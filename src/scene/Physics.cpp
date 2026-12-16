// Physics.cpp - spring joints + painted cloth (position-based dynamics).
#include "Physics.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

static const float kSubstep = 1.0f / 120.0f;
static const int kMaxSubsteps = 8;

static Vec3 lerp3(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

static Vec3 closestOnSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 ab = b - a;
    float l2 = dot(ab, ab);
    if (l2 < 1e-12f) return a;
    float t = std::clamp(dot(p - a, ab) / l2, 0.0f, 1.0f);
    return a + ab * t;
}

// Rotation that turns direction u into direction v (Rodrigues).
static Mat4 rotationBetween(Vec3 u, Vec3 v) {
    Mat4 r = Mat4::identity();
    float lu = length(u), lv = length(v);
    if (lu < 1e-8f || lv < 1e-8f) return r;
    u = u * (1.0f / lu); v = v * (1.0f / lv);
    Vec3 w = cross(u, v);
    float c = dot(u, v);
    if (c < -0.9999f) return r;
    float k = 1.0f / (1.0f + c);
    r.m[0][0] = w.x * w.x * k + c;   r.m[0][1] = w.x * w.y * k - w.z; r.m[0][2] = w.x * w.z * k + w.y;
    r.m[1][0] = w.y * w.x * k + w.z; r.m[1][1] = w.y * w.y * k + c;   r.m[1][2] = w.y * w.z * k - w.x;
    r.m[2][0] = w.z * w.x * k - w.y; r.m[2][1] = w.z * w.y * k + w.x; r.m[2][2] = w.z * w.z * k + c;
    return r;
}

static Mat4 translate(const Vec3& t) {
    Mat4 m = Mat4::identity();
    m.m[0][3] = t.x; m.m[1][3] = t.y; m.m[2][3] = t.z;
    return m;
}

// Matrices for skinning a mesh on the CPU (same maths as the vertex shader).
static void meshPalette(const Mesh& mesh, const std::vector<Mat4>& pose, std::vector<Mat4>& out) {
    out.clear();
    if (mesh.skinned) {
        for (size_t b = 0; b < mesh.boneNodes.size(); b++) out.push_back(pose[mesh.boneNodes[b]] * mesh.geometryToBone[b]);
    } else if (!mesh.instanceNodes.empty()) {
        out.push_back(instanceWorld(pose, mesh, 0));
    } else {
        out.push_back(Mat4::identity());
    }
}
static Vec3 skinPoint(const Vertex& v, const std::vector<Mat4>& pal) {
    Vec3 p(v.pos[0], v.pos[1], v.pos[2]), r(0, 0, 0);
    float total = 0;
    for (int k = 0; k < 4; k++) {
        if (v.weights[k] <= 0 || v.bones[k] >= pal.size()) continue;
        r += pal[v.bones[k]].transformPoint(p) * v.weights[k];
        total += v.weights[k];
    }
    return total > 0 ? r * (1.0f / total) : pal[0].transformPoint(p);
}

static std::vector<std::string> splitKeywords(const char* text) {
    std::vector<std::string> out;
    std::string cur;
    for (const char* c = text;; c++) {
        if (*c == 0 || *c == ',' || *c == ' ' || *c == ';') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
            if (*c == 0) break;
        } else cur += (char)std::tolower((unsigned char)*c);
    }
    return out;
}

bool Physics::active() const { return settings.enabled && (!m_spring.empty() || !m_cloth.empty()); }

void Physics::setup(const Scene& scene) {
    clothMeshes.assign(scene.meshes.size(), ClothMeshSettings());
    wiggleMeshes.assign(scene.meshes.size(), WiggleSettings());
    for (size_t i = 0; i < scene.meshes.size(); i++) {
        const Mesh& m = scene.meshes[i];
        for (size_t c = 0; c < m.colorSetNames.size(); c++) {
            std::string n = m.colorSetNames[c];
            for (char& ch : n) ch = (char)std::tolower((unsigned char)ch);
            if (n.find("cloth") != std::string::npos || n.find("sim") != std::string::npos) {
                clothMeshes[i].enabled = true;
                clothMeshes[i].colorSet = (int)c;
                break;
            }
        }
    }
    m_spring.clear(); m_cloth.clear(); m_capsules.clear(); m_chainRoots.clear();
    m_dirty = true;
    m_hasPose = false;
}

void Physics::rebuild(const Scene& scene, const std::vector<Mat4>& pose) {
    m_grab = Grab();
    if (clothMeshes.size() != scene.meshes.size()) clothMeshes.resize(scene.meshes.size());
    if (wiggleMeshes.size() != scene.meshes.size()) wiggleMeshes.resize(scene.meshes.size());
    m_groundY = scene.groundHeight;
    buildSprings(scene, pose);
    buildColliders(scene, pose);
    buildCloth(scene, pose);
    m_dirty = false;
}

void Physics::reset(const Scene& scene, std::vector<Mat4>& pose) {
    if (m_dirty || !m_hasPose) rebuild(scene, pose);
    m_hasPose = true;
    m_time = 0;
    m_accum = 0;
    if (!settings.enabled) return;
    updateTargets(scene, pose);
    m_animPrev = m_animCur;
    for (SpringJoint& s : m_spring) s.p = s.prev = m_animCur[s.joint];
    for (Cloth& c : m_cloth) {
        c.targetPrev = c.target;
        c.p = c.prev = c.target;
    }
    // Pre-roll half a second in this pose so hair and cloth start settled.
    for (int i = 0; i < 60; i++) { substep(kSubstep, 1.0f); m_time += kSubstep; }
    applySpringsToPose(scene, pose);
    writeClothVertices(scene);
}

void Physics::step(const Scene& scene, std::vector<Mat4>& pose, double dt) {
    if (!settings.enabled) return;
    if (m_dirty || !m_hasPose) { reset(scene, pose); return; }

    m_animPrev = m_animCur;
    updateTargets(scene, pose);

    int n = 0;
    if (dt > 0) {
        m_accum += dt;
        n = (int)(m_accum / kSubstep);
        if (n < 1) n = 1;
        if (n > kMaxSubsteps) n = kMaxSubsteps;
        m_accum = std::max(0.0, m_accum - n * kSubstep);
    }
    for (int i = 0; i < n; i++) {
        substep(kSubstep, (i + 1) / (float)n);
        m_time += kSubstep;
    }
    if (n == 0) {
        for (Cloth& c : m_cloth)
            for (size_t i = 0; i < c.p.size(); i++)
                if (c.invMass[i] == 0) c.p[i] = c.prev[i] = c.target[i];
        for (SpringJoint& s : m_spring)
            if (s.parent < 0) s.p = s.prev = m_animCur[s.joint];
    }
    applySpringsToPose(scene, pose);
    writeClothVertices(scene);
}

const std::vector<Vertex>* Physics::clothVertices(int meshIndex) const {
    if (!settings.enabled || meshIndex < 0 || meshIndex >= (int)m_clothOfMesh.size()) return nullptr;
    int c = m_clothOfMesh[meshIndex];
    return c >= 0 && !m_cloth[c].out.empty() ? &m_cloth[c].out : nullptr;
}

// Building
void Physics::buildSprings(const Scene& scene, const std::vector<Mat4>& pose) {
    m_spring.clear();
    m_chainRoots.clear();
    const size_t J = scene.joints.size();
    m_springOfJoint.assign(J, -1);
    m_animCur.assign(J, Vec3());
    m_animPrev = m_animCur;
    if (J == 0) return;

    std::vector<std::string> keys = splitKeywords(settings.springKeywords);
    std::vector<int> order(J);
    for (size_t i = 0; i < J; i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return scene.joints[a].depth < scene.joints[b].depth; });

    std::vector<char> dyn(J, 0);
    for (int j : order) {
        const Joint& jt = scene.joints[j];
        if (jt.owner < 0) continue;
        if (jt.parent >= 0 && dyn[jt.parent]) { dyn[j] = 1; continue; }
        std::string n = jt.name;
        size_t colon = n.find_last_of(':');
        if (colon != std::string::npos) n = n.substr(colon + 1);
        for (char& c : n) c = (char)std::tolower((unsigned char)c);
        for (const std::string& k : keys)
            if (!k.empty() && n.find(k) != std::string::npos) { dyn[j] = 1; break; }
    }
    for (int j : order) {
        if (!dyn[j]) continue;
        SpringJoint s;
        s.joint = j;
        int pj = scene.joints[j].parent;
        s.parent = (pj >= 0 && dyn[pj]) ? m_springOfJoint[pj] : -1;
        Vec3 p = pose[scene.joints[j].node].translation();
        s.p = s.prev = p;
        if (s.parent >= 0) s.restLength = length(p - pose[scene.joints[pj].node].translation());
        else m_chainRoots.push_back(scene.joints[j].name);
        m_springOfJoint[j] = (int)m_spring.size();
        m_spring.push_back(s);
    }
    // Chains of a single joint can't swing anything: drop them.
    std::vector<int> childCount(m_spring.size(), 0);
    for (const SpringJoint& s : m_spring) if (s.parent >= 0) childCount[s.parent]++;
    if (std::all_of(m_spring.begin(), m_spring.end(), [](const SpringJoint& s) { return s.parent < 0; })) {
        m_spring.clear();
        m_chainRoots.clear();
        m_springOfJoint.assign(J, -1);
    }
}

// Corrective / twist / helper joints (pec, delt, bulge, lid, lip...) don't get body colliders of their
// own: their skin belongs to the main joint above them.
static bool helperJoint(const std::string& name) {
    std::vector<std::string> t;
    std::string cur;
    auto flush = [&]() { if (!cur.empty()) t.push_back(cur); cur.clear(); };
    for (char ch : name) {
        unsigned char c = (unsigned char)ch;
        if (c == ':') { flush(); t.clear(); continue; }
        if (!std::isalpha(c)) { flush(); continue; }
        if (std::isupper(c) && !cur.empty() && std::islower((unsigned char)cur.back())) flush();
        cur += (char)std::tolower(c);
    }
    flush();
    static const char* bad[] = { "corr", "correct", "corrective", "twist", "roll", "jiggle", "bulge", "fix", "helper", "help", "pec", "delt",
                                 "trap", "lat", "breast", "lid", "eyelid", "brow", "lip", "cheek", "socket", "ik", "ctrl", "bend", "drv",
                                 "driver", "aux", "adj", "meta", "jaw", "tongue", "teeth", "eye", "ear", "cor", "corrector", "pose", "sdk", "blend" };
    for (const std::string& w : t)
        for (const char* b : bad) if (w == b) return true;
    return false;
}

// Fitted bodies, like Unreal's Physics Asset: one capsule per main body part - hips, up to three spine
// pieces (belly, mid, chest) and the neck lying across the body, the head, and upper arm, forearm, hand,
// thigh, shin and foot on each side. Each is fitted to the skin it carries: centred on it, as long as it runs
// along the part (8th to 92nd percentile) and as thick as the median distance of the skin from its axis.
// Its ends ride on the part's joint, so it follows the animation. Returns false when there's no hips / spine.
float g_bodyFit = 0.25f;   // how thick a fitted body is: this share of its skin lies within it (lower: inside the skin)
static bool buildSimpleBodies(const Scene& scene, const std::vector<Mat4>& pose, const std::vector<int>& springOf,
                              const std::vector<char>& clothMesh, std::vector<Capsule>& out) {
    const int J = (int)scene.joints.size();
    std::vector<std::string> role(J);
    for (int j = 0; j < J; j++) role[j] = scene.joints[j].owner < 0 ? std::string() : canonicalJointName(scene.joints[j].name);
    auto P = [&](int j) { return pose[scene.joints[j].node].translation(); };
    auto depth = [&](int j) { int d = 0; for (int k = scene.joints[j].parent; k >= 0 && d < 512; k = scene.joints[k].parent) d++; return d; };
    std::set<int> owners;
    for (int j = 0; j < J; j++) if (!role[j].empty()) owners.insert(scene.joints[j].owner);
    bool any = false;
    for (int owner : owners) {
        auto find = [&](const std::string& r) { int best = -1; for (int j = 0; j < J; j++) if (scene.joints[j].owner == owner && role[j] == r && (best < 0 || depth(j) < depth(best))) best = j; return best; };
        const int hips = find("hips");
        std::vector<int> spine;
        for (int j = 0; j < J; j++) if (scene.joints[j].owner == owner && role[j] == "spine") spine.push_back(j);
        if (hips < 0 || spine.empty()) continue;
        std::sort(spine.begin(), spine.end(), [&](int a, int b) { return depth(a) < depth(b); });
        const int neck = find("neck"), head = find("head");
        struct Body { int frame; Vec3 axis; std::vector<Vec3> pts; std::string role; };
        std::vector<Body> bodies;
        std::map<int, int> bodyOf;   // joint -> body
        // across the body: left minus right (thighs, else upper arms), else the hips' own X
        Vec3 across(1, 0, 0);
        { const int tl = find("thigh_l"), tr = find("thigh_r"), ul = find("upperarm_l"), ur = find("upperarm_r");
          if (tl >= 0 && tr >= 0 && length(P(tl) - P(tr)) > 1e-4f) across = normalize(P(tl) - P(tr));
          else if (ul >= 0 && ur >= 0 && length(P(ul) - P(ur)) > 1e-4f) across = normalize(P(ul) - P(ur)); }
        auto add = [&](int frame, const Vec3& axis, const char* r) { bodies.push_back({ frame, axis, {}, r }); return (int)bodies.size() - 1; };
        bodyOf[hips] = add(hips, across, "hips");
        // the spine in at most three pieces: each piece takes the joints nearest it
        const int nS = (int)spine.size(), pieces = std::min(3, nS);
        std::vector<int> pieceBody(pieces);
        for (int k = 0; k < pieces; k++) pieceBody[k] = add(spine[std::min(nS - 1, (k * nS) / pieces)], across, "spine");
        for (int k = 0; k < nS; k++) bodyOf[spine[k]] = pieceBody[std::min(pieces - 1, (k * pieces) / nS)];
        auto axisTo = [&](int a, int b) { Vec3 d = b >= 0 ? P(b) - P(a) : Vec3(0, 1, 0); return length(d) > 1e-5f ? normalize(d) : Vec3(0, 1, 0); };
        if (neck >= 0) bodyOf[neck] = add(neck, axisTo(neck, head), "neck");
        if (head >= 0) bodyOf[head] = add(head, neck >= 0 ? axisTo(neck, head) : Vec3(0, 1, 0), "head");
        for (const char* sd : { "l", "r" }) {
            const std::string S = sd;
            const int ua = find("upperarm_" + S), fa = find("forearm_" + S), ha = find("hand_" + S);
            const int th = find("thigh_" + S), ca = find("calf_" + S), ft = find("foot_" + S), to = find("toe_" + S);
            int fin = find("middle1_" + S); if (fin < 0) fin = find("index1_" + S);
            if (ua >= 0) bodyOf[ua] = add(ua, axisTo(ua, fa), "arm");
            if (fa >= 0) bodyOf[fa] = add(fa, axisTo(fa, ha), "arm");
            if (ha >= 0) bodyOf[ha] = add(ha, axisTo(ha, fin), "hand");
            if (th >= 0) bodyOf[th] = add(th, axisTo(th, ca), "leg");
            if (ca >= 0) bodyOf[ca] = add(ca, axisTo(ca, ft), "leg");
            if (ft >= 0) bodyOf[ft] = add(ft, axisTo(ft, to), "foot");
        }
        // which body a joint's skin belongs to: its own, else the nearest joint above it that has one
        // (twists, correctives, fingers and toes go to their part; clavicles' skin to none - like Unreal)
        std::vector<int> jb(J, -1);
        for (int j = 0; j < J; j++) {
            if (scene.joints[j].owner != owner) continue;
            if (role[j].rfind("clavicle", 0) == 0) continue;
            for (int k = j; k >= 0; k = scene.joints[k].parent) {
                auto it = bodyOf.find(k);
                if (it != bodyOf.end()) { jb[j] = it->second; break; }
                if (role[k].rfind("clavicle", 0) == 0) break;
            }
        }
        std::unordered_map<int, int> jointOfNode;
        for (int j = 0; j < J; j++) jointOfNode[scene.joints[j].node] = j;
        std::vector<Mat4> pal;
        size_t total = 0;
        for (size_t mi = 0; mi < scene.meshes.size(); mi++) if (scene.meshes[mi].skinned) total += scene.meshes[mi].vertices.size();
        const size_t stride = std::max<size_t>(1, total / 40000);
        for (size_t mi = 0; mi < scene.meshes.size(); mi++) {
            const Mesh& mesh = scene.meshes[mi];
            if (!mesh.skinned || !mesh.visible || mesh.deleted || (mi < clothMesh.size() && clothMesh[mi])) continue;
            meshPalette(mesh, pose, pal);
            for (size_t v = 0; v < mesh.vertices.size(); v += stride) {
                const Vertex& vx = mesh.vertices[v];
                int best = 0;
                for (int k = 1; k < 4; k++) if (vx.weights[k] > vx.weights[best]) best = k;
                if (vx.bones[best] >= mesh.boneNodes.size()) continue;
                auto it = jointOfNode.find(mesh.boneNodes[vx.bones[best]]);
                if (it == jointOfNode.end() || scene.joints[it->second].owner != owner) continue;
                const int b = jb[it->second];
                if (b < 0 || (it->second < (int)springOf.size() && springOf[it->second] >= 0)) continue;
                bodies[b].pts.push_back(skinPoint(vx, pal));
            }
        }
        auto pct = [](std::vector<float> v, float q) { if (v.empty()) return 0.0f; size_t k = std::min(v.size() - 1, (size_t)(q * v.size())); std::nth_element(v.begin(), v.begin() + k, v.end()); return v[k]; };
        for (Body& bd : bodies) {
            if (bd.pts.size() < 12) continue;
            Vec3 c(0, 0, 0);
            for (const Vec3& p : bd.pts) c += p;
            c = c * (1.0f / bd.pts.size());
            const Vec3 d = bd.axis;
            std::vector<float> t, q;
            t.reserve(bd.pts.size()); q.reserve(bd.pts.size());
            for (const Vec3& p : bd.pts) { const float tt = dot(p - c, d); t.push_back(tt); q.push_back(length(p - c - d * tt)); }
            // the hand and foot are flatter than round: a slimmer fit keeps them inside the fingers / sole
            const float r = pct(q, (bd.role == "hand" || bd.role == "foot" ? 0.8f : 1.0f) * g_bodyFit);
            if (r < 1e-4f) continue;
            float lo = pct(t, 0.08f) + r, hi = pct(t, 0.92f) - r;
            if (lo > hi) lo = hi = (lo + hi) * 0.5f;
            const Vec3 A = c + d * lo, B = c + d * hi;
            const Mat4 inv = inverse(pose[scene.joints[bd.frame].node]);
            Capsule cap;
            cap.jointA = bd.frame; cap.jointB = -1; cap.frame = bd.frame;
            cap.la = inv.transformPoint(A); cap.lb = inv.transformPoint(B);
            cap.radius = r;
            cap.a = A; cap.b = B;
            out.push_back(cap);
            any = true;
        }
    }
    return any;
}

void Physics::buildColliders(const Scene& scene, const std::vector<Mat4>& pose) {
    m_capsules.clear();
    for (const Scene::Sphere& s : scene.demoColliders) {
        Capsule c;
        c.radius = s.radius;
        c.a = c.b = s.center;
        m_capsules.push_back(c);
    }
    const size_t J = scene.joints.size();
    if (!settings.bodyColliders || J == 0 || scene.meshes.empty()) return;
    {
        std::vector<char> cm(scene.meshes.size(), 0);
        for (size_t mi = 0; mi < scene.meshes.size() && mi < clothMeshes.size(); mi++) cm[mi] = clothMeshes[mi].enabled ? 1 : 0;
        if (buildSimpleBodies(scene, pose, m_springOfJoint, cm, m_capsules)) { applyBodyEdits(); return; }
    }
    // no hips / spine found by name: one capsule per main bone (the older, finer set)

    // Main joints only: a helper's skin goes to the nearest main joint above it
    // fingers count as helpers too: their skin goes to the hand (they barely move the cloth)
    auto finger = [&](int j) { std::string k = canonicalJointName(scene.joints[j].name);
        for (const char* f : { "thumb", "index", "middle", "ring", "pinky" })
            if (k.rfind(f, 0) == 0) return true;
        return false;
    };
    std::vector<int> mainOf(J, -1);
    for (size_t j = 0; j < J; j++) {
        int k = (int)j;
        while (k >= 0 && (helperJoint(scene.joints[k].name) || finger(k))) k = scene.joints[k].parent;
        mainOf[j] = scene.joints[j].owner < 0 ? -1 : k;
    }
    std::unordered_map<int, int> jointOfNode;
    for (size_t j = 0; j < J; j++) if (mainOf[j] >= 0) jointOfNode[scene.joints[j].node] = mainOf[j];
    std::vector<std::vector<int>> children(J);
    for (size_t j = 0; j < J; j++) {
        if (mainOf[j] != (int)j) continue;
        int p = scene.joints[j].parent >= 0 ? mainOf[scene.joints[j].parent] : -1;
        if (p >= 0 && m_springOfJoint[j] < 0 && m_springOfJoint[p] < 0) children[p].push_back((int)j);
    }

    // Distances from each body vertex to the bone it is mostly weighted to.
    std::map<std::pair<int, int>, std::vector<float>> samples;
    std::vector<Mat4> pal;
    size_t totalVerts = 0;
    for (size_t mi = 0; mi < scene.meshes.size(); mi++)
        if (scene.meshes[mi].skinned && !(mi < clothMeshes.size() && clothMeshes[mi].enabled)) totalVerts += scene.meshes[mi].vertices.size();
    size_t stride = std::max<size_t>(1, totalVerts / 30000);

    for (size_t mi = 0; mi < scene.meshes.size(); mi++) {
        const Mesh& mesh = scene.meshes[mi];
        if (!mesh.skinned || !mesh.visible) continue;
        if (mi < clothMeshes.size() && clothMeshes[mi].enabled) continue;
        meshPalette(mesh, pose, pal);
        for (size_t v = 0; v < mesh.vertices.size(); v += stride) {
            const Vertex& vx = mesh.vertices[v];
            int best = 0;
            for (int k = 1; k < 4; k++) if (vx.weights[k] > vx.weights[best]) best = k;
            if (vx.bones[best] >= mesh.boneNodes.size()) continue;
            auto it = jointOfNode.find(mesh.boneNodes[vx.bones[best]]);
            if (it == jointOfNode.end()) continue;
            int j = it->second;
            if (m_springOfJoint[j] >= 0) continue;
            Vec3 p = skinPoint(vx, pal);
            Vec3 a = pose[scene.joints[j].node].translation();
            if (children[j].empty()) {
                samples[{ j, -1 }].push_back(length(p - a));
            } else {
                int bestChild = -1; float bestD = 1e30f;
                for (int c : children[j]) {
                    Vec3 b = pose[scene.joints[c].node].translation();
                    float d = length(p - closestOnSegment(p, a, b));
                    if (d < bestD) { bestD = d; bestChild = c; }
                }
                samples[{ j, bestChild }].push_back(bestD);
            }
        }
    }
    for (auto& kv : samples) {
        std::vector<float>& d = kv.second;
        if (d.size() < 8) continue;
        // Fit the body: the median distance of the skin from the bone (a bit tighter than before
        // left gaps cloth sank into)
        std::nth_element(d.begin(), d.begin() + d.size() * 55 / 100, d.end());
        float r = d[d.size() * 55 / 100];
        if (r < 1e-4f) continue;
        Capsule c;
        c.jointA = kv.first.first;
        c.jointB = kv.first.second;
        c.radius = r;
        m_capsules.push_back(c);
    }
    applyBodyEdits();
}

void Physics::buildCloth(const Scene& scene, const std::vector<Mat4>& pose) {
    m_cloth.clear();
    m_clothOfMesh.assign(scene.meshes.size(), -1);
    std::vector<Mat4> pal;
    for (size_t mi = 0; mi < scene.meshes.size(); mi++) {
        const ClothMeshSettings& cs = clothMeshes[mi];
        const Mesh& mesh = scene.meshes[mi];
        const size_t sets = mesh.colorSetNames.size();
        if (!cs.enabled || sets == 0 || cs.colorSet >= (int)sets || mesh.colors.size() < mesh.vertices.size() * sets * 4) continue;

        Cloth c;
        c.mesh = (int)mi;
        c.wiggle = mi < wiggleMeshes.size() && wiggleMeshes[mi].on == 1;
        // 1) Fine points: one per original control point (UV-seam copies share one)
        std::unordered_map<uint32_t, uint32_t> fineOfCP;
        c.particleOfVertex.resize(mesh.vertices.size());
        for (size_t v = 0; v < mesh.vertices.size(); v++) {
            uint32_t cp = v < mesh.controlPoint.size() ? mesh.controlPoint[v] : (uint32_t)v;
            auto it = fineOfCP.find(cp);
            uint32_t fi;
            if (it == fineOfCP.end()) {
                fi = (uint32_t)c.fineRep.size();
                fineOfCP[cp] = fi;
                c.fineRep.push_back((int)v);
                c.fineWeight.push_back(0.0f);
            } else fi = it->second;
            c.particleOfVertex[v] = fi;
            float w = mesh.colors[(v * sets + cs.colorSet) * 4 + std::clamp(cs.channel, 0, 3)];
            if (cs.invert) w = 1.0f - w;
            c.fineWeight[fi] = std::max(c.fineWeight[fi], std::clamp(w, 0.0f, 1.0f));
        }
        const size_t F = c.fineRep.size();
        for (float& w : c.fineWeight) if (w < 0.01f) w = 0.0f;
        size_t freeFine = 0;
        for (float w : c.fineWeight) freeFine += w > 0;
        if (freeFine == 0) continue;
        meshPalette(mesh, pose, pal);
        c.fineTarget.resize(F);
        for (size_t f = 0; f < F; f++) c.fineTarget[f] = skinPoint(mesh.vertices[c.fineRep[f]], pal);

        // 2) Simulated points: the fine points, or clusters of them when the mesh is dense.
        //    Pinned and free points never share a cluster.
        const size_t maxP = (size_t)std::max(50, settings.clothMaxParticles);
        c.coarseOf.resize(F);
        size_t C = F;
        float cell = 0;
        std::unordered_map<uint64_t, uint32_t> clusterOfCell;
        auto cellKey = [&](const Vec3& p, bool pinned) {
            int64_t x = (int64_t)std::floor(p.x / cell) + 1000000, y = (int64_t)std::floor(p.y / cell) + 1000000, z = (int64_t)std::floor(p.z / cell) + 1000000;
            return ((uint64_t)x * 73856093ull) ^ ((uint64_t)y * 19349663ull << 1) ^ ((uint64_t)z * 83492791ull << 2) ^ (pinned ? 0x9E3779B97F4A7C15ull : 0);
        };
        if (F <= maxP) {
            for (size_t f = 0; f < F; f++) c.coarseOf[f] = (uint32_t)f;
        } else {
            float area = 0;
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const Vec3& a = c.fineTarget[c.particleOfVertex[mesh.indices[t]]];
                area += 0.5f * length(cross(c.fineTarget[c.particleOfVertex[mesh.indices[t + 1]]] - a, c.fineTarget[c.particleOfVertex[mesh.indices[t + 2]]] - a));
            }
            cell = std::max(1e-4f, std::sqrt(std::max(area, 1e-8f) / (float)maxP));
            for (int attempt = 0; attempt < 12; attempt++) {
                clusterOfCell.clear();
                for (size_t f = 0; f < F; f++) {
                    uint64_t k = cellKey(c.fineTarget[f], c.fineWeight[f] == 0);
                    auto it = clusterOfCell.find(k);
                    if (it == clusterOfCell.end()) it = clusterOfCell.emplace(k, (uint32_t)clusterOfCell.size()).first;
                    c.coarseOf[f] = it->second;
                }
                C = clusterOfCell.size();
                if (C <= maxP * 1.3) break;
                cell *= 1.25f;
            }
        }
        // Averages per simulated point
        c.coarseCount.assign(C, 0.0f);
        std::vector<float> wsum(C, 0.0f);
        std::vector<char> pinnedC(C, 0);
        c.target.assign(C, Vec3(0, 0, 0));
        for (size_t f = 0; f < F; f++) {
            uint32_t k = c.coarseOf[f];
            c.coarseCount[k] += 1.0f;
            c.target[k] += c.fineTarget[f];
            wsum[k] += c.fineWeight[f];
            if (c.fineWeight[f] == 0) pinnedC[k] = 1;
        }
        c.maxDist.resize(C);
        c.invMass.resize(C);
        for (size_t k = 0; k < C; k++) {
            c.target[k] = c.target[k] * (1.0f / std::max(1.0f, c.coarseCount[k]));
            float w = pinnedC[k] ? 0.0f : wsum[k] / std::max(1.0f, c.coarseCount[k]);
            c.maxDist[k] = w * cs.maxDistance;
            c.invMass[k] = w > 0 ? 1.0f : 0.0f;
        }
        c.targetPrev = c.p = c.prev = c.target;

        // 3) How each fine point follows: its own cluster plus the nearest neighbouring ones.
        c.fineMap.assign(F * 4, 0);
        c.fineW.assign(F * 4, 0.0f);
        if (C == F) {
            for (size_t f = 0; f < F; f++) { c.fineMap[f * 4] = (uint32_t)f; c.fineW[f * 4] = 1.0f; }
        } else {
            for (size_t f = 0; f < F; f++) {
                const Vec3& p = c.fineTarget[f];
                uint32_t best[4] = { c.coarseOf[f], 0, 0, 0 };
                float bd[4] = { length(c.target[c.coarseOf[f]] - p), 1e30f, 1e30f, 1e30f };
                for (int dz = -1; dz <= 1; dz++)
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                            for (int pin = 0; pin < 2; pin++) {
                                auto it = clusterOfCell.find(cellKey(p + Vec3(dx * cell, dy * cell, dz * cell), pin == 1));
                                if (it == clusterOfCell.end() || it->second == best[0]) continue;
                                float d = length(c.target[it->second] - p);
                                for (int s = 1; s < 4; s++)
                                    if (d < bd[s]) {
                                        for (int m = 3; m > s; m--) { bd[m] = bd[m - 1]; best[m] = best[m - 1]; }
                                        bd[s] = d; best[s] = it->second;
                                        break;
                                    }
                            }
                float tw = 0;
                for (int s = 0; s < 4; s++) {
                    if (bd[s] > 1e29f) continue;
                    float w = 1.0f / (bd[s] * bd[s] + cell * cell * 0.05f);
                    c.fineMap[f * 4 + s] = best[s];
                    c.fineW[f * 4 + s] = w;
                    tw += w;
                }
                for (int s = 0; s < 4; s++) c.fineW[f * 4 + s] /= std::max(tw, 1e-12f);
            }
        }
        c.finePos = c.fineTarget;

        // Stretch edges + bend links (across each shared edge) between simulated points.
        std::unordered_map<uint64_t, uint32_t> edgeOpposite;
        std::unordered_set<uint64_t> haveEdge, haveBend;
        auto key = [](uint32_t a, uint32_t b) { if (a > b) std::swap(a, b); return ((uint64_t)a << 32) | b; };
        auto addLink = [&](std::vector<Edge>& list, std::unordered_set<uint64_t>& seen, uint32_t a, uint32_t b) {
            if (a == b || (c.invMass[a] == 0 && c.invMass[b] == 0)) return;
            if (!seen.insert(key(a, b)).second) return;
            list.push_back({ a, b, length(c.target[a] - c.target[b]) });
        };
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            uint32_t tri[3] = { c.coarseOf[c.particleOfVertex[mesh.indices[t]]], c.coarseOf[c.particleOfVertex[mesh.indices[t + 1]]],
                                c.coarseOf[c.particleOfVertex[mesh.indices[t + 2]]] };
            if (tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2]) {
                for (int e = 0; e < 3; e++) addLink(c.stretch, haveEdge, tri[e], tri[(e + 1) % 3]);
                continue;
            }
            for (int e = 0; e < 3; e++) {
                uint32_t a = tri[e], b = tri[(e + 1) % 3], o = tri[(e + 2) % 3];
                addLink(c.stretch, haveEdge, a, b);
                uint64_t k = key(a, b);
                auto it = edgeOpposite.find(k);
                if (it == edgeOpposite.end()) edgeOpposite[k] = o;
                else addLink(c.bend, haveBend, it->second, o);
            }
        }
        const size_t P = C;

        // Only test colliders near the cloth.
        Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        for (size_t i = 0; i < P; i++) { mn = vmin(mn, c.target[i]); mx = vmax(mx, c.target[i]); }
        float pad = cs.maxDistance + 0.1f;
        mn = mn - Vec3(pad, pad, pad); mx = mx + Vec3(pad, pad, pad);
        for (size_t k = 0; k < m_capsules.size(); k++) {
            const Capsule& cap = m_capsules[k];
            Vec3 a = cap.jointA >= 0 ? pose[scene.joints[cap.jointA].node].translation() : cap.a;
            Vec3 b = cap.jointB >= 0 ? pose[scene.joints[cap.jointB].node].translation() : (cap.jointA >= 0 ? a : cap.b);
            Vec3 cmin = vmin(a, b) - Vec3(cap.radius, cap.radius, cap.radius);
            Vec3 cmax = vmax(a, b) + Vec3(cap.radius, cap.radius, cap.radius);
            bool overlap = cmin.x <= mx.x && cmax.x >= mn.x && cmin.y <= mx.y && cmax.y >= mn.y && cmin.z <= mx.z && cmax.z >= mn.z;
            if (overlap || cap.jointA < 0) c.colliders.push_back((int)k);
        }

        c.out = mesh.vertices;
        for (Vertex& v : c.out) { v.bones[0] = v.bones[1] = v.bones[2] = v.bones[3] = 0; v.weights[0] = 1; v.weights[1] = v.weights[2] = v.weights[3] = 0; }
        m_clothOfMesh[mi] = (int)m_cloth.size();
        m_cloth.push_back(std::move(c));
    }
}

// Simulation
void Physics::updateTargets(const Scene& scene, const std::vector<Mat4>& pose) {
    if (m_animCur.size() != scene.joints.size()) m_animCur.assign(scene.joints.size(), Vec3());
    for (size_t j = 0; j < scene.joints.size(); j++) m_animCur[j] = pose[scene.joints[j].node].translation();
    for (Capsule& c : m_capsules) {
        if (c.jointA < 0) continue;
        if (c.frame >= 0 && c.frame < (int)scene.joints.size()) {
            const Mat4& F = pose[scene.joints[c.frame].node];
            c.a = F.transformPoint(c.la); c.b = F.transformPoint(c.lb);
        } else {
            c.a = m_animCur[c.jointA];
            c.b = c.jointB >= 0 ? m_animCur[c.jointB] : c.a;
        }
        if (c.extA != 0 || c.extB != 0) {
            Vec3 ax = c.b - c.a; float l = length(ax);
            Vec3 d = l > 1e-6f ? ax * (1.0f / l) : Vec3(0, 1, 0);
            c.a = c.a - d * c.extA; c.b = c.b + d * c.extB;
        }
    }
    std::vector<Mat4> pal;
    for (Cloth& c : m_cloth) {
        const Mesh& mesh = scene.meshes[c.mesh];
        meshPalette(mesh, pose, pal);
        c.targetPrev = c.target;
        for (size_t f = 0; f < c.fineRep.size(); f++) c.fineTarget[f] = skinPoint(mesh.vertices[c.fineRep[f]], pal);
        for (Vec3& t : c.target) t = Vec3(0, 0, 0);
        for (size_t f = 0; f < c.fineRep.size(); f++) c.target[c.coarseOf[f]] += c.fineTarget[f];
        for (size_t k = 0; k < c.target.size(); k++) c.target[k] = c.target[k] * (1.0f / std::max(1.0f, c.coarseCount[k]));
    }
    buildMeshColliders(scene, pose);
}

// Mesh colliders
static Vec3 closestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    // Ericson, Real-Time Collision Detection 5.1.5
    Vec3 ab = b - a, ac = c - a, ap = p - a;
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    Vec3 bp = p - b; float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    Vec3 cp = p - c; float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    float den = 1.0f / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}
static long long cellKey(int x, int y, int z) { return ((long long)(x & 0x1FFFFF) << 42) | ((long long)(y & 0x1FFFFF) << 21) | (long long)(z & 0x1FFFFF); }
static const float kMeshReach = 0.015f;

void Physics::buildMeshColliders(const Scene& scene, const std::vector<Mat4>& pose) {
    m_mtri.clear(); m_cellStart.clear(); m_cellTris.clear();
    for (Cloth& c : m_cloth) { c.hintP.resize(c.p.size(), -1); c.hintF.resize(c.fineRep.size(), -1); }
    bool any = false;
    for (size_t i = 0; i < meshColliders.size() && i < scene.meshes.size(); i++) if (meshColliders[i]) any = true;
    if (!any || (m_cloth.empty() && m_spring.empty())) return;
    // only the part of each collider near what's simulated: the targets' box, grown by how far they can swing
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    float swing = 0.1f;
    for (const Cloth& c : m_cloth) {
        for (const Vec3& t : c.target) { mn = vmin(mn, t); mx = vmax(mx, t); }
        for (float d : c.maxDist) swing = std::max(swing, std::min(d, 1.0f));
    }
    for (const SpringJoint& s : m_spring) if (s.joint >= 0 && s.joint < (int)m_animCur.size()) { mn = vmin(mn, m_animCur[s.joint]); mx = vmax(mx, m_animCur[s.joint]); swing = std::max(swing, 0.5f); }
    if (mn.x > mx.x) return;
    const Vec3 grow(swing + 0.1f, swing + 0.1f, swing + 0.1f);
    mn = mn - grow; mx = mx + grow;
    std::vector<Mat4> pal;
    std::vector<Vec3> wp;
    for (size_t mi = 0; mi < meshColliders.size() && mi < scene.meshes.size(); mi++) {
        if (!meshColliders[mi]) continue;
        const Mesh& m = scene.meshes[mi];
        if (!m.visible || m.deleted) continue;
        if (mi < m_clothOfMesh.size() && m_clothOfMesh[mi] >= 0) continue;
        meshPalette(m, pose, pal);
        for (Mat4& x : pal) x = m.userXform * x;
        // Skin only the vertices in the region, then simplify by clustering them on a 2.5 cm grid
        const float cl = 0.025f, icl = 1.0f / cl;
        std::vector<int> cluster(m.vertices.size(), -1);
        std::unordered_map<long long, int> clusterOf;
        std::vector<Vec3> csum; std::vector<float> ccount;
        for (size_t v = 0; v < m.vertices.size(); v++) {
            Vec3 p = skinPoint(m.vertices[v], pal);
            if (p.x < mn.x || p.y < mn.y || p.z < mn.z || p.x > mx.x || p.y > mx.y || p.z > mx.z) continue;
            long long k = ((long long)((int)std::floor(p.x * icl) & 0x1FFFFF) << 42) | ((long long)((int)std::floor(p.y * icl) & 0x1FFFFF) << 21) | (long long)((int)std::floor(p.z * icl) & 0x1FFFFF);
            auto it = clusterOf.find(k);
            int c;
            if (it == clusterOf.end()) { c = (int)csum.size(); clusterOf[k] = c; csum.push_back(Vec3(0, 0, 0)); ccount.push_back(0); }
            else c = it->second;
            csum[c] += p; ccount[c] += 1; cluster[v] = c;
        }
        wp.resize(csum.size());
        for (size_t c = 0; c < csum.size(); c++) wp[c] = csum[c] * (1.0f / ccount[c]);
        std::unordered_map<long long, char> seen;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
            int ia = cluster[m.indices[t]], ib = cluster[m.indices[t + 1]], ic = cluster[m.indices[t + 2]];
            if (ia < 0 || ib < 0 || ic < 0 || ia == ib || ib == ic || ia == ic) continue;
            int lo = std::min(ia, std::min(ib, ic)), hi = std::max(ia, std::max(ib, ic)), mid = ia + ib + ic - lo - hi;
            long long key = ((long long)lo << 42) ^ ((long long)mid << 21) ^ (long long)hi;
            if (!seen.emplace(key, 1).second) continue;
            const Vec3& a = wp[ia]; const Vec3& b = wp[ib]; const Vec3& c = wp[ic];
            Vec3 n = cross(b - a, c - a); float l = length(n);
            if (l < 1e-12f) continue;
            m_mtri.push_back({ a, b, c, n * (1.0f / l) });
        }
    }
    if (m_mtri.empty()) return;
    const float reach = kMeshReach + std::max(settings.clothThickness, settings.springRadius);
    Vec3 tmn(1e30f, 1e30f, 1e30f), tmx(-1e30f, -1e30f, -1e30f);
    for (const MTri& t : m_mtri) { tmn = vmin(tmn, vmin(t.a, vmin(t.b, t.c))); tmx = vmax(tmx, vmax(t.a, vmax(t.b, t.c))); }
    m_mcell = std::max(0.03f, reach);
    for (;;) {
        for (int k = 0; k < 3; k++) m_gdim[k] = std::max(1, (int)std::ceil(((&tmx.x)[k] - (&tmn.x)[k]) / m_mcell) + 1);
        if ((long long)m_gdim[0] * m_gdim[1] * m_gdim[2] <= 1000000) break;
        m_mcell *= 1.5f;
    }
    m_gmin = tmn;
    const size_t cells = (size_t)m_gdim[0] * m_gdim[1] * m_gdim[2];
    const float inv = 1.0f / m_mcell;
    auto range = [&](const MTri& t, int* lo, int* hi) {
        Vec3 a = vmin(t.a, vmin(t.b, t.c)), b = vmax(t.a, vmax(t.b, t.c));
        for (int k = 0; k < 3; k++) {
            lo[k] = std::clamp((int)(((&a.x)[k] - (&m_gmin.x)[k]) * inv), 0, m_gdim[k] - 1);
            hi[k] = std::clamp((int)(((&b.x)[k] - (&m_gmin.x)[k]) * inv), 0, m_gdim[k] - 1);
        }
    };
    m_cellStart.assign(cells + 1, 0);
    int lo[3], hi[3];
    for (const MTri& t : m_mtri) {
        range(t, lo, hi);
        for (int z = lo[2]; z <= hi[2]; z++) for (int y = lo[1]; y <= hi[1]; y++) for (int x = lo[0]; x <= hi[0]; x++) m_cellStart[((size_t)z * m_gdim[1] + y) * m_gdim[0] + x + 1]++;
    }
    for (size_t c = 0; c < cells; c++) m_cellStart[c + 1] += m_cellStart[c];
    m_cellTris.resize(m_cellStart[cells]);
    std::vector<int> fill(m_cellStart.begin(), m_cellStart.end() - 1);
    for (int i = 0; i < (int)m_mtri.size(); i++) {
        range(m_mtri[i], lo, hi);
        for (int z = lo[2]; z <= hi[2]; z++) for (int y = lo[1]; y <= hi[1]; y++) for (int x = lo[0]; x <= hi[0]; x++) m_cellTris[fill[((size_t)z * m_gdim[1] + y) * m_gdim[0] + x]++] = i;
    }
}

// Keep a point on its own side of the nearest collider surface: the side its skinned (home) spot is on.
// So hair under a visor stays under it and hair over the head stays over it. Without a home: outside.
void Physics::collideMeshes(Vec3& p, float thickness, const Vec3* home, int* hint) const {
    if (m_mtri.empty() || m_cellStart.empty()) return;
    const float inv = 1.0f / m_mcell;
    const float reach = kMeshReach + thickness;
    // only the cells the reach box around p touches
    int lo[3], hi[3];
    for (int k = 0; k < 3; k++) {
        const float v = ((&p.x)[k] - (&m_gmin.x)[k]) * inv, r = reach * inv;
        lo[k] = std::max((int)std::floor(v - r), 0); hi[k] = std::min((int)std::floor(v + r), m_gdim[k] - 1);
        if (lo[k] > hi[k]) return;
    }
    float best = reach * reach; int bi = -1; Vec3 bq;
    if (hint && *hint >= 0 && *hint < (int)m_mtri.size()) {
        const MTri& t = m_mtri[*hint];
        Vec3 q = closestOnTriangle(p, t.a, t.b, t.c); Vec3 d = p - q; float d2 = dot(d, d);
        if (d2 < best) { best = d2; bi = *hint; bq = q; }
    }
    for (int z = lo[2]; z <= hi[2]; z++)
        for (int y = lo[1]; y <= hi[1]; y++)
            for (int x = lo[0]; x <= hi[0]; x++) {
                const size_t c = ((size_t)z * m_gdim[1] + y) * m_gdim[0] + x;
                for (int k = m_cellStart[c]; k < m_cellStart[c + 1]; k++) {
                    const MTri& t = m_mtri[m_cellTris[k]];
                    float pl = dot(p - t.a, t.n);
                    if (pl * pl >= best) continue;
                    Vec3 q = closestOnTriangle(p, t.a, t.b, t.c);
                    Vec3 d = p - q; float d2 = dot(d, d);
                    if (d2 < best) { best = d2; bi = m_cellTris[k]; bq = q; }
                }
            }
    if (hint) *hint = bi;
    if (bi < 0) return;
    Vec3 n = m_mtri[bi].n;
    if (home) {
        const MTri& t = m_mtri[bi];
        Vec3 hq = closestOnTriangle(*home, t.a, t.b, t.c);
        Vec3 hd = *home - hq;
        float side = dot(hd, n);
        // its home is close behind this surface (hair under a visor): that's its side. A home far away
        // (draping cloth) says nothing about this spot, so then the surface's outside counts.
        if (side < -0.002f && dot(hd, hd) < 0.08f * 0.08f) n = n * -1.0f;
    }
    float s = dot(p - bq, n);
    if (s < thickness) p = p + n * (thickness - s);
}

void Physics::collide(Vec3& p, float thickness, const std::vector<int>* subset, float groundY, const Vec3* home, bool meshes, int* hint) const {
    const float scale = settings.colliderScale;
    auto test = [&](const Capsule& c) {
        if (c.off) return;
        float r = (c.jointA >= 0 ? c.radius * scale * c.scale : c.radius) + thickness;
        Vec3 q = closestOnSegment(p, c.a, c.b);
        Vec3 d = p - q;
        float l2 = dot(d, d);
        if (l2 >= r * r) return;
        float l = std::sqrt(l2);
        p = l > 1e-6f ? q + d * (r / l) : q + Vec3(0, r, 0);
    };
    if (subset) { for (int i : *subset) test(m_capsules[i]); }
    else for (const Capsule& c : m_capsules) test(c);
    for (const Capsule& c : m_external) {
        float r = c.radius + thickness;
        Vec3 q = closestOnSegment(p, c.a, c.b);
        Vec3 d = p - q;
        float l2 = dot(d, d);
        if (l2 >= r * r) continue;
        float l = std::sqrt(l2);
        p = l > 1e-6f ? q + d * (r / l) : q + Vec3(0, r, 0);
    }
    if (meshes) collideMeshes(p, thickness, home, hint);
    if (settings.groundCollision && p.y < groundY + thickness) p.y = groundY + thickness;
}

void Physics::substep(float h, float blend) {
    const Vec3 g(0, -settings.gravity, 0);
    float wa = settings.windDirection * kPi / 180.0f;
    Vec3 windDir(std::sin(wa), 0, std::cos(wa));
    auto wind = [&](const Vec3& p) {
        if (settings.windStrength <= 0) return Vec3(0, 0, 0);
        float gust = 1.0f + settings.windTurbulence * std::sin((float)m_time * 2.3f + p.x * 1.7f + p.z * 1.3f + p.y * 0.9f);
        return windDir * (settings.windStrength * gust);
    };
    const float h2 = h * h;

    // spring joints (parents are always before children in m_spring)
    const float stiff = settings.springStiffness * 0.5f;
    const float damp = 1.0f - settings.springDamping;
    for (SpringJoint& s : m_spring) {
        Vec3 anim = lerp3(m_animPrev[s.joint], m_animCur[s.joint], blend);
        if (s.parent < 0) { s.prev = s.p; s.p = anim; continue; }
        const SpringJoint& par = m_spring[s.parent];
        Vec3 animParent = lerp3(m_animPrev[par.joint], m_animCur[par.joint], blend);
        Vec3 offset = anim - animParent;
        float rest = length(offset);
        Vec3 vel = (s.p - s.prev) * damp;
        s.prev = s.p;
        s.p += vel + (g * settings.springGravity + wind(s.p) * 0.5f) * h2;
        Vec3 target = par.p + offset;
        s.p += (target - s.p) * stiff;
        if (m_grab.type == 1 && &s == &m_spring[m_grab.index]) s.p = m_grab.target;
        for (int pass = 0; pass < 2; pass++) {
            Vec3 d = s.p - par.p;
            float l = length(d);
            if (l > 1e-6f) s.p = par.p + d * (rest / l);
            if (pass == 0) collide(s.p, settings.springRadius, nullptr, m_groundY, &m_animCur[s.joint]);
        }
    }

    // cloth
    const float clothDamp = 1.0f - settings.clothDamping;
    for (Cloth& c : m_cloth) {
        const size_t P = c.p.size();
        std::vector<Vec3> T(P);
        for (size_t i = 0; i < P; i++) T[i] = lerp3(c.targetPrev[i], c.target[i], blend);
        if (c.wiggle && c.mesh >= 0 && c.mesh < (int)wiggleMeshes.size()) {
            // a damped spring toward the skinned spot: lags when the head moves, overshoots a little, settles.
            // A light pass on the edges keeps neighbours together so the shape holds.
            const WiggleSettings& ws = wiggleMeshes[c.mesh];
            const float k = std::clamp(ws.stiffness, 0.01f, 1.0f) * 0.35f, dmp = 1.0f - std::clamp(ws.damping, 0.0f, 1.0f) * 0.5f;
            for (size_t i = 0; i < P; i++) {
                if (c.invMass[i] == 0) { c.prev[i] = c.p[i]; c.p[i] = T[i]; continue; }
                Vec3 vel = (c.p[i] - c.prev[i]) * dmp;
                c.prev[i] = c.p[i];
                c.p[i] += vel + (g * ws.gravity + wind(c.p[i]) * 0.3f) * h2;
                c.p[i] += (T[i] - c.p[i]) * k;
            }
            for (int it = 0; it < 2; it++)
                for (const Edge& e : c.stretch) {
                    float wa = c.invMass[e.a], wb = c.invMass[e.b];
                    if (wa + wb <= 0) continue;
                    Vec3 d = c.p[e.b] - c.p[e.a];
                    float l = length(d);
                    if (l < 1e-9f) continue;
                    Vec3 corr = d * ((l - e.rest) / (l * (wa + wb)) * 0.25f);
                    c.p[e.a] += corr * wa;
                    c.p[e.b] = c.p[e.b] - corr * wb;
                }
            for (size_t i = 0; i < P; i++) {
                if (c.invMass[i] == 0) continue;
                Vec3 off = c.p[i] - T[i];
                float l = length(off);
                if (l > c.maxDist[i]) c.p[i] = T[i] + off * (c.maxDist[i] / l);
            }
            continue;
        }
        for (size_t i = 0; i < P; i++) {
            if (c.invMass[i] == 0) { c.prev[i] = c.p[i]; c.p[i] = T[i]; continue; }
            Vec3 vel = (c.p[i] - c.prev[i]) * clothDamp;
            c.prev[i] = c.p[i];
            c.p[i] += vel + (g + wind(c.p[i])) * h2;
        }
        auto solve = [&](std::vector<Edge>& list, float k) {
            for (const Edge& e : list) {
                float wa = c.invMass[e.a], wb = c.invMass[e.b];
                Vec3 d = c.p[e.b] - c.p[e.a];
                float l = length(d);
                if (l < 1e-9f) continue;
                Vec3 corr = d * ((l - e.rest) / (l * (wa + wb)) * k);
                c.p[e.a] += corr * wa;
                c.p[e.b] = c.p[e.b] - corr * wb;
            }
        };
        bool held = m_grab.type == 2 && &c == &m_cloth[m_grab.cloth];
        if (held) c.p[m_grab.index] = m_grab.target;
        for (int it = 0; it < settings.clothIterations; it++) {
            solve(c.stretch, settings.clothStretch);
            solve(c.bend, settings.clothBend * 0.5f);
            if (held) c.p[m_grab.index] = m_grab.target;
            if (it + 1 < settings.clothIterations && (it & 1))
                for (size_t i = 0; i < P; i++) if (c.invMass[i] != 0) collide(c.p[i], settings.clothThickness, &c.colliders, m_groundY, &T[i], true, c.hintP.size() == P ? &c.hintP[i] : nullptr);
        }
        for (size_t i = 0; i < P; i++) {
            if (c.invMass[i] == 0) continue;
            if (held && (int)i == m_grab.index) continue;
            Vec3 off = c.p[i] - T[i];
            float l = length(off);
            if (l > c.maxDist[i]) c.p[i] = T[i] + off * (c.maxDist[i] / l);
            const Vec3 before = c.p[i];
            collide(c.p[i], settings.clothThickness, &c.colliders, m_groundY, &T[i], true, c.hintP.size() == P ? &c.hintP[i] : nullptr);
            if (c.p[i].x != before.x || c.p[i].y != before.y || c.p[i].z != before.z)
                c.prev[i] = c.prev[i] + (c.p[i] - c.prev[i]) * 0.35f;
        }
    }
}

// Turn the simulated joint positions back into joint rotations, and carry every
// child node (more joints, props, meshes) along with them.
void Physics::applySpringsToPose(const Scene& scene, std::vector<Mat4>& pose) const {
    if (m_spring.empty()) return;
    const size_t J = scene.joints.size();
    std::vector<int> order(J);
    for (size_t i = 0; i < J; i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return scene.joints[a].depth < scene.joints[b].depth; });

    std::vector<std::vector<int>> simChildren(J);
    for (const SpringJoint& s : m_spring)
        if (s.parent >= 0) simChildren[m_spring[s.parent].joint].push_back(s.joint);

    std::vector<Mat4> D(J, Mat4::identity());
    std::vector<char> moved(J, 0);
    for (int j : order) {
        int p = scene.joints[j].parent;
        if (p >= 0) { D[j] = D[p]; moved[j] = moved[p]; }
        if (simChildren[j].empty()) continue;
        const Mat4& W = pose[scene.joints[j].node];
        Vec3 a = (D[j] * W).translation();
        Vec3 b(0, 0, 0), want(0, 0, 0);
        for (int c : simChildren[j]) {
            b += (D[j] * pose[scene.joints[c].node]).translation();
            want += m_spring[m_springOfJoint[c]].p;
        }
        float inv = 1.0f / simChildren[j].size();
        b = b * inv; want = want * inv;
        D[j] = translate(a) * rotationBetween(b - a, want - a) * translate(-a) * D[j];
        moved[j] = 1;
    }

    // Nearest joint at or above each node.
    const int N = (int)pose.size();
    std::vector<int> nodeJoint(N, -2);
    for (size_t j = 0; j < J; j++) nodeJoint[scene.joints[j].node] = (int)j;
    std::vector<int> chain;
    for (int n = 0; n < N; n++) {
        int cur = n;
        chain.clear();
        while (cur >= 0 && nodeJoint[cur] == -2) {
            chain.push_back(cur);
            cur = cur < (int)scene.nodeParents.size() ? scene.nodeParents[cur] : -1;
        }
        int found = cur >= 0 ? nodeJoint[cur] : -1;
        for (int c : chain) nodeJoint[c] = found;
    }
    for (int n = 0; n < N; n++) {
        int j = nodeJoint[n];
        if (j >= 0 && moved[j]) pose[n] = D[j] * pose[n];
    }
}

void Physics::writeClothVertices(const Scene& scene) {
    for (Cloth& c : m_cloth) {
        const Mesh& mesh = scene.meshes[c.mesh];
        // Each full-resolution point = where the skin puts it + how far its simulated points moved
        const size_t F = c.fineRep.size();
        for (size_t f = 0; f < F; f++) {
            if (c.fineWeight[f] == 0) { c.finePos[f] = c.fineTarget[f]; continue; }
            Vec3 off(0, 0, 0);
            for (int s = 0; s < 4; s++) {
                float w = c.fineW[f * 4 + s];
                if (w <= 0) continue;
                uint32_t k = c.fineMap[f * 4 + s];
                off += (c.p[k] - c.target[k]) * w;
            }
            c.finePos[f] = c.fineTarget[f] + off;
            // The full-resolution points collide too, so the detailed mesh doesn't dip between
            // the simulated points into the body
            const bool nearMesh = c.hintF.size() == F && f < c.coarseOf.size() && c.coarseOf[f] < c.hintP.size() && c.hintP[c.coarseOf[f]] >= 0;
            collide(c.finePos[f], settings.clothThickness * 0.5f, &c.colliders, m_groundY, &c.fineTarget[f], nearMesh, nearMesh ? &c.hintF[f] : nullptr);
        }
        std::vector<Vec3> nrm(F, Vec3(0, 0, 0));
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            uint32_t a = c.particleOfVertex[mesh.indices[t]], b = c.particleOfVertex[mesh.indices[t + 1]], d = c.particleOfVertex[mesh.indices[t + 2]];
            Vec3 n = cross(c.finePos[b] - c.finePos[a], c.finePos[d] - c.finePos[a]);
            nrm[a] += n; nrm[b] += n; nrm[d] += n;
        }
        for (size_t v = 0; v < c.out.size(); v++) {
            uint32_t fi = c.particleOfVertex[v];
            Vec3 n = normalize(nrm[fi]);
            c.out[v].pos[0] = c.finePos[fi].x; c.out[v].pos[1] = c.finePos[fi].y; c.out[v].pos[2] = c.finePos[fi].z;
            c.out[v].nrm[0] = n.x; c.out[v].nrm[1] = n.y; c.out[v].nrm[2] = n.z;
        }
    }
}

// Cached playback
void Physics::saveState(State& out) const {
    out.spring.resize(m_spring.size() * 2);
    for (size_t i = 0; i < m_spring.size(); i++) { out.spring[i * 2] = m_spring[i].p; out.spring[i * 2 + 1] = m_spring[i].prev; }
    out.cloth.resize(m_cloth.size());
    for (size_t c = 0; c < m_cloth.size(); c++) {
        const Cloth& cl = m_cloth[c];
        out.cloth[c].resize(cl.p.size() * 2);
        for (size_t i = 0; i < cl.p.size(); i++) { out.cloth[c][i * 2] = cl.p[i]; out.cloth[c][i * 2 + 1] = cl.prev[i]; }
    }
}

bool Physics::loadState(const State& st, const Scene& scene, std::vector<Mat4>& pose) {
    if (!settings.enabled || m_dirty || !m_hasPose) return false;
    if (st.spring.size() != m_spring.size() * 2 || st.cloth.size() != m_cloth.size()) return false;
    for (size_t c = 0; c < m_cloth.size(); c++) if (st.cloth[c].size() != m_cloth[c].p.size() * 2) return false;
    updateTargets(scene, pose);
    m_animPrev = m_animCur;
    for (size_t i = 0; i < m_spring.size(); i++) { m_spring[i].p = st.spring[i * 2]; m_spring[i].prev = st.spring[i * 2 + 1]; }
    for (size_t c = 0; c < m_cloth.size(); c++) {
        Cloth& cl = m_cloth[c];
        for (size_t i = 0; i < cl.p.size(); i++) { cl.p[i] = st.cloth[c][i * 2]; cl.prev[i] = st.cloth[c][i * 2 + 1]; }
        cl.targetPrev = cl.target;
    }
    applySpringsToPose(scene, pose);
    writeClothVertices(scene);
    return true;
}

size_t Physics::stateBytes() const {
    size_t n = m_spring.size() * 2;
    for (const Cloth& c : m_cloth) n += c.p.size() * 2;
    return n * sizeof(Vec3);
}

int Physics::clothParticles() const {
    int n = 0;
    for (const Cloth& c : m_cloth) n += (int)c.p.size();
    return n;
}

void Physics::colliderLines(std::vector<Vec3>& out) const {
    const int seg = 16;
    std::vector<Capsule> all = m_capsules;
    all.insert(all.end(), m_external.begin(), m_external.end());
    for (const Capsule& c : all) {
        float r = c.jointA >= 0 ? c.radius * settings.colliderScale : c.radius;
        Vec3 axis = c.b - c.a;
        Vec3 dir = length(axis) > 1e-6f ? normalize(axis) : Vec3(0, 1, 0);
        Vec3 helper = std::fabs(dir.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
        Vec3 u = normalize(cross(dir, helper)), v = cross(dir, u);
        auto circle = [&](const Vec3& center, const Vec3& x, const Vec3& y) {
            for (int i = 0; i < seg; i++) {
                float a0 = i * 2 * kPi / seg, a1 = (i + 1) * 2 * kPi / seg;
                out.push_back(center + x * (std::cos(a0) * r) + y * (std::sin(a0) * r));
                out.push_back(center + x * (std::cos(a1) * r) + y * (std::sin(a1) * r));
            }
        };
        circle(c.a, u, v);
        circle(c.a, u, dir);
        circle(c.a, v, dir);
        if (length(axis) > 1e-6f) {
            circle(c.b, u, v);
            circle(c.b, u, dir);
            circle(c.b, v, dir);
            for (Vec3 side : { u, v, -u, -v }) { out.push_back(c.a + side * r); out.push_back(c.b + side * r); }
        }
    }
}

// Mouse grab
bool Physics::beginGrab(const Vec3& o, const Vec3& d, float pickRadius) {
    endGrab();
    if (!settings.enabled) return false;
    float best = pickRadius;
    auto consider = [&](const Vec3& p, int type, int cloth, int index) {
        float t = dot(p - o, d);
        if (t <= 0) return;
        float dist = length(p - (o + d * t));
        if (dist < best) { best = dist; m_grab.type = type; m_grab.cloth = cloth; m_grab.index = index; m_grab.depth = t; }
    };
    for (size_t i = 0; i < m_spring.size(); i++) if (m_spring[i].parent >= 0) consider(m_spring[i].p, 1, -1, (int)i);
    for (size_t c = 0; c < m_cloth.size(); c++)
        for (size_t i = 0; i < m_cloth[c].p.size(); i++)
            if (m_cloth[c].invMass[i] > 0) consider(m_cloth[c].p[i], 2, (int)c, (int)i);
    if (m_grab.type == 0) return false;
    m_grab.target = o + d * m_grab.depth;
    if (m_grab.type == 2) { m_grab.savedInvMass = m_cloth[m_grab.cloth].invMass[m_grab.index]; m_cloth[m_grab.cloth].invMass[m_grab.index] = 0; }
    return true;
}

void Physics::updateGrab(const Vec3& o, const Vec3& d) {
    if (m_grab.type == 0) return;
    m_grab.target = o + d * m_grab.depth;
}

void Physics::endGrab() {
    if (m_grab.type == 2 && m_grab.cloth < (int)m_cloth.size() && m_grab.index < (int)m_cloth[m_grab.cloth].invMass.size())
        m_cloth[m_grab.cloth].invMass[m_grab.index] = m_grab.savedInvMass;
    m_grab = Grab();
}
