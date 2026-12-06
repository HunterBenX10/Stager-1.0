// Rig controls, constraints, IK and skin binding.
#include "StagerApp.h"

static void rigControlsPanel(App& app);
static void riggingDisplay(App& app);

// Rigging Toolkit: bind a mesh to the skeleton, paint skin weights
// (Maya: Replace / Add / Scale / Smooth), flood, prune, normalize and mirror weights.
static char g_rigFilter[64] = "";

static float g_bindFalloff = 4.0f;

static int g_bindMaxInf = 4;

static int g_mirrorDir = 0;

// World position of every joint of the main character (current pose)
static Vec3 jointWorld(App& app, int node) { return node >= 0 && node < (int)app.nodeWorld.size() ? app.nodeWorld[node].translation() : Vec3(0, 0, 0); }

static float segDist(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 ab = b - a; float l2 = dot(ab, ab);
    float t = l2 > 1e-12f ? std::clamp(dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return length(p - (a + ab * t));
}

// Bind Skin (Maya: Bind Skin, closest distance): each point takes its nearest bones, by distance to the
// bone segments (a joint owns the segments to its children), falloff^-power, top N, normalized.
bool bindSkin(App& app, int mi) {
    Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.meshes.size()) return false;
    Mesh& m = sc.meshes[mi];
    if (m.skinned) { app.message = "That mesh is already skinned. Paint its weights instead."; return false; }
    // the mesh's own character's skeleton (an added character's mesh binds to that character)
    const int owner = std::max(0, m.owner);
    std::vector<int> js;
    for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].owner == owner && sc.joints[j].node >= 0) js.push_back(j);
    if (js.empty()) { app.message = "There's no skeleton to bind to. Import a character (or a skeleton), or build one in the Rig Builder."; return false; }
    pushGeoUndo(app, mi, "Bind skin");
    if (m.subdivLevel > 0 || !m.baseVertices.empty()) {
        m.subdivLevel = 0; sc.applySubdivision(mi);
        m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
    }
    std::vector<Vec3> wp;
    restPositions(app, mi, wp);
    // segments per joint
    struct Seg { int joint; Vec3 a, b; };
    std::vector<Seg> segs;
    for (int j : js) {
        Vec3 a = jointWorld(app, sc.joints[j].node);
        bool child = false;
        for (int c : js) if (sc.joints[c].parent == j) { segs.push_back({ j, a, jointWorld(app, sc.joints[c].node) }); child = true; }
        if (!child) segs.push_back({ j, a, a });
    }
    // the bones this mesh uses: joints in order (only those that end up with weight)
    std::map<int, int> slot;
    std::vector<int> boneNodes;
    const float eps = 1e-4f;
    // weights per control point (seams share), computed on the first vertex of each
    for (size_t v = 0; v < m.vertices.size(); v++) {
        std::map<int, float> best;
        for (const Seg& s : segs) { float d = segDist(wp[v], s.a, s.b); auto it = best.find(s.joint); if (it == best.end() || d < it->second) best[s.joint] = d; }
        std::vector<std::pair<float, int>> w;
        for (auto& kv : best) w.push_back({ 1.0f / std::pow(kv.second + eps, g_bindFalloff), kv.first });
        std::sort(w.begin(), w.end(), [](auto& x, auto& y) { return x.first > y.first; });
        const int n = std::min<int>((int)w.size(), std::clamp(g_bindMaxInf, 1, 4));
        float sum = 0;
        for (int k = 0; k < n; k++) sum += w[k].first;
        Vertex& vx = m.vertices[v];
        for (int k = 0; k < 4; k++) { vx.bones[k] = 0; vx.weights[k] = 0; }
        for (int k = 0; k < n; k++) {
            float ww = w[k].first / std::max(sum, 1e-20f);
            if (ww < 0.01f && k > 0) continue;
            int j = w[k].second;
            if (!slot.count(j)) { slot[j] = (int)boneNodes.size(); boneNodes.push_back(sc.joints[j].node); }
            vx.bones[k] = (uint16_t)slot[j]; vx.weights[k] = ww;
        }
        float s2 = 0; for (int k = 0; k < 4; k++) s2 += vx.weights[k];
        for (int k = 0; k < 4; k++) vx.weights[k] /= std::max(s2, 1e-6f);
    }
    // bind matrices: at this pose the skinned mesh sits exactly where it is now
    const Mat4 g = m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(app.nodeWorld, m, 0);
    m.boneNodes = boneNodes;
    m.geometryToBone.resize(boneNodes.size());
    for (size_t b = 0; b < boneNodes.size(); b++) m.geometryToBone[b] = inverse(app.nodeWorld[boneNodes[b]]) * g;
    m.instanceNodes.clear(); m.geometryToNode.clear();
    m.skinned = true;
    m.owner = owner;
    m.edited = true;
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    if (g_ms.mesh == mi) g_ms.em = mdl::fromMesh(m);
    showToast(app, "Bound to " + std::to_string(boneNodes.size()) + " joints");
    return true;
}

// Unbind: freeze the mesh where it is now (Maya: Unbind Skin, keep history off)
void unbindSkin(App& app, int mi) {
    Mesh& m = app.scene.meshes[mi];
    if (!m.skinned) return;
    pushGeoUndo(app, mi, "Unbind skin");
    std::vector<Vec3> wp;
    restPositions(app, mi, wp);
    const Mat4 inv = inverse(m.userXform);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        Vec3 p = inv.transformPoint(wp[v]);
        m.vertices[v].pos[0] = p.x; m.vertices[v].pos[1] = p.y; m.vertices[v].pos[2] = p.z;
        for (int k = 0; k < 4; k++) { m.vertices[v].bones[k] = 0; m.vertices[v].weights[k] = k == 0 ? 1.0f : 0.0f; }
    }
    m.skinned = false; m.boneNodes.clear(); m.geometryToBone.clear();
    m.instanceNodes.assign(1, -1); m.geometryToNode.assign(1, Mat4::identity());
    m.prop = true; m.edited = true;
    // normals follow the pose too
    mdl::EditMesh em = mdl::fromMesh(m);
    mdl::toMesh(em, m);
    app.renderer.uploadMesh(app.scene, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    if (g_ms.mesh == mi) g_ms.em = mdl::fromMesh(m);
}

static std::string mirrorJointName(const std::string& n) {
    struct P { const char* a; const char* b; };
    static const P pairs[] = { { "Left", "Right" }, { "left", "right" }, { "LEFT", "RIGHT" }, { "_L", "_R" }, { "_l", "_r" }, { "L_", "R_" }, { "l_", "r_" }, { ".L", ".R" }, { "Lf", "Rt" } };
    for (const P& p : pairs) {
        size_t i = n.find(p.a);
        if (i != std::string::npos) return n.substr(0, i) + p.b + n.substr(i + std::strlen(p.a));
        i = n.find(p.b);
        if (i != std::string::npos) return n.substr(0, i) + p.a + n.substr(i + std::strlen(p.b));
    }
    return n;
}

// Mirror skin weights across X (Maya: Mirror Skin Weights): each point on the target side copies the
// weights of the nearest point on the other side, with left / right joints swapped.
static int mirrorWeights(App& app, int mi) {
    Scene& sc = app.scene;
    Mesh& m = sc.meshes[mi];
    if (!m.skinned) return 0;
    pushGeoUndo(app, mi, "Mirror weights");
    // joint node -> its mirror's bone slot (added to the mesh's bones if it isn't there yet)
    std::map<int, int> nodeSlot;
    for (size_t b = 0; b < m.boneNodes.size(); b++) nodeSlot[m.boneNodes[b]] = (int)b;
    auto mirrorSlot = [&](int b) {
        int node = m.boneNodes[b];
        std::string mn = mirrorJointName(sc.nodeNames[node]);
        if (mn == sc.nodeNames[node]) return b;
        int other = -1;
        for (const Joint& j : sc.joints) if (j.owner == 0 && sc.nodeNames[j.node] == mn) { other = j.node; break; }
        if (other < 0) return b;
        auto it = nodeSlot.find(other);
        if (it != nodeSlot.end()) return it->second;
        // a new bone slot: its bind matrix from the source's (mirrored joint, same mesh space)
        int s = (int)m.boneNodes.size();
        m.boneNodes.push_back(other);
        const Mat4 meshToWorld = app.nodeWorld[node] * m.geometryToBone[b];
        m.geometryToBone.push_back(inverse(app.nodeWorld[other]) * meshToWorld);
        nodeSlot[other] = s;
        return s;
    };
    // bind-space positions (the mesh's own)
    const size_t nv = m.vertices.size();
    std::vector<Vec3> P(nv);
    for (size_t v = 0; v < nv; v++) P[v] = Vec3(m.vertices[v].pos[0], m.vertices[v].pos[1], m.vertices[v].pos[2]);
    // a coarse grid for the nearest search
    float cell = std::max(1e-3f, length(m.localMax - m.localMin) / 64.0f);
    std::unordered_map<int64_t, std::vector<int>> grid;
    auto key = [&](const Vec3& p) { int64_t x = (int64_t)std::floor(p.x / cell), y = (int64_t)std::floor(p.y / cell), z = (int64_t)std::floor(p.z / cell); return (x * 73856093) ^ (y * 19349663) ^ (z * 83492791); };
    for (size_t v = 0; v < nv; v++) grid[key(P[v])].push_back((int)v);
    std::vector<Vertex> out = m.vertices;
    int changed = 0;
    for (size_t v = 0; v < nv; v++) {
        const bool target = g_mirrorDir == 0 ? P[v].x < -1e-5f : P[v].x > 1e-5f;
        if (!target) continue;
        Vec3 q(-P[v].x, P[v].y, P[v].z);
        int best = -1; float bd = 1e30f;
        for (int r = 0; r <= 2 && best < 0; r++)
            for (int dx = -r; dx <= r; dx++) for (int dy = -r; dy <= r; dy++) for (int dz = -r; dz <= r; dz++) {
                auto it = grid.find(key(Vec3(q.x + dx * cell, q.y + dy * cell, q.z + dz * cell)));
                if (it == grid.end()) continue;
                for (int c : it->second) { float d = length(P[c] - q); if (d < bd) { bd = d; best = c; } }
            }
        if (best < 0) continue;
        Vertex& o = out[v];
        const Vertex& src = m.vertices[best];
        for (int k = 0; k < 4; k++) { o.bones[k] = (uint16_t)(src.weights[k] > 0 ? mirrorSlot(src.bones[k]) : 0); o.weights[k] = src.weights[k]; }
        changed++;
    }
    for (size_t v = 0; v < nv; v++) for (int k = 0; k < 4; k++) { m.vertices[v].bones[k] = out[v].bones[k]; m.vertices[v].weights[k] = out[v].weights[k]; }
    m.edited = true;
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, mi);
    app.physics.markDirty();
    return changed;
}

static void pruneWeights(App& app, int mi, float below) {
    Mesh& m = app.scene.meshes[mi];
    pushGeoUndo(app, mi, "Prune weights");
    for (Vertex& v : m.vertices) {
        float s = 0;
        for (int k = 0; k < 4; k++) { if (v.weights[k] < below) v.weights[k] = 0; s += v.weights[k]; }
        if (s <= 0) continue;
        for (int k = 0; k < 4; k++) v.weights[k] /= s;
    }
    m.edited = true;
    app.renderer.uploadMesh(app.scene, mi);
}

// Controls: curves you grab to pose the skeleton (FK), IK handles with pole vectors, and the
// constraints joining them to joints. Evaluated every frame after the animation (rigApply).
static Mat4 rotAxisAngle(const Vec3& axis, float a) {
    Vec3 u = normalize(axis); float c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat4 r = Mat4::identity();
    r.m[0][0] = t * u.x * u.x + c;       r.m[0][1] = t * u.x * u.y - s * u.z; r.m[0][2] = t * u.x * u.z + s * u.y;
    r.m[1][0] = t * u.x * u.y + s * u.z; r.m[1][1] = t * u.y * u.y + c;       r.m[1][2] = t * u.y * u.z - s * u.x;
    r.m[2][0] = t * u.x * u.z - s * u.y; r.m[2][1] = t * u.y * u.z + s * u.x; r.m[2][2] = t * u.z * u.z + c;
    return r;
}

// rotation taking direction a onto b (shortest arc)
Mat4 rotBetween(Vec3 a, Vec3 b) {
    a = normalize(a); b = normalize(b);
    Vec3 ax = cross(a, b);
    float s = length(ax), c = std::clamp(dot(a, b), -1.0f, 1.0f);
    if (s < 1e-7f) {
        if (c > 0) return Mat4::identity();
        Vec3 p = std::fabs(a.x) < 0.9f ? cross(a, Vec3(1, 0, 0)) : cross(a, Vec3(0, 1, 0));
        return rotAxisAngle(p, 3.14159265f);
    }
    return rotAxisAngle(ax, std::atan2(s, c));
}

Mat4 orthoNormal(Mat4 m) {
    Vec3 x(m.m[0][0], m.m[1][0], m.m[2][0]), y(m.m[0][1], m.m[1][1], m.m[2][1]);
    x = normalize(x); Vec3 z = normalize(cross(x, y)); y = cross(z, x);
    m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z; m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z; m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
    return m;
}

static std::map<int, Mat4> g_bendFrame;

// The control a control follows now: its space (Rig Builder: IK hands / head can switch) or its parent
static int ctrlParent(int i) {
    const RigControl& c = g_rig.controls[i];
    if (i < (int)g_rigX.size()) {
        const RigControlX& x = g_rigX[i];
        const int k = std::clamp((int)std::lround(x.space), 0, 3);
        if (k > 0 && x.spaces[k] != -1) { const int sp = x.spaces[k]; return sp == -2 ? -1 : (sp < i ? sp : c.parent); }
    }
    return c.parent;
}

static std::vector<Mat4>* g_curW = nullptr;

static int ctrlFollowNode(int i) {
    if (i >= (int)g_rigX.size()) return -1;
    const RigControlX& x = g_rigX[i];
    if (x.kind == 7) return (int)x.pad[1];
    if (x.pad[0] > 0.5f) return x.joint2;
    return -1;
}

Mat4 ctrlParentWorld(int i) {
    auto bf = g_bendFrame.find(i);
    if (bf != g_bendFrame.end()) return bf->second;
    const int fn = ctrlFollowNode(i);
    if (fn >= 0 && g_curW && fn < (int)g_curW->size()) return orthoNormal((*g_curW)[fn]);
    const int p = ctrlParent(i);
    return (p >= 0 && p < (int)g_ctrlWorld.size() && p < i) ? g_ctrlWorld[p] : Mat4::identity();
}

void rigControlWorlds() {
    g_ctrlWorld.resize(g_rig.controls.size());
    for (size_t i = 0; i < g_rig.controls.size(); i++) g_ctrlWorld[i] = ctrlParentWorld((int)i) * g_rig.controls[i].local;
}

// Node depths (parents first), for pushing changes down the hierarchy
static std::vector<int> g_nodeOrder;

void nodeOrder(const Scene& sc) {
    const int n = (int)sc.nodeParents.size();
    if ((int)g_nodeOrder.size() == n) return;
    std::vector<int> depth(n, 0);
    for (int i = 0; i < n; i++) { int d = 0; for (int p = sc.nodeParents[i]; p >= 0 && d < 1000; p = sc.nodeParents[p]) d++; depth[i] = d; }
    g_nodeOrder.resize(n);
    for (int i = 0; i < n; i++) g_nodeOrder[i] = i;
    std::stable_sort(g_nodeOrder.begin(), g_nodeOrder.end(), [&](int a, int b) { return depth[a] < depth[b]; });
}

// W[node] changed to `nw`: its descendants keep their local transforms
void setNodeWorld(const Scene& sc, std::vector<Mat4>& W, int node, const Mat4& nw) {
    std::vector<Mat4> old = W;
    W[node] = nw;
    std::vector<char> moved(W.size(), 0);
    moved[node] = 1;
    for (int n : g_nodeOrder) {
        int p = n < (int)sc.nodeParents.size() ? sc.nodeParents[n] : -1;
        if (p < 0 || !moved[p] || n == node) continue;
        W[n] = W[p] * inverse(old[p]) * old[n];
        moved[n] = 1;
    }
}

// Twist about `axis` (world) of rotation `cur` relative to `rest`, both world matrices (radians)
static float twistAbout(const Mat4& rest, const Mat4& cur, const Vec3& axisW) {
    Vec3 a = normalize(axisW);
    Vec3 p = std::fabs(a.y) < 0.9f ? normalize(cross(a, Vec3(0, 1, 0))) : normalize(cross(a, Vec3(1, 0, 0)));
    // p carried by the change from rest to now, then laid back on the plane across the bone
    Mat4 d = orthoNormal(cur) * inverse(orthoNormal(rest));
    Vec3 q = d.transformPoint(p) - d.transformPoint(Vec3(0, 0, 0));
    // undo the swing: rotate the bone's rest axis onto its current axis first
    Vec3 a0 = d.transformPoint(a) - d.transformPoint(Vec3(0, 0, 0));
    Mat4 unswing = rotBetween(a0, a);
    q = unswing.transformPoint(q) - unswing.transformPoint(Vec3(0, 0, 0));
    q = q - a * dot(q, a);
    if (length(q) < 1e-6f) return 0;
    q = normalize(q);
    return std::atan2(dot(cross(p, q), a), dot(p, q));
}

static Mat4 blendRot(const Mat4& a, const Mat4& b, float t) { return orthoNormal(lerp(a, b, t)); }

static void applySpineIK(App& app, std::vector<Mat4>& W, const RigSpineIK& sp) {
    const int n = (int)sp.joints.size();
    if (n < 2 || sp.hips < 0 || sp.chest < 0 || sp.hips >= (int)g_ctrlWorld.size() || sp.chest >= (int)g_ctrlWorld.size()) return;
    const Scene& sc = app.scene;
    const Mat4 H = g_ctrlWorld[sp.hips] * g_rig.controls[sp.hips].offset;
    const Mat4 C = g_ctrlWorld[sp.chest] * g_rig.controls[sp.chest].offset;
    Vec3 p0 = W[sp.joints[0]].translation(), p2 = C.translation();
    Vec3 p1 = (p0 + p2) * 0.5f;
    if (sp.mid >= 0 && sp.mid < (int)g_ctrlWorld.size()) p1 = g_ctrlWorld[sp.mid].translation() * 2.0f - (p0 + p2) * 0.5f;
    // rest lengths along the chain (the curve is walked by them, so the spine doesn't stretch much)
    std::vector<float> rl(n, 0);
    for (int k = 1; k < n; k++) rl[k] = rl[k - 1] + length(sc.restWorld(sp.joints[k]).translation() - sc.restWorld(sp.joints[k - 1]).translation());
    const float total = std::max(1e-5f, rl[n - 1]);
    const Mat4 dH = orthoNormal(H) * inverse(orthoNormal(sc.restWorld(sp.joints[0])));
    const Mat4 dC = orthoNormal(C) * inverse(orthoNormal(sc.restWorld(sp.joints[n - 1])));
    for (int k = 1; k < n; k++) {
        const float t = rl[k] / total;
        Vec3 pos = p0 * ((1 - t) * (1 - t)) + p1 * (2 * (1 - t) * t) + p2 * (t * t);
        Mat4 nw = orthoNormal(blendRot(dH, dC, t) * orthoNormal(sc.restWorld(sp.joints[k])));
        nw.m[0][3] = pos.x; nw.m[1][3] = pos.y; nw.m[2][3] = pos.z;
        setNodeWorld(sc, W, sp.joints[k], nw);
    }
}

void rigApply(App& app, std::vector<Mat4>& W) {
    g_curW = &W;
    if (!g_rig.on || g_rig.controls.empty()) { g_ctrlWorld.clear(); rigControlWorlds(); return; }
    const Scene& sc = app.scene;
    nodeOrder(sc);
    rigControlWorlds();
    const int nN = (int)W.size();
    const int nC = (int)g_rig.controls.size();
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    // which joints each control drives (FK / point / parent), applied parents first
    std::vector<int> byNode(nN, -1);
    for (int i = 0; i < nC; i++) { const RigControl& c = g_rig.controls[i]; if (c.joint >= 0 && c.joint < nN && c.con > 0 && c.ikUpper < 0) byNode[c.joint] = i; }
    // controls riding on a joint (fingers on the hand, face on the head) - and everything under them - go after the IK
    std::vector<char> late(nC, 0);
    for (int i = 0; i < nC; i++) { const int p = ctrlParent(i); late[i] = ctrlFollowNode(i) >= 0 || (p >= 0 && p < i && late[p]); }
    // IK spines (one per rigged character): applied when the walk reaches their first bending joint
    std::vector<int> spineAt(nN, -1);
    std::vector<char> inSpine(nN, 0), spineDone(g_spineIKs.size(), 1);
    for (size_t s = 0; s < g_spineIKs.size(); s++) {
        const RigSpineIK& sp = g_spineIKs[s];
        if (sp.joints.size() < 2 || sp.joints[1] < 0 || sp.joints[1] >= nN) continue;
        spineDone[s] = 0;
        spineAt[sp.joints[1]] = (int)s;
        for (size_t k = 1; k < sp.joints.size(); k++) if (sp.joints[k] >= 0 && sp.joints[k] < nN) inSpine[sp.joints[k]] = 1;
    }
    for (int n : g_nodeOrder) {
        if (n >= nN) continue;
        if (spineAt[n] >= 0 && !spineDone[spineAt[n]]) { applySpineIK(app, W, g_spineIKs[spineAt[n]]); spineDone[spineAt[n]] = 1; }
        if (byNode[n] < 0 || late[byNode[n]]) continue;
        if (inSpine[n]) continue;
        const RigControl& c = g_rig.controls[byNode[n]];
        Mat4 t = g_ctrlWorld[byNode[n]] * c.offset;
        Mat4 nw = W[n];
        if (c.con == 1) nw = t;
        else if (c.con == 2) { for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = t.m[r][k]; }
        else if (c.con == 3) { nw.m[0][3] = t.m[0][3]; nw.m[1][3] = t.m[1][3]; nw.m[2][3] = t.m[2][3]; }
        setNodeWorld(sc, W, n, nw);
    }
    for (size_t s = 0; s < g_spineIKs.size(); s++) if (!spineDone[s]) applySpineIK(app, W, g_spineIKs[s]);
    // IK: two bones reach the handle, bending toward the pole; blended with FK by the handle's IK/FK
    auto solveIK = [&](int i) {
        const RigControl& c = g_rig.controls[i];
        if (c.ikUpper < 0 || c.ikLower < 0 || c.joint < 0 || c.ikUpper >= nN || c.ikLower >= nN || c.joint >= nN) return;
        RigControlX& x = g_rigX[i];
        const float w = std::clamp(x.ikfk, 0.0f, 1.0f);
        const Mat4 fk[3] = { W[c.ikUpper], W[c.ikLower], W[c.joint] };
        if (w <= 0.0f) return;
        Mat4 handle = g_ctrlWorld[i] * c.offset;
        // foot roll: + rolls onto the ball (heel lifts), - back onto the heel (toes lift)
        Mat4 rollM = Mat4::identity(); bool rolled = false;
        if (x.kind == 8 && std::fabs(x.roll) > 1e-3f) {
            Vec3 side(g_ctrlWorld[i].m[0][0], g_ctrlWorld[i].m[1][0], g_ctrlWorld[i].m[2][0]);
            Vec3 pivot = handle.translation();
            if (x.roll > 0 && x.joint2 >= 0 && x.joint2 < nN) pivot = (handle * inverse(fk[2]) * W[x.joint2]).translation();
            else { pivot.y = sc.groundHeight; Vec3 back = Vec3(g_ctrlWorld[i].m[0][2], g_ctrlWorld[i].m[1][2], g_ctrlWorld[i].m[2][2]); pivot = pivot - normalize(back) * (g_rig.controls[i].size * 0.4f); }
            rollM = translation(pivot) * rotAxisAngle(side, x.roll * kPi / 180.0f) * translation(pivot * -1.0f);
            handle = rollM * handle; rolled = true;
        }
        Vec3 pa = W[c.ikUpper].translation(), pb = W[c.ikLower].translation(), pc = W[c.joint].translation();
        const float l1 = length(pb - pa), l2 = length(pc - pb);
        if (l1 < 1e-5f || l2 < 1e-5f) return;
        Vec3 t = handle.translation();
        Vec3 toT = t - pa;
        float d = std::clamp(length(toT), std::fabs(l1 - l2) + 1e-4f, l1 + l2 - 1e-4f);
        Vec3 dir = normalize(toT);
        Vec3 pole = (c.pole >= 0 && c.pole < (int)g_ctrlWorld.size()) ? g_ctrlWorld[c.pole].translation() : pb;
        Vec3 side = pole - pa;
        Vec3 bend = side - dir * dot(side, dir);
        if (length(bend) < 1e-5f) bend = (pb - pa) - dir * dot(pb - pa, dir);
        if (length(bend) < 1e-5f) bend = std::fabs(dir.y) < 0.9f ? cross(dir, Vec3(0, 1, 0)) : cross(dir, Vec3(1, 0, 0));
        bend = normalize(bend);
        float cosA = std::clamp((l1 * l1 + d * d - l2 * l2) / (2 * l1 * d), -1.0f, 1.0f);
        Vec3 nb = pa + (dir * cosA + bend * std::sqrt(1 - cosA * cosA)) * l1;
        Mat4 R1 = translation(pa) * rotBetween(pb - pa, nb - pa) * translation(pa * -1.0f);
        setNodeWorld(sc, W, c.ikUpper, R1 * W[c.ikUpper]);
        Vec3 pb2 = W[c.ikLower].translation(), pc2 = W[c.joint].translation();
        Vec3 goal = pa + dir * d;
        Mat4 R2 = translation(pb2) * rotBetween(pc2 - pb2, goal - pb2) * translation(pb2 * -1.0f);
        setNodeWorld(sc, W, c.ikLower, R2 * W[c.ikLower]);
        {
            Mat4 nw = W[c.joint];
            for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = handle.m[r][k];
            setNodeWorld(sc, W, c.joint, nw);
        }
        if (rolled && x.roll > 0 && x.joint2 >= 0 && x.joint2 < nN) {
            Mat4 bw = W[x.joint2];
            Vec3 bp = bw.translation();
            Mat4 rr = rollM; rr.m[0][3] = rr.m[1][3] = rr.m[2][3] = 0;
            Mat4 back = translation(bp) * inverse(rr) * translation(bp * -1.0f);
            setNodeWorld(sc, W, x.joint2, back * bw);
        }
        if (w < 1.0f) {
            const Mat4 ik[3] = { W[c.ikUpper], W[c.ikLower], W[c.joint] };
            const int nodes[3] = { c.ikUpper, c.ikLower, c.joint };
            for (int k = 0; k < 3; k++) {
                Mat4 m = blendRot(fk[k], ik[k], w);
                Vec3 p = fk[k].translation() * (1 - w) + ik[k].translation() * w;
                m.m[0][3] = p.x; m.m[1][3] = p.y; m.m[2][3] = p.z;
                if (k > 0) { m.m[0][3] = W[nodes[k]].m[0][3]; m.m[1][3] = W[nodes[k]].m[1][3]; m.m[2][3] = W[nodes[k]].m[2][3]; }
                setNodeWorld(sc, W, nodes[k], m);
            }
        }
    };
    for (int i = 0; i < nC; i++) if (ctrlFollowNode(i) < 0) solveIK(i);
    {
        rigControlWorlds();
        for (int n : g_nodeOrder) {
            if (n >= nN || byNode[n] < 0 || !late[byNode[n]]) continue;
            const RigControl& c = g_rig.controls[byNode[n]];
            Mat4 t = g_ctrlWorld[byNode[n]] * c.offset;
            Mat4 nw = W[n];
            if (c.con == 1) nw = t;
            else if (c.con == 2) { for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = t.m[r][k]; }
            else if (c.con == 3) { nw.m[0][3] = t.m[0][3]; nw.m[1][3] = t.m[1][3]; nw.m[2][3] = t.m[2][3]; }
            setNodeWorld(sc, W, n, nw);
        }
        rigControlWorlds();
        bool any = false;
        for (int i = 0; i < nC; i++) if (ctrlFollowNode(i) >= 0 && g_rig.controls[i].ikUpper >= 0) { solveIK(i); any = true; }
        if (any) rigControlWorlds();
    }
    // the set that isn't in use sits on the limb: in FK the IK handle (and pole) follow the hand, in IK the FK controls
    // follow the bones - so switching (or grabbing the other set) never jumps
    for (int i = 0; i < nC; i++) {
        RigControl& c = g_rig.controls[i];
        const RigControlX& x = g_rigX[i];
        if ((x.kind != 1 && x.kind != 8) || c.ikUpper < 0 || c.ikLower < 0 || c.joint < 0 || c.joint >= nN || i == g_rig.sel) continue;
        if (x.ikfk <= 0.001f && x.kind == 1) {
            c.local = inverse(ctrlParentWorld(i)) * W[c.joint] * inverse(c.offset);
            if (c.pole >= 0 && c.pole < nC && c.pole != g_rig.sel) {
                const Vec3 pa = W[c.ikUpper].translation(), pb = W[c.ikLower].translation(), pc = W[c.joint].translation();
                const Vec3 out = pb - (pa + pc) * 0.5f;
                const float chain = length(pb - pa) + length(pc - pb);
                if (length(out) > chain * 0.04f) {
                    Mat4 pw = ctrlParentWorld(c.pole);
                    g_rig.controls[c.pole].local = inverse(pw) * translation(pb + normalize(out) * chain * 0.6f);
                }
            }
            rigControlWorlds();
        } else if (x.ikfk >= 0.999f) {
            const int nodes[3] = { c.ikUpper, c.ikLower, c.joint };
            for (int k = 0; k < 3; k++) {
                const int f = x.fk[k];
                if (f < 0 || f >= nC || f == g_rig.sel || nodes[k] >= nN) continue;
                rigControlWorlds();
                g_rig.controls[f].local = inverse(ctrlParentWorld(f)) * W[nodes[k]] * inverse(g_rig.controls[f].offset);
            }
            rigControlWorlds();
        }
    }
    // twist joints: a share of the twist along the bone (forearm / shin take the hand's / foot's twist)
    for (const RigTwist& tw : g_twists) {
        if (tw.node < 0 || tw.node >= nN || tw.start < 0 || tw.start >= nN || tw.end < 0 || tw.end >= nN) continue;
        const Mat4& S = W[tw.start];
        Vec3 ps = S.translation(), pe = W[tw.end].translation();
        Vec3 axis = pe - ps;
        if (length(axis) < 1e-6f) continue;
        float ang = 0;
        if (tw.mode == 0) {
            Mat4 restRel = inverse(orthoNormal(sc.restWorld(tw.start))) * orthoNormal(sc.restWorld(tw.end));
            Mat4 curRel = inverse(orthoNormal(S)) * orthoNormal(W[tw.end]);
            Vec3 axL = inverse(orthoNormal(S)).transformPoint(pe) - inverse(orthoNormal(S)).transformPoint(ps);
            ang = twistAbout(restRel, curRel, axL) * tw.t;
        } else {
            const int par = tw.start < (int)sc.nodeParents.size() ? sc.nodeParents[tw.start] : -1;
            if (par >= 0) {
                Mat4 restRel = inverse(orthoNormal(sc.restWorld(par))) * orthoNormal(sc.restWorld(tw.start));
                Mat4 curRel = inverse(orthoNormal(W[par])) * orthoNormal(S);
                Vec3 axL = inverse(orthoNormal(W[par])).transformPoint(pe) - inverse(orthoNormal(W[par])).transformPoint(ps);
                ang = -twistAbout(restRel, curRel, axL) * (1.0f - tw.t);
            }
        }
        Mat4 base = S * tw.restLocal;
        Vec3 p = base.translation();
        W[tw.node] = translation(p) * rotAxisAngle(axis, ang) * translation(p * -1.0f) * base;
    }
    // bendy limbs: each bend control sits mid-segment; moving it curves the twist joints of that segment
    g_bendFrame.clear();
    for (int i = 0; i < nC; i++) {
        const RigControlX& x = g_rigX[i];
        if (x.kind != 3 || x.segA < 0 || x.segB < 0 || x.segA >= nN || x.segB >= nN) continue;
        Vec3 a = W[x.segA].translation(), b = W[x.segB].translation();
        Mat4 F = orthoNormal(W[x.segA]);
        Vec3 mid = (a + b) * 0.5f;
        F.m[0][3] = mid.x; F.m[1][3] = mid.y; F.m[2][3] = mid.z;
        g_bendFrame[i] = F;
        g_ctrlWorld[i] = F * g_rig.controls[i].local;
        Vec3 off = g_ctrlWorld[i].translation() - mid;
        const float L = length(b - a);
        for (const RigTwist& tw : g_twists) {
            if (tw.start != x.segA || tw.node < 0 || tw.node >= nN) continue;
            float t = std::clamp(dot(W[tw.node].translation() - a, b - a) / std::max(1e-8f, L * L), 0.0f, 1.0f);
            float k = std::sin(t * kPi);
            W[tw.node].m[0][3] += off.x * k; W[tw.node].m[1][3] += off.y * k; W[tw.node].m[2][3] += off.z * k;
        }
    }
    // face: eyes look at their aim, lids follow their controls, ribbons (lips / brows) follow the drivers
    for (int i = 0; i < nC; i++) {
        const RigControlX& x = g_rigX[i];
        const RigControl& c = g_rig.controls[i];
        if (x.kind == 6 && c.joint >= 0 && c.joint < nN) {
            const Mat4 eyeRest = sc.restWorld(c.joint);
            Vec3 restDir = x.rest.translation() - eyeRest.translation();
            if (length(restDir) < 1e-6f) continue;
            const int hp = c.joint < (int)sc.nodeParents.size() ? sc.nodeParents[c.joint] : -1;
            Mat4 carry = hp >= 0 ? orthoNormal(W[hp]) * inverse(orthoNormal(sc.restWorld(hp))) : Mat4::identity();
            Vec3 d0 = carry.transformPoint(restDir) - carry.transformPoint(Vec3(0, 0, 0));
            Vec3 pos = W[c.joint].translation();
            Vec3 d1 = g_ctrlWorld[i].translation() - pos;
            if (length(d1) < 1e-6f) continue;
            W[c.joint] = translation(pos) * rotBetween(d0, d1) * translation(pos * -1.0f) * W[c.joint];
        } else if (x.kind == 7 && x.joint2 >= 0 && x.joint2 < nN) {
            Vec3 dl = c.local.translation() - c.bindLocal.translation();
            const float range = std::max(1e-4f, c.size * 2.0f);
            const float ang = std::clamp(-dl.y / range, -1.0f, 1.2f) * (kPi * 0.33f) * (x.sub == 0 ? 1.0f : -1.0f);
            const int hp = x.joint2 < (int)sc.nodeParents.size() ? sc.nodeParents[x.joint2] : -1;
            Vec3 ax = hp >= 0 ? Vec3(W[hp].m[0][0], W[hp].m[1][0], W[hp].m[2][0]) : Vec3(1, 0, 0);
            Vec3 pos = W[x.joint2].translation();
            W[x.joint2] = translation(pos) * rotAxisAngle(ax, ang) * translation(pos * -1.0f) * W[x.joint2];
        }
    }
    for (const RigRibbon& rb : g_ribbons) {
        // each driver: how far it moved from its rest spot (in its parent's space)
        std::vector<Vec3> off(rb.drivers.size(), Vec3(0, 0, 0));
        for (size_t k = 0; k < rb.drivers.size(); k++) {
            const int d = rb.drivers[k];
            if (d < 0 || d >= nC) continue;
            const RigControl& c = g_rig.controls[d];
            Mat4 pw = ctrlParentWorld(d);
            Vec3 dl = c.local.translation() - c.bindLocal.translation();
            off[k] = pw.transformPoint(dl) - pw.transformPoint(Vec3(0, 0, 0));
        }
        for (size_t j = 0; j < rb.joints.size(); j++) {
            const int n = rb.joints[j];
            if (n < 0 || n >= nN) continue;
            const int par = n < (int)sc.nodeParents.size() ? sc.nodeParents[n] : -1;
            Mat4 base = (par >= 0 ? W[par] : Mat4::identity()) * rb.restLocal[j];
            // smooth blend of the drivers around it along the curve (piecewise, eased)
            const float u = rb.ju[j];
            Vec3 o(0, 0, 0);
            int lo = -1, hi = -1;
            for (size_t k = 0; k < rb.du.size(); k++) { if (rb.du[k] <= u && (lo < 0 || rb.du[k] > rb.du[lo])) lo = (int)k; if (rb.du[k] >= u && (hi < 0 || rb.du[k] < rb.du[hi])) hi = (int)k; }
            if (lo < 0) lo = hi;
            if (hi < 0) hi = lo;
            if (lo >= 0) {
                float t = (hi == lo) ? 0.0f : (u - rb.du[lo]) / std::max(1e-5f, rb.du[hi] - rb.du[lo]);
                t = t * t * (3 - 2 * t);
                o = off[lo] * (1 - t) + off[hi] * t;
            }
            base.m[0][3] += o.x; base.m[1][3] += o.y; base.m[2][3] += o.z;
            W[n] = base;
        }
    }
}

// Shapes, as line segments in the control's own space (unit size; flat shapes face along `axis`)
static void ctrlSegments(const RigControl& c, std::vector<Vec3>& seg) {
    seg.clear();
    auto P = [&](float a, float b, float n) {
        if (c.axis == 0) return Vec3(n, a, b);
        if (c.axis == 1) return Vec3(a, n, b);
        return Vec3(a, b, n);
    };
    auto ring = [&](int ax) {
        const int N = 32;
        for (int i = 0; i < N; i++) {
            float a0 = 6.2831853f * i / N, a1 = 6.2831853f * (i + 1) / N;
            Vec3 p0, p1;
            if (ax == 0) { p0 = Vec3(0, std::cos(a0), std::sin(a0)); p1 = Vec3(0, std::cos(a1), std::sin(a1)); }
            else if (ax == 1) { p0 = Vec3(std::cos(a0), 0, std::sin(a0)); p1 = Vec3(std::cos(a1), 0, std::sin(a1)); }
            else { p0 = Vec3(std::cos(a0), std::sin(a0), 0); p1 = Vec3(std::cos(a1), std::sin(a1), 0); }
            seg.push_back(p0); seg.push_back(p1);
        }
    };
    switch (c.shape) {
    case 1: { Vec3 q[4] = { P(-1, -1, 0), P(1, -1, 0), P(1, 1, 0), P(-1, 1, 0) }; for (int i = 0; i < 4; i++) { seg.push_back(q[i]); seg.push_back(q[(i + 1) % 4]); } break; }
    case 2: { for (int e = 0; e < 12; e++) { static const int E[12][2] = { {0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7} };
                for (int k = 0; k < 2; k++) { int v = E[e][k]; seg.push_back(Vec3(v & 1 ? 1.f : -1.f, v & 2 ? 1.f : -1.f, v & 4 ? 1.f : -1.f) * 0.6f); } } break; }
    case 3: ring(0); ring(1); ring(2); break;
    case 4: {
        const float a[][2] = { {0.25f,0.25f},{0.25f,0.7f},{0.45f,0.7f},{0,1.15f},{-0.45f,0.7f},{-0.25f,0.7f},{-0.25f,0.25f} };
        for (int q = 0; q < 4; q++) {
            float ang = q * 1.5707963f, cs = std::cos(ang), sn = std::sin(ang);
            for (int i = 0; i < 6; i++) {
                float x0 = a[i][0] * cs - a[i][1] * sn, y0 = a[i][0] * sn + a[i][1] * cs, x1 = a[i + 1][0] * cs - a[i + 1][1] * sn, y1 = a[i + 1][0] * sn + a[i + 1][1] * cs;
                seg.push_back(P(x0, y0, 0)); seg.push_back(P(x1, y1, 0));
            }
        }
        break;
    }
    case 5: { Vec3 v[6] = { Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,1,0), Vec3(0,-1,0), Vec3(0,0,1), Vec3(0,0,-1) };
              for (int i = 0; i < 2; i++) for (int j = 2; j < 6; j++) { seg.push_back(v[i] * 0.6f); seg.push_back(v[j] * 0.6f); }
              seg.push_back(v[2] * 0.6f); seg.push_back(v[4] * 0.6f); seg.push_back(v[4] * 0.6f); seg.push_back(v[3] * 0.6f); seg.push_back(v[3] * 0.6f); seg.push_back(v[5] * 0.6f); seg.push_back(v[5] * 0.6f); seg.push_back(v[2] * 0.6f); break; }
    case 6: seg = { Vec3(-1,0,0), Vec3(1,0,0), Vec3(0,-1,0), Vec3(0,1,0), Vec3(0,0,-1), Vec3(0,0,1) }; break;
    default: ring(c.axis); break;
    }
}

void sideColor(int side, float* c) {
    if (side == 1) { c[0] = 0.08f; c[1] = 0.42f; c[2] = 1.0f; }
    else if (side == 2) { c[0] = 1.0f; c[1] = 0.08f; c[2] = 0.08f; }
    else { c[0] = 1.0f; c[1] = 0.92f; c[2] = 0.0f; }
}

static int jointSideOf(const Scene& sc, int node) { for (const Joint& j : sc.joints) if (j.node == node) return j.side; return 0; }

// A control on joint `node` (FK by default), parented to the control of its nearest driven ancestor
int addControl(App& app, int node, int con, int shape, float size, const char* suffix) {
    Scene& sc = app.scene;
    rigControlWorlds();
    RigControl c;
    std::string nm = sc.nodeNames[node];
    size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
    snprintf(c.name, sizeof(c.name), "%s_%s", nm.c_str(), suffix);
    c.shape = shape; c.size = size; c.joint = node; c.con = con;
    sideColor(jointSideOf(sc, node), c.color);
    Mat4 jw = app.nodeWorld[node];
    Mat4 cw = orthoNormal(jw);
    // the flat shapes face down the bone
    int child = -1;
    for (int n = 0; n < (int)sc.nodeParents.size(); n++) if (sc.nodeParents[n] == node) { child = n; break; }
    Vec3 bone = child >= 0 ? app.nodeWorld[child].translation() - jw.translation() : (sc.nodeParents[node] >= 0 ? jw.translation() - app.nodeWorld[sc.nodeParents[node]].translation() : Vec3(0, 1, 0));
    float best = -1;
    for (int k = 0; k < 3; k++) { Vec3 ax(cw.m[0][k], cw.m[1][k], cw.m[2][k]); float d = std::fabs(dot(ax, normalize(bone))); if (d > best) { best = d; c.axis = k; } }
    // parent: the control of the closest ancestor that has one, else the root control (no joint), else none
    c.parent = -1;
    for (int p = sc.nodeParents[node]; p >= 0 && c.parent < 0; p = sc.nodeParents[p])
        for (int i = (int)g_rig.controls.size() - 1; i >= 0; i--) if (g_rig.controls[i].joint == p && g_rig.controls[i].ikUpper < 0) { c.parent = i; break; }
    if (c.parent < 0) for (int i = 0; i < (int)g_rig.controls.size(); i++) if (g_rig.controls[i].joint < 0 && g_rig.controls[i].shape == 4) { c.parent = i; break; }
    Mat4 pw = c.parent >= 0 ? g_ctrlWorld[c.parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * cw;
    c.offset = inverse(cw) * jw;
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

int addLocator(const char* name, const Vec3& pos, int shape, float size, const float* col, int parent) {
    rigControlWorlds();
    RigControl c;
    snprintf(c.name, sizeof(c.name), "%s", name);
    c.shape = shape; c.size = size; c.joint = -1; c.con = 0; c.parent = parent; c.axis = 1;
    for (int k = 0; k < 3; k++) c.color[k] = col[k];
    Mat4 pw = parent >= 0 ? g_ctrlWorld[parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * translation(pos);
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

// IK handle at `end` for upper -> lower -> end, with a pole behind the middle joint
int addIK(App& app, int upper, int lower, int end, float size, int parent) {
    Scene& sc = app.scene;
    rigControlWorlds();
    const Vec3 pa = app.nodeWorld[upper].translation(), pb = app.nodeWorld[lower].translation(), pc = app.nodeWorld[end].translation();
    float col[3]; sideColor(jointSideOf(sc, end), col);
    std::string nm = sc.nodeNames[end]; size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
    // pole: out from the middle joint, the way it bends. A (nearly) straight limb, or one bent the wrong way,
    // uses the character's facing: knees bend forward, elbows back.
    Vec3 mid = pa + (pc - pa) * 0.5f;
    Vec3 out = pb - mid;
    const float chain = length(pb - pa) + length(pc - pb);
    Vec3 axis = pc - pa;
    axis = length(axis) > 1e-6f ? normalize(axis) : Vec3(0, -1, 0);
    const bool leg = axis.y < -0.7f;   // a chain hanging down
    Vec3 want = (leg ? g_rigForward : g_rigForward * -1.0f);
    want = want - axis * dot(want, axis);
    if (length(want) < 1e-4f) want = Vec3(0, 0, leg ? 1.0f : -1.0f);
    want = normalize(want);
    if (length(out) < chain * 0.04f || dot(out, want) <= 0) out = want;
    Vec3 polePos = pb + normalize(out) * chain * 0.6f;
    int pole = addLocator((nm + "_pole").c_str(), polePos, 5, size * 0.6f, col, parent);
    RigControl c;
    snprintf(c.name, sizeof(c.name), "%s_IK", nm.c_str());
    c.shape = 2; c.size = size; c.joint = end; c.con = 2; c.parent = parent; c.ikUpper = upper; c.ikLower = lower; c.pole = pole;
    for (int k = 0; k < 3; k++) c.color[k] = col[k];
    Mat4 cw = orthoNormal(app.nodeWorld[end]);
    Mat4 pw = parent >= 0 ? g_ctrlWorld[parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * cw;
    c.offset = inverse(cw) * app.nodeWorld[end];
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

// Auto-rig a biped (Mixamo / Unreal / HumanIK / Advanced Skeleton names): modules for the
// root, spine, neck / head, clavicles, arms (FK or IK), legs (IK or FK), fingers and toes.
static bool g_arIKArms = false, g_arIKLegs = true, g_arFingers = true, g_arOther = false;

static float g_arSize = 1.0f;

static void autoRig(App& app) {
    Scene& sc = app.scene;
    if (sc.joints.empty()) { app.message = "There's no skeleton to rig."; return; }
    g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1;
    // canonical names -> nodes (main character)
    std::map<std::string, int> key;
    std::vector<int> spine, neck;
    for (const Joint& j : sc.joints) {
        if (j.owner != 0 || j.node < 0) continue;
        std::string k = canonicalJointName(j.name);
        if (k.empty()) continue;
        if (k == "spine") spine.push_back(j.node);
        else if (k == "neck") neck.push_back(j.node);
        else if (!key.count(k)) key[k] = j.node;
    }
    auto depthOf = [&](int n) { int d = 0; for (int p = sc.nodeParents[n]; p >= 0; p = sc.nodeParents[p]) d++; return d; };
    std::sort(spine.begin(), spine.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    std::sort(neck.begin(), neck.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    if (!key.count("hips")) { app.message = "Auto-rig couldn't find the hips / pelvis joint.\nIt reads Mixamo, Unreal, HumanIK and similar names."; return; }
    // the character's height sets control sizes
    float y0 = 1e30f, y1 = -1e30f;
    for (const Joint& j : sc.joints) if (j.owner == 0 && j.node >= 0) { float y = app.nodeWorld[j.node].m[1][3]; y0 = std::min(y0, y); y1 = std::max(y1, y); }
    const float H = std::max(0.3f, y1 - y0) * g_arSize;
    const int hips = key["hips"];
    {
        Vec3 f(0, 0, 0);
        for (const char* s : { "_l", "_r" })
            if (key.count(std::string("foot") + s) && key.count(std::string("toe") + s)) {
                Vec3 d = app.nodeWorld[key[std::string("toe") + s]].translation() - app.nodeWorld[key[std::string("foot") + s]].translation();
                d.y = 0; f = f + d;
            }
        g_rigForward = length(f) > 1e-5f ? normalize(f) : Vec3(0, 0, 1);
    }
    float gcol[3] = { 1.0f, 0.85f, 0.1f };
    Vec3 hp = app.nodeWorld[hips].translation();
    int global = addLocator("global_ctrl", Vec3(hp.x, y0 - 0.0f, hp.z), 4, H * 0.3f, gcol, -1);
    int hipsC = addControl(app, hips, 1, 0, H * 0.16f, "COG");
    g_rig.controls[hipsC].parent = global;
    { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[hips]); g_rig.controls[hipsC].local = g_rig.controls[hipsC].bindLocal = inverse(g_ctrlWorld[global]) * cw; }
    for (int n : spine) addControl(app, n, 2, 0, H * 0.13f);
    for (int n : neck) addControl(app, n, 2, 0, H * 0.06f);
    if (key.count("head")) addControl(app, key["head"], 2, 0, H * 0.09f);
    for (const char* s : { "l", "r" }) {
        std::string S = s;
        auto has = [&](const char* k) { return key.count(std::string(k) + "_" + S) > 0; };
        auto get = [&](const char* k) { return key[std::string(k) + "_" + S]; };
        if (has("clavicle")) addControl(app, get("clavicle"), 2, 0, H * 0.05f);
        if (has("upperarm") && has("forearm") && has("hand")) {
            if (g_arIKArms) addIK(app, get("upperarm"), get("forearm"), get("hand"), H * 0.04f, global);
            else { addControl(app, get("upperarm"), 2, 0, H * 0.05f); addControl(app, get("forearm"), 2, 0, H * 0.04f); addControl(app, get("hand"), 2, 0, H * 0.045f); }
        }
        if (g_arFingers)
            for (const char* f : { "thumb", "index", "middle", "ring", "pinky" })
                for (int k = 0; k <= 3; k++) { std::string fk = std::string(f) + std::to_string(k); if (has(fk.c_str())) addControl(app, get(fk.c_str()), 2, 0, H * 0.012f); }
        if (has("thigh") && has("calf") && has("foot")) {
            if (g_arIKLegs) addIK(app, get("thigh"), get("calf"), get("foot"), H * 0.05f, global);
            else { addControl(app, get("thigh"), 2, 0, H * 0.07f); addControl(app, get("calf"), 2, 0, H * 0.055f); addControl(app, get("foot"), 2, 0, H * 0.05f); }
        }
        if (has("toe")) addControl(app, get("toe"), 2, 0, H * 0.03f);
    }
    if (g_arOther) {
        std::set<int> done;
        for (const RigControl& c : g_rig.controls) done.insert(c.joint);
        std::vector<int> rest;
        for (const Joint& j : sc.joints) if (j.owner == 0 && j.node >= 0 && !done.count(j.node) && canonicalJointName(j.name).empty()) {
            bool leaf = true; for (int n = 0; n < (int)sc.nodeParents.size(); n++) if (sc.nodeParents[n] == j.node) leaf = false;
            if (!leaf) rest.push_back(j.node);
        }
        std::sort(rest.begin(), rest.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
        for (int n : rest) addControl(app, n, 2, 0, H * 0.03f);
    }
    g_rig.on = true;
    app.settings.showJoints = false;
    showToast(app, "Rig built: " + std::to_string(g_rig.controls.size()) + " controls");
}

// viewport: draw the controls, pick them, move them with the gizmo
static bool g_ctrlDragging = false;

bool rigViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (g_rig.controls.empty() || !g_rig.show) return false;
    if (g_ctrlWorld.size() != g_rig.controls.size()) rigControlWorlds();
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    const ImVec2 mp = io.MousePos;
    int hover = -1; float hd = 7.0f * dpi;
    std::vector<Vec3> seg;
    for (int i = 0; i < (int)g_rig.controls.size(); i++) {
        const RigControl& c = g_rig.controls[i];
        if (!c.visible) continue;
        ctrlSegments(c, seg);
        Mat4 w = g_ctrlWorld[i];
        const bool sel = g_rig.sel == i;
        const RigLook& lk = rigLook(i);
        const float op = std::clamp(lk.opacity, 0.05f, 1.0f);
        ImU32 col = sel ? IM_COL32(255, 255, 255, 255) : ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], op));
        const float th = (sel ? 2.8f : 2.0f) * dpi * g_ctrlThick * std::max(0.2f, lk.width);
        for (size_t k = 0; k + 1 < seg.size(); k += 2) {
            ImVec2 a, b;
            Vec3 pa = w.transformPoint(seg[k] * c.size), pb = w.transformPoint(seg[k + 1] * c.size);
            if (!proj(pa, a) || !proj(pb, b)) continue;
            dl->AddLine(a, b, col, th);
            float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
            float t = l2 > 0 ? std::clamp(((mp.x - a.x) * vx + (mp.y - a.y) * vy) / l2, 0.0f, 1.0f) : 0;
            float d = std::hypot(a.x + vx * t - mp.x, a.y + vy * t - mp.y);
            if (d < hd) { hd = d; hover = i; }
        }
        if (c.pole >= 0 && c.pole < (int)g_ctrlWorld.size() && c.ikLower >= 0 && c.ikLower < (int)app.nodeWorld.size()) {
            ImVec2 a, b;
            if (proj(app.nodeWorld[c.ikLower].translation(), a) && proj(g_ctrlWorld[c.pole].translation(), b)) dl->AddLine(a, b, IM_COL32(200, 200, 200, 120), 1.0f);
        }
    }
    bool used = false;
    // gizmo on the selected control
    if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size() && app.gizmoOp != 3) {
        RigControl& c = g_rig.controls[g_rig.sel];
        float view[16], pr[16], m16[16];
        toGL(cam.view, view); toGL(cam.proj, pr); toGL(g_ctrlWorld[g_rig.sel], m16);
        ImGuizmo::OPERATION op = app.gizmoOp == 0 ? ImGuizmo::TRANSLATE : app.gizmoOp == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        ImGuizmo::PushID(4242);
        // grabbing a limb's IK handle / pole while it's in FK (or one of its FK controls while it's in IK) switches it.
        // The other set always sits on the limb (rigApply), so nothing jumps.
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGuizmo::IsOver()) {
            const int i = g_rig.sel;
            int ik = -1; bool fkCtrl = false;
            for (int k = 0; k < (int)g_rig.controls.size() && ik < 0; k++) {
                const RigControlX& o = rx(k);
                if (o.kind != 1 && o.kind != 8) continue;
                if (k == i || g_rig.controls[k].pole == i) ik = k;
                else if (o.fk[0] == i || o.fk[1] == i || o.fk[2] == i) { ik = k; fkCtrl = true; }
            }
            if (ik >= 0) {
                float& w = rx(ik).ikfk;
                const float before = w;
                if (!fkCtrl && w < 0.5f) w = 1.0f;
                if (fkCtrl && w >= 0.5f) w = 0.0f;
                if (w != before) {
                    showToast(app, std::string(g_rig.controls[ik].name) + (w > 0.5f ? ": IK" : ": FK"));
                    if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time);
                    app.timeJumped = true;
                }
            }
        }
        // World / Object (toolbar): rotate and move along the world's axes or the control's own; scale is always its own
        bool changed = ImGuizmo::Manipulate(view, pr, op, app.gizmoLocal || app.gizmoOp == 2 ? ImGuizmo::LOCAL : ImGuizmo::WORLD, m16);
        bool freeBusy = false;
        if (!changed && app.gizmoOp == 1) {
            Mat4 w = fromGL(m16);
            if (freeRotate(app, dl, cam, origin, w, 2, hovered, ImGuizmo::IsUsing() || ImGuizmo::IsOver(), freeBusy)) { toGL(w, m16); changed = true; }
        }
        if (changed) {
            Mat4 nw = fromGL(m16);
            Mat4 pw = ctrlParentWorld(g_rig.sel);
            c.local = inverse(pw) * nw;
            rigControlWorlds();
            app.timeJumped = true;
        }
        const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver() || freeBusy;
        g_overlayGizmoBusy |= busy;
        ImGuizmo::PopID();
        if (busy) return true;
    }
    if (hover >= 0 && hovered && !io.KeyAlt) {
        ImGui::SetTooltip("%s", g_rig.controls[hover].name);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            g_rig.sel = hover;
            app.selKind = App::SelNone; app.selIndex = -1;
            if (app.gizmoOp == 3) app.gizmoOp = 1;
            used = true;
        }
    } else if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && g_rig.sel >= 0) {
        g_rig.sel = -1;
    }
    return used;
}

bool rigKeys(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || g_rig.sel < 0) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { g_rig.sel = -1; return true; }
    (void)app;
    return false;
}

static void rigResetPose() { for (RigControl& c : g_rig.controls) c.local = c.bindLocal; rigControlWorlds(); }

static void deleteControl(int i) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    // children move up to its parent (keeping where they are)
    rigControlWorlds();
    const int par = g_rig.controls[i].parent;
    for (int k = 0; k < (int)g_rig.controls.size(); k++) {
        RigControl& c = g_rig.controls[k];
        if (c.parent == i) { Mat4 pw = par >= 0 ? g_ctrlWorld[par] : Mat4::identity(); c.local = inverse(pw) * g_ctrlWorld[k]; c.bindLocal = c.local; c.parent = par; }
        if (c.pole == i) c.pole = -1;
    }
    if (i < (int)g_rigX.size()) g_rigX.erase(g_rigX.begin() + i);
    if (i < (int)g_rigLook.size()) g_rigLook.erase(g_rigLook.begin() + i);
    g_rig.controls.erase(g_rig.controls.begin() + i);
    for (RigControl& c : g_rig.controls) { if (c.parent > i) c.parent--; if (c.pole > i) c.pole--; }
    auto fix = [&](int& r) { if (r == i) r = -1; else if (r > i) r--; };
    for (RigControlX& x : g_rigX) { for (int& f : x.fk) fix(f); for (int& sp : x.spaces) if (sp >= 0) fix(sp); }
    for (RigRibbon& rb : g_ribbons) for (size_t k = 0; k < rb.drivers.size(); k++) fix(rb.drivers[k]);
    for (RigSpineIK& sp : g_spineIKs) { fix(sp.hips); fix(sp.mid); fix(sp.chest); }
    g_rig.sel = -1;
    rigControlWorlds();
}

void riggingWindow(App& app) {
    if (!app.showRigging) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###rigging") == 0) { ImGui::SetNextWindowFocus(); g_focusTab = nullptr; }
    if (!ImGui::Begin(IL(IC_PEOPLE, "Rigging Toolkit###rigging"), &app.showRigging)) { ImGui::End(); return; }
    rigBuilderPanel(app);
    socketsPanel(app);
    Scene& sc = app.scene;
    const int mi = app.paint.active && app.paint.target == 2 ? app.paint.mesh : (app.selKind == App::SelMesh ? app.selIndex : -1);
    if (mi < 0 || mi >= (int)sc.meshes.size()) {
        rigControlsPanel(app);
        riggingDisplay(app);
        ImGui::End();
        return;
    }
    Mesh& m = sc.meshes[mi];
    ImGui::Text("%s", m.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled(m.skinned ? "(skinned, %zu joints)" : "(not skinned)", m.boneNodes.size());
    if (beginSection("Bind Skin")) {
        if (!m.skinned) {
            lSliderInt("Max influences", &g_bindMaxInf, 1, 4);
            lSliderFloat("Falloff", &g_bindFalloff, 1.0f, 10.0f, "%.1f");
            helpMarker("How quickly a joint's pull fades with distance. Low = soft, blended joints; high = stiff, each part on its nearest bone.");
            if (ImGui::Button("Bind to the skeleton", ImVec2(-FLT_MIN, 0))) bindSkin(app, mi);
        } else {
            if (ImGui::Button("Unbind (freeze in this pose)")) unbindSkin(app, mi);
        }
        endSection();
    }
    if (m.skinned && beginSection("Paint Skin Weights")) {
        const bool painting = app.paint.active && app.paint.target == 2 && app.paint.mesh == mi;
        if (ImGui::Button(painting ? "Done painting (Enter)" : "Paint skin weights", ImVec2(-FLT_MIN, 0))) { if (painting) endPaint(app); else startPaint(app, mi, 2); }
        const char* ops[] = { "Replace", "Add", "Scale", "Smooth" };
        lCombo("Operation", &app.paint.op, ops, 4);
        helpMarker("Replace: set the joint's weight to the value. Add: raise it by the value. Scale: multiply it. Smooth: blend with the neighbours.\nIn the viewport: Ctrl paints 0, Shift smooths.");
        lSliderFloat("Value", &app.paint.value, 0.0f, 1.0f, "%.2f");
        lSliderFloat("Radius", &app.paint.radius, 0.005f, 0.5f, "%.3f m", ImGuiSliderFlags_Logarithmic);
        lSliderFloat("Strength", &app.paint.strength, 0.05f, 1.0f, "%.2f");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::Button("Flood")) {
            pushGeoUndo(app, mi, "Flood weights");
            const int was = app.paint.target; app.paint.target = 2;
            for (size_t v = 0; v < m.vertices.size(); v++) {
                float w = paintWeight(app, mi, v), to = app.paint.value;
                if (app.paint.op == 1) to = w + app.paint.value; else if (app.paint.op == 2) to = w * app.paint.value; else if (app.paint.op == 3) to = w;
                setPaintWeight(app, mi, v, to);
            }
            app.paint.target = was;
            app.renderer.uploadMesh(sc, mi); m.edited = true;
        }
        ImGui::SameLine(); if (ImGui::Button("Prune < 0.01")) pruneWeights(app, mi, 0.01f);
        ImGui::SameLine();
        if (ImGui::Button("Mirror")) { int n = mirrorWeights(app, mi); showToast(app, "Mirrored " + std::to_string(n) + " points"); }
        ImGui::SameLine();
        const char* md[] = { "+X to -X", "-X to +X" };
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6); ImGui::Combo("##mdir", &g_mirrorDir, md, 2);
        // influences
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##jf", "Filter joints...", g_rigFilter, sizeof(g_rigFilter));
        ImGui::BeginChild("##influences", ImVec2(0, ImGui::GetFontSize() * 18), ImGuiChildFlags_Borders);
        std::vector<float> total(m.boneNodes.size(), 0.0f);
        for (const Vertex& v : m.vertices) for (int k = 0; k < 4; k++) if (v.bones[k] < total.size()) total[v.bones[k]] += v.weights[k];
        std::string f = g_rigFilter;
        std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        for (size_t b = 0; b < m.boneNodes.size(); b++) {
            std::string n = m.boneNodes[b] >= 0 && m.boneNodes[b] < (int)sc.nodeNames.size() ? sc.nodeNames[m.boneNodes[b]] : "?";
            std::string ln = n; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
            if (!f.empty() && ln.find(f) == std::string::npos) continue;
            ImGui::PushID((int)b);
            char label[200];
            snprintf(label, sizeof(label), "%s%s", n.c_str(), total[b] < 1e-4f ? "   (no weight)" : "");
            if (ImGui::Selectable(label, app.paint.joint == (int)b)) { app.paint.joint = (int)b; if (!painting) startPaint(app, mi, 2); }
            ImGui::PopID();
        }
        ImGui::EndChild();
        endSection();
    }
    rigControlsPanel(app);
    riggingDisplay(app);
    ImGui::End();
}

// Bake the clip onto the rig (like Unreal's "Bake to Control Rig" / Maya's bake to controls):
// a key on every frame on every control so it reproduces the clip, then (optionally) the keys that
// add nothing are removed. Edit the curves in the Graph Editor; File > Export animation bakes it back.
static float g_bakeTolRot = 0.4f, g_bakeTolMove = 0.15f;

static bool g_bakeReduce = true;

// Removes keys the curve doesn't need: each one goes if the curve without it stays within tol of the samples
static int reduceCurve(Curve& c, const std::vector<std::pair<double, float>>& samples, float tol) {
    int removed = 0;
    bool any = true;
    while (any && c.keys.size() > 2) {
        any = false;
        for (size_t i = 1; i + 1 < c.keys.size(); ) {
            Key k = c.keys[i];
            // auto tangents reach one key further each way: check that whole stretch
            const double ta = c.keys[i >= 2 ? i - 2 : 0].t, tb = c.keys[std::min(i + 2, c.keys.size() - 1)].t;
            c.keys.erase(c.keys.begin() + i);
            c.update();
            bool ok = true;
            for (const auto& sp : samples) {
                if (sp.first < ta - 1e-9 || sp.first > tb + 1e-9) continue;
                if (std::fabs(c.eval(sp.first) - sp.second) > tol) { ok = false; break; }
            }
            if (ok) { removed++; any = true; }
            else { c.keys.insert(c.keys.begin() + i, k); c.update(); i++; }
        }
    }
    // a flat curve: one key is enough
    bool flat = true;
    for (const auto& sp : samples) if (std::fabs(sp.second - samples.front().second) > tol) { flat = false; break; }
    if (flat && c.keys.size() > 1) { removed += (int)c.keys.size() - 1; c.keys.resize(1); c.keys[0].v = samples.front().second; c.update(); }
    return removed;
}

// owner -1: every control over the main clip; otherwise that character's controls over its own clip
void bakeClipToRig(App& app, int owner) {
    Scene& sc = app.scene;
    if (sc.joints.empty()) { app.message = "There's no skeleton."; return; }
    if (g_rig.controls.empty()) {
        if (owner > 0) { app.message = "Build that character's rig first (Rig Builder)."; return; }
        computePose(app, sc.timeBegin(), 0.0f);
        autoRig(app);
        if (g_rig.controls.empty()) return;
    }
    const double fps = std::max(1.0, sc.fps);
    double tB = sc.timeBegin(), tE = sc.timeEnd();
    // an added character loops its own clip on the main clock, starting where the main clip starts
    if (owner > 0 && owner - 1 < (int)sc.extras.size() && sc.extras[owner - 1].scene) {
        const Scene& sub = *sc.extras[owner - 1].scene;
        tE = tB + std::max(0.0, sub.timeEnd() - sub.timeBegin());
    }
    const int f0 = (int)std::lround(tB * fps), f1 = std::max(f0, (int)std::lround(tE * fps));
    const int nC = (int)g_rig.controls.size();
    // samples per control channel
    std::vector<std::array<std::vector<std::pair<double, float>>, 9>> smp(nC);
    std::vector<std::array<float, 9>> last(nC);
    const bool wasOn = g_rig.on;
    std::vector<Mat4> want(nC);
    for (int f = f0; f <= f1; f++) {
        const double t = f / fps;
        g_rig.on = false;
        computePose(app, t, 0.0f);
        const std::vector<Mat4>& W = app.nodeWorld;
        rigControlWorlds();
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            Mat4 cw = g_ctrlWorld[i];
            if (c.joint >= 0 && c.joint < (int)W.size() && (c.con > 0 || c.ikUpper >= 0)) cw = W[c.joint] * inverse(c.offset);
            if (c.con == 2 && c.ikUpper < 0) {
                Mat4 keep = (c.parent >= 0 && c.parent < i) ? want[c.parent] * c.bindLocal : c.bindLocal;
                cw.m[0][3] = keep.m[0][3]; cw.m[1][3] = keep.m[1][3]; cw.m[2][3] = keep.m[2][3];
            }
            want[i] = cw;
        }
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            if (c.ikUpper < 0 || c.pole < 0 || c.pole >= nC || c.ikLower < 0) continue;
            Vec3 pa = W[c.ikUpper].translation(), pb = W[c.ikLower].translation(), pc = W[c.joint].translation();
            Vec3 ax = pc - pa; float la = length(ax);
            if (la < 1e-5f) continue;
            ax = ax * (1.0f / la);
            Vec3 bend = (pb - pa) - ax * dot(pb - pa, ax);
            if (length(bend) < 1e-5f) continue;
            Vec3 pos = pb + normalize(bend) * (length(pb - pa) + length(pc - pb)) * 0.6f;
            want[c.pole].m[0][3] = pos.x; want[c.pole].m[1][3] = pos.y; want[c.pole].m[2][3] = pos.z;
        }
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            if (c.joint < 0 && c.ikUpper < 0) {
                bool isPole = false;
                for (const RigControl& o : g_rig.controls) if (o.pole == i) isPole = true;
                if (!isPole) continue;
            }
            Mat4 local = (c.parent >= 0 && c.parent < i) ? inverse(want[c.parent]) * want[i] : want[i];
            float trs[9]; matrixTRS(local, trs, std::clamp((int)std::lround(rx(i).pad[3]), 0, 5));
            for (int k = 0; k < 9; k++) {
                float v = trs[k];
                if (k >= 3 && k < 6 && f > f0) v = unwrapNear(v, last[i][k]);
                last[i][k] = v;
                smp[i][k].push_back({ t, v });
            }
        }
    }
    g_rig.on = wasOn;
    // the keys
    int keys = 0, removed = 0, baked = 0;
    for (int i = 0; i < nC; i++) {
        if (owner >= 0 && ctrlOwner(i) != owner) continue;
        baked++;
        for (int k = 0; k < 9; k++) {
            if (smp[i][k].empty()) continue;
            const std::string id = "ctrl:" + std::to_string(i) + "." + std::string("tx\0ty\0tz\0rx\0ry\0rz\0sx\0sy\0sz" + k * 3);
            Curve& cv = app.curves[id];
            cv.keys.clear();
            for (const auto& sp : smp[i][k]) { Key key; key.t = sp.first; key.v = sp.second; key.tangent = TanAuto; cv.keys.push_back(key); }
            cv.update();
            if (g_bakeReduce) removed += reduceCurve(cv, smp[i][k], k < 3 ? g_bakeTolMove * 0.01f : k < 6 ? g_bakeTolRot : 0.001f);
            keys += (int)cv.keys.size();
        }
    }
    g_rig.on = true;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    updateKeyRange(app);
    app.timeJumped = true;
    app.showGraph = true;
    char b[256];
    snprintf(b, sizeof(b), "Baked %d frames onto %d controls: %d keys%s.\nSelect a control and edit its curves in the Graph Editor.\nFile > Export animation (FBX) bakes the result back onto the skeleton for Unreal.",
             f1 - f0 + 1, baked, keys, g_bakeReduce ? (" (" + std::to_string(removed) + " unneeded ones removed)").c_str() : "");
    app.message = b;
}

// Rotate order (Maya's rotateOrder). Keys are converted so the animation looks the same.
static void setRotOrder(App& app, int i, int order) {
    const int old = std::clamp((int)std::lround(rx(i).pad[3]), 0, 5);
    if (old == order) return;
    const std::string o = "ctrl:" + std::to_string(i);
    static const char* rn[3] = { "rx", "ry", "rz" };
    Curve* cv[3] = { nullptr, nullptr, nullptr };
    std::set<double> times;
    for (int k = 0; k < 3; k++) {
        auto it = app.curves.find(o + "." + rn[k]);
        if (it == app.curves.end()) continue;
        cv[k] = &it->second;
        for (const Key& key : it->second.keys) times.insert(key.t);
    }
    float cur[9]; matrixTRS(g_rig.controls[i].local, cur, old);
    std::vector<std::pair<double, std::array<float, 3>>> out;
    float prev[3] = { 0, 0, 0 };
    bool first = true;
    for (double t : times) {
        float trs[9] = { 0, 0, 0, 0, 0, 0, 1, 1, 1 };
        for (int k = 0; k < 3; k++) trs[3 + k] = cv[k] ? cv[k]->eval(t) : cur[3 + k];
        float n[9]; matrixTRS(trsMatrix(trs, old), n, order);
        std::array<float, 3> e = { n[3], n[4], n[5] };
        if (!first) for (int k = 0; k < 3; k++) e[k] = unwrapNear(e[k], prev[k]);
        for (int k = 0; k < 3; k++) prev[k] = e[k];
        first = false;
        out.push_back({ t, e });
    }
    for (int k = 0; k < 3; k++) {
        if (out.empty()) break;
        Curve& c = app.curves[o + "." + rn[k]];
        for (auto& [t, e] : out) c.setKey(t, e[k]);
    }
    rx(i).pad[3] = (float)order;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    app.timeJumped = true;
}

// Controls / auto-rig part of the toolkit (works without a mesh selected)
static void rigControlsPanel(App& app) {
    Scene& sc = app.scene;
    if (beginSection("Auto-Rig (biped)")) {
        lCheckbox("IK legs", &g_arIKLegs);
        lCheckbox("IK arms", &g_arIKArms);
        helpMarker("IK: a handle at the hand / foot and a pole for the elbow / knee. Off: FK circles on each bone.");
        lCheckbox("Finger controls", &g_arFingers);
        lCheckbox("Other chains (hair, tails...)", &g_arOther);
        lSliderFloat("Control size", &g_arSize, 0.3f, 3.0f, "%.2fx");
        if (ImGui::Button(g_rig.controls.empty() ? "Build rig" : "Rebuild rig", ImVec2(-FLT_MIN, 0))) autoRig(app);
        endSection();
    }
    if (beginSection("Edit the animation (bake to rig)")) {
        lCheckbox("Reduce keys", &g_bakeReduce);
        helpMarker("Off: a key on every frame (exact, like Maya's bake). On: keys the curve doesn't need are removed,\nso the curves are easy to edit, staying within these tolerances of the original.");
        if (g_bakeReduce) {
            lSliderFloat("Rotation tolerance", &g_bakeTolRot, 0.05f, 3.0f, "%.2f deg");
            lSliderFloat("Move tolerance", &g_bakeTolMove, 0.02f, 2.0f, "%.2f cm");
        }
        if (ImGui::Button("Bake clip to rig", ImVec2(-FLT_MIN, 0))) bakeClipToRig(app, -1);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replaces the controls' keys with the current clip (whole clip range).");
        endSection();
    }
    if (beginSection("Controls")) {
        lCheckbox("Rig drives the skeleton", &g_rig.on);
        helpMarker("On: the controls pose the joints (the clip is ignored where a control drives a joint). Off: the animation plays as it was.");
        lCheckbox("Show controls", &g_rig.show);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::Button("Reset pose")) { rigResetPose(); app.timeJumped = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Every control back to where the rig was built");
        ImGui::SameLine();
        if (ImGui::Button("Delete all rigs")) { g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1; app.timeJumped = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Every character's controls go (the joints stay). For one character: Rig Builder > Remove rig.");
        ImGui::BeginChild("##ctrls", ImVec2(0, ImGui::GetFontSize() * 10), ImGuiChildFlags_Borders);
        for (int i = 0; i < (int)g_rig.controls.size(); i++) {
            RigControl& c = g_rig.controls[i];
            int d = 0; for (int p = c.parent; p >= 0 && d < 50; p = g_rig.controls[p].parent) d++;
            ImGui::PushID(i);
            ImGui::ColorButton("##c", ImVec4(c.color[0], c.color[1], c.color[2], 1), ImGuiColorEditFlags_NoTooltip, ImVec2(ImGui::GetFontSize() * 0.7f, ImGui::GetFontSize() * 0.7f));
            ImGui::SameLine(0, 4 + d * 8.0f);
            if (ImGui::Selectable(c.name, g_rig.sel == i)) { g_rig.sel = i; app.selKind = App::SelNone; app.selIndex = -1; if (app.gizmoOp == 3) app.gizmoOp = 1; }
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size()) { subHeading("Selected control"); rigControlProperties(app); }
        endSection();
    }
    if (beginSection("Add a control", false)) {
        static char filter[64] = "";
        static int pick = -1, shape = 0, con = 2;
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##cf", "Filter joints...", filter, sizeof(filter));
        ImGui::BeginChild("##cj", ImVec2(0, ImGui::GetFontSize() * 8), ImGuiChildFlags_Borders);
        std::string f = filter; std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        for (const Joint& j : sc.joints) {
            if (j.owner != 0) continue;
            std::string ln = j.name; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
            if (!f.empty() && ln.find(f) == std::string::npos) continue;
            ImGui::PushID(j.node);
            if (ImGui::Selectable(j.name.c_str(), pick == j.node)) pick = j.node;
            ImGui::PopID();
        }
        ImGui::EndChild();
        const char* shapes[] = { "Circle", "Square", "Cube", "Sphere", "Arrows", "Diamond", "Cross" };
        lCombo("Shape##add", &shape, shapes, 7);
        const char* cons[] = { "None", "Parent (move + turn)", "Orient (turn)", "Point (move)" };
        lCombo("Constraint##add", &con, cons, 4);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        ImGui::BeginDisabled(pick < 0);
        if (ImGui::Button("Add control")) {
            float y0 = 1e30f, y1 = -1e30f;
            for (const Joint& j : sc.joints) if (j.owner == 0) { y0 = std::min(y0, app.nodeWorld[j.node].m[1][3]); y1 = std::max(y1, app.nodeWorld[j.node].m[1][3]); }
            g_rig.sel = addControl(app, pick, con, shape, std::max(0.3f, y1 - y0) * 0.05f);
            app.selKind = App::SelNone; app.selIndex = -1;
        }
        ImGui::EndDisabled();
        endSection();
    }
}

// ---- The selected control: its look, then its attributes (IK / FK, foot roll, space, rotate order)
void rigControlProperties(App& app) {
    Scene& sc = app.scene;
    if (g_rig.sel < 0 || g_rig.sel >= (int)g_rig.controls.size()) return;
    const int i = g_rig.sel;
    RigControl& c = g_rig.controls[i];
    RigControlX& x = rx(i);
    RigLook& lk = rigLook(i);
    lInputText("Name", c.name, sizeof(c.name));
    subHeading("Look");
    const char* shapes[] = { "Circle", "Square", "Cube", "Sphere", "Arrows", "Diamond", "Cross" };
    lCombo("Shape", &c.shape, shapes, 7);
    const char* axes[] = { "X", "Y", "Z" };
    lCombo("Facing", &c.axis, axes, 3);
    lSliderFloat("Size", &c.size, 0.002f, 3.0f, "%.3f m", ImGuiSliderFlags_Logarithmic);
    lColor3("Colour", c.color);
    lSliderFloat("Opacity", &lk.opacity, 0.05f, 1.0f, "%.2f");
    lSliderFloat("Thickness", &lk.width, 0.25f, 4.0f, "%.2fx");
    lCheckbox("Visible", &c.visible);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
    if (ImGui::SmallButton("Same look on its side")) {
        // every control of the same colour family (left / right / centre) takes this one's look
        auto sideOf = [](const float* col) { return col[2] > col[0] + 0.2f ? 1 : col[0] > col[2] + 0.2f && col[1] < 0.6f ? 2 : 0; };
        const int sd = sideOf(c.color);
        for (int k = 0; k < (int)g_rig.controls.size(); k++)
            if (sideOf(g_rig.controls[k].color) == sd) { std::memcpy(g_rig.controls[k].color, c.color, sizeof(c.color)); rigLook(k) = lk; }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Colour, opacity and thickness onto every control of this side");
    // attributes
    int ik = (x.kind == 1 || x.kind == 8) ? i : -1;
    if (ik < 0) for (int k = 0; k < (int)g_rig.controls.size() && ik < 0; k++) { const RigControlX& o = rx(k); if ((o.kind == 1 || o.kind == 8) && (o.fk[0] == i || o.fk[1] == i || o.fk[2] == i || g_rig.controls[k].pole == i)) ik = k; }
    const bool spaces = x.spaces[1] != -1 || x.spaces[2] != -1 || x.spaces[3] != -1;
    subHeading("Attributes");
    if (ik >= 0) {
        RigControlX& kx = rx(ik);
        // a switch, like the IK/FK attribute on a Maya rig's settings control
        leftLabel("Mode");
        const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        const bool isIK = kx.ikfk >= 0.5f;
        auto modeBtn = [&](const char* label, bool on) {
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
            bool hit = ImGui::Button(label, ImVec2(bw, 0));
            if (on) ImGui::PopStyleColor();
            return hit;
        };
        if (modeBtn("FK", !isIK) && isIK) { rbMatchFKtoIK(app, ik); if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); }
        ImGui::SameLine();
        if (modeBtn("IK", isIK) && !isIK) { rbMatchIKtoFK(app, ik); if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); }
        g_labelPending = false;
        helpMarker("Switching keeps the pose. Grabbing the other set's control in the viewport switches too.");
        if (lSliderFloat("IK / FK blend", &kx.ikfk, 0.0f, 1.0f, kx.ikfk >= 0.999f ? "IK" : kx.ikfk <= 0.001f ? "FK" : "%.2f")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); }
        if (kx.kind == 8) {
            if (lSliderFloat("Foot roll", &kx.roll, -60.0f, 90.0f, "%.0f deg")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".roll", app.time); }
            helpMarker("+ rolls onto the ball (the heel lifts), - rocks back onto the heel.");
        }
    }
    if (spaces) {
        std::vector<std::string> names;
        std::vector<int> slots;
        for (int k = 0; k < 4; k++) {
            if (k > 0 && x.spaces[k] == -1) continue;
            std::string n = k == 0 ? std::string("Parent") : x.spaces[k] == -2 ? std::string("World") : std::string(g_rig.controls[x.spaces[k]].name);
            names.push_back(n); slots.push_back(k);
        }
        int cur = 0;
        for (size_t k = 0; k < slots.size(); k++) if (slots[k] == std::clamp((int)std::lround(x.space), 0, 3)) cur = (int)k;
        leftLabel("Space");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##space", names[cur].c_str())) {
            for (size_t k = 0; k < names.size(); k++) if (ImGui::Selectable(names[k].c_str(), (int)k == cur)) rbSetSpace(app, i, slots[k]);
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("What it follows. Switching keeps it where it is (Maya's space switch with matching).");
    }
    {
        int ro = std::clamp((int)std::lround(x.pad[3]), 0, 5);
        if (lCombo("Rotate order", &ro, kRotOrderNames, 6)) setRotOrder(app, i, ro);
    }
    if (c.joint >= 0 && c.joint < (int)sc.nodeNames.size() && c.ikUpper < 0) {
        const char* cons[] = { "None", "Parent (move + turn)", "Orient (turn)", "Point (move)" };
        lCombo("Constraint", &c.con, cons, 4);
    }
    if (c.joint >= 0 && c.joint < (int)sc.nodeNames.size()) { leftLabel("Joint"); ImGui::TextDisabled("%s", sc.nodeNames[c.joint].c_str()); g_labelPending = false; }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
    if (ImGui::Button("Zero")) { c.local = c.bindLocal; rigControlWorlds(); app.timeJumped = true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Back to where it was built (Maya: zero out)");
    ImGui::SameLine();
    if (ImGui::Button("Key (S)")) keyObject(app, "ctrl:" + std::to_string(i), -1);
    ImGui::SameLine();
    if (ImGui::Button("Delete")) { deleteControl(i); app.timeJumped = true; }
}

// The Scene panel's "Rig controls": a tree by parent, with eye toggles; clicking selects the control
void rigControlsTree(App& app) {
    const int n = (int)g_rig.controls.size();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    static std::vector<char> open;
    if ((int)open.size() != n) open.assign(n, 1);
    std::vector<std::vector<int>> kids(n);
    std::vector<int> roots;
    for (int i = 0; i < n; i++) { const int p = g_rig.controls[i].parent; if (p >= 0 && p < n && p != i) kids[p].push_back(i); else roots.push_back(i); }
    const float h = ImGui::GetTextLineHeight() + 4 * dpi;
    std::function<void(int, int)> row = [&](int i, int depth) {
        RigControl& c = g_rig.controls[i];
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorPos();
        const float right = ImGui::GetContentRegionAvail().x;
        const float eyeW = h;
        if (ImGui::Selectable("##r", g_rig.sel == i, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(10.0f, right - eyeW), h))) {
            g_rig.sel = i; app.selKind = App::SelNone; app.selIndex = -1; app.multi.clear();
            if (app.gizmoOp == 3) app.gizmoOp = 1;
        }
        float x = p.x + depth * 12 * dpi;
        if (!kids[i].empty()) {
            ImGui::SetCursorPos(ImVec2(x, p.y));
            if (ImGui::InvisibleButton("##fold", ImVec2(10 * dpi, h))) open[i] = !open[i];
            ImVec2 a = ImGui::GetItemRectMin();
            const float cy = a.y + h * 0.5f, s = 3.5f * dpi, cx = a.x + 5 * dpi;
            ImU32 col = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            if (open[i]) ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s, cy - s * 0.5f), ImVec2(cx + s, cy - s * 0.5f), ImVec2(cx, cy + s * 0.6f), col);
            else ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s * 0.5f, cy - s), ImVec2(cx - s * 0.5f, cy + s), ImVec2(cx + s * 0.6f, cy), col);
        }
        x += 12 * dpi;
        // a ring in the control's colour
        {
            ImVec2 base = ImGui::GetWindowPos();
            ImVec2 cc(base.x + x + 5 * dpi - ImGui::GetScrollX(), base.y + p.y + h * 0.5f - ImGui::GetScrollY());
            ImGui::GetWindowDrawList()->AddCircle(cc, 4.5f * dpi, ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], c.visible ? 1.0f : 0.35f)), 16, 2.0f * dpi);
        }
        ImGui::SetCursorPos(ImVec2(x + 16 * dpi, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f));
        if (c.visible) ImGui::TextUnformatted(c.name); else ImGui::TextDisabled("%s", c.name);
        ImGui::SetCursorPos(ImVec2(p.x + right - eyeW, p.y));
        if (iconButton("##vis", c.visible ? Icon_eye : Icon_eye_off, false, c.visible ? "Hide" : "Show", h - 10 * dpi)) c.visible = !c.visible;
        ImGui::SetCursorPos(p);
        ImGui::Dummy(ImVec2(1.0f, h));
        ImGui::PopID();
        if (open[i]) for (int k : kids[i]) row(k, depth + 1);
    };
    for (int r : roots) row(r, 0);
}

static void riggingDisplay(App& app) {
    if (beginSection("Display", false)) {
        lCheckbox("Show joints (J)", &app.settings.showJoints);
        lCheckbox("Joints through the mesh", &app.settings.jointsXRay);
        endSection();
    }
}

// The scene put a new node at atNode and a new joint at atJoint (Scene::addJointNode): every node /
// joint index at or after them moved up one, so the rig, sockets, ragdoll and snapshots follow.
void rigNodesInserted(App& app, int atNode, int atJoint) {
    if (atNode < 0) return;
    auto n = [&](int& v) { if (v >= atNode) v++; };
    for (RigControl& c : g_rig.controls) { n(c.joint); n(c.ikUpper); n(c.ikLower); }
    for (RigControlX& x : g_rigX) {
        n(x.segA); n(x.segB); n(x.joint2);
        if (x.kind == 6 && x.sub >= 0) n(x.sub);
        if (x.kind == 7) { int v = (int)x.pad[1]; n(v); x.pad[1] = (float)v; }
    }
    for (RigTwist& t : g_twists) { n(t.node); n(t.start); n(t.end); }
    for (RigRibbon& r : g_ribbons) for (int& j : r.joints) n(j);
    for (RigSpineIK& sp : g_spineIKs) for (int& j : sp.joints) n(j);
    for (Socket& s : g_sockets) n(s.node);
    if (atJoint >= 0) for (RagdollJoint& r : g_rd.joints) if (r.joint >= atJoint) r.joint++;
    g_rd.cache.clear();
    auto insertCol = [&](std::vector<Mat4>& W) {
        if ((int)W.size() < atNode) return;
        const int p = atNode < (int)app.scene.nodeParents.size() ? app.scene.nodeParents[atNode] : -1;
        W.insert(W.begin() + atNode, p >= 0 && p < (int)W.size() ? W[p] : Mat4::identity());
    };
    if (!g_rd.startPose.empty()) insertCol(g_rd.startPose);
    insertCol(app.nodeWorld);
    if (!app.prevNodeWorld.empty()) insertCol(app.prevNodeWorld);
    // snapshots keep a pose per node: the new node takes its parent's
    for (App::Snapshot& s : app.snapshots) {
        if (!s.data || (int)s.data->world.size() < atNode) continue;
        auto d = std::make_shared<App::SnapData>(*s.data);
        insertCol(d->world);
        s.data = d;
    }
    g_bendFrame.clear();
}

// One character's rig goes: its controls (and their keys), twists, ribbons and spine IK.
// The other characters' controls keep working: their indices (and keys) are renumbered.
void rigRemoveOwner(App& app, int owner) {
    const Scene& sc = app.scene;
    const int nC = (int)g_rig.controls.size();
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    std::vector<int> map(nC, -1);
    int kept = 0;
    for (int i = 0; i < nC; i++) if (ctrlOwner(i) != owner) map[i] = kept++;
    auto ownerOfNode = [&](int node) { return sc.nodeOwner(node); };
    // ribbons and spines of that character
    std::vector<int> ribMap(g_ribbons.size(), -1);
    {
        std::vector<RigRibbon> keep;
        for (size_t r = 0; r < g_ribbons.size(); r++) {
            const RigRibbon& rb = g_ribbons[r];
            if (!rb.joints.empty() && ownerOfNode(rb.joints[0]) == owner) continue;
            ribMap[r] = (int)keep.size();
            keep.push_back(rb);
        }
        g_ribbons.swap(keep);
    }
    g_twists.erase(std::remove_if(g_twists.begin(), g_twists.end(), [&](const RigTwist& t) { return ownerOfNode(t.node) == owner; }), g_twists.end());
    g_spineIKs.erase(std::remove_if(g_spineIKs.begin(), g_spineIKs.end(), [&](const RigSpineIK& sp) {
        return (!sp.joints.empty() && ownerOfNode(sp.joints[0]) == owner) || (sp.hips >= 0 && sp.hips < nC && map[sp.hips] < 0); }), g_spineIKs.end());
    if (kept == nC) return;
    auto fix = [&](int& r) { if (r >= 0 && r < nC) r = map[r]; };
    std::vector<RigControl> cs;
    std::vector<RigControlX> xs;
    std::vector<RigLook> ls;
    for (int i = 0; i < nC; i++) {
        if (map[i] < 0) continue;
        RigControl c = g_rig.controls[i];
        RigControlX x = g_rigX[i];
        ls.push_back(i < (int)g_rigLook.size() ? g_rigLook[i] : RigLook());
        fix(c.parent); fix(c.pole);
        for (int& f : x.fk) fix(f);
        for (int& s : x.spaces) if (s >= 0) fix(s);
        if (x.ribbon >= 0) x.ribbon = x.ribbon < (int)ribMap.size() ? ribMap[x.ribbon] : -1;
        cs.push_back(c); xs.push_back(x);
    }
    g_rig.controls.swap(cs);
    g_rigX.swap(xs);
    g_rigLook.swap(ls);
    for (RigRibbon& rb : g_ribbons) for (int& d : rb.drivers) fix(d);
    for (RigSpineIK& sp : g_spineIKs) { fix(sp.hips); fix(sp.mid); fix(sp.chest); }
    // keys "ctrl:<i>.<attr>": renumbered, the removed character's dropped
    std::map<std::string, Curve> moved;
    for (auto it = app.curves.begin(); it != app.curves.end();) {
        std::string o, a; splitChan(it->first, o, a);
        if (o.rfind("ctrl:", 0) == 0) {
            const int i = atoi(o.c_str() + 5);
            if (i >= 0 && i < nC && map[i] >= 0) moved["ctrl:" + std::to_string(map[i]) + "." + a] = std::move(it->second);
            it = app.curves.erase(it);
            continue;
        }
        ++it;
    }
    for (auto& kv : moved) app.curves[kv.first] = std::move(kv.second);
    g_rig.sel = -1;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    rigControlWorlds();
}
