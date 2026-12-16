// Rig Builder: modules, guides, skeleton and control generation, sockets.
#include "StagerApp.h"
#include <cstring>

static const char* kRBModNames[RBModCount] = { "Spine", "Neck / head", "Arm", "Hand", "Leg", "Face", "Chain" };

static RigBuilder g_rb;
static bool g_rbCorrectives = true;    // add _cor joints (elbows, knees, chest, back) to a new skeleton
static bool g_rbKeepWeights = true;    // Rebuild rig keeps painted weights (by joint name)
static int g_rbCtrlStyle = 0;          // controls: 0 the Rig builder's, 1 Quick auto-rig's
static bool g_rbClothCopy = true;      // clothes / hair / eyes copy the body's weights
static bool g_rbRebindFile = false;    // its own skeleton: Rebuild rig rebinds the skin (heat map, clothes copy the body)
static bool g_rbRebindSet = false;     // Rebind skin was set by hand (else: on for a character with no skin yet, off for one that has its own)
static bool g_rbShowNames = false;     // every guide's name beside it in the viewport

// Each character keeps its own guides and modules; the one being worked on lives in g_rb.
static int g_rbOwner = 0;
struct RBCharGuides { std::vector<RBGuide> g; std::vector<RBModule> mods; float height = 1.8f; Vec3 origin; };
static std::map<int, RBCharGuides> g_rbChars;
// Skinned meshes as they were before a build (their file's skin), so Remove rig can put them back
struct RBMeshBackup {
    std::vector<Vertex> vertices; std::vector<uint32_t> indices; std::vector<MeshPart> parts;
    std::vector<int> boneNodes, instanceNodes; std::vector<Mat4> geometryToBone, geometryToNode;
    bool skinned = false, prop = false; Vec3 localMin, localMax;
};
static std::map<int, RBMeshBackup> g_rbBackup;

static void rbStash() { RBCharGuides& c = g_rbChars[g_rbOwner]; c.g = g_rb.g; c.mods = g_rb.mods; c.height = g_rb.height; c.origin = g_rb.origin; }
static void rbLoad(int owner) {
    g_rbOwner = owner;
    auto it = g_rbChars.find(owner);
    if (it != g_rbChars.end()) { g_rb.g = it->second.g; g_rb.mods = it->second.mods; g_rb.height = it->second.height; g_rb.origin = it->second.origin; }
    else { g_rb.g.clear(); g_rb.mods.clear(); g_rb.height = 1.8f; g_rb.origin = Vec3(0, 0, 0); }
    g_rb.drag = g_rb.hover = g_rb.sel = -1;
}

// Is this character on the stage? (0 main: has meshes left; k + 1: added and not removed)
static bool rbCharAlive(const App& app, int owner) {
    const Scene& sc = app.scene;
    if (owner > 0) return owner - 1 < (int)sc.extras.size() && sc.extras[owner - 1].scene && !sc.extras[owner - 1].removed;
    for (const Mesh& m : sc.meshes) if (m.owner == 0 && !m.deleted && !m.prop && m.stage == 0) return true;
    return false;
}
static std::string rbCharName(const App& app, int owner) {
    const Scene& sc = app.scene;
    if (owner > 0 && owner - 1 < (int)sc.extras.size()) return sc.extras[owner - 1].name.empty() ? "Character " + std::to_string(owner + 1) : sc.extras[owner - 1].name;
    return sc.displayName.empty() ? std::string("Main character") : sc.displayName;
}
// Where a character's nodes from its file end (joints after that were built in Stager)
static int rbFileNodeEnd(const Scene& sc, int owner) {
    if (owner <= 0) return sc.fbxNodeCount();
    const Scene::ExtraChar& e = sc.extras[owner - 1];
    return e.nodeOffset + (e.scene ? e.scene->fbxNodeCount() : 0);
}
// A joint's owner, also in an added character's own scene (its animation import skips set-aside joints)
static void rbSetJointOwner(Scene& sc, int j, int owner) {
    if (j < 0 || j >= (int)sc.joints.size()) return;
    sc.joints[j].owner = owner;
    const int k = sc.nodeOwner(sc.joints[j].node);
    if (k > 0) {
        Scene::ExtraChar& e = sc.extras[k - 1];
        const int sj = j - e.jointOffset;
        if (e.scene && sj >= 0 && sj < (int)e.scene->joints.size()) e.scene->joints[sj].owner = owner < 0 ? -1 : 0;
    }
}
// After Scene::addJointNode: everything that holds node / joint indices moves with them
static void rbAfterInsert(App& app) {
    const int at = app.scene.lastInsertedNode, jat = app.scene.lastInsertedJoint;
    if (at < 0) return;
    rigNodesInserted(app, at, jat);
    for (int& j : g_rb.retired) if (j >= jat) j++;
    for (auto& kv : g_rbBackup) {
        for (int& b : kv.second.boneNodes) if (b >= at) b++;
        for (int& n : kv.second.instanceNodes) if (n >= at) n++;
    }
}

static int rbFind(const std::string& n) { for (int i = 0; i < (int)g_rb.g.size(); i++) if (g_rb.g[i].name == n) return i; return -1; }

static std::string rbSide(int side) { return side == 1 ? "_l" : side == 2 ? "_r" : ""; }

// the template (height 1, feet at 0, facing +Z, the character's left at +X)
static void rbAddModuleGuides(int mi) {
    RBModule& m = g_rb.mods[mi];
    const float sx = m.side == 2 ? -1.0f : 1.0f;
    const std::string s = rbSide(m.side);
    auto add = [&](const std::string& name, float x, float y, float z, const std::string& parent, bool face = false) {
        RBGuide g; g.name = name; g.pos = Vec3(x * sx, y, z); g.parent = rbFind(parent); g.side = m.side; g.mod = mi; g.face = face;
        g_rb.g.push_back(g);
        return (int)g_rb.g.size() - 1;
    };
    switch (m.type) {
    case RBSpine:
        add("pelvis", 0, 0.53f, 0.0f, "");
        add("spine_mid", 0, 0.62f, -0.005f, "pelvis");
        add("chest", 0, 0.72f, -0.005f, "spine_mid");
        break;
    case RBNeck:
        add("neck", 0, 0.835f, -0.008f, "chest");
        add("head", 0, 0.875f, 0.0f, "neck");
        add("head_end", 0, 1.0f, 0.0f, "head");
        break;
    case RBArm:
        add("clavicle" + s, 0.015f, 0.815f, 0.02f, "chest");
        add("upperarm" + s, 0.085f, 0.815f, -0.005f, "clavicle" + s);
        add("lowerarm" + s, 0.25f, 0.815f, -0.02f, "upperarm" + s);
        add("hand" + s, 0.415f, 0.815f, -0.005f, "lowerarm" + s);
        break;
    case RBHand: {
        static const char* fn[5] = { "thumb", "index", "middle", "ring", "pinky" };
        static const float P[5][4][3] = {
            { { 0.43f, 0.81f, 0.025f }, { 0.455f, 0.80f, 0.045f }, { 0.475f, 0.795f, 0.06f }, { 0.495f, 0.79f, 0.07f } },
            { { 0.475f, 0.815f, 0.022f }, { 0.505f, 0.815f, 0.024f }, { 0.525f, 0.815f, 0.025f }, { 0.545f, 0.815f, 0.026f } },
            { { 0.478f, 0.815f, 0.007f }, { 0.512f, 0.815f, 0.007f }, { 0.534f, 0.815f, 0.007f }, { 0.556f, 0.815f, 0.007f } },
            { { 0.476f, 0.813f, -0.008f }, { 0.508f, 0.813f, -0.009f }, { 0.528f, 0.813f, -0.01f }, { 0.548f, 0.813f, -0.01f } },
            { { 0.47f, 0.81f, -0.022f }, { 0.495f, 0.81f, -0.024f }, { 0.51f, 0.81f, -0.025f }, { 0.525f, 0.81f, -0.026f } } };
        for (int f = 0; f < 5; f++) {
            if (!m.fingers[f]) continue;
            std::string prev = "hand" + s;
            if (m.metacarpals && f > 0) {
                // the palm bone: from by the wrist out to the knuckle
                const std::string mc = std::string(fn[f]) + "_meta" + s;
                add(mc, 0.415f + (P[f][0][0] - 0.415f) * 0.25f, 0.815f + (P[f][0][1] - 0.815f) * 0.25f, -0.005f + (P[f][0][2] + 0.005f) * 0.25f, prev);
                prev = mc;
            }
            for (int k = 0; k < (f == 0 ? 3 : 4); k++) {   // the thumb ends at its 3rd (no thumb_04 tip)
                std::string nm = std::string(fn[f]) + "_0" + std::to_string(k + 1) + s;
                add(nm, P[f][k][0], P[f][k][1], P[f][k][2], prev);
                prev = nm;
            }
        }
        break;
    }
    case RBLeg:
        add("thigh" + s, 0.055f, 0.50f, 0.0f, "pelvis");
        add("calf" + s, 0.06f, 0.28f, 0.015f, "thigh" + s);
        add("foot" + s, 0.065f, 0.05f, -0.015f, "calf" + s);
        add("ball" + s, 0.065f, 0.012f, 0.06f, "foot" + s);
        add("toe_end" + s, 0.065f, 0.012f, 0.11f, "ball" + s);
        break;
    case RBFace: {
        add("jaw", 0, 0.905f, 0.02f, "head", true);
        add("chin", 0, 0.86f, 0.075f, "jaw", true);
        add("nose", 0, 0.915f, 0.09f, "head", true);
        add("lip_upper_mid", 0, 0.899f, 0.082f, "head", true);
        add("lip_lower_mid", 0, 0.885f, 0.079f, "jaw", true);
        for (int sd = 1; sd <= 2; sd++) {
            const float x = sd == 1 ? 1.0f : -1.0f;
            const std::string q = rbSide(sd);
            auto addS = [&](const std::string& nm, float px, float py, float pz, const std::string& par) {
                RBGuide g; g.name = nm + q; g.pos = Vec3(px * x, py, pz); g.parent = rbFind(par); g.side = sd; g.mod = mi; g.face = true;
                g_rb.g.push_back(g);
            };
            addS("eye", 0.022f, 0.935f, 0.055f, "head");
            addS("lid_upper", 0.022f, 0.943f, 0.068f, "head");
            addS("lid_lower", 0.022f, 0.927f, 0.067f, "head");
            addS("brow_in", 0.01f, 0.955f, 0.075f, "head");
            addS("brow_mid", 0.027f, 0.958f, 0.072f, "head");
            addS("brow_out", 0.043f, 0.952f, 0.058f, "head");
            addS("lip_corner", 0.017f, 0.893f, 0.07f, "head");
            addS("lip_upper", 0.008f, 0.897f, 0.079f, "head");
            addS("lip_lower", 0.008f, 0.887f, 0.077f, "jaw");
            addS("cheek", 0.035f, 0.91f, 0.065f, "head");
        }
        break;
    }
    case RBChain: {
        std::string par = m.parentGuide.empty() ? std::string("pelvis") : m.parentGuide;
        int pg = rbFind(par);
        Vec3 base = pg >= 0 ? g_rb.g[pg].pos : Vec3(0, 0.5f, 0);
        std::string prev = par;
        const std::string nm = m.name.empty() ? std::string("tail") : m.name;
        for (int k = 0; k < std::max(2, m.count); k++) {
            std::string n = nm + "_0" + std::to_string(k + 1);
            RBGuide g; g.name = n; g.pos = base + Vec3(0, -0.02f * (k + 1), -0.06f * (k + 1)); g.parent = rbFind(prev); g.side = 0; g.mod = mi;
            g_rb.g.push_back(g);
            prev = n;
        }
        break;
    }
    }
}

static void rbLinkMirrors() {
    for (RBGuide& g : g_rb.g) g.mirror = -1;
    for (int i = 0; i < (int)g_rb.g.size(); i++) {
        const std::string& n = g_rb.g[i].name;
        if (n.size() < 2) continue;
        std::string other;
        if (n.compare(n.size() - 2, 2, "_l") == 0) other = n.substr(0, n.size() - 2) + "_r";
        else if (n.compare(n.size() - 2, 2, "_r") == 0) other = n.substr(0, n.size() - 2) + "_l";
        if (!other.empty()) g_rb.g[i].mirror = rbFind(other);
    }
}

// Rebuild the guide list from the modules, keeping positions of guides that still exist (by name)
static void rbRegenerate() {
    std::map<std::string, Vec3> keep;
    for (const RBGuide& g : g_rb.g) keep[g.name] = g.pos;
    const float H = g_rb.height;
    std::vector<RBGuide> old = g_rb.g;
    g_rb.g.clear();
    for (int mi = 0; mi < (int)g_rb.mods.size(); mi++) {
        if (!g_rb.mods[mi].on) continue;
        const size_t first = g_rb.g.size();
        rbAddModuleGuides(mi);
        if (g_rb.mods[mi].type != RBChain)
            for (size_t k = first; k < g_rb.g.size(); k++) g_rb.g[k].pos = g_rb.origin + g_rb.g[k].pos * H;
    }
    for (RBGuide& g : g_rb.g) { auto it = keep.find(g.name); if (it != keep.end()) g.pos = it->second; }
    rbLinkMirrors();
}

static void rbDefaultModules() {
    g_rb.mods.clear();
    auto mod = [&](int type, int side) { RBModule m; m.type = type; m.side = side; m.name = kRBModNames[type]; if (type == RBNeck) m.count = 1; if (type == RBArm) m.ikfk = true; g_rb.mods.push_back(m); };
    mod(RBSpine, 0); mod(RBNeck, 0);
    mod(RBArm, 1); mod(RBArm, 2); mod(RBHand, 1); mod(RBHand, 2);
    mod(RBLeg, 1); mod(RBLeg, 2); mod(RBFace, 0);
}

// Fit the template to the character's meshes (like AccuRIG's auto placement)
// The meshes of the character being rigged (not the other characters, props or the set)
static bool rbCharMesh(const Mesh& m, int owner) {
    return !m.deleted && m.stage == 0 && m.owner == owner && (owner > 0 || !m.prop);
}
static void rbMeshPoints(App& app, std::vector<Vec3>& pts) {
    pts.clear();
    std::vector<Vec3> wp;
    bool anyChar = false;
    for (const Mesh& m : app.scene.meshes) if (rbCharMesh(m, g_rbOwner) && m.visible && m.role == 0) anyChar = true;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        if (!rbCharMesh(m, g_rbOwner) || !m.visible || (anyChar && m.role != 0)) continue;
        restPositions(app, mi, wp);
        for (size_t v = 0; v < wp.size(); v += (wp.size() > 60000 ? 3 : 1)) pts.push_back(wp[v]);
    }
}

static void rbFit(App& app) {
    std::vector<Vec3> P;
    rbMeshPoints(app, P);
    if (P.empty()) { app.message = "No mesh to fit the guides to."; return; }
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (const Vec3& p : P) { mn = vmin(mn, p); mx = vmax(mx, p); }
    const float H = std::max(0.1f, mx.y - mn.y);
    g_rb.height = H;
    // the middle of the body (x): the centre line through the hips, the belly and the head (the median of
    // their slices, so a hand or a prop on one side doesn't pull it over); its depth from the torso
    float cx = 0, cz = 0; int nc = 0;
    for (const Vec3& p : P) if (std::fabs(p.y - (mn.y + 0.6f * H)) < 0.05f * H) { cx += p.x; cz += p.z; nc++; }
    if (nc) { cx /= nc; cz /= nc; } else { cx = (mn.x + mx.x) * 0.5f; cz = (mn.z + mx.z) * 0.5f; }
    {
        std::vector<float> mids;
        for (float hy : { 0.50f, 0.60f, 0.70f, 0.92f, 0.97f }) {
            float lo = 1e30f, hi = -1e30f;
            for (const Vec3& p : P) if (std::fabs(p.y - (mn.y + hy * H)) < 0.02f * H) { lo = std::min(lo, p.x); hi = std::max(hi, p.x); }
            if (hi > lo) mids.push_back((lo + hi) * 0.5f);
        }
        mids.push_back((mn.x + mx.x) * 0.5f);
        std::sort(mids.begin(), mids.end());
        cx = mids[mids.size() / 2];
        // standing on the world's centre line (modelled at x = 0): exactly on it
        if (std::fabs(cx) < 0.02f * H) cx = 0.0f;
    }
    g_rb.origin = Vec3(cx, mn.y, cz);
    // the arm: from the shoulder to the farthest fingertip on the left (+X) - works for T- and A-poses
    Vec3 tip(cx + 0.556f * H, mn.y + 0.815f * H, cz);
    {
        float best = -1e30f;
        for (const Vec3& p : P) if (p.y > mn.y + 0.40f * H && p.x - cx > best) { best = p.x - cx; tip = p; }
    }
    // landmarks from the mesh's front silhouette (like Mixamo / AccuRIG): the crotch, the legs' centres,
    // the shoulders (torso edge and the top of the arm beside it) and the neck's narrowest point. Each falls
    // back to the template's proportions when the mesh doesn't show it clearly.
    auto slice = [&](float y, float band, float x0, float x1, float& lo, float& hi) {
        lo = 1e30f; hi = -1e30f; int n = 0;
        for (const Vec3& p : P) if (std::fabs(p.y - y) < band && p.x >= x0 && p.x <= x1) { lo = std::min(lo, p.x); hi = std::max(hi, p.x); n++; }
        return n;
    };
    float crotchY = -1;
    for (float f = 0.30f; f < 0.62f; f += 0.004f) {
        float lo, hi;
        if (slice(mn.y + f * H, 0.004f * H, cx - 0.012f * H, cx + 0.012f * H, lo, hi) > 0) { crotchY = mn.y + f * H; break; }
    }
    float thighY = mn.y + 0.50f * H, legX = cx + 0.055f * H;
    if (crotchY > mn.y + 0.38f * H && crotchY < mn.y + 0.58f * H) {
        thighY = crotchY + 0.03f * H;
        float lo, hi;
        if (slice(crotchY - 0.04f * H, 0.006f * H, cx + 0.004f * H, cx + 0.16f * H, lo, hi) > 3) {
            // the left leg alone: stop at the first gap (a hand by the hip would widen it)
            std::vector<float> xs;
            for (const Vec3& p : P) if (std::fabs(p.y - (crotchY - 0.04f * H)) < 0.006f * H && p.x > cx + 0.004f * H && p.x < cx + 0.16f * H) xs.push_back(p.x);
            std::sort(xs.begin(), xs.end());
            float e = xs.empty() ? hi : xs[0];
            for (size_t k = 1; k < xs.size(); k++) { if (xs[k] - xs[k - 1] > 0.012f * H) break; e = xs[k]; }
            const float c = (xs.empty() ? lo : xs[0]) * 0.5f + e * 0.5f;
            if (c > cx + 0.02f * H && c < cx + 0.12f * H) legX = c;
        }
    }
    // torso edge at the chest (stop at the first gap: an A-pose arm hangs beside it)
    float torsoEdge = cx + 0.12f * H;
    {
        std::vector<float> xs;
        const float y = mn.y + 0.72f * H;
        for (const Vec3& p : P) if (std::fabs(p.y - y) < 0.006f * H && p.x > cx && p.x < cx + 0.3f * H) xs.push_back(p.x);
        std::sort(xs.begin(), xs.end());
        if (!xs.empty()) { float e = xs[0]; for (size_t k = 1; k < xs.size(); k++) { if (xs[k] - xs[k - 1] > 0.012f * H) break; e = xs[k]; } if (e > cx + 0.06f * H && e < cx + 0.22f * H) torsoEdge = e; }
    }
    float shoulderY = mn.y + 0.815f * H, shoulderX = cx + 0.085f * H;
    {
        shoulderX = cx + (torsoEdge - cx) * 0.78f;
        // the top of the shoulder just outside the joint, then down by about half the arm's thickness
        float top = -1e30f;
        for (const Vec3& p : P) if (std::fabs(p.x - (torsoEdge + 0.01f * H)) < 0.008f * H && p.y > mn.y + 0.66f * H && p.y < mn.y + 0.92f * H) top = std::max(top, p.y);
        if (top > mn.y + 0.72f * H && top < mn.y + 0.9f * H) shoulderY = top - 0.035f * H;
    }
    // the neck: the narrowest slice between the shoulders and the head
    float neckY = mn.y + 0.855f * H;
    {
        float best = 1e30f;
        for (float y = shoulderY + 0.02f * H; y < mx.y - 0.09f * H; y += 0.004f * H) {
            float lo, hi;
            if (slice(y, 0.004f * H, cx - 0.12f * H, cx + 0.12f * H, lo, hi) < 3) continue;
            if (hi - lo < best) { best = hi - lo; neckY = y; }
        }
        neckY = std::clamp(neckY, shoulderY + 0.02f * H, mx.y - 0.09f * H);
    }
    // the template's heights onto the measured ones (piecewise: ground, hips, shoulders, neck, top of the head)
    auto mapY = [&](float ty) {
        const float A[5] = { 0.0f, 0.50f, 0.815f, 0.855f, 1.0f };
        const float Bm[5] = { mn.y, thighY, shoulderY, neckY, mx.y };
        if (ty <= A[0]) return mn.y + ty * H;
        for (int k = 0; k < 4; k++) if (ty <= A[k + 1]) { const float u = (ty - A[k]) / (A[k + 1] - A[k]); return Bm[k] + (Bm[k + 1] - Bm[k]) * u; }
        return mx.y + (ty - 1.0f) * H;
    };
    const Vec3 shoulder(shoulderX, shoulderY, cz);
    const Vec3 armDir = tip - shoulder;
    const float armLen = std::max(0.05f * H, length(armDir));
    // start from the template
    std::vector<RBGuide> tmpl;
    {
        std::vector<RBGuide> keepG = g_rb.g;
        g_rb.g.clear();
        for (int mi = 0; mi < (int)g_rb.mods.size(); mi++) if (g_rb.mods[mi].on) rbAddModuleGuides(mi);
        tmpl = g_rb.g;
        g_rb.g = keepG;
    }
    for (RBGuide& g : tmpl) {
        const int type = g.mod >= 0 ? g_rb.mods[g.mod].type : RBSpine;
        const bool arm = (type == RBArm || type == RBHand) && std::fabs(g.pos.x) > 0.05f;
        if (arm && g.side != 2) {
            const float t = (std::fabs(g.pos.x) - 0.085f) / (0.556f - 0.085f);
            Vec3 along = shoulder + armDir * t;
            // the template's small offsets (finger spread, thumb) turned with the arm
            Vec3 dir = normalize(armDir);
            Vec3 upv = normalize(cross(Vec3(0, 0, 1), dir)); if (upv.y < 0) upv = upv * -1.0f;
            const float k = armLen / (0.471f * H);
            g.pos = along + upv * ((g.pos.y - 0.815f) * H * k) + Vec3(0, 0, g.pos.z * H * k);
        } else if (type == RBLeg && g.side != 2) {
            // the leg: its centre measured below the crotch, the template's offsets kept; heights scaled to the hip
            const float ky = g.pos.y < 0.06f ? mn.y + g.pos.y * H : mapY(g.pos.y);
            g.pos = Vec3(legX + (g.pos.x - 0.055f) * H, ky, cz + g.pos.z * H);
        } else if (g.name.rfind("clavicle", 0) == 0) {
            g.pos = Vec3(cx + g.pos.x * H, shoulderY, cz + g.pos.z * H);
        } else g.pos = Vec3(cx + g.pos.x * H, mapY(g.pos.y), cz + g.pos.z * H);
    }
    // fingers: found in the mesh (left hand; the right is mirrored from it). The hand is cut across by planes
    // square to the arm, through the mesh's triangles: the outlines in each cut are the fingers (front-most =
    // index). Each finger is followed out to its tip and back to where it joins the next (the webbing); the
    // knuckle sits behind that, the joints along it in a real hand's proportions, centred in its thickness.
    // The thumb is the piece in front of the index nearer the wrist. What it can't see keeps the template's place.
    {
        auto G = [&](const std::string& n) -> RBGuide* { for (RBGuide& g : tmpl) if (g.name == n) return &g; return nullptr; };
        RBGuide* hg = G("hand_l");
        int handMod = -1;
        for (int mi = 0; mi < (int)g_rb.mods.size(); mi++) if (g_rb.mods[mi].type == RBHand && g_rb.mods[mi].side != 2 && g_rb.mods[mi].on) handMod = mi;
        if (hg && handMod >= 0) {
            const Vec3 W = hg->pos;
            Vec3 D = tip - W;
            const float L = length(D);
            if (L > 0.04f * H && L < 0.2f * H) {
                D = normalize(D);
                Vec3 S = Vec3(0, 0, 1) - D * D.z; S = length(S) > 1e-4f ? normalize(S) : Vec3(0, 0, 1);   // toward the front (the thumb side)
                const Vec3 U = cross(D, S);
                // the hand's triangles, in hand space (a along the arm, s to the front, u through the palm)
                struct T3 { float a[3], s[3], u[3]; };
                std::vector<T3> tris;
                {
                    std::vector<Vec3> wp;
                    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
                        const Mesh& m = app.scene.meshes[mi];
                        if (!rbCharMesh(m, g_rbOwner) || !m.visible || m.role != 0) continue;
                        restPositions(app, mi, wp);
                        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                            T3 tr; bool closeBy = false, inside = true;
                            for (int k = 0; k < 3; k++) {
                                const uint32_t vi = m.indices[t + k];
                                if (vi >= wp.size()) { inside = false; break; }
                                const Vec3 q = wp[vi] - W;
                                tr.a[k] = dot(q, D); tr.s[k] = dot(q, S); tr.u[k] = dot(q, U);
                                if (tr.a[k] > -0.05f * L && tr.a[k] < 1.1f * L && std::fabs(tr.s[k]) < 0.8f * L && std::fabs(tr.u[k]) < 0.5f * L) closeBy = true;
                            }
                            if (inside && closeBy) tris.push_back(tr);
                        }
                    }
                }
                struct Cl { float s0, s1, u0, u1; float sm() const { return (s0 + s1) * 0.5f; } float um() const { return (u0 + u1) * 0.5f; } };
                auto cut = [&](float a0, std::vector<Cl>& out) {
                    out.clear();
                    std::vector<Cl> segs;
                    for (const T3& t : tris) {
                        float ps[2], pu[2]; int n = 0;
                        for (int i = 0; i < 3 && n < 2; i++) {
                            const int j = (i + 1) % 3;
                            const float di = t.a[i] - a0, dj = t.a[j] - a0;
                            if ((di < 0) != (dj < 0)) { const float f = di / (di - dj); ps[n] = t.s[i] + (t.s[j] - t.s[i]) * f; pu[n] = t.u[i] + (t.u[j] - t.u[i]) * f; n++; }
                        }
                        if (n == 2) segs.push_back({ std::min(ps[0], ps[1]), std::max(ps[0], ps[1]), std::min(pu[0], pu[1]), std::max(pu[0], pu[1]) });
                    }
                    std::sort(segs.begin(), segs.end(), [](const Cl& x, const Cl& y) { return x.s0 < y.s0; });
                    for (const Cl& c : segs) {
                        if (out.empty() || c.s0 > out.back().s1 + L * 0.002f) out.push_back(c);
                        else { Cl& o = out.back(); o.s1 = std::max(o.s1, c.s1); o.u0 = std::min(o.u0, c.u0); o.u1 = std::max(o.u1, c.u1); }
                    }
                    out.erase(std::remove_if(out.begin(), out.end(), [&](const Cl& c) { return c.s1 - c.s0 < L * 0.02f; }), out.end());
                    std::sort(out.begin(), out.end(), [](const Cl& x, const Cl& y) { return x.sm() > y.sm(); });   // front (index) first
                };
                std::vector<int> want;   // the fingers this hand has (1 index .. 4 pinky)
                for (int f = 1; f <= 4; f++) if (g_rb.mods[handMod].fingers[f]) want.push_back(f);
                const int nf = (int)want.size();
                float aStar = -1; std::vector<Cl> cs;
                for (float fr = 0.45f; fr <= 0.95f && nf > 0; fr += 0.01f) {
                    std::vector<Cl> c; cut(L * fr, c);
                    if ((int)c.size() == nf) { aStar = L * fr; cs = c; break; }
                    if ((int)c.size() == nf + 1 && c[0].s0 - c[1].s1 > L * 0.03f) { c.erase(c.begin()); aStar = L * fr; cs = c; break; }   // the thumb's in this cut too
                }
                static const char* fnames[5] = { "thumb", "index", "middle", "ring", "pinky" };
                const float step = L * 0.01f;
                auto nearest = [&](const std::vector<Cl>& c, float s, float halfW) -> const Cl* {
                    const Cl* best = nullptr; float bd = halfW * 1.5f;
                    for (const Cl& q : c) { const float d = std::fabs(q.sm() - s); if (d < bd) { bd = d; best = &q; } }
                    return best;
                };
                if (aStar > 0) {
                    for (int k = 0; k < nf; k++) {
                        const float halfW = std::max((cs[k].s1 - cs[k].s0) * 0.5f, L * 0.02f);
                        // out to the tip, keeping each cut's centre (the finger may bend a little)
                        std::vector<std::pair<float, Cl>> track;
                        float sPrev = cs[k].sm(), aTip = aStar;
                        for (float a = aStar; a < L * 1.12f; a += step) {
                            std::vector<Cl> c; cut(a, c);
                            const Cl* q = nearest(c, sPrev, halfW);
                            if (!q) break;
                            track.push_back({ a, *q }); sPrev = q->sm(); aTip = a;
                        }
                        // back toward the palm while it's still its own piece: the webbing
                        float aWeb = aStar;
                        for (float a = aStar - step; a > L * 0.25f; a -= step) {
                            std::vector<Cl> c; cut(a, c);
                            const Cl* q = nearest(c, cs[k].sm(), halfW);
                            if (!q || q->s1 - q->s0 > halfW * 2.0f * 1.6f) break;
                            aWeb = a; track.insert(track.begin(), { a, *q });
                        }
                        const float Lf = std::max(aTip - aWeb, L * 0.12f) * 1.25f;   // knuckle to tip (the webbing hides a quarter)
                        const float aK = aTip - Lf;
                        auto at = [&](float a) {
                            Cl r = track.empty() ? cs[k] : track.front().second;
                            for (const auto& t : track) if (t.first <= a) r = t.second;
                            float s = r.sm(), u = r.um();
                            if (a < aWeb) {
                                // in the palm: centred in the palm's thickness on this finger's line
                                std::vector<Cl> c; cut(a, c);
                                for (const Cl& q : c) if (s >= q.s0 - L * 0.01f && s <= q.s1 + L * 0.01f) {
                                    // the palm's cut is one wide piece: its thickness where this finger's line crosses it
                                    float ulo = 1e30f, uhi = -1e30f;
                                    for (const T3& t : tris) {
                                        float pu[2], psx[2]; int n = 0;
                                        for (int i = 0; i < 3 && n < 2; i++) { const int j = (i + 1) % 3; const float di = t.a[i] - a, dj = t.a[j] - a; if ((di < 0) != (dj < 0)) { const float f = di / (di - dj); psx[n] = t.s[i] + (t.s[j] - t.s[i]) * f; pu[n] = t.u[i] + (t.u[j] - t.u[i]) * f; n++; } }
                                        if (n == 2 && std::min(psx[0], psx[1]) <= s + L * 0.01f && std::max(psx[0], psx[1]) >= s - L * 0.01f) { ulo = std::min({ ulo, pu[0], pu[1] }); uhi = std::max({ uhi, pu[0], pu[1] }); }
                                    }
                                    if (uhi > ulo) u = (ulo + uhi) * 0.5f;
                                    break;
                                }
                            }
                            return W + D * a + S * s + U * u;
                        };
                        const float fr4[4] = { 0.0f, 0.45f, 0.72f, 0.96f };
                        const std::string nm = fnames[want[k]];
                        for (int j = 0; j < 4; j++) if (RBGuide* g = G(nm + "_0" + std::to_string(j + 1) + "_l")) g->pos = at(aK + Lf * fr4[j]);
                        if (RBGuide* mg = G(nm + "_meta_l")) { const RBGuide* hg = G("hand_l"); const RBGuide* k1 = G(nm + "_01_l"); if (hg && k1) mg->pos = hg->pos + (k1->pos - hg->pos) * 0.25f; }
                    }
                    // the thumb: a piece in front of the index, nearer the wrist; followed to its tip
                    if (g_rb.mods[handMod].fingers[0]) {
                        const float indexFront = cs[0].s1;
                        float aT = -1; Cl tipC{};
                        for (float a = std::min(aStar, L * 0.8f); a > L * 0.15f; a -= step) {
                            std::vector<Cl> c; cut(a, c);
                            if (c.size() >= 2 && c[0].s0 > indexFront + L * 0.005f) { aT = a; tipC = c[0]; break; }
                        }
                        if (aT > 0) {
                            // the farthest cut it's still apart in (its tip end)
                            for (float a = aT + step; a < L; a += step) {
                                std::vector<Cl> c; cut(a, c);
                                if (c.empty() || c[0].s0 <= indexFront + L * 0.005f) break;
                                aT = a; tipC = c[0];
                            }
                            std::vector<Cl> c0; cut(L * 0.1f, c0);
                            float palmFront = L * 0.15f, palmU = 0;
                            if (!c0.empty()) { palmFront = c0[0].s1; palmU = c0[0].um(); }
                            const Vec3 base = W + D * (L * 0.1f) + S * (palmFront * 0.55f) + U * palmU;
                            const Vec3 tp = W + D * aT + S * tipC.sm() + U * tipC.um();
                            const float fr3[3] = { 0.0f, 0.45f, 0.78f };
                            for (int j = 0; j < 3; j++) if (RBGuide* g = G(std::string("thumb_0") + std::to_string(j + 1) + "_l")) g->pos = base + (tp - base) * fr3[j];
                        }
                    }
                } else showToast(app, "Couldn't tell the fingers apart on this mesh - the finger guides keep their usual places");
            }
        }
    }
    // centre each guide in the body around it (depth; and height for arms, width for legs)
    auto centre = [&](RBGuide& g, int type) {
        const float r = 0.035f * H;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        int n = 0;
        for (const Vec3& p : P) {
            bool in;
            if (type == RBArm || type == RBHand) in = std::fabs(p.x - g.pos.x) < r * 0.4f && std::fabs(p.y - g.pos.y) < r * 2.5f && std::fabs(p.z - g.pos.z) < r * 2.5f;
            else if (type == RBLeg) in = std::fabs(p.y - g.pos.y) < r * 0.4f && std::fabs(p.x - g.pos.x) < r * 1.5f && std::fabs(p.z - g.pos.z) < r * 3.0f;
            else in = std::fabs(p.y - g.pos.y) < r * 0.4f && std::fabs(p.x - g.pos.x) < r * 2.0f;
            if (!in) continue;
            const float v[3] = { p.x, p.y, p.z };
            for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], v[k]); hi[k] = std::max(hi[k], v[k]); }
            n++;
        }
        if (n < 3) return;
        g.pos.z = (lo[2] + hi[2]) * 0.5f;
        if (type == RBArm || type == RBHand) g.pos.y = (lo[1] + hi[1]) * 0.5f;
        if (type == RBLeg && g.name.rfind("ball", 0) != 0 && g.name.rfind("toe", 0) != 0) g.pos.x = (lo[0] + hi[0]) * 0.5f;
    };
    // face points sit just inside the front of the face
    auto front = [&](RBGuide& g, float inset) {
        const float r = 0.012f * H;
        float best = -1e30f;
        for (const Vec3& p : P) if (std::fabs(p.x - g.pos.x) < r && std::fabs(p.y - g.pos.y) < r) best = std::max(best, p.z);
        if (best > -1e29f) g.pos.z = best - inset * H;
    };
    for (RBGuide& g : tmpl) {
        const int type = g.mod >= 0 ? g_rb.mods[g.mod].type : RBSpine;
        if (type == RBFace) {
            const std::string& n = g.name;
            if (n.rfind("eye", 0) == 0) front(g, 0.012f);
            else if (n.rfind("jaw", 0) == 0) { RBGuide t = g; centre(t, RBSpine); g.pos.z = t.pos.z; }
            else if (n.rfind("chin", 0) == 0) front(g, 0.008f);
            else front(g, n.rfind("lid", 0) == 0 ? 0.003f : 0.002f);
        } else if (type != RBChain && type != RBHand && g.name.rfind("toe", 0) != 0 && g.name.rfind("ball", 0) != 0 && g.name != "head_end") centre(g, type);
    }
    // left / right: make the sides exact mirrors of the left
    g_rb.g = tmpl;
    rbLinkMirrors();
    for (RBGuide& g : g_rb.g) if (g.side == 2 && g.mirror >= 0) { const Vec3& o = g_rb.g[g.mirror].pos; g.pos = Vec3(2 * cx - o.x, o.y, o.z); }
    app.message.clear();
    showToast(app, "Guides fitted - drag them into place (front / side views)");
}

// Editing guides in the viewport
static bool rbProj(App& app, const CameraView& cam, ImVec2 origin, const Vec3& p, ImVec2& out) {
    Mat4 vp = cam.proj * cam.view;
    float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
    float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
    float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
    if (w <= 1e-6f) return false;
    out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    return true;
}

static void rbRay(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mp, Vec3& ro, Vec3& rd) {
    Mat4 inv = inverse(cam.proj * cam.view);
    float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
    auto un = [&](float z) {
        float v[4] = { nx, ny, z, 1 }, r[4];
        for (int i = 0; i < 4; i++) r[i] = inv.m[i][0] * v[0] + inv.m[i][1] * v[1] + inv.m[i][2] * v[2] + inv.m[i][3] * v[3];
        return Vec3(r[0] / r[3], r[1] / r[3], r[2] / r[3]);
    };
    Vec3 a = un(0.0f), b = un(1.0f);
    ro = a; rd = normalize(b - a);
}

bool guideViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (!g_rb.editing || !g_rb.show || g_rb.g.empty()) return false;
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    std::vector<ImVec2> sp(g_rb.g.size());
    std::vector<char> ok(g_rb.g.size(), 0);
    for (size_t i = 0; i < g_rb.g.size(); i++) ok[i] = rbProj(app, cam, origin, g_rb.g[i].pos, sp[i]);
    // bones between guides
    for (size_t i = 0; i < g_rb.g.size(); i++) {
        int p = g_rb.g[i].parent;
        if (p < 0 || !ok[i] || !ok[p]) continue;
        dl->AddLine(sp[p], sp[i], IM_COL32(0, 0, 0, 150), 3.5f * dpi);
        dl->AddLine(sp[p], sp[i], IM_COL32(235, 235, 240, 200), 1.6f * dpi);
    }
    // the centre line the spine and head stay on (Symmetry), dashed
    if (g_rb.symmetry) {
        const int pg = rbFind("pelvis");
        const float z = pg >= 0 ? g_rb.g[pg].pos.z : g_rb.origin.z;
        ImVec2 a, b;
        if (rbProj(app, cam, origin, Vec3(g_rb.origin.x, g_rb.origin.y, z), a) && rbProj(app, cam, origin, Vec3(g_rb.origin.x, g_rb.origin.y + g_rb.height * 1.05f, z), b)) {
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            const int dashes = std::max(1, (int)(len / (8.0f * dpi)));
            for (int k = 0; k < dashes; k += 2) {
                const float t0 = (float)k / dashes, t1 = std::min(1.0f, (float)(k + 1) / dashes);
                dl->AddLine(ImVec2(a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0), ImVec2(a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1), IM_COL32(255, 220, 20, 110), 1.0f * dpi);
            }
        }
    }
    const ImVec2 mp = io.MousePos;
    // the character's centre line: left / right mirror across it, and with Symmetry the spine, neck,
    // head and face-centre guides stay on it (only up / down and forward / back)
    const float mirX2 = 2.0f * g_rb.origin.x;
    auto lockCentre = [&](RBGuide& gg) {
        if (!g_rb.symmetry || gg.side != 0) return;
        if (gg.mod >= 0 && gg.mod < (int)g_rb.mods.size() && g_rb.mods[gg.mod].type == RBChain) return;
        gg.pos.x = g_rb.origin.x;
    };
    // move a guide (and its mirror; Shift: with everything below it) to np
    auto moveGuide = [&](int gi, const Vec3& np, bool withChildren) {
        RBGuide& g = g_rb.g[gi];
        if (withChildren) {
            Vec3 d = np - g.pos;
            std::vector<char> under(g_rb.g.size(), 0); under[gi] = 1;
            for (int pass = 0; pass < 8; pass++) for (size_t k = 0; k < g_rb.g.size(); k++) if (g_rb.g[k].parent >= 0 && under[g_rb.g[k].parent]) under[k] = 1;
            for (size_t k = 0; k < g_rb.g.size(); k++) if (under[k]) {
                g_rb.g[k].pos = g_rb.g[k].pos + d;
                lockCentre(g_rb.g[k]);
                int m = g_rb.g[k].mirror;
                if (g_rb.symmetry && m >= 0 && !under[m]) g_rb.g[m].pos = Vec3(mirX2 - g_rb.g[k].pos.x, g_rb.g[k].pos.y, g_rb.g[k].pos.z);
            }
        } else {
            g.pos = np;
            lockCentre(g);
            if (g_rb.symmetry && g.mirror >= 0) g_rb.g[g.mirror].pos = Vec3(mirX2 - g.pos.x, g.pos.y, g.pos.z);
        }
    };
    if (g_rb.sel >= (int)g_rb.g.size()) g_rb.sel = -1;
    // the move gizmo on the selected guide (W; like any other object)
    if (g_rb.sel >= 0 && g_rb.drag < 0 && app.gizmoOp != 3) {
        float view[16], pr[16], m16[16];
        Mat4 m = Mat4::identity();
        // its axes follow the joint it makes (Object / local): Y down the bone (to its child, else on from its
        // parent), Z to the front (world Z as the second axis), X across - easy to slide it along the limb
        if (app.gizmoLocal) {
            const RBGuide& sg = g_rb.g[g_rb.sel];
            int child = -1;
            for (size_t k = 0; k < g_rb.g.size(); k++) if (g_rb.g[k].parent == g_rb.sel && !g_rb.g[k].face) { child = (int)k; if (g_rb.g[k].mod == sg.mod) break; }
            Vec3 y = child >= 0 ? g_rb.g[child].pos - sg.pos : sg.parent >= 0 ? sg.pos - g_rb.g[sg.parent].pos : Vec3(0, 1, 0);
            y = length(y) > 1e-6f ? normalize(y) : Vec3(0, 1, 0);
            Vec3 fz = Vec3(0, 0, 1);
            if (std::fabs(dot(fz, y)) > 0.95f) fz = Vec3(0, 1, 0);
            Vec3 x = normalize(cross(y, fz));
            Vec3 z = cross(x, y);
            m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z;
            m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z;
            m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
        }
        m.m[0][3] = g_rb.g[g_rb.sel].pos.x; m.m[1][3] = g_rb.g[g_rb.sel].pos.y; m.m[2][3] = g_rb.g[g_rb.sel].pos.z;
        toGL(cam.view, view); toGL(cam.proj, pr); toGL(m, m16);
        ImGuizmo::PushID(4343);
        if (ImGuizmo::Manipulate(view, pr, ImGuizmo::TRANSLATE, app.gizmoLocal ? ImGuizmo::LOCAL : ImGuizmo::WORLD, m16)) {
            Mat4 nm = fromGL(m16);
            moveGuide(g_rb.sel, Vec3(nm.m[0][3], nm.m[1][3], nm.m[2][3]), io.KeyShift);
        }
        const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
        g_overlayGizmoBusy |= busy;
        ImGuizmo::PopID();
        if (busy) return true;
    }
    // hover
    if (g_rb.drag < 0) {
        g_rb.hover = -1;
        float best = 1e30f;
        for (size_t i = 0; i < g_rb.g.size(); i++) {
            if (!ok[i]) continue;
            const float r = (g_rb.g[i].face ? 5.0f : 8.0f) * dpi * g_rb.guideSize + 3.0f * dpi;
            float d = std::hypot(sp[i].x - mp.x, sp[i].y - mp.y);
            if (d < r && d < best) { best = d; g_rb.hover = (int)i; }
        }
    }
    for (size_t i = 0; i < g_rb.g.size(); i++) {
        if (!ok[i]) continue;
        const RBGuide& g = g_rb.g[i];
        const float r = (g.face ? 5.0f : 8.0f) * dpi * g_rb.guideSize;
        ImU32 col = g.side == 1 ? IM_COL32(40, 120, 255, 255) : g.side == 2 ? IM_COL32(255, 45, 40, 255) : IM_COL32(255, 220, 20, 255);
        const bool hot = (int)i == g_rb.hover || (int)i == g_rb.drag;
        dl->AddCircleFilled(sp[i], r, (col & 0x00FFFFFF) | 0x50000000);
        dl->AddCircle(sp[i], r, IM_COL32(0, 0, 0, 200), 0, 4.0f * dpi);
        dl->AddCircle(sp[i], r, hot ? IM_COL32(255, 255, 255, 255) : col, 0, 2.2f * dpi);
        dl->AddCircleFilled(sp[i], 1.8f * dpi, IM_COL32(255, 255, 255, 230));
        if (g_rbShowNames) {
            // the guide's name beside it (shadowed so it reads on any background)
            const char* nm = g.name.c_str();
            const ImVec2 tp(sp[i].x + r + 3 * dpi, sp[i].y - ImGui::GetFontSize() * 0.5f);
            dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 200), nm);
            dl->AddText(tp, hot ? IM_COL32(255, 255, 255, 255) : IM_COL32(225, 225, 225, 230), nm);
        }
    }
    if (g_rb.hover >= 0 && hovered && g_rb.drag < 0 && !g_rbShowNames) ImGui::SetTooltip("%s", g_rb.g[g_rb.hover].name.c_str());
    // drag: in the plane facing the camera through the guide
    if (hovered && g_rb.hover < 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_rb.sel = -1;
    if (hovered && g_rb.hover >= 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_rb.drag = g_rb.hover;
        g_rb.sel = g_rb.hover;
        if (app.gizmoOp == 3 || app.gizmoOp != 0) app.gizmoOp = 0;
        Vec3 ro, rd; rbRay(app, cam, origin, mp, ro, rd);
        Vec3 fwd = Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]);
        g_rb.dragPlaneN = normalize(fwd);
        const Vec3& P = g_rb.g[g_rb.drag].pos;
        const float den = dot(rd, g_rb.dragPlaneN);
        Vec3 hit = std::fabs(den) > 1e-6f ? ro + rd * (dot(P - ro, g_rb.dragPlaneN) / den) : P;
        g_rb.dragOff = P - hit;
    }
    if (g_rb.drag >= 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            Vec3 ro, rd; rbRay(app, cam, origin, mp, ro, rd);
            RBGuide& g = g_rb.g[g_rb.drag];
            float den = dot(rd, g_rb.dragPlaneN);
            if (std::fabs(den) > 1e-6f) {
                Vec3 hit = ro + rd * (dot(g.pos - ro, g_rb.dragPlaneN) / den);
                moveGuide(g_rb.drag, hit + g_rb.dragOff, io.KeyShift);
            }
        } else g_rb.drag = -1;
        return true;
    }
    return g_rb.hover >= 0 && hovered;
}

// Fit to mesh once the guides are placed: each guide slides only across its bone (not along it) to the middle
// of the mesh around it - rays out in 8 directions square to the bone, nearest surface each way, halfway between
// opposite hits. Guides whose surroundings aren't a closed ring (nothing found one way) stay put.
static void rbCentreInMesh(App& app) {
    std::vector<Vec3> P;
    rbMeshPoints(app, P);
    if (P.empty()) { app.message = "No mesh to centre the guides in."; return; }
    const float H = std::max(0.1f, g_rb.height);
    const float slab = 0.012f * H, reach = 0.16f * H, maxMove = 0.05f * H;
    int moved = 0;
    std::vector<Vec3> newPos(g_rb.g.size());
    for (size_t i = 0; i < g_rb.g.size(); i++) {
        RBGuide& g = g_rb.g[i];
        newPos[i] = g.pos;
        if (g.face || (g_rb.symmetry && g.side == 2 && g.mirror >= 0)) continue;
        int child = -1;
        for (size_t k = 0; k < g_rb.g.size(); k++) if (g_rb.g[k].parent == (int)i && !g_rb.g[k].face) { child = (int)k; if (g_rb.g[k].mod == g.mod) break; }
        Vec3 d = child >= 0 ? g_rb.g[child].pos - g.pos : g.parent >= 0 ? g.pos - g_rb.g[g.parent].pos : Vec3(0, 1, 0);
        if (length(d) < 1e-6f) continue;
        d = normalize(d);
        Vec3 a = std::fabs(d.y) < 0.9f ? normalize(cross(d, Vec3(0, 1, 0))) : normalize(cross(d, Vec3(1, 0, 0)));
        Vec3 b = cross(d, a);
        // nearest surface point in each of 8 directions around the bone
        float hit[8]; for (float& h : hit) h = 1e30f;
        for (const Vec3& p : P) {
            const Vec3 r = p - g.pos;
            const float along = dot(r, d);
            if (std::fabs(along) > slab) continue;
            const Vec3 q = r - d * along;
            const float dist = length(q);
            if (dist < 1e-5f || dist > reach) continue;
            float ang = std::atan2(dot(q, b), dot(q, a));
            if (ang < 0) ang += 2 * kPi;
            const int sec = (int)std::floor(ang / (2 * kPi) * 8.0f + 0.5f) % 8;
            hit[sec] = std::min(hit[sec], dist);
        }
        Vec3 off(0, 0, 0); int pairs = 0;
        for (int k = 0; k < 4; k++) {
            if (hit[k] > reach || hit[k + 4] > reach) continue;
            const float ang = k * 2 * kPi / 8.0f;
            const Vec3 u = a * std::cos(ang) + b * std::sin(ang);
            off = off + u * ((hit[k] - hit[k + 4]) * 0.5f);
            pairs++;
        }
        if (pairs < 2) continue;
        off = off * (2.0f / pairs);   // each pair gives the centre along its own line; n pairs evenly round add up to n/2 of it
        if (length(off) > maxMove) off = normalize(off) * maxMove;
        Vec3 np = g.pos + off;
        if (g.side == 0 && !(g.mod >= 0 && g.mod < (int)g_rb.mods.size() && g_rb.mods[g.mod].type == RBChain) && g_rb.symmetry) np.x = g_rb.origin.x;
        if (length(np - g.pos) > 1e-5f) moved++;
        newPos[i] = np;
    }
    for (size_t i = 0; i < g_rb.g.size(); i++) g_rb.g[i].pos = newPos[i];
    if (g_rb.symmetry) for (RBGuide& gg : g_rb.g) if (gg.side == 2 && gg.mirror >= 0) { const Vec3& o = g_rb.g[gg.mirror].pos; gg.pos = Vec3(2 * g_rb.origin.x - o.x, o.y, o.z); }
    app.message = std::to_string(moved) + " guides centred in the mesh (Shift-click Fit to mesh to place them all again).";
}

static bool g_rbFrameNextView = false;
static void rbView(App& app, int which) {
    setActiveOrbit(app);
    if (which == 2) { app.orthoView = false; app.orthoAxis = -1; return; }
    // turns the camera square on to the front / side and keeps how close it is (only the first look at
    // fresh guides frames them: rbView(app, 0, true))
    const bool frame = g_rbFrameNextView;
    g_rbFrameNextView = false;
    app.orbit.yaw = which == 0 ? 0.0f : 90.0f; app.orbit.pitch = 0.0f;
    app.orthoView = true; app.orthoAxis = which == 0 ? 4 : 0;
    if (frame) {
        Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        for (const RBGuide& g : g_rb.g) { mn = vmin(mn, g.pos); mx = vmax(mx, g.pos); }
        if (!g_rb.g.empty()) frameBox(app, mn, mx);
        app.orbit.yaw = which == 0 ? 0.0f : 90.0f; app.orbit.pitch = 0.0f;
    }
}

// Build
static Mat4 rbAim(const Vec3& p, const Vec3& toward, const Vec3& up) {
    Vec3 x = toward - p;
    if (length(x) < 1e-6f) x = Vec3(0, 1, 0);
    x = normalize(x);
    Vec3 u = std::fabs(dot(x, normalize(up))) > 0.98f ? Vec3(0, 0, 1) : up;
    Vec3 z = normalize(cross(x, u));
    Vec3 y = cross(z, x);
    Mat4 m = Mat4::identity();
    m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z;
    m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z;
    m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
    m.m[0][3] = p.x; m.m[1][3] = p.y; m.m[2][3] = p.z;
    return m;
}

static Vec3 rbCatmull(const std::vector<Vec3>& pts, float u) {
    const int n = (int)pts.size();
    if (n == 1) return pts[0];
    float f = std::clamp(u, 0.0f, 1.0f) * (n - 1);
    int i = std::min((int)f, n - 2); float t = f - i;
    Vec3 p0 = pts[std::max(0, i - 1)], p1 = pts[i], p2 = pts[i + 1], p3 = pts[std::min(n - 1, i + 2)];
    float t2 = t * t, t3 = t2 * t;
    return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
}

// ---- Rigging the file's own skeleton (Mixamo, Unreal, HumanIK... names): the builder's joint names -> its nodes
static int rbChildOf(const Scene& sc, int node) {
    for (int n = 0; n < (int)sc.nodeParents.size(); n++) if (sc.nodeParents[n] == node) return n;
    return -1;
}
// Builder names (pelvis, spine_01, upperarm_l, thumb_02_r, ball_l...) -> nodes of the character's skeleton.
// spineCount / neckCount: how many of each it has. False: no humanoid skeleton (no hips).
static bool rbFileSkeletonMap(const App& app, int owner, std::map<std::string, int>& out, int& spineCount, int& neckCount) {
    const Scene& sc = app.scene;
    out.clear(); spineCount = neckCount = 0;
    std::map<std::string, int> key;
    std::vector<int> spine, neck;
    for (const Joint& j : sc.joints) {
        if (j.owner != owner || j.node < 0) continue;
        const std::string k = canonicalJointName(j.name);
        if (k.empty()) continue;
        if (k == "spine") spine.push_back(j.node);
        else if (k == "neck") neck.push_back(j.node);
        else if (!key.count(k)) key[k] = j.node;
    }
    if (!key.count("hips")) return false;
    auto depthOf = [&](int n) { int d = 0; for (int p = sc.nodeParents[n]; p >= 0 && d < 1000; p = sc.nodeParents[p]) d++; return d; };
    std::sort(spine.begin(), spine.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    std::sort(neck.begin(), neck.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    if (spine.size() > 6) spine.resize(6);
    if (neck.size() > 4) neck.resize(4);
    const int hips = key["hips"];
    out["pelvis"] = hips;
    // root: the joint above the hips, if the file has one
    const int up = hips < (int)sc.nodeParents.size() ? sc.nodeParents[hips] : -1;
    if (up >= 0) for (const Joint& j : sc.joints) if (j.node == up && j.owner == owner) out["root"] = up;
    for (size_t k = 0; k < spine.size(); k++) out["spine_0" + std::to_string(k + 1)] = spine[k];
    for (size_t k = 0; k < neck.size(); k++) out["neck_0" + std::to_string(k + 1)] = neck[k];
    spineCount = (int)spine.size(); neckCount = (int)neck.size();
    if (key.count("head")) { out["head"] = key["head"]; const int he = rbChildOf(sc, key["head"]); if (he >= 0) out["head_end"] = he; }
    for (const char* s : { "_l", "_r" }) {
        const std::string S = s, side = S.substr(1);
        auto get = [&](const std::string& k) { auto it = key.find(k + "_" + side); return it == key.end() ? -1 : it->second; };
        auto put = [&](const std::string& n, int node) { if (node >= 0) out[n + S] = node; };
        put("clavicle", get("clavicle")); put("upperarm", get("upperarm")); put("lowerarm", get("forearm")); put("hand", get("hand"));
        put("thigh", get("thigh")); put("calf", get("calf")); put("foot", get("foot")); put("ball", get("toe"));
        if (get("toe") >= 0) put("toe_end", rbChildOf(sc, get("toe")));
        else if (get("foot") >= 0) {
            // no joint the names table calls a toe (ball_l, Toes, ToeBase_01...): the foot's own child is the ball
            int ball = -1;
            for (const Joint& j : sc.joints) {
                if (j.owner != owner || j.node < 0 || sc.nodeParents[j.node] != get("foot")) continue;
                std::string low; for (char ch : j.name) low += (char)std::tolower((unsigned char)ch);
                if (low.find("_cor") != std::string::npos || low.find("heel") != std::string::npos || low.find("twist") != std::string::npos) continue;
                ball = j.node; break;
            }
            if (ball >= 0) { put("ball", ball); put("toe_end", rbChildOf(sc, ball)); }
        }
        for (const char* f : { "thumb", "index", "middle", "ring", "pinky" }) {
            // Unreal-style thumbs start at the metacarpal (thumb0): it becomes the first joint
            const int base = get(std::string(f) + "0") >= 0 ? 0 : 1;
            for (int k = 0; k < 4; k++) put(std::string(f) + "_0" + std::to_string(k + 1), get(std::string(f) + std::to_string(base + k)));
        }
    }
    return true;
}
static bool rbHasFileSkeleton(const App& app, int owner) {
    std::map<std::string, int> m; int a, b;
    return rbFileSkeletonMap(app, owner, m, a, b);
}

// Rig templates (.stagerig): the guides (relative to the body's height and centre line), the modules, the
// correctives' ranges and the skin weights (by joint name, at points relative to the body) - load onto a
// similar character to skip placing and painting. The weights land on the next Build rig.
struct RBTplCor { std::string name; float follow, push, maxAngle, move[3], bulge, start; };
struct RBTplSkin { std::string mesh; SkinByName w; };
static std::vector<RBTplCor> g_tplCor;
static std::vector<RBTplSkin> g_tplSkin;

namespace {
struct TplOut { FILE* f; void raw(const void* p, size_t n) { fwrite(p, 1, n, f); } template <class T> void pod(const T& v) { raw(&v, sizeof(T)); }
    void str(const std::string& s2) { uint32_t n = (uint32_t)s2.size(); pod(n); raw(s2.data(), n); } };
struct TplIn { FILE* f; bool ok = true; void raw(void* p, size_t n) { if (fread(p, 1, n, f) != n) ok = false; } template <class T> void pod(T& v) { raw(&v, sizeof(T)); }
    void str(std::string& s2) { uint32_t n = 0; pod(n); if (!ok || n > 4096) { ok = false; return; } s2.resize(n); if (n) raw(&s2[0], n); } };
}

static void rbSaveTemplate(App& app) {
    if (g_rb.g.empty()) { app.message = "No guides to save."; return; }
    const std::string path = saveFileDialog(app.hwnd, L"Stager rig template (*.stagerig)\0*.stagerig\0", L"stagerig", "biped.stagerig");
    if (path.empty()) return;
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { app.message = "Couldn't write " + path; return; }
    TplOut o{ f };
    o.raw("SRIGTPL1", 8);
    const float H = std::max(0.1f, g_rb.height);
    const Vec3 O = g_rb.origin;
    uint32_t nm = (uint32_t)g_rb.mods.size(); o.pod(nm);
    for (const RBModule& m : g_rb.mods) {
        o.pod(m.type); o.pod(m.side); o.pod(m.on); o.pod(m.count); o.pod(m.twist); o.pod(m.bendy); o.pod(m.ikfk); o.pod(m.spineMode);
        for (bool b : m.fingers) o.pod(b);
        o.pod(m.ikFingers); o.pod(m.metacarpals); o.str(m.name); o.str(m.parentGuide);
    }
    uint32_t ng = (uint32_t)g_rb.g.size(); o.pod(ng);
    for (const RBGuide& g : g_rb.g) { o.str(g.name); const Vec3 r = (g.pos - O) * (1.0f / H); o.pod(r); }
    const Scene& sc = app.scene;
    uint32_t nc = 0; for (const RigCorrective& c : g_correctives) if (c.node >= 0 && c.node < (int)sc.nodeNames.size()) nc++;
    o.pod(nc);
    for (const RigCorrective& c : g_correctives) {
        if (c.node < 0 || c.node >= (int)sc.nodeNames.size()) continue;
        o.str(sc.nodeNames[c.node]); o.pod(c.follow); o.pod(c.push); o.pod(c.maxAngle); o.raw(c.move, sizeof(c.move)); o.pod(c.bulge); o.pod(c.spare[0]);
    }
    std::vector<std::pair<std::string, SkinByName>> skins;
    for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
        const Mesh& m = sc.meshes[mi];
        if (!rbCharMesh(m, g_rbOwner) || m.role != 0 || !m.skinned) continue;
        SkinByName w;
        if (skinSaveByName(app, mi, w)) skins.push_back({ m.name, std::move(w) });
    }
    uint32_t ns = (uint32_t)skins.size(); o.pod(ns);
    for (auto& [name, w] : skins) {
        o.str(name);
        uint32_t nv = (uint32_t)w.nv; o.pod(nv);
        for (uint32_t v = 0; v < nv; v++) {
            const Vec3 r = (w.pos[v] - O) * (1.0f / H); o.pod(r);
            uint8_t k = (uint8_t)std::min<size_t>(w.w[v].size(), 8); o.pod(k);
            for (uint8_t q = 0; q < k; q++) { o.str(w.w[v][q].first); o.pod(w.w[v][q].second); }
        }
    }
    fclose(f);
    app.message = "Saved the rig template: " + std::to_string(ng) + " guides, " + std::to_string(nc) + " correctives, " + std::to_string(ns) + " skinned meshes.";
}

static void rbLoadTemplate(App& app) {
    const std::string path = openFileDialog(app.hwnd, L"Stager rig template (*.stagerig)\0*.stagerig\0All files\0*.*\0");
    if (path.empty()) return;
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) { app.message = "Couldn't open " + path; return; }
    TplIn in{ f };
    char magic[8] = {}; in.raw(magic, 8);
    if (!in.ok || std::memcmp(magic, "SRIGTPL1", 8) != 0) { fclose(f); app.message = "That isn't a Stager rig template."; return; }
    std::vector<RBModule> mods;
    uint32_t nm = 0; in.pod(nm);
    for (uint32_t i = 0; in.ok && i < nm && i < 256; i++) {
        RBModule m;
        in.pod(m.type); in.pod(m.side); in.pod(m.on); in.pod(m.count); in.pod(m.twist); in.pod(m.bendy); in.pod(m.ikfk); in.pod(m.spineMode);
        for (bool& b : m.fingers) in.pod(b);
        in.pod(m.ikFingers); in.pod(m.metacarpals); in.str(m.name); in.str(m.parentGuide);
        mods.push_back(m);
    }
    std::map<std::string, Vec3> rel;
    uint32_t ng = 0; in.pod(ng);
    for (uint32_t i = 0; in.ok && i < ng && i < 4096; i++) { std::string n; Vec3 r; in.str(n); in.pod(r); rel[n] = r; }
    std::vector<RBTplCor> cors;
    uint32_t nc = 0; in.pod(nc);
    for (uint32_t i = 0; in.ok && i < nc && i < 4096; i++) {
        RBTplCor c; in.str(c.name); in.pod(c.follow); in.pod(c.push); in.pod(c.maxAngle); in.raw(c.move, sizeof(c.move)); in.pod(c.bulge); in.pod(c.start);
        cors.push_back(c);
    }
    std::vector<RBTplSkin> skins;
    uint32_t ns = 0; in.pod(ns);
    for (uint32_t i = 0; in.ok && i < ns && i < 256; i++) {
        RBTplSkin sk; in.str(sk.mesh);
        uint32_t nv = 0; in.pod(nv);
        if (nv > 5000000) { in.ok = false; break; }
        sk.w.nv = nv; sk.w.pos.resize(nv); sk.w.w.resize(nv);
        for (uint32_t v = 0; in.ok && v < nv; v++) {
            in.pod(sk.w.pos[v]);
            uint8_t k = 0; in.pod(k);
            for (uint8_t q = 0; in.ok && q < k && q < 8; q++) { std::string n; float wt = 0; in.str(n); in.pod(wt); sk.w.w[v].push_back({ n, wt }); sk.w.names.insert(n); }
        }
        skins.push_back(std::move(sk));
    }
    fclose(f);
    if (!in.ok || mods.empty()) { app.message = "The rig template is damaged or from a newer Stager."; return; }
    // the modules, then the guides placed for this character (its height and centre line) and moved to the template's
    g_rb.mods = mods;
    g_rb.g.clear();
    rbRegenerate();
    rbFit(app);
    const float H = std::max(0.1f, g_rb.height);
    for (RBGuide& g : g_rb.g) { auto it = rel.find(g.name); if (it != rel.end()) g.pos = g_rb.origin + it->second * H; }
    g_rb.editing = true; g_rb.show = true;
    g_tplCor = std::move(cors);
    g_tplSkin = std::move(skins);
    app.message = "Rig template loaded: " + std::to_string(rel.size()) + " guides placed. Check them, then Build rig - the template's corrective ranges and skin weights go on with it.";
}

// after a build: the template's corrective ranges (by joint name) and skin weights (nearest point, by joint name)
static void rbApplyTemplate(App& app, int owner) {
    Scene& sc = app.scene;
    for (const RBTplCor& t : g_tplCor)
        for (RigCorrective& c : g_correctives)
            if (c.node >= 0 && c.node < (int)sc.nodeNames.size() && sc.nodeNames[c.node] == t.name) {
                c.follow = t.follow; c.push = t.push; c.maxAngle = t.maxAngle; std::memcpy(c.move, t.move, sizeof(c.move)); c.bulge = t.bulge; c.spare[0] = t.start;
            }
    if (g_tplSkin.empty()) return;
    const float H = std::max(0.1f, g_rb.height);
    int done = 0;
    for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
        const Mesh& m = sc.meshes[mi];
        if (!rbCharMesh(m, owner) || m.role != 0 || !m.skinned) continue;
        // the template mesh of the same name, else every template mesh together
        SkinByName w;
        const RBTplSkin* same = nullptr;
        for (const RBTplSkin& t : g_tplSkin) if (t.mesh == m.name) same = &t;
        for (const RBTplSkin& t : g_tplSkin) {
            if (same && &t != same) continue;
            for (size_t v = 0; v < t.w.nv; v++) { w.pos.push_back(g_rb.origin + t.w.pos[v] * H); w.w.push_back(t.w.w[v]); }
            w.names.insert(t.w.names.begin(), t.w.names.end());
        }
        w.nv = w.pos.size();
        if (w.nv && skinRestoreByName(app, mi, owner, w, 0.03f * H, true)) done++;
    }
    g_tplSkin.clear(); g_tplCor.clear();
    if (done) app.message += "\nTemplate weights on " + std::to_string(done) + " meshes.";
}

static void rbBuild(App& app) {
    Scene& sc = app.scene;
    const int owner = g_rbOwner;
    if (!rbCharAlive(app, owner)) { app.message = "That character isn't on the stage any more - pick another one at the top of the Rig Builder."; return; }
    Scene::ExtraChar* ex = owner > 0 ? &sc.extras[owner - 1] : nullptr;
    // the file's own skeleton: guides go onto its joints (rest pose), and the controls drive those joints
    std::map<std::string, int> fileNode;
    int fileSpineN = 0, fileNeckN = 0;
    const bool fileSkel = g_rb.useFileSkeleton && rbFileSkeletonMap(app, owner, fileNode, fileSpineN, fileNeckN) && fileSpineN > 0;
    // guides are only for a new skeleton: a character with its own (Mixamo, Unreal, the Rig builder's, ...)
    // is rigged straight from its joints
    if (!fileSkel && g_rb.g.empty()) {
        app.message = g_rb.useFileSkeleton && rbHasFileSkeleton(app, owner)
            ? "Its skeleton's spine couldn't be found by name (Mixamo, Unreal and HumanIK names are read).\nPick \"New skeleton from guides\" and place guides instead."
            : "Place the guides first (Start guides) - or, for a character with its own skeleton, pick \"Its own skeleton\".";
        return;
    }
    std::vector<Mat4> restW;
    if (fileSkel) {
        g_rig.on = false;
        rigRemoveOwner(app, owner);
        computePose(app, app.time, 0.0f);
        // the bind (rest) pose: the controls are made there
        restW = app.nodeWorld;
        if (owner == 0) for (const Joint& j : sc.joints) if (j.owner == owner && j.node >= 0 && j.node < (int)restW.size()) restW[j.node] = sc.restWorld(j.node);
        for (RBModule& m : g_rb.mods) {
            if (m.type == RBSpine) m.count = std::clamp(fileSpineN, 1, 6);
            if (m.type == RBNeck) { m.count = std::max(1, fileNeckN); m.on = fileNeckN > 0 || fileNode.count("head"); }
            if (m.type == RBFace || m.type == RBChain) m.on = false;   // the file has no face / chain joints the builder knows
            if (m.type == RBArm || m.type == RBLeg) m.twist = 0;   // the file's own twist joints are used (bendy works with them)
        }
        rbRegenerate();
        if (g_rb.g.empty()) { rbDefaultModules(); rbRegenerate(); }
        auto at = [&](const std::string& n, Vec3& p) { auto it = fileNode.find(n); if (it == fileNode.end()) return false; p = restW[it->second].translation(); return true; };
        float y0 = 1e30f, y1 = -1e30f;
        for (const Joint& j : sc.joints) if (j.owner == owner && j.node >= 0) { const float y = restW[j.node].m[1][3]; y0 = std::min(y0, y); y1 = std::max(y1, y); }
        Vec3 hp; at("pelvis", hp);
        g_rb.origin = Vec3(hp.x, y0, hp.z);
        g_rb.height = std::max(0.3f, y1 - y0);
        for (RBGuide& gd : g_rb.g) {
            Vec3 p;
            std::string n = gd.name;
            if (n == "chest") n = "spine_0" + std::to_string(fileSpineN);
            else if (n == "spine_mid") n = "spine_0" + std::to_string(std::max(1, (fileSpineN + 1) / 2));
            else if (n == "neck") n = "neck_01";
            if (at(n, p) || (gd.name == "neck" && at("head", p))) gd.pos = p;
        }
    }
    auto G = [&](const std::string& n) -> const RBGuide* { int i = rbFind(n); return i >= 0 ? &g_rb.g[i] : nullptr; };
    if (!G("pelvis") || !G("chest")) { app.message = "The Spine module is needed (pelvis and chest guides)."; return; }
    // 0. This character's old Rig Builder rig goes (the other characters' rigs stay)
    rigRemoveOwner(app, owner);
    // 1. Set the old skeleton aside: skinned character meshes keep their current shape as static meshes
    //    (not when rigging the file's skeleton: its joints and skin stay)
    g_rig.on = false;
    computePose(app, app.time, 0.0f);
    // painted weights on the rig's own skeleton, kept by joint name so the rebuilt skeleton takes them back
    std::map<int, SkinByName> keptSkin;
    for (int mi = 0; mi < (int)sc.meshes.size() && !fileSkel && g_rbKeepWeights && g_rb.bindSkin; mi++) {
        const Mesh& m = sc.meshes[mi];
        if (!rbCharMesh(m, owner) || m.role != 0 || !m.skinned || m.boneNodes.empty() || g_rb.firstAddedNode < 0) continue;
        bool ours = true;
        for (int n : m.boneNodes) if (n < g_rb.firstAddedNode) { ours = false; break; }
        if (ours) skinSaveByName(app, mi, keptSkin[mi]);
    }
    for (int mi = 0; mi < (int)sc.meshes.size() && !fileSkel; mi++) {
        Mesh& m = sc.meshes[mi];
        if (!rbCharMesh(m, owner) || m.role != 0) continue;
        if (m.skinned) {
            // the file's skin, so Remove rig can put it back
            if (!g_rbBackup.count(mi)) {
                RBMeshBackup b;
                b.vertices = m.vertices; b.indices = m.indices; b.parts = m.parts;
                b.boneNodes = m.boneNodes; b.geometryToBone = m.geometryToBone;
                b.instanceNodes = m.instanceNodes; b.geometryToNode = m.geometryToNode;
                b.skinned = true; b.prop = m.prop; b.localMin = m.localMin; b.localMax = m.localMax;
                g_rbBackup[mi] = std::move(b);
            }
            unbindSkin(app, mi);
        }
        m.prop = false;
    }
    for (int j = 0; j < (int)sc.joints.size() && !fileSkel; j++)
        if (sc.joints[j].owner == owner) {
            rbSetJointOwner(sc, j, -1);
            if (std::find(g_rb.retired.begin(), g_rb.retired.end(), j) == g_rb.retired.end()) g_rb.retired.push_back(j);
        }
    g_rig.sel = -1;
    if (g_rb.firstAddedNode < 0) g_rb.firstAddedNode = sc.nodeCount();
    const int firstCtrl = (int)g_rig.controls.size();
    // 2. Joints
    std::map<std::string, int> node;
    auto mk = [&](const std::string& name, const std::string& parent, const Vec3& p, const Vec3& aim, const Vec3& up) {
        if (fileSkel) {   // the file's joint of that name (or none: that part gets no control)
            (void)parent; (void)p; (void)aim; (void)up;
            auto it = fileNode.find(name);
            if (it == fileNode.end()) return -1;
            node[name] = it->second;
            return it->second;
        }
        int pn = -1;
        auto it = node.find(parent); if (it != node.end()) pn = it->second;
        Mat4 w = rbAim(p, aim, up);
        // an added character keeps its joints in its own file's space (it can be moved / turned)
        if (ex) w = inverse(ex->xform) * w;
        int j = sc.addJointNode(name, pn, w, owner);
        if (j < 0) return -1;
        g_rb.added.push_back({ name, pn, w, (int)sc.ops.size(), owner });
        rbAfterInsert(app);
        node[name] = sc.joints[j].node;
        return sc.joints[j].node;
    };
    const Vec3 UP(0, 1, 0), FWD(0, 0, 1);
    const float H = g_rb.height;
    const Vec3 pel = G("pelvis")->pos;
    const float ground = g_rb.origin.y;   // the character's feet (the fit)
    mk("root", "", Vec3(pel.x, ground, pel.z), Vec3(pel.x, ground + 1, pel.z), FWD);
    // spine: pelvis .. chest along the curve through the guides
    int spineN = 3, spineMode = 1;
    for (const RBModule& m : g_rb.mods) if (m.type == RBSpine) { spineN = std::clamp(m.count, 1, 6); spineMode = std::min<int>(m.spineMode, 2); }
    const bool ikSpine = spineMode >= 1;
    if (fileSkel) spineN = std::clamp(fileSpineN, 1, 6);
    std::vector<Vec3> sp = { pel, G("spine_mid") ? G("spine_mid")->pos : (pel + G("chest")->pos) * 0.5f, G("chest")->pos };
    std::vector<std::string> spineNames = { "pelvis" };
    for (int k = 1; k <= spineN; k++) spineNames.push_back("spine_0" + std::to_string(k));
    const Vec3 neckP = G("neck") ? G("neck")->pos : G("chest")->pos + Vec3(0, 0.1f * H, 0);
    for (size_t k = 0; k < spineNames.size(); k++) {
        float u = (float)k / spineN;
        Vec3 p = rbCatmull(sp, u), q = k + 1 < spineNames.size() ? rbCatmull(sp, (float)(k + 1) / spineN) : neckP;
        mk(spineNames[k], k == 0 ? "root" : spineNames[k - 1], p, q, FWD);
    }
    const std::string chestJ = spineNames.back();
    node["chest"] = node[chestJ];
    // neck / head
    std::string headJ;
    if (G("neck") && G("head")) {
        int nN = 1;
        for (const RBModule& m : g_rb.mods) if (m.type == RBNeck) nN = std::clamp(m.count, 1, 4);
        if (fileSkel) nN = std::max(1, fileNeckN);
        std::string prev = chestJ;
        for (int k = 0; k < nN; k++) {
            Vec3 p = G("neck")->pos + (G("head")->pos - G("neck")->pos) * ((float)k / nN);
            Vec3 q = G("neck")->pos + (G("head")->pos - G("neck")->pos) * ((float)(k + 1) / nN);
            std::string nm = "neck_0" + std::to_string(k + 1);
            mk(nm, prev, p, q, FWD); prev = nm;
        }
        const Vec3 he = G("head_end") ? G("head_end")->pos : G("head")->pos + Vec3(0, 0.12f * H, 0);
        mk("head", prev, G("head")->pos, he, FWD);
        mk("head_end", "head", he, he + Vec3(0, 0.05f, 0), FWD);
        headJ = "head";
    }
    // arms / hands / legs per side
    std::vector<RigTwist> twists;
    auto twistJoints = [&](const std::string& seg, const std::string& a, const std::string& b, int count, int mode, const std::string& side) {
        if (!node.count(a) || !node.count(b)) return;
        const Vec3 pa = G(a)->pos, pb = G(b)->pos;
        for (int k = 1; k <= count; k++) {
            float t = (float)k / (count + 1);
            std::string nm = seg + "_twist_0" + std::to_string(k) + side;
            int n = mk(nm, a, pa + (pb - pa) * t, pb, mode == 0 ? UP : UP);
            if (n < 0) continue;
            // mode 1 (upper arm / thigh): t is how much of the roll it lets through - the first none (it holds the
            // shoulder still), the last most; mode 0 (forearm / shin): how much of the hand's / foot's twist it takes
            RigTwist tw; tw.node = n; tw.start = node[a]; tw.end = node[b]; tw.t = mode == 0 ? t : (float)(k - 1) / std::max(1, count); tw.mode = mode;
            tw.restLocal = inverse(sc.restWorld(node[a])) * sc.restWorld(n);
            twists.push_back(tw);
        }
    };
    for (const RBModule& m : g_rb.mods) {
        if (!m.on) continue;
        const std::string s = rbSide(m.side);
        if (m.type == RBArm && G("clavicle" + s) && G("upperarm" + s) && G("lowerarm" + s) && G("hand" + s)) {
            mk("clavicle" + s, chestJ, G("clavicle" + s)->pos, G("upperarm" + s)->pos, UP);
            mk("upperarm" + s, "clavicle" + s, G("upperarm" + s)->pos, G("lowerarm" + s)->pos, UP);
            mk("lowerarm" + s, "upperarm" + s, G("lowerarm" + s)->pos, G("hand" + s)->pos, UP);
            Vec3 handAim = G("middle_01" + s) ? G("middle_01" + s)->pos : G("hand" + s)->pos + (G("hand" + s)->pos - G("lowerarm" + s)->pos) * 0.3f;
            mk("hand" + s, "lowerarm" + s, G("hand" + s)->pos, handAim, UP);
            twistJoints("upperarm", "upperarm" + s, "lowerarm" + s, m.twist, 1, s);
            twistJoints("lowerarm", "lowerarm" + s, "hand" + s, m.twist, 0, s);
        }
        if (m.type == RBHand && node.count("hand" + s)) {
            static const char* fn[5] = { "thumb", "index", "middle", "ring", "pinky" };
            // one bend axis for the whole hand, like the Jigsaw / Maya rig: every finger joint's Z runs across the
            // palm (pinky -> index), so every knuckle curls about its own Z alike (each joint used to take world up
            // on its own, and fingers hanging down in an A-pose flipped to a fallback axis, joint by joint)
            Vec3 across(0, 0, 0);
            {
                const RBGuide* gi = G("index_01" + s); const RBGuide* gp = G("pinky_01" + s);
                if (!gi) gi = G("index_meta" + s);
                if (!gp) gp = G("pinky_meta" + s);
                if (gi && gp) across = gi->pos - gp->pos;
            }
            auto fingerUp = [&](const Vec3& from, const Vec3& to, Vec3& signRef) -> Vec3 {
                Vec3 x = to - from;
                if (length(x) < 1e-6f || length(across) < 1e-6f) return UP;
                x = normalize(x);
                Vec3 b = normalize(across);
                // keep the old sign (Z toward cross(bone, up)) so the curls still bend the same way
                if (length(signRef) < 0.5f) {
                    Vec3 old = cross(x, UP);
                    signRef = (length(old) > 0.2f && dot(old, b) < 0) ? Vec3(-1, -1, -1) : Vec3(1, 1, 1);
                }
                b = b * signRef.x;
                if (std::fabs(dot(b, x)) > 0.98f) return UP;
                return cross(b, x);   // rbAim makes Z = cross(X, up) = the across axis, square to the bone
            };
            Vec3 signRef(0, 0, 0);
            for (int f = 0; f < 5; f++) {
                if (!m.fingers[f]) continue;
                // the Jigsaw hand: hand > index_meta > index_01 > 02 > 03 (no tip joint: the tip guide only aims 03);
                // the thumb: thumb_meta > thumb_01 > thumb_02 (from its three guides)
                std::string prev = "hand" + s;
                std::string prevG = "hand" + s;
                if (const RBGuide* mg = G(std::string(fn[f]) + "_meta" + s)) {
                    const RBGuide* k1 = G(std::string(fn[f]) + "_01" + s);
                    const Vec3 to = k1 ? k1->pos : mg->pos + (mg->pos - G(prev)->pos);
                    mk(std::string(fn[f]) + "_meta" + s, prev, mg->pos, to, f == 0 ? UP : fingerUp(mg->pos, to, signRef));
                    prev = prevG = std::string(fn[f]) + "_meta" + s;
                }
                const int last = 3;   // guides 01..03 make joints; a finger's 04 guide is its tip
                for (int k = 1; k <= last; k++) {
                    const std::string gn = std::string(fn[f]) + "_0" + std::to_string(k) + s;
                    const RBGuide* g = G(gn); if (!g) break;
                    const RBGuide* nx = G(std::string(fn[f]) + "_0" + std::to_string(k + 1) + s);
                    Vec3 aim = nx ? nx->pos : g->pos + (g->pos - G(prevG)->pos);
                    // the thumb's joints are named one down: its first guide is its meta
                    const std::string nm = f == 0 ? (k == 1 ? std::string("thumb_meta") + s : std::string("thumb_0") + std::to_string(k - 1) + s) : gn;
                    // the thumb keeps its own plane (it bends across the palm, not with the fingers)
                    Vec3 up = UP;
                    if (f == 0) {
                        const RBGuide* t1 = G("thumb_01" + s); const RBGuide* t2 = G("thumb_02" + s); const RBGuide* t3 = G("thumb_03" + s);
                        if (t1 && t2 && t3) {
                            Vec3 n = cross(t2->pos - t1->pos, t3->pos - t2->pos);
                            if (length(n) > 1e-8f) {
                                Vec3 x = normalize(aim - g->pos);
                                n = normalize(n);
                                if (dot(n, cross(x, UP)) < 0) n = n * -1.0f;
                                up = cross(n, x);
                            }
                        }
                    } else up = fingerUp(g->pos, aim, signRef);
                    mk(nm, prev, g->pos, aim, up);
                    prev = nm; prevG = gn;
                }
            }
        }
        if (m.type == RBLeg && G("thigh" + s) && G("calf" + s) && G("foot" + s)) {
            mk("thigh" + s, "pelvis", G("thigh" + s)->pos, G("calf" + s)->pos, FWD);
            mk("calf" + s, "thigh" + s, G("calf" + s)->pos, G("foot" + s)->pos, FWD);
            Vec3 ballP = G("ball" + s) ? G("ball" + s)->pos : G("foot" + s)->pos + Vec3(0, -0.03f * H, 0.06f * H);
            mk("foot" + s, "calf" + s, G("foot" + s)->pos, ballP, UP);
            Vec3 toeP = G("toe_end" + s) ? G("toe_end" + s)->pos : ballP + Vec3(0, 0, 0.05f * H);
            mk("ball" + s, "foot" + s, ballP, toeP, UP);
            mk("toe_end" + s, "ball" + s, toeP, toeP + (toeP - ballP), UP);
            twistJoints("thigh", "thigh" + s, "calf" + s, m.twist, 1, s);
            twistJoints("calf", "calf" + s, "foot" + s, m.twist, 0, s);
        }
        if (m.type == RBChain) {
            const std::string nm = m.name.empty() ? std::string("tail") : m.name;
            std::string prev = m.parentGuide.empty() ? std::string("pelvis") : m.parentGuide;
            if (prev == "chest") prev = chestJ;
            for (int k = 1; k <= std::max(2, m.count); k++) {
                std::string jn = nm + "_0" + std::to_string(k);
                const RBGuide* g = G(jn); if (!g) break;
                const RBGuide* nx = G(nm + "_0" + std::to_string(k + 1));
                mk(jn, prev, g->pos, nx ? nx->pos : g->pos + (g->pos - (G(prev) ? G(prev)->pos : g->pos + Vec3(0, 0.05f, 0))), UP);
                prev = jn;
            }
        }
    }
    // face joints
    bool face = false;
    for (const RBModule& m : g_rb.mods) if (m.on && m.type == RBFace) face = true;
    if (fileSkel) face = false;
    std::vector<std::pair<std::vector<std::string>, std::vector<float>>> ribbonJoints;
    std::vector<std::string> browJ[3], lipUpJ, lipLowJ;
    if (face && !headJ.empty() && G("jaw")) {
        mk("jaw", "head", G("jaw")->pos, G("chin") ? G("chin")->pos : G("jaw")->pos + Vec3(0, -0.04f * H, 0.05f * H), UP);
        if (G("chin")) mk("chin", "jaw", G("chin")->pos, G("chin")->pos + Vec3(0, 0, 0.02f * H), UP);
        if (G("nose")) mk("nose", "head", G("nose")->pos, G("nose")->pos + Vec3(0, 0, 0.02f * H), UP);
        for (int sd = 1; sd <= 2; sd++) {
            const std::string q = rbSide(sd);
            if (G("eye" + q)) {
                mk("eye" + q, "head", G("eye" + q)->pos, G("eye" + q)->pos + FWD, UP);
                for (const char* lid : { "lid_upper", "lid_lower" })
                    if (G(std::string(lid) + q)) {
                        mk(std::string("eye") + lid + q, "head", G("eye" + q)->pos, G(std::string(lid) + q)->pos, UP);
                        mk(std::string("eye") + lid + "_end" + q, std::string("eye") + lid + q, G(std::string(lid) + q)->pos, G(std::string(lid) + q)->pos + FWD, UP);
                    }
            }
            if (G("cheek" + q)) mk("cheek" + q, "head", G("cheek" + q)->pos, G("cheek" + q)->pos + FWD, UP);
            if (G("brow_in" + q) && G("brow_mid" + q) && G("brow_out" + q)) {
                std::vector<Vec3> pts = { G("brow_in" + q)->pos, G("brow_mid" + q)->pos, G("brow_out" + q)->pos };
                for (int k = 0; k < 5; k++) {
                    std::string nm = "brow_0" + std::to_string(k + 1) + q;
                    mk(nm, "head", rbCatmull(pts, k / 4.0f), rbCatmull(pts, k / 4.0f) + FWD, UP);
                    browJ[sd].push_back(nm);
                }
            }
        }
        // lips: upper along corner_r -> upper_r -> mid -> upper_l -> corner_l (head); lower between the corners (jaw)
        if (G("lip_corner_l") && G("lip_corner_r") && G("lip_upper_mid") && G("lip_lower_mid")) {
            std::vector<Vec3> up = { G("lip_corner_r")->pos, G("lip_upper_r") ? G("lip_upper_r")->pos : G("lip_upper_mid")->pos, G("lip_upper_mid")->pos, G("lip_upper_l") ? G("lip_upper_l")->pos : G("lip_upper_mid")->pos, G("lip_corner_l")->pos };
            std::vector<Vec3> lo = { G("lip_corner_r")->pos, G("lip_lower_r") ? G("lip_lower_r")->pos : G("lip_lower_mid")->pos, G("lip_lower_mid")->pos, G("lip_lower_l") ? G("lip_lower_l")->pos : G("lip_lower_mid")->pos, G("lip_corner_l")->pos };
            for (int k = 0; k <= 6; k++) { std::string nm = "lip_upper_0" + std::to_string(k + 1); mk(nm, "head", rbCatmull(up, k / 6.0f), rbCatmull(up, k / 6.0f) + FWD, UP); lipUpJ.push_back(nm); }
            for (int k = 1; k <= 5; k++) { std::string nm = "lip_lower_0" + std::to_string(k); mk(nm, "jaw", rbCatmull(lo, k / 6.0f), rbCatmull(lo, k / 6.0f) + FWD, UP); lipLowJ.push_back(nm); }
        }
    }
    // corrective joints (_cor), the Biped Rig Builder set: pivots at the hips, knees, elbows, wrists, shoulders
    // (delts) and traps that take half the bend, and pec / lat anchors on the chest that lean 20% with the arm
    const size_t corFirst = g_correctives.size();
    auto addCor = [&](int nodeN, int parentN, int pivotN, int childN, float follow, int mode) -> RigCorrective* {
        if (nodeN < 0 || parentN < 0 || pivotN < 0) return nullptr;
        RigCorrective cr; cr.node = nodeN; cr.parent = parentN; cr.pivot = pivotN; cr.child = childN; cr.follow = follow; cr.mode = mode;
        g_correctives.push_back(cr);
        return &g_correctives.back();
    };
    // a corrective's driven range: by `deg` of bend it has moved out / up / forward (metres) and grown by `bulge`
    auto drive = [](RigCorrective* c, float deg, float out, float up, float fwd, float bulge) {
        if (!c) return;
        c->maxAngle = deg; c->move[0] = out; c->move[1] = up; c->move[2] = fwd; c->bulge = bulge;
    };
    auto nodeOf = [&](const std::string& n) { auto it = node.find(n); return it == node.end() ? -1 : it->second; };
    if (!fileSkel && g_rbCorrectives) {
        for (const RBModule& m : g_rb.mods) {
            if (!m.on) continue;
            const std::string s = rbSide(m.side);
            const std::string q = m.side == 1 ? "_l" : "_r";
            if (m.type == RBArm && node.count("upperarm" + s) && node.count("lowerarm" + s) && node.count("hand" + s)) {
                const Vec3 ua = G("upperarm" + s)->pos, la = G("lowerarm" + s)->pos, ha = G("hand" + s)->pos;
                const float arm = length(la - ua);
                const int up = nodeOf("upperarm" + s), lo = nodeOf("lowerarm" + s), hd = nodeOf("hand" + s), cl = nodeOf("clavicle" + s);
                addCor(mk("elbow_front" + q + "_cor", "lowerarm" + s, la + FWD * (0.12f * arm), ha, UP), up, lo, hd, 0.5f, 0);
                addCor(mk("elbow_back" + q + "_cor", "lowerarm" + s, la - FWD * (0.14f * arm), ha, UP), up, lo, hd, 0.5f, 0);
                addCor(mk("wrist_front" + q + "_cor", "hand" + s, ha + FWD * (0.08f * arm), ha + (ha - la), UP), lo, hd, -1, 0.5f, 0);
                addCor(mk("wrist_back" + q + "_cor", "hand" + s, ha - FWD * (0.08f * arm), ha + (ha - la), UP), lo, hd, -1, 0.5f, 0);
                {
                    // out (thumb side away from the body is the back of the wrist's side) / in: across the wrist
                    const Vec3 sideV = normalize(cross(ha - la, FWD)) * (s == "_l" ? 1.0f : -1.0f);
                    addCor(mk("wrist_out" + q + "_cor", "hand" + s, ha + sideV * (0.07f * arm), ha + (ha - la), UP), lo, hd, -1, 0.5f, 0);
                    addCor(mk("wrist_in" + q + "_cor", "hand" + s, ha - sideV * (0.07f * arm), ha + (ha - la), UP), lo, hd, -1, 0.5f, 0);
                }
                if (cl >= 0) {
                    addCor(mk("delt_up" + q + "_cor", "upperarm" + s, ua + UP * (0.16f * arm), la, UP), cl, up, lo, 0.5f, 0);
                    addCor(mk("delt_back" + q + "_cor", "upperarm" + s, ua - FWD * (0.16f * arm), la, UP), cl, up, lo, 0.5f, 0);
                    const Vec3 cp = G("clavicle" + s)->pos;
                    addCor(mk("trap_up" + q + "_cor", "clavicle" + s, (cp + ua) * 0.5f + UP * (0.12f * arm), ua, UP), node[chestJ], cl, up, 0.5f, 0);
                }
                // the pec's outer edge (by the armpit) goes with the arm; the chest (the nipple) stays on the ribcage
                const Vec3 pecP = Vec3(ua.x + (pel.x - ua.x) * 0.15f, ua.y - 0.35f * arm, ua.z) + FWD * (0.25f * arm);
                const Vec3 chsP = Vec3(ua.x + (pel.x - ua.x) * 0.45f, ua.y - 0.5f * arm, ua.z) + FWD * (0.35f * arm);
                const Vec3 latP = Vec3(ua.x + (pel.x - ua.x) * 0.2f, ua.y - 0.6f * arm, ua.z) - FWD * (0.28f * arm);
                addCor(mk("pec" + q + "_cor", chestJ, pecP, pecP + FWD, UP), node[chestJ], up, lo, 0.2f, 1);
                addCor(mk("chest" + q + "_cor", chestJ, chsP, chsP + FWD, UP), node[chestJ], up, lo, 0.0f, 1);
                addCor(mk("lat" + q + "_cor", chestJ, latP, latP - FWD, UP), node[chestJ], up, lo, 0.12f, 1);
            }
            if (m.type == RBLeg && node.count("thigh" + s) && node.count("calf" + s) && node.count("foot" + s)) {
                const Vec3 th = G("thigh" + s)->pos, ca = G("calf" + s)->pos, ft = G("foot" + s)->pos;
                const float leg = length(ca - th);
                const int t = nodeOf("thigh" + s), c = nodeOf("calf" + s), f = nodeOf("foot" + s), pv = nodeOf("pelvis");
                addCor(mk("knee_front" + q + "_cor", "calf" + s, ca + FWD * (0.12f * leg), ft, FWD), t, c, f, 0.5f, 0);
                addCor(mk("hip_front" + q + "_cor", "thigh" + s, th + FWD * (0.2f * leg) - UP * (0.05f * leg), ca, FWD), pv, t, c, 0.5f, 0);
                addCor(mk("hip_back" + q + "_cor", "thigh" + s, th - FWD * (0.25f * leg) - UP * (0.05f * leg), ca, FWD), pv, t, c, 0.5f, 0);
            }
        }
    }
    if (fileSkel) {
        auto F0 = [&](const std::string& n) { auto it = fileNode.find(n); return it == fileNode.end() ? -1 : it->second; };
        // the file's twist joints (upperarm_twist_01_l, lowerarm_twist_02_r, thigh_twist..., calf_twist...): driven
        // like the builder's - the upper arm / thigh ones hold the shoulder / hip still and fade the roll in toward
        // the elbow / knee; the forearm / shin ones take the hand's / foot's twist, more toward the wrist / ankle
        for (const char* sd : { "_l", "_r" }) {
            const std::string S = sd;
            const struct { const char* seg; const char* a; const char* b; int mode; } segs[4] = {
                { "upperarm", "upperarm", "lowerarm", 1 }, { "lowerarm", "lowerarm", "hand", 0 },
                { "thigh", "thigh", "calf", 1 }, { "calf", "calf", "foot", 0 } };
            for (const auto& sg : segs) {
                const int a = F0(sg.a + S), b = F0(sg.b + S);
                if (a < 0 || b < 0) continue;
                const Vec3 pa = restW[a].translation(), pb = restW[b].translation(), ab = pb - pa;
                const float L2 = dot(ab, ab);
                if (L2 < 1e-10f) continue;
                for (const Joint& j : sc.joints) {
                    if (j.owner != owner || j.node < 0) continue;
                    std::string low; for (char ch : j.name) low += (char)std::tolower((unsigned char)ch);
                    if (low.find("twist") == std::string::npos) continue;
                    // under this bone (or under its own twist chain)
                    bool under = false;
                    for (int p = sc.nodeParents[j.node]; p >= 0; p = sc.nodeParents[p]) { if (p == a) { under = true; break; } if (p == b) break; }
                    if (!under) continue;
                    const float t = std::clamp(dot(restW[j.node].translation() - pa, ab) / L2, 0.0f, 1.0f);
                    if (std::any_of(twists.begin(), twists.end(), [&](const RigTwist& q) { return q.node == j.node; })) continue;
                    RigTwist tw; tw.node = j.node; tw.start = a; tw.end = b; tw.t = std::max(0.05f, t); tw.mode = sg.mode;
                    tw.restLocal = inverse(restW[a]) * restW[j.node];
                    twists.push_back(tw);
                }
                if (sg.mode == 1) {
                    // the upper arm's / thigh's twists by their order: the first holds the top still
                    std::vector<RigTwist*> mine;
                    for (RigTwist& q : twists) if (q.start == a && q.end == b) mine.push_back(&q);
                    std::sort(mine.begin(), mine.end(), [](const RigTwist* x, const RigTwist* y) { return x->t < y->t; });
                    for (size_t q = 0; q < mine.size(); q++) mine[q]->t = (float)q / std::max<size_t>(1, mine.size());
                }
            }
        }
        // the file's own correctives (Biped Rig Builder / Jigsaw names: knee_front_l_cor, delt_up_r_cor, pec_l_cor ...)
        auto F = [&](const std::string& n) { auto it = fileNode.find(n); return it == fileNode.end() ? -1 : it->second; };
        auto parentOf = [&](int n) { return n >= 0 && n < (int)sc.nodeParents.size() ? sc.nodeParents[n] : -1; };
        for (const Joint& j : sc.joints) {
            if (j.owner != owner || j.node < 0) continue;
            std::string nm = sc.nodeNames[j.node];
            const size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
            std::string low; for (char ch : nm) low += (char)std::tolower((unsigned char)ch);
            if (low.size() < 5 || (low.find("_cor") == std::string::npos && low.find("corrective") == std::string::npos)) continue;
            if (std::any_of(g_correctives.begin(), g_correctives.end(), [&](const RigCorrective& c) { return c.node == j.node; })) continue;
            auto hasTok = [&](const char* t) { return low.find(t) != std::string::npos; };
            const bool L = hasTok("_l_") || hasTok("left") || low.rfind("l_", 0) == 0, R = hasTok("_r_") || hasTok("right") || low.rfind("r_", 0) == 0;
            std::string s = L && !R ? "_l" : R && !L ? "_r" : "";
            if (s.empty()) { const Vec3 p = restW[j.node].translation(); const int pv = F("pelvis"); s = pv >= 0 && p.x < restW[pv].m[0][3] ? "_r" : "_l"; }
            const int up = F("upperarm" + s), lo = F("lowerarm" + s), hd = F("hand" + s), cl = F("clavicle" + s);
            const int th = F("thigh" + s), ca = F("calf" + s), ft = F("foot" + s);
            if (hasTok("knee")) addCor(j.node, th, ca, ft, 0.5f, 0);
            else if (hasTok("hip")) addCor(j.node, parentOf(th), th, ca, 0.5f, 0);
            else if (hasTok("elbow")) addCor(j.node, up, lo, hd, 0.5f, 0);
            else if (hasTok("wrist")) addCor(j.node, lo, hd, -1, 0.5f, 0);
            else if (hasTok("delt") || hasTok("shoulder")) addCor(j.node, cl, up, lo, 0.5f, 0);
            else if (hasTok("trap")) addCor(j.node, parentOf(cl), cl, up, 0.5f, 0);
            else if (hasTok("bicep")) drive(addCor(j.node, up, lo, hd, 0.0f, 0), 120.0f, 0, 0.006f, 0.022f, 1.18f);
            else if (hasTok("tricep")) drive(addCor(j.node, up, lo, hd, 0.0f, 0), 120.0f, 0, 0, -0.008f, 1.05f);
            else if (hasTok("nipple") || (hasTok("chest") && !hasTok("pec"))) addCor(j.node, parentOf(j.node), up, lo, 0.0f, 1);
            else if (hasTok("pec") || hasTok("lat") || hasTok("chest") || hasTok("back") || hasTok("scap"))
                addCor(j.node, parentOf(j.node), up, lo, 0.2f, 1);
        }
    }
    g_twists.insert(g_twists.end(), twists.begin(), twists.end());
    app.nodeWorld.resize(sc.nodeCount());
    for (size_t k = corFirst; k < g_correctives.size(); k++) {
        RigCorrective& cr = g_correctives[k];
        const Mat4 pw = fileSkel ? restW[cr.parent] : sc.restWorld(cr.parent), cw = fileSkel ? restW[cr.node] : sc.restWorld(cr.node);
        cr.restLocal = inverse(pw) * cw;
        const Mat4 qw = fileSkel ? restW[cr.pivot] : sc.restWorld(cr.pivot);
        cr.restLocal2 = inverse(qw) * cw;
    }
    app.physics.setup(sc);
    computePose(app, app.time, 0.0f);
    // 3. Skin (the file's skeleton keeps the file's skin)
    if (g_rb.bindSkin && !fileSkel) {
        // the body first (heat map); then clothes, hair and eyes copy the body's weights (they move exactly with
        // the skin under them), unless switched off
        std::vector<int> todo;
        for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
            Mesh& m = sc.meshes[mi];
            if (!rbCharMesh(m, owner) || !m.visible || m.role != 0 || m.skinned) continue;
            m.owner = owner;
            todo.push_back(mi);
        }
        const int body = g_rbClothCopy ? characterBodyMesh(app, owner) : -1;
        const bool bodyTodo = body >= 0 && std::find(todo.begin(), todo.end(), body) != todo.end();
        if (bodyTodo) {
            bindSkin(app, body);
            // the body's painted weights come back before the clothes copy it (the clothes' own old weights
            // don't: they follow the body)
            auto ks = keptSkin.find(body);
            if (ks != keptSkin.end()) skinRestoreByName(app, body, owner, ks->second);
        }
        for (int mi : todo) {
            if (mi == body) continue;
            if (bodyTodo && sc.meshes[body].skinned) copySkinFromMesh(app, mi, body);
            else {
                bindSkin(app, mi);
                auto ks = keptSkin.find(mi);
                if (ks != keptSkin.end()) skinRestoreByName(app, mi, owner, ks->second);
            }
        }
    }
    // 4. Controls
    computePose(app, app.time, 0.0f);
    if (fileSkel) app.nodeWorld = restW;   // made at the bind pose
    auto N = [&](const std::string& n) { auto it = node.find(n); return it == node.end() ? -1 : it->second; };
    // which way the character faces: from the heels to the toes
    {
        Vec3 f(0, 0, 0);
        for (const char* s : { "_l", "_r" })
            if (N(std::string("foot") + s) >= 0 && N(std::string("ball") + s) >= 0) {
                Vec3 d = app.nodeWorld[N(std::string("ball") + s)].translation() - app.nodeWorld[N(std::string("foot") + s)].translation();
                d.y = 0; f = f + d;
            }
        g_rigForward = length(f) > 1e-5f ? normalize(f) : Vec3(0, 0, 1);
    }
    const float yel[3] = { 1.0f, 0.92f, 0.0f };
    const float grn[3] = { 0.15f, 0.9f, 0.25f };
    // master (places the whole character) and global under it, flat on the ground
    int master = addLocator("master_ctrl", Vec3(pel.x, ground, pel.z), 8, H * 0.42f, grn, -1);
    int global = addLocator("global_ctrl", Vec3(pel.x, ground, pel.z), 0, H * 0.3f, yel, master);   // a plain yellow circle inside the green dashed master
    if (N("root") >= 0) {
        rigControlWorlds();
        RigControl& gc = g_rig.controls[global];
        gc.joint = N("root"); gc.con = 1;
        gc.offset = inverse(g_ctrlWorld[global]) * app.nodeWorld[N("root")];
    }
    int cog = addControl(app, N("pelvis"), 1, 0, H * 0.17f, "COG");
    g_rig.controls[cog].parent = global;
    { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[N("pelvis")]); g_rig.controls[cog].local = g_rig.controls[cog].bindLocal = inverse(g_ctrlWorld[global]) * cw; g_rig.controls[cog].offset = inverse(cw) * app.nodeWorld[N("pelvis")]; }
    ctrlBoxLook(cog, Vec3(0.13f * H, 0.035f * H, 0.09f * H), Vec3(0, 0, 0));
    // hips (reverse spine): under the COG, it turns the pelvis alone - the chest stays where it is
    std::vector<int> legIKs;   // their poles follow the feet once the feet are placed
    int hipsC = addControl(app, N("pelvis"), 1, 0, H * 0.11f, "hips_ctrl");
    g_rig.controls[hipsC].parent = cog;
    {
        rigControlWorlds();
        Mat4 cw = orthoNormal(app.nodeWorld[N("pelvis")]);
        g_rig.controls[hipsC].local = g_rig.controls[hipsC].bindLocal = inverse(g_ctrlWorld[cog]) * cw;
        g_rig.controls[hipsC].offset = inverse(cw) * app.nodeWorld[N("pelvis")];
        g_rig.controls[cog].joint = -1; g_rig.controls[cog].con = 0;   // the COG carries everything; the hips drive the pelvis
        ctrlOffsetWorld(hipsC, Vec3(0, -0.03f * H, 0));
    }
    int chestC = -1;
    if (ikSpine && spineN >= 2) {
        rigControlWorlds();
        std::vector<int> fkc;   // FK + IK: the FK chain (made first, so it comes before what it carries)
        if (spineMode == 2) {
            // FK + IK: a chain of FK controls up the spine (circles, no joints of their own) carries the IK controls
            const float blu[3] = { 0.25f, 0.6f, 1.0f };
            int prev = cog;
            for (size_t k = 1; k < spineNames.size(); k++) {
                const int n = N(spineNames[k]); if (n < 0) continue;
                const int f = addLocator((spineNames[k] + "_fk_ctrl").c_str(), app.nodeWorld[n].translation(), 0, H * 0.14f, blu, prev);
                rigControlWorlds();
                Mat4 w = orthoNormal(app.nodeWorld[n]);
                g_rig.controls[f].local = g_rig.controls[f].bindLocal = inverse(g_ctrlWorld[prev]) * w;
                g_rig.controls[f].axis = 1;
                rx(f).joint2 = n; rx(f).sub = 3;   // an FK spine control: drives this joint when the COG's Spine is FK
                fkc.push_back(f); prev = f;
            }
        }
        Vec3 midP = app.nodeWorld[N(spineNames[spineNames.size() / 2])].translation();
        int mid = addLocator("spine_mid_ctrl", midP, 0, H * 0.1f, yel, cog);
        g_rig.controls[mid].axis = 1;
        rx(mid).kind = 4; rx(mid).sub = 1;
        chestC = addControl(app, N(chestJ), 0, 0, H * 0.11f, "chest_ctrl");
        g_rig.controls[chestC].parent = cog;
        { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[N(chestJ)]); g_rig.controls[chestC].local = g_rig.controls[chestC].bindLocal = inverse(g_ctrlWorld[cog]) * cw; g_rig.controls[chestC].offset = inverse(cw) * app.nodeWorld[N(chestJ)]; }
        rx(chestC).kind = 4; rx(chestC).sub = 2;
        RigSpineIK sik;
        for (const std::string& n : spineNames) sik.joints.push_back(N(n));
        sik.hips = hipsC; sik.mid = mid; sik.chest = chestC;
        g_spineIKs.push_back(sik);
        // the mid control rides on the COG; the chest rides on the mid (Maya spline-IK spine: turning the mid
        // carries the chest and the shoulders, the chest turns the upper body, the curve bends between)
        g_rig.controls[mid].parent = cog;
        {
            rigControlWorlds();
            const Mat4 cw = g_ctrlWorld[chestC];
            g_rig.controls[chestC].parent = mid;
            rigControlWorlds();
            g_rig.controls[chestC].local = g_rig.controls[chestC].bindLocal = inverse(g_ctrlWorld[mid]) * cw;
        }
        if (!fkc.empty()) {
            auto reparent = [&](int c, int p) {
                if (c < 0 || p < 0) return;
                rigControlWorlds();
                const Mat4 w = g_ctrlWorld[c];
                g_rig.controls[c].parent = p;
                rigControlWorlds();
                g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(g_ctrlWorld[p]) * w;
            };
            (void)reparent;   // IK / FK switch: the FK chain and the IK controls each hang from the COG on their own
        }
    } else {
        for (size_t k = 1; k < spineNames.size(); k++) {
            int c = addControl(app, N(spineNames[k]), 2, 0, H * 0.12f);
            if (spineNames[k] == chestJ) chestC = c;
            // the spine hangs from the COG, not the hips (so the hips turn on their own)
            if (k == 1 && c >= 0 && g_rig.controls[c].parent == hipsC) {
                rigControlWorlds();
                const Mat4 w = g_ctrlWorld[c];
                g_rig.controls[c].parent = cog;
                rigControlWorlds();
                g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(g_ctrlWorld[cog]) * w;
            }
        }
    }
    int headC = -1;
    for (int k = 1; k <= 4; k++) if (N("neck_0" + std::to_string(k)) >= 0) addControl(app, N("neck_0" + std::to_string(k)), 2, 0, H * 0.06f);
    if (N("head") >= 0) {
        headC = addControl(app, N("head"), 1, 2, H * 0.07f);   // moves too: the neck stretches to follow
        rigLook(headC).spare3[2] = 1.0f;
        {
            // a box floating over the head, like the Maya rig's
            const Vec3 hp = app.nodeWorld[N("head")].translation();
            const Vec3 top = N("head_end") >= 0 ? app.nodeWorld[N("head_end")].translation() : hp + Vec3(0, 0.12f * H, 0);
            ctrlBoxLook(headC, Vec3(0.065f * H, 0.022f * H, 0.065f * H), (top - hp) + Vec3(0, 0.04f * H, 0));
        }
        rx(headC).spaces[1] = -2; rx(headC).spaces[2] = chestC; rx(headC).spaces[3] = cog;
    }
    for (const RBModule& m : g_rb.mods) {
        if (!m.on) continue;
        const std::string s = rbSide(m.side);
        if (m.type == RBArm && N("hand" + s) >= 0 && N("upperarm" + s) >= 0 && N("lowerarm" + s) >= 0) {
            if (N("clavicle" + s) >= 0) addControl(app, N("clavicle" + s), 2, 0, H * 0.05f);
            int fu = addControl(app, N("upperarm" + s), 2, 0, H * 0.05f);
            int fl = addControl(app, N("lowerarm" + s), 2, 0, H * 0.042f);
            int fh = addControl(app, N("hand" + s), 2, 0, H * 0.045f);
            if (m.ikfk) {
                int ik = addIK(app, N("upperarm" + s), N("lowerarm" + s), N("hand" + s), H * 0.045f, global, -1);
                RigControlX& x = rx(ik); x.kind = 1; x.fk[0] = fu; x.fk[1] = fl; x.fk[2] = fh; x.ikfk = 1.0f;   // starts in IK (grabbing an FK control switches)
                x.spaces[1] = -2; x.spaces[2] = cog; x.spaces[3] = chestC;
                rx(g_rig.controls[ik].pole).kind = 2;
            }
            if (m.bendy) for (int sg = 0; sg < 2; sg++) {
                float col[3]; sideColor(m.side, col); for (float& c : col) c = std::min(1.0f, c * 0.6f + 0.35f);
                int b = addLocator((std::string(sg == 0 ? "upperarm_bend" : "lowerarm_bend") + s + "_ctrl").c_str(), Vec3(0, 0, 0), 6, H * 0.025f, col, -1);
                g_rig.controls[b].local = g_rig.controls[b].bindLocal = Mat4::identity();
                rx(b).kind = 3; rx(b).segA = N(sg == 0 ? "upperarm" + s : "lowerarm" + s); rx(b).segB = N(sg == 0 ? "lowerarm" + s : "hand" + s);
            }
        }
        if (m.type == RBHand && N("hand" + s) >= 0) {
            static const char* fn[5] = { "thumb", "index", "middle", "ring", "pinky" };
            int fingerFK[5][3]; for (auto& r : fingerFK) r[0] = r[1] = r[2] = -1;
            for (int f = 0; f < 5; f++) for (int k = 0; k <= 3; k++) {
                // k 0: the metacarpal (when the hand has them) - it rides on the hand and carries the finger
                const int mcN = N(std::string(fn[f]) + "_meta" + s);
                int n = k == 0 ? mcN : N(std::string(fn[f]) + "_0" + std::to_string(k) + s);
                if (n < 0) continue;
                int c = addControl(app, n, 2, 0, H * (k == 0 ? 0.016f : 0.012f));
                if (k == 0 || (k == 1 && mcN < 0)) {
                    rx(c).sub = 0;
                    rx(c).joint2 = N("hand" + s);
                    rx(c).pad[0] = 1.0f;
                    rigControlWorlds();
                    g_rig.controls[c].parent = -1;
                    g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(orthoNormal(app.nodeWorld[N("hand" + s)])) * orthoNormal(app.nodeWorld[n]);
                }
                if (k >= 1) fingerFK[f][k - 1] = c;
            }
            addFingerAttrCtrl(app, N("hand" + s), m.side, H);
            if (m.ikFingers) for (int f = 0; f < 5; f++) {
                const int j1 = N(std::string(fn[f]) + "_01" + s), j2 = N(std::string(fn[f]) + "_02" + s), j3 = N(std::string(fn[f]) + "_03" + s);
                if (j1 < 0 || j2 < 0 || j3 < 0 || fingerFK[f][0] < 0) continue;
                const int hand = N("hand" + s);
                const Mat4 hw = orthoNormal(app.nodeWorld[hand]);
                int ik = addIK(app, j1, j2, j3, H * 0.014f, -1);
                RigControlX& x = rx(ik); x.kind = 1; x.fk[0] = fingerFK[f][0]; x.fk[1] = fingerFK[f][1]; x.fk[2] = fingerFK[f][2]; x.ikfk = 1.0f;
                // the handle and its pole ride on the hand
                for (int q : { ik, g_rig.controls[ik].pole }) {
                    if (q < 0) continue;
                    rigControlWorlds();
                    const Mat4 wq = g_ctrlWorld[q];
                    rx(q).joint2 = hand; rx(q).pad[0] = 1.0f;
                    g_rig.controls[q].parent = -1;
                    g_rig.controls[q].local = g_rig.controls[q].bindLocal = inverse(hw) * wq;
                }
                rx(g_rig.controls[ik].pole).kind = 2;
                // the pole close to the finger (above the knuckle), not out at arm's length
                RigControl& pc = g_rig.controls[g_rig.controls[ik].pole];
                const Vec3 a = app.nodeWorld[j1].translation(), b = app.nodeWorld[j2].translation(), e = app.nodeWorld[j3].translation();
                Vec3 out = b - (a + (e - a) * 0.5f);
                if (length(out) < 1e-4f) out = Vec3(0, 1, 0);
                const Vec3 pp = b + normalize(out) * (length(b - a) + length(e - b)) * 1.2f;
                pc.local = pc.bindLocal = inverse(hw) * translation(pp);
            }
        }
        if (m.type == RBLeg && N("foot" + s) >= 0 && N("thigh" + s) >= 0 && N("calf" + s) >= 0) {
            int fu = addControl(app, N("thigh" + s), 2, 0, H * 0.06f);
            int fl = addControl(app, N("calf" + s), 2, 0, H * 0.05f);
            int ff = addControl(app, N("foot" + s), 2, 0, H * 0.045f);
            int ft = N("ball" + s) >= 0 ? addControl(app, N("ball" + s), 2, 7, H * 0.022f) : -1;
            if (ft >= 0) {
                rx(ft).joint2 = N("foot" + s); rx(ft).pad[0] = 1.0f;
                g_rig.controls[ft].parent = -1;
                g_rig.controls[ft].local = g_rig.controls[ft].bindLocal = inverse(orthoNormal(app.nodeWorld[N("foot" + s)])) * orthoNormal(app.nodeWorld[N("ball" + s)]);
            }
            if (m.ikfk) {
                int ik = addIK(app, N("thigh" + s), N("calf" + s), N("foot" + s), H * 0.05f, global, 1);
                RigControlX& x = rx(ik); x.kind = 8; x.fk[0] = fu; x.fk[1] = fl; x.fk[2] = ff; x.ikfk = 1.0f; x.joint2 = N("ball" + s);
                x.spaces[1] = -2; x.spaces[2] = cog;
                rx(g_rig.controls[ik].pole).kind = 2;
                legIKs.push_back(ik);
                // the IK foot: a flat box under the foot, facing forward
                g_rig.controls[ik].shape = 5; g_rig.controls[ik].axis = 1;
                Mat4 fw = translation(app.nodeWorld[N("foot" + s)].translation());
                rigControlWorlds();
                Mat4 pw = g_ctrlWorld[global];
                g_rig.controls[ik].local = g_rig.controls[ik].bindLocal = inverse(pw) * fw;
                g_rig.controls[ik].offset = inverse(fw) * app.nodeWorld[N("foot" + s)];
            }
            if (m.bendy) for (int sg = 0; sg < 2; sg++) {
                float col[3]; sideColor(m.side, col); for (float& c : col) c = std::min(1.0f, c * 0.6f + 0.35f);
                int b = addLocator((std::string(sg == 0 ? "thigh_bend" : "calf_bend") + s + "_ctrl").c_str(), Vec3(0, 0, 0), 6, H * 0.03f, col, -1);
                g_rig.controls[b].local = g_rig.controls[b].bindLocal = Mat4::identity();
                rx(b).kind = 3; rx(b).segA = N(sg == 0 ? "thigh" + s : "calf" + s); rx(b).segB = N(sg == 0 ? "calf" + s : "foot" + s);
            }
        }
        if (m.type == RBChain) {
            const std::string nm = m.name.empty() ? std::string("tail") : m.name;
            for (int k = 1; k <= std::max(2, m.count); k++) { int n = N(nm + "_0" + std::to_string(k)); if (n >= 0) addControl(app, n, 2, 0, H * 0.035f); }
        }
    }
    // face controls: they ride on the head joint (lower lip / chin on the jaw)
    if (face && N("head") >= 0 && N("jaw") >= 0) {
        rigControlWorlds();
        auto follow = [&](int c, int nodeF) {
            rigControlWorlds();
            Mat4 cw = g_ctrlWorld[c];
            rx(c).joint2 = nodeF; rx(c).pad[0] = 1.0f;
            g_rig.controls[c].parent = -1;
            g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(orthoNormal(app.nodeWorld[nodeF])) * cw;
        };
        auto loc = [&](const std::string& name, const Vec3& p, int side, float size, int shape) {
            float col[3]; sideColor(side, col);
            int c = addLocator(name.c_str(), p, shape, size, col, -1);
            g_rig.controls[c].axis = 2;
            rigControlWorlds();
            return c;
        };
        const float fz = 0.03f * H;
        int jawC = addControl(app, N("jaw"), 2, 1, H * 0.035f);
        follow(jawC, N("head"));
        // eye aim: a master in front of the face with one target per eye
        if (N("eye_l") >= 0 && N("eye_r") >= 0) {
            Vec3 el = app.nodeWorld[N("eye_l")].translation(), er = app.nodeWorld[N("eye_r")].translation();
            Vec3 c = (el + er) * 0.5f + Vec3(0, 0, 0.35f * H);
            int master = loc("eyes_aim_ctrl", c, 0, H * 0.035f, 1);
            follow(master, N("head"));
            rx(master).kind = 6; rx(master).sub = -1;
            for (int sd = 1; sd <= 2; sd++) {
                const int en = N(sd == 1 ? "eye_l" : "eye_r");
                Vec3 p = app.nodeWorld[en].translation() + Vec3(0, 0, 0.35f * H);
                int e = loc(std::string("eye_aim") + rbSide(sd) + "_ctrl", p, sd, H * 0.014f, 0);
                rigControlWorlds();
                g_rig.controls[e].parent = master;
                g_rig.controls[e].local = g_rig.controls[e].bindLocal = inverse(g_ctrlWorld[master]) * translation(p);
                g_rig.controls[e].joint = en; g_rig.controls[e].con = 0;
                rx(e).kind = 6; rx(e).sub = en;
                rigControlWorlds();
                rx(e).rest = g_ctrlWorld[e];
            }
        }
        for (int sd = 1; sd <= 2; sd++) {
            const std::string q = rbSide(sd);
            for (int up = 0; up < 2; up++) {
                const std::string lj = std::string("eye") + (up == 0 ? "lid_upper" : "lid_lower") + q;
                const RBGuide* g = G(std::string(up == 0 ? "lid_upper" : "lid_lower") + q);
                if (N(lj) < 0 || !g) continue;
                int c = loc(lj + "_ctrl", g->pos + Vec3(0, 0, fz), sd, H * 0.008f, 1);
                follow(c, N("head"));
                rx(c).kind = 7; rx(c).sub = up; rx(c).joint2 = N(lj); rx(c).pad[0] = 0.0f;
                rx(c).pad[1] = (float)N("head");
            }
            if (N("cheek" + q) >= 0) { int c = addControl(app, N("cheek" + q), 1, 3, H * 0.012f); follow(c, N("head")); }
        }
        if (N("nose") >= 0) { int c = addControl(app, N("nose"), 1, 3, H * 0.012f); follow(c, N("head")); }
        // ribbons
        auto ribbon = [&](const std::vector<std::string>& joints, const std::vector<float>& ju, const std::vector<std::pair<int, float>>& drivers) {
            RigRibbon rb;
            for (size_t k = 0; k < joints.size(); k++) {
                int n = N(joints[k]); if (n < 0) continue;
                int par = sc.nodeParents[n];
                rb.joints.push_back(n); rb.ju.push_back(ju[k]);
                rb.restLocal.push_back(inverse(sc.restWorld(par)) * sc.restWorld(n));
            }
            for (auto& d : drivers) { rb.drivers.push_back(d.first); rb.du.push_back(d.second); }
            g_ribbons.push_back(rb);
        };
        for (int sd = 1; sd <= 2; sd++) {
            const std::string q = rbSide(sd);
            if (browJ[sd].size() == 5) {
                std::vector<std::pair<int, float>> dr;
                const char* bn[3] = { "brow_in", "brow_mid", "brow_out" };
                for (int k = 0; k < 3; k++) {
                    int c = loc(std::string(bn[k]) + q + "_ctrl", G(bn[k] + q)->pos + Vec3(0, 0, fz), sd, H * 0.01f, 3);
                    follow(c, N("head"));
                    rx(c).kind = 5; dr.push_back({ c, k * 0.5f });
                }
                ribbon(browJ[sd], { 0, 0.25f, 0.5f, 0.75f, 1.0f }, dr);
            }
        }
        if (lipUpJ.size() == 7 && lipLowJ.size() == 5) {
            int cr = loc("lip_corner_r_ctrl", G("lip_corner_r")->pos + Vec3(0, 0, fz), 2, H * 0.009f, 3); follow(cr, N("head"));
            int cl = loc("lip_corner_l_ctrl", G("lip_corner_l")->pos + Vec3(0, 0, fz), 1, H * 0.009f, 3); follow(cl, N("head"));
            int um = loc("lip_upper_ctrl", G("lip_upper_mid")->pos + Vec3(0, 0, fz), 0, H * 0.009f, 3); follow(um, N("head"));
            int lm = loc("lip_lower_ctrl", G("lip_lower_mid")->pos + Vec3(0, 0, fz), 0, H * 0.009f, 3); follow(lm, N("jaw"));
            int ur = -1, ul = -1, lr = -1, ll = -1;
            if (G("lip_upper_r")) { ur = loc("lip_upper_r_ctrl", G("lip_upper_r")->pos + Vec3(0, 0, fz), 2, H * 0.006f, 3); follow(ur, N("head")); }
            if (G("lip_upper_l")) { ul = loc("lip_upper_l_ctrl", G("lip_upper_l")->pos + Vec3(0, 0, fz), 1, H * 0.006f, 3); follow(ul, N("head")); }
            if (G("lip_lower_r")) { lr = loc("lip_lower_r_ctrl", G("lip_lower_r")->pos + Vec3(0, 0, fz), 2, H * 0.006f, 3); follow(lr, N("jaw")); }
            if (G("lip_lower_l")) { ll = loc("lip_lower_l_ctrl", G("lip_lower_l")->pos + Vec3(0, 0, fz), 1, H * 0.006f, 3); follow(ll, N("jaw")); }
            for (int c : { cr, cl, um, lm, ur, ul, lr, ll }) if (c >= 0) rx(c).kind = 5;
            std::vector<std::pair<int, float>> du = { { cr, 0.0f }, { um, 0.5f }, { cl, 1.0f } }, dl = { { cr, 0.0f }, { lm, 0.5f }, { cl, 1.0f } };
            if (ur >= 0) du.push_back({ ur, 0.25f });
            if (ul >= 0) du.push_back({ ul, 0.75f });
            if (lr >= 0) dl.push_back({ lr, 0.25f });
            if (ll >= 0) dl.push_back({ ll, 0.75f });
            ribbon(lipUpJ, { 0, 1 / 6.0f, 2 / 6.0f, 0.5f, 4 / 6.0f, 5 / 6.0f, 1.0f }, du);
            ribbon(lipLowJ, { 1 / 6.0f, 2 / 6.0f, 0.5f, 4 / 6.0f, 5 / 6.0f }, dl);
        }
    }
    // leg poles follow their IK foot (Space: Parent = the foot, World, COG), like the Maya rig
    for (int ik : legIKs) poleFollowsFoot(ik, cog);
    // right side behaves as the mirror of the left (both arms out with the same rotation)
    rigMirrorBehavior(firstCtrl);
    rigLookPolish(app, H);
    rigSetHinges(app, firstCtrl);   // elbows and knees bend about one axis
    rigFreezeOffsets(firstCtrl);   // offset groups: every control starts at 0 0 0
    // remember every control's rest (this character's new ones), and whose they are
    rigControlWorlds();
    for (int i = firstCtrl; i < (int)g_rig.controls.size(); i++) {
        if (rx(i).kind != 6 || rx(i).sub < 0) rx(i).rest = g_ctrlWorld[i];
        setCtrlOwner(i, owner);
    }
    g_rig.on = true;
    g_rig.show = true;
    g_rb.editing = false;
    app.settings.showJoints = false;
    app.timeJumped = true;
    app.physics.setup(sc); app.physics.markDirty();
    // joints were numbered in: older undo steps no longer fit the stage
    app.undoStack.clear(); app.redoStack.clear(); app.undoValid = false;
    int nj = 0; for (const Joint& j : sc.joints) if (j.owner == owner) nj++;
    char b[512];
    snprintf(b, sizeof(b), "Rig built on %s: %d joints, %d controls%s.\nSelect a control to pose it (S keys it). IK/FK, spaces and foot roll: the Controls panel.\n"
             "Mocap: Rig Builder > Animation > Retarget mocap onto this rig.",
             rbCharName(app, owner).c_str(), nj, (int)g_rig.controls.size() - firstCtrl,
             fileSkel ? (g_rbRebindFile ? " on the file's own skeleton, skin rebound (heat map, clothes copy the body)" : " on the file's own skeleton and skin") : g_rb.bindSkin ? ", skin bound by distance (paint weights to fix)" : "");
    app.message = b;
    if (!fileSkel) rbApplyTemplate(app, owner);
    // Rebind skin, unless set by hand: on when the character has no skin yet, off when it came skinned (a rig from
    // Maya, Unreal, Mixamo keeps its own weights)
    if (fileSkel && !g_rbRebindSet) { const int b0 = characterBodyMesh(app, owner); g_rbRebindFile = !(b0 >= 0 && sc.meshes[b0].skinned); }
    if (fileSkel && g_rbRebindFile) rebindCharacter(app, owner);
    else if (fileSkel) {
        // the file's skin stays exactly as it is; only meshes that have none yet (clothes added later) copy the body's
        const int body = characterBodyMesh(app, owner);
        int added = 0;
        if (body >= 0 && sc.meshes[body].skinned)
            for (int i = 0; i < (int)sc.meshes.size(); i++) {
                const Mesh& m = sc.meshes[i];
                if (i == body || m.deleted || m.prop || m.skinned || m.role != 0 || std::max(0, m.owner) != owner) continue;
                if (copySkinFromMesh(app, i, body)) added++;
            }
        if (added) app.message += "\n" + std::to_string(added) + " unskinned mesh(es) copied the body's weights.";
    }
    if (g_rbCtrlStyle == 1 && owner == 0) {
        const std::string built = app.message;
        quickAutoRigOnBuilt(app);
        if (app.message.empty() || app.message == built) app.message = built + "\nControls: Quick auto-rig's.";
        return;
    }
    afterRigBuilt(app);
}

// IK / FK matching and space switching (keep the pose where it is)
// A matched control is keyed when it's animated (or Auto key is on): otherwise its curves put it back
// on the next frame and the switch lands on top of the old pose.
static void keyMatched(App& app, int i, bool trs, std::initializer_list<const char*> attrs = {}) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    const std::string obj = "ctrl:" + std::to_string(i);
    if (!app.autoKey && !objectHasKeys(app, obj)) return;
    if (trs) for (const ChanInfo& ch : objectChannels(obj)) { std::string o, a; splitChan(ch.id, o, a); if (trsIndex(a) >= 0) setKey(app, ch.id, app.time); }
    for (const char* a : attrs) { const std::string id = obj + "." + a; if (app.autoKey || app.curves.count(id)) setKey(app, id, app.time); }
}

void rbMatchIKtoFK(App& app, int ik) {
    const RigControl& c = g_rig.controls[ik];
    if (c.joint < 0 || c.joint >= (int)app.nodeWorld.size()) return;
    RigControlX& x = rx(ik);
    // the reverse foot starts flat: its pivots would move the matched foot off the FK one
    if (x.kind == 8) {
        x.roll = 0;
        RigLook& fl = rigLook(ik);
        fl.bank = fl.heelTwist = fl.toeTwist = fl.toeTap = 0; fl.spare2[0] = fl.spare2[1] = fl.spare2[2] = 0;
    }
    rigControlWorlds();
    Mat4 hw = app.nodeWorld[c.joint] * inverse(c.offset);
    g_rig.controls[ik].local = inverse(ctrlParentWorld(ik)) * hw;
    rigControlWorlds();   // a leg's pole rides on the foot: it needs the foot's new place first
    if (c.pole >= 0) {
        Vec3 pa = app.nodeWorld[c.ikUpper].translation(), pb = app.nodeWorld[c.ikLower].translation(), pc = app.nodeWorld[c.joint].translation();
        Vec3 out = pb - (pa + pc) * 0.5f;
        const float chain = length(pb - pa) + length(pc - pb);
        if (length(out) < chain * 0.02f) {
            // (nearly) straight: keep the pole on the side it's on now, square to the limb
            const Vec3 dir = normalize(pc - pa), cur = g_ctrlWorld[c.pole].translation() - pb;
            out = cur - dir * dot(cur, dir);
            if (length(out) < 1e-5f) out = x.kind == 8 ? g_rigForward : g_rigForward * -1.0f;
        }
        const Vec3 pp = pb + normalize(out) * chain * 0.6f;
        Mat4 pw = g_ctrlWorld[c.pole]; pw.m[0][3] = pp.x; pw.m[1][3] = pp.y; pw.m[2][3] = pp.z;
        g_rig.controls[c.pole].local = inverse(ctrlParentWorld(c.pole)) * pw;
        rigControlWorlds();
    }
    x.ikfk = 1.0f;
    keyMatched(app, ik, true, { "ikfk", "roll", "bank", "heelTwist", "toeTwist", "toeTap", "ballRoll", "toeRoll", "heelRoll" });
    keyMatched(app, c.pole, true);
    app.timeJumped = true;
}

void rbMatchFKtoIK(App& app, int ik) {
    const RigControlX& x = rx(ik);
    const RigControl& c = g_rig.controls[ik];
    const int nodes[3] = { c.ikUpper, c.ikLower, c.joint };
    for (int k = 0; k < 3; k++) {
        const int f = x.fk[k];
        if (f < 0 || nodes[k] < 0) continue;
        rigControlWorlds();
        Mat4 want = app.nodeWorld[nodes[k]] * inverse(g_rig.controls[f].offset);
        g_rig.controls[f].local = inverse(ctrlParentWorld(f)) * want;
        hingeLimit(f, g_rig.controls[f].local);
        rigControlWorlds();
        // the elbow / knee only turns on its hinge, so what the IK bent off that axis is lost and the FK wrist /
        // ankle would land beside the IK one: swing the upper control about the shoulder / hip so the end lands
        // on the IK wrist / ankle (Maya's match does the same with its pole), then the hand / foot matches exactly
        if (k == 1 && x.fk[0] >= 0 && x.fk[2] >= 0 && c.joint >= 0 && c.joint < (int)app.nodeWorld.size()) {
            const int up = x.fk[0], end = x.fk[2];
            const Vec3 hip = g_ctrlWorld[up].translation();
            const Vec3 cur = (g_ctrlWorld[end] * g_rig.controls[end].offset).translation();
            const Vec3 tgt = app.nodeWorld[c.joint].translation();
            if (length(cur - hip) > 1e-5f && length(tgt - hip) > 1e-5f) {
                const Mat4 d = rotBetween(normalize(cur - hip), normalize(tgt - hip));
                const Mat4 w0 = g_ctrlWorld[up];
                // d turns w0's axes (scale kept: d is a pure turn)
                Mat4 nw = d * w0;
                nw.m[0][3] = hip.x; nw.m[1][3] = hip.y; nw.m[2][3] = hip.z;
                g_rig.controls[up].local = inverse(ctrlParentWorld(up)) * nw;
                rigControlWorlds();
            }
        }
    }
    rx(ik).ikfk = 0.0f;
    keyMatched(app, ik, false, { "ikfk" });
    for (int k = 0; k < 3; k++) keyMatched(app, x.fk[k], true);
    app.timeJumped = true;
}

void rbSetSpace(App& app, int i, int slot) {
    rigControlWorlds();
    Mat4 keep = g_ctrlWorld[i];
    rx(i).space = (float)slot;
    g_rig.controls[i].local = inverse(ctrlParentWorld(i)) * keep;
    if (app.autoKey) { setKey(app, "ctrl:" + std::to_string(i) + ".space", app.time); }
    app.timeJumped = true;
}

// Which character the builder works on
void rbSetTarget(App& app, int owner) {
    (void)app;
    if (owner == g_rbOwner) return;
    rbStash();
    rbLoad(owner);
    g_rb.editing = !g_rb.g.empty() && g_rb.editing;
}

// Does this character carry a Rig Builder rig (controls of its own)?
static bool rbHasRig(int owner) {
    for (int i = 0; i < (int)g_rig.controls.size(); i++) if (ctrlOwner(i) == owner) return true;
    return false;
}

// Remove rig: the controls and the built skeleton go; the character's own skeleton (from its file)
// and its skin come back, or - for a mesh that had none - it's a plain mesh again.
static void rbRemoveRig(App& app, int owner, bool keepMeshes) {
    Scene& sc = app.scene;
    rigRemoveOwner(app, owner);
    g_rig.on = false;
    computePose(app, app.time, 0.0f);
    const int fileEnd = rbFileNodeEnd(sc, owner);
    const int first = owner > 0 && owner - 1 < (int)sc.extras.size() ? sc.extras[owner - 1].nodeOffset : 0;
    std::set<int> built;
    for (int j = 0; j < (int)sc.joints.size(); j++) {
        const Joint& J = sc.joints[j];
        if (sc.nodeOwner(J.node) != owner) continue;
        if (J.node >= fileEnd) built.insert(J.node);
    }
    // meshes on the built joints: their file skin back, or frozen as plain meshes
    for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
        Mesh& m = sc.meshes[mi];
        if (m.deleted || !m.skinned) continue;
        bool onBuilt = false;
        for (int b : m.boneNodes) if (built.count(b)) { onBuilt = true; break; }
        if (!onBuilt) continue;
        auto bk = g_rbBackup.find(mi);
        if (keepMeshes && bk != g_rbBackup.end() && bk->second.vertices.size() > 0) {
            pushGeoUndo(app, mi, "Remove rig");
            const RBMeshBackup& b = bk->second;
            m.vertices = b.vertices; m.indices = b.indices; m.parts = b.parts;
            m.boneNodes = b.boneNodes; m.geometryToBone = b.geometryToBone;
            m.instanceNodes = b.instanceNodes; m.geometryToNode = b.geometryToNode;
            m.skinned = b.skinned; m.prop = b.prop; m.localMin = b.localMin; m.localMax = b.localMax;
            m.subdivApplied = 0; m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear();
            m.boneBoxMin.clear(); m.boneBoxMax.clear();
            m.edited = false;
            app.renderer.uploadMesh(sc, mi);
            g_rbBackup.erase(bk);
        } else {
            unbindSkin(app, mi);
            m.prop = false;
        }
    }
    // the built joints aside, the character's own skeleton back
    for (int j = 0; j < (int)sc.joints.size(); j++) {
        const int node = sc.joints[j].node;
        if (sc.nodeOwner(node) != owner) continue;
        if (node >= fileEnd) {
            if (sc.joints[j].owner >= 0) { rbSetJointOwner(sc, j, -1); if (std::find(g_rb.retired.begin(), g_rb.retired.end(), j) == g_rb.retired.end()) g_rb.retired.push_back(j); }
        } else if (node >= first && sc.joints[j].owner < 0 && keepMeshes) {
            rbSetJointOwner(sc, j, owner);
            g_rb.retired.erase(std::remove(g_rb.retired.begin(), g_rb.retired.end(), j), g_rb.retired.end());
        }
    }
    g_rig.on = !g_rig.controls.empty();
    app.renderer.invalidateRayTracing();
    app.physics.setup(sc); app.physics.markDirty();
    app.timeJumped = true;
    computePose(app, app.time, 0.0f);
}

// Outliner > Delete on a whole character
void rbRemoveCharacter(App& app, int owner) {
    Scene& sc = app.scene;
    if (owner > 0 && (owner - 1 >= (int)sc.extras.size() || sc.extras[owner - 1].removed)) return;
    rigRemoveOwner(app, owner);
    for (int j = 0; j < (int)sc.joints.size(); j++)
        if (sc.joints[j].owner >= 0 && sc.nodeOwner(sc.joints[j].node) == owner) {
            rbSetJointOwner(sc, j, -1);
            if (std::find(g_rb.retired.begin(), g_rb.retired.end(), j) == g_rb.retired.end()) g_rb.retired.push_back(j);
        }
    for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
        Mesh& m = sc.meshes[mi];
        if (m.deleted || m.owner != owner || (owner == 0 && m.prop && !m.skinned)) continue;
        m.deleted = true; m.visible = false;
        if (mi < (int)app.physics.clothMeshes.size()) app.physics.clothMeshes[mi].enabled = false;
        for (App::Group& g : app.groups)
            if (g.kind == App::GroupMeshes) g.members.erase(std::remove(g.members.begin(), g.members.end(), mi), g.members.end());
    }
    if (owner > 0) sc.extras[owner - 1].removed = true;
    // its guides go too; the builder moves to a character that's still here
    if (owner == g_rbOwner) { g_rb.g.clear(); g_rb.editing = false; g_rb.drag = g_rb.hover = g_rb.sel = -1; }
    g_rbChars.erase(owner);
    g_rig.on = !g_rig.controls.empty();
    app.physics.setup(sc); app.physics.markDirty();
    app.renderer.invalidateRayTracing();
    app.timeJumped = true;
}

// Retarget mocap onto the rig (like the Maya Biped Rig Builder): the FBX's animation is matched onto this
// character's skeleton by joint names, then baked onto its controls - a key per frame you can edit.
static void rbRetargetMocap(App& app, int owner) {
    Scene& sc = app.scene;
    std::string p = openFileDialog(app.hwnd, L"Animation (*.fbx)\0*.fbx;*.FBX\0All files\0*.*\0");
    if (p.empty()) return;
    std::string err;
    int matched = 0, total = 0, added = 0;
    if (owner == 0) {
        added = sc.importAnimation(p, err, matched, total);
        if (added > 0) sc.selectClip((int)sc.clips.size() - added);
    } else added = sc.importAnimationFor(owner - 1, p, err, matched, total);
    if (added == 0) { app.message = "Could not use that animation:\n\n" + err; return; }
    app.time = sc.timeBegin();
    app.timeJumped = true;
    bakeClipToRig(app, owner);
    char b[256];
    snprintf(b, sizeof(b), "\n\n%d of %d joints matched the mocap. Joints with no partner keep their rest pose.", matched, total);
    app.message += b;
    app.exportStart = frameOf(app, sc.timeBegin());
    app.exportEnd = frameOf(app, sc.timeEnd());
}

// The panel
void rigBuilderPanel(App& app) {
    if (!beginSection("Rig builder")) return;
    Scene& sc = app.scene;
    // which character: any on the stage can have its own rig
    {
        std::vector<int> chars;
        if (rbCharAlive(app, 0)) chars.push_back(0);
        for (int k = 0; k < (int)sc.extras.size(); k++) if (rbCharAlive(app, k + 1)) chars.push_back(k + 1);
        if (!chars.empty() && std::find(chars.begin(), chars.end(), g_rbOwner) == chars.end()) rbSetTarget(app, chars[0]);
        // selecting a character (or one of its meshes) points the builder at it
        {
            static int lastSel = -2;
            int selOwner = -1;
            if (app.selKind == App::SelCharacter) selOwner = 0;
            else if (app.selKind == App::SelExtra) selOwner = app.selIndex + 1;
            else if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)sc.meshes.size() && rbCharMesh(sc.meshes[app.selIndex], sc.meshes[app.selIndex].owner))
                selOwner = sc.meshes[app.selIndex].owner;
            if (selOwner >= 0 && selOwner != lastSel && std::find(chars.begin(), chars.end(), selOwner) != chars.end() && g_rb.drag < 0) rbSetTarget(app, selOwner);
            lastSel = selOwner;
        }
        if (chars.empty()) {
            ImGui::TextWrapped("No character on the stage. Import one (File > Open, or Import > Add as a character) to rig it.");
            endSection();
            return;
        }
        leftLabel("Character");
        std::string cur = rbCharName(app, g_rbOwner) + (rbHasRig(g_rbOwner) ? "  (rigged)" : "");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##rbchar", cur.c_str())) {
            for (int o : chars) {
                std::string nm = rbCharName(app, o) + (rbHasRig(o) ? "  (rigged)" : "");
                ImGui::PushID(o);
                if (ImGui::Selectable(nm.c_str(), o == g_rbOwner)) rbSetTarget(app, o);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("Every character on the stage can have its own rig: pick one, place its guides and build.\nThe other characters' rigs stay as they are.");
    }
    if (g_rb.mods.empty()) rbDefaultModules();
    const bool hasFile = rbHasFileSkeleton(app, g_rbOwner);
    if (hasFile) {
        static const char* modes[] = { "Its own skeleton", "New skeleton from guides" };
        int mode = g_rb.useFileSkeleton ? 0 : 1;
        if (lCombo("Rig", &mode, modes, 2)) g_rb.useFileSkeleton = mode == 0;
        helpMarker("Its own skeleton: the controls drive the joints and skin from its file (Mixamo, Unreal, HumanIK names) - no guides needed.\nNew skeleton: place guides, and Stager builds joints and binds the skin.");
    }
    const bool fileMode = hasFile && g_rb.useFileSkeleton;
    const float w3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    if (fileMode) ImGui::BeginDisabled();
    if (ImGui::Button(g_rb.g.empty() ? "Start guides" : "Fit to mesh", ImVec2(w3, 0))) {
        if (g_rb.g.empty()) { rbRegenerate(); rbFit(app); g_rb.editing = true; g_rb.show = true; g_rbFrameNextView = true; rbView(app, 0); }
        else if (ImGui::GetIO().KeyShift) { rbFit(app); g_rb.editing = true; g_rb.show = true; }
        else { rbCentreInMesh(app); g_rb.editing = true; g_rb.show = true; }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(g_rb.g.empty() ? "Places every guide on the character from its height, arm span and shape."
        : "Centres each guide inside the mesh around it (across its bone), keeping where you put it along the bone.\nShift-click: place every guide again from scratch.");
    ImGui::SameLine();
    if (ImGui::Button("Front view", ImVec2(w3, 0))) rbView(app, 0);
    ImGui::SameLine();
    if (ImGui::Button("Side view", ImVec2(w3, 0))) rbView(app, 1);
    if (fileMode) ImGui::EndDisabled();
    if (!g_rb.g.empty() && !fileMode) {
        lCheckbox("Edit guides", &g_rb.editing);
        helpMarker("Drag a circle to move it (mirrored to the other side). Shift-drag moves it and everything below it.\nAlt + mouse still orbits / pans. Blue = left, red = right, yellow = centre.");
        if (lCheckbox("Symmetry", &g_rb.symmetry) && g_rb.symmetry) {
            // back on: centre guides onto the centre line, right side mirrored from the left
            for (RBGuide& gg : g_rb.g)
                if (gg.side == 0 && !(gg.mod >= 0 && gg.mod < (int)g_rb.mods.size() && g_rb.mods[gg.mod].type == RBChain)) gg.pos.x = g_rb.origin.x;
            for (RBGuide& gg : g_rb.g) if (gg.side == 2 && gg.mirror >= 0) { const Vec3& o = g_rb.g[gg.mirror].pos; gg.pos = Vec3(2 * g_rb.origin.x - o.x, o.y, o.z); }
        }
        helpMarker("Left and right mirror across the character's centre line, and the spine, neck, head and face-centre\nguides stay on it (they only move up / down and forward / back).");
        if (subFold("Guide options", false)) {
        lCheckbox("Guide names", &g_rbShowNames);
        lSliderFloat("Guide size", &g_rb.guideSize, 0.5f, 2.5f, "%.1fx");
        if (ImGui::SmallButton("Snap centre to world X = 0")) {
            const float d = -g_rb.origin.x;
            g_rb.origin.x = 0.0f;
            (void)d;
            for (RBGuide& gg : g_rb.g)
                if (gg.side == 0 && !(gg.mod >= 0 && gg.mod < (int)g_rb.mods.size() && g_rb.mods[gg.mod].type == RBChain)) gg.pos.x = 0.0f;
            for (RBGuide& gg : g_rb.g) if (gg.side == 2 && gg.mirror >= 0) { const Vec3& o = g_rb.g[gg.mirror].pos; gg.pos = Vec3(-o.x, o.y, o.z); }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The centre line exactly on the world's X = 0 (for a character modelled at the origin).");
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove guides")) { g_rb.g.clear(); g_rb.editing = false; g_rb.drag = g_rb.hover = g_rb.sel = -1; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Takes the guides off (the mesh is left as it is). Start guides puts them back.");
        }
    }
    // modules (Auto-Rig Pro style): each part on / off with its options
    // open while setting up; folded once the character is rigged (the list is long)
    if (subFold("Modules", !rbHasRig(g_rbOwner))) {
        bool changed = false;
        int remove = -1;
        // easy to read: boxes with a visible edge, modules that are off greyed out
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.55f, 0.60f, 0.9f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.26f, 0.26f, 0.28f, 1.0f));
        for (int mi = 0; mi < (int)g_rb.mods.size(); mi++) {
            RBModule& m = g_rb.mods[mi];
            ImGui::PushID(mi);
            std::string label = std::string(kRBModNames[m.type]) + (m.side == 1 ? " (left)" : m.side == 2 ? " (right)" : "") + (m.type == RBChain ? " - " + m.name : "");
            changed |= ImGui::Checkbox("##on", &m.on);
            ImGui::SameLine();
            if (!m.on) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            bool open = ImGui::TreeNode(label.c_str());
            if (!m.on) ImGui::PopStyleColor();
            if (m.type == RBChain) { ImGui::SameLine(); if (ImGui::SmallButton("x")) remove = mi; }
            if (open) {
                if (m.type == RBSpine) {
                    changed |= ImGui::SliderInt("Spine joints", &m.count, 1, 6);
                    int sm = std::min<int>(m.spineMode, 2);
                    const char* modes[] = { "FK", "IK", "IK / FK switch" };
                    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
                    if (ImGui::Combo("Spine controls", &sm, modes, 3)) m.spineMode = (uint8_t)sm;
                    ImGui::SetItemTooltip("FK: a control per spine joint.\nIK: hips / mid / chest on a curve.\nIK / FK switch: both sets, switched on the COG (like the arms) - the pose carries over when you switch.");
                }
                if (m.type == RBNeck) changed |= ImGui::SliderInt("Neck joints", &m.count, 1, 4);
                if (m.type == RBArm || m.type == RBLeg) {
                    ImGui::SliderInt("Twist joints", &m.twist, 0, 4);
                    ImGui::Checkbox("Bendy (mid controls)", &m.bendy);
                    ImGui::Checkbox("IK / FK", &m.ikfk);
                }
                if (m.type == RBHand) {
                    static const char* fn[5] = { "Thumb", "Index", "Middle", "Ring", "Pinky" };
                    for (int f = 0; f < 5; f++) { if (f) ImGui::SameLine(); changed |= ImGui::Checkbox(fn[f], &m.fingers[f]); }
                    changed |= ImGui::Checkbox("Metacarpals", &m.metacarpals);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("A palm bone before each finger (Jigsaw: index_meta_l), so the finger keeps its three joints\nand the palm can cup. Each gets a control that carries its finger.");
                    ImGui::Checkbox("IK fingers", &m.ikFingers);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Each finger also gets an IK handle at its last knuckle (with a pole), riding on the hand:\nplant fingertips on a prop or the floor. IK/FK blends per finger, like the arms.");
                }
                if (m.type == RBChain) {
                    char buf[48]; snprintf(buf, sizeof(buf), "%s", m.name.c_str());
                    if (ImGui::InputText("Name", buf, sizeof(buf))) { m.name = buf; changed = true; }
                    changed |= ImGui::SliderInt("Joints", &m.count, 2, 12);
                    if (ImGui::BeginCombo("Hangs from", m.parentGuide.c_str())) {
                        for (const RBGuide& g : g_rb.g) if (ImGui::Selectable(g.name.c_str(), g.name == m.parentGuide)) { m.parentGuide = g.name; changed = true; }
                        ImGui::EndCombo();
                    }
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (remove >= 0) { g_rb.mods.erase(g_rb.mods.begin() + remove); changed = true; }
    {
            // bendy limbs for every arm and leg at once (each module has its own box too)
            bool anyB = false, allB = true, anyLimb = false;
            for (const RBModule& m : g_rb.mods) if (m.type == RBArm || m.type == RBLeg) { anyLimb = true; anyB |= m.bendy; allB &= m.bendy; }
            if (anyLimb) {
                bool b = allB;
                if (lCheckbox(anyB && !allB ? "Bendy arms and legs (some)" : "Bendy arms and legs", &b))
                    for (RBModule& m : g_rb.mods) if (m.type == RBArm || m.type == RBLeg) m.bendy = b;
                helpMarker("A mid control on each upper / lower arm and leg that bows the limb (cartoony arcs, fixing elbows and knees). Rebuild the rig to add or remove them.");
            }
        }
        if (ImGui::Button("+ Chain (tail, hair, cape, ears...)")) {
            RBModule m; m.type = RBChain; m.count = 4; m.name = "chain_" + std::to_string(g_rb.mods.size());
            m.parentGuide = g_rb.g.empty() ? std::string("pelvis") : g_rb.g[0].name;
            g_rb.mods.push_back(m); changed = true;
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        if (changed && !g_rb.g.empty()) rbRegenerate();
    }
    // what the build does: sensible defaults, folded away
    if (subFold("Build options", false)) {
    if (!fileMode) lCheckbox("Bind skin", &g_rb.bindSkin);
    if (fileMode) {
        if (!g_rbRebindSet) { const int b0 = characterBodyMesh(app, g_rbOwner); g_rbRebindFile = !(b0 >= 0 && app.scene.meshes[b0].skinned); }
        if (lCheckbox("Rebind skin", &g_rbRebindFile)) g_rbRebindSet = true;
        helpMarker("On its own, this follows the character: on when it has no skin yet, off when it came skinned (a rig from Maya, Unreal, Mixamo keeps its weights).\nOn: Build rig redoes the weights - the body bound with the heat map, the clothes, hair and eyes copying the body.\nOff: the skin is kept exactly as it is (and any weights you painted); only meshes with no skin yet copy the body's.");
    }
    if (!fileMode && g_rb.bindSkin) { lCheckbox("Keep painted weights", &g_rbKeepWeights); helpMarker("Rebuild rig gives each mesh its painted weights back, joint by joint name. New joints (new correctives) keep the share the fresh bind gives them."); }
    if (!fileMode && g_rb.bindSkin) { lCheckbox("Clothes copy the body", &g_rbClothCopy); helpMarker("The body (a mesh called Body, else the biggest) is bound with the heat map; clothes, hair and eyes then take the weights of the body under them, so they move exactly with the skin (Maya: Copy Skin Weights)."); }
    if (!fileMode) lCheckbox("Corrective joints", &g_rbCorrectives);
    helpMarker("Binds the character's meshes to the new joints by distance (Maya: closest distance).\nTidy it up with Paint Skin Weights below.");
    {
        // whose controls go on the joints: the Rig builder's, or Quick auto-rig's (its FK/IK spine on the COG,
        // reverse feet, orientations like the Maya Biped Rig Builder)
        ImGui::TextUnformatted("Controls");
        const char* cs[2] = { "Rig builder", "Quick auto-rig" };
        for (int b = 0; b < 2; b++) {
            if (b) ImGui::SameLine();
            const bool on = g_rbCtrlStyle == b;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(cs[b])) g_rbCtrlStyle = b;
            if (on) ImGui::PopStyleColor();
        }
        helpMarker("Quick auto-rig: the joints and skin come from your guides, then Quick auto-rig's controls go on them (FK/IK spine switched on the COG, reverse feet). Main character only.");
        if (g_rbCtrlStyle == 1 && g_rbOwner != 0) ImGui::TextDisabled("Quick auto-rig controls: main character only");
    }
    lSliderFloat("Control thickness", &g_ctrlThick, 0.5f, 3.0f, "%.1fx");
    if (!fileMode) {
        ImGui::Spacing();
        // templates: guides, modules, corrective ranges and skin weights from a rig made before
        const float w2 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
        if (ImGui::Button("Load template...", ImVec2(w2, 0))) rbLoadTemplate(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Places the guides as a saved rig had them (scaled to this character) and sets its modules.\nThe next Build rig also takes its corrective ranges and skin weights (by joint name, nearest point).");
        ImGui::SameLine();
        ImGui::BeginDisabled(g_rb.g.empty());
        if (ImGui::Button("Save template...", ImVec2(w2, 0))) rbSaveTemplate(app);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Saves these guides, modules, corrective ranges and the skin weights you painted, to reuse on a similar character.");
        if (!g_tplSkin.empty() || !g_tplCor.empty()) ImGui::TextDisabled("Template weights go on at the next Build rig.");
    }
    }
    const bool rigged = rbHasRig(g_rbOwner);
    const float bwB = rigged ? (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.7f : -FLT_MIN;
    if (ImGui::Button(!rigged ? "Build rig" : "Rebuild rig", ImVec2(bwB, ImGui::GetFrameHeight() * 1.3f))) rbBuild(app);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Joints (Unreal names) + skin + controls. A skinned character is set aside first (in its current pose),\nso build from the bind / T-pose frame.");
    if (rigged) {
        ImGui::SameLine();
        if (ImGui::Button("Remove", ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.3f))) rbRemoveRig(app, g_rbOwner, true);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Takes this character's rig off: controls, built joints and their keys.\nIts own skeleton and skin (from its file) come back; a mesh that had none is a plain mesh again.");
    }
    endSection();
}

// the rig's animation in / out (shown in the Rigging Toolkit's Animation section)
void rbAnimationButtons(App& app) {
    if (!rbHasRig(g_rbOwner)) return;
    if (ImGui::Button("Retarget mocap onto this rig...", ImVec2(-FLT_MIN, 0))) rbRetargetMocap(app, g_rbOwner);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pick an FBX (Mixamo, Unreal, HumanIK, Rokoko...): its motion is matched onto this skeleton by joint\nnames and baked onto the controls, a key per frame (extra keys trimmed). Edit it in the Graph Editor.");
    if (ImGui::Button("Bake the playing clip onto this rig", ImVec2(-FLT_MIN, 0))) bakeClipToRig(app, g_rbOwner);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The clip this character plays now (an imported animation) becomes keys on its controls.");
}

// Saving: the joints the builder made (they aren't in the character's file), and its settings
static std::string rbJointLine(const RigBuilder::Added& a) {
    std::string nm = a.name;
    for (char& c : nm) if (c == '|' || c == '\n') c = '_';
    char b[64];
    std::string out = nm + "|" + std::to_string(a.parent) + "|" + std::to_string(a.opPos);
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { snprintf(b, sizeof(b), "|%.7g", a.world.m[r][c]); out += b; }
    if (a.owner > 0) out += "|" + std::to_string(a.owner);
    return out;
}

void rbReadJoint(App& app, const std::string& v) {
    std::vector<std::string> f;
    size_t st = 0;
    for (;;) { size_t e = v.find('|', st); f.push_back(v.substr(st, e == std::string::npos ? std::string::npos : e - st)); if (e == std::string::npos) break; st = e + 1; }
    if (f.size() < 19) return;
    RigBuilder::Added a;
    a.name = f[0]; a.parent = std::atoi(f[1].c_str()); a.opPos = std::atoi(f[2].c_str());
    for (int k = 0; k < 16; k++) a.world.m[k / 4][k % 4] = (float)std::atof(f[3 + k].c_str());
    if (f.size() >= 20) a.owner = std::atoi(f[19].c_str());
    if (g_rb.firstAddedNode < 0) g_rb.firstAddedNode = app.scene.nodeCount();
    // (the rest of the stage - rig, skins - is read after the joints, already numbered for them)
    if (app.scene.addJointNode(a.name, a.parent, a.world, a.owner) >= 0) g_rb.added.push_back(a);
}

void rbVisit(App& app, Archive& ar) {
    uint32_t tag = ar.load ? 0u : 0x31585247u;
    ar.pod(tag);
    if (ar.load && tag != 0x31585247u) { ar.pos -= sizeof(tag); return; }
    uint32_t n = (uint32_t)g_rigX.size(); ar.pod(n);
    if (ar.load) { if (n > 100000) n = 0; g_rigX.resize(n); }
    for (uint32_t i = 0; i < n; i++) ar.pod(g_rigX[i]);
    // control looks and attributes (1.1). The first 1.1 betas kept just opacity and width.
    {
        uint32_t tag = ar.load ? 0u : 0x344B4F4Cu;
        ar.pod(tag);
        if (ar.load && tag == 0x334B4F4Cu) {
            uint32_t m = 0; ar.pod(m);
            if (m > 100000) m = 0;
            g_rigLook.assign(m, RigLook());
            for (uint32_t k = 0; k < m; k++) { RigLookV3 o; ar.pod(o); std::memcpy((void*)&g_rigLook[k], &o, sizeof(RigLookV3)); }
        } else if (!ar.load || tag == 0x344B4F4Cu) {
            uint32_t m = (uint32_t)g_rigLook.size(); ar.pod(m);
            if (ar.load) { if (m > 100000) m = 0; g_rigLook.assign(m, RigLook()); }
            for (uint32_t k = 0; k < m; k++) ar.pod(g_rigLook[k]);
        } else if (tag == 0x324B4F4Cu) {
            uint32_t m = 0; ar.pod(m);
            if (m > 100000) m = 0;
            g_rigLook.assign(m, RigLook());
            for (uint32_t k = 0; k < m; k++) {
                RigLookV2 o; ar.pod(o);
                RigLook& l = g_rigLook[k];
                l.opacity = o.opacity; l.width = o.width; for (int q = 0; q < 3; q++) { l.off[q] = o.off[q]; l.scl[q] = o.scl[q]; }
                l.xray = o.xray; l.fist = o.fist; l.cup = o.cup; l.spread = o.spread; l.relax = o.relax;
                l.bank = o.bank; l.heelTwist = o.heelTwist; l.toeTwist = o.toeTwist; l.toeTap = o.toeTap; l.flipCurl = o.flipCurl;
            }
        } else if (tag == 0x4B4F4F4Cu) {
            uint32_t m = 0; ar.pod(m);
            if (m > 100000) m = 0;
            g_rigLook.assign(m, RigLook());
            for (uint32_t k = 0; k < m; k++) { ar.pod(g_rigLook[k].opacity); ar.pod(g_rigLook[k].width); }
        } else { ar.pos -= sizeof(tag); g_rigLook.clear(); }
    }
    // offset groups (1.1 beta 4)
    {
        uint32_t tag = ar.load ? 0u : 0x4F52455Au;
        ar.pod(tag);
        if (!ar.load || tag == 0x4F52455Au) {
            uint32_t m = (uint32_t)g_ctrlZero.size(); ar.pod(m);
            if (ar.load) { if (m > 100000) m = 0; g_ctrlZero.assign(m, Mat4::identity()); }
            for (uint32_t k = 0; k < m; k++) ar.pod(g_ctrlZero[k]);
        } else { ar.pos -= sizeof(tag); g_ctrlZero.clear(); }
    }
    constraintsVisit(ar);
    drivenKeysVisit(ar);
    n = (uint32_t)g_twists.size(); ar.pod(n);
    if (ar.load) { if (n > 100000) n = 0; g_twists.resize(n); }
    for (uint32_t i = 0; i < n; i++) ar.pod(g_twists[i]);
    n = (uint32_t)g_ribbons.size(); ar.pod(n);
    if (ar.load) { if (n > 1000) n = 0; g_ribbons.resize(n); }
    for (uint32_t i = 0; i < n; i++) {
        RigRibbon& r = g_ribbons[i];
        ar.vec(r.joints, [&](int& x) { ar.pod(x); });
        ar.vec(r.ju, [&](float& x) { ar.pod(x); });
        ar.vec(r.restLocal, [&](Mat4& x) { ar.pod(x); });
        ar.vec(r.drivers, [&](int& x) { ar.pod(x); });
        ar.vec(r.du, [&](float& x) { ar.pod(x); });
    }
    // (older layout: one spine IK here - the first; all of them are in the block at the end)
    RigSpineIK legacy = g_spineIKs.empty() ? RigSpineIK() : g_spineIKs[0];
    ar.vec(legacy.joints, [&](int& x) { ar.pod(x); });
    ar.pod(legacy.hips); ar.pod(legacy.mid); ar.pod(legacy.chest);
    if (ar.load) { g_spineIKs.clear(); if (!legacy.joints.empty()) g_spineIKs.push_back(legacy); }
    // the builder: guides, modules, the skeleton set aside
    auto visitGuide = [&](RBGuide& g) { ar.str(g.name); ar.pod(g.pos); ar.pod(g.parent); ar.pod(g.mirror); ar.pod(g.side); ar.pod(g.mod); ar.pod(g.face); };
    auto visitMod = [&](RBModule& m) {
        ar.pod(m.type); ar.pod(m.side); ar.pod(m.on); ar.pod(m.count); ar.pod(m.twist); ar.pod(m.bendy); ar.pod(m.ikfk); ar.pod(m.spineMode);
        for (bool& f : m.fingers) ar.pod(f);
        ar.str(m.name); ar.str(m.parentGuide);
    };
    ar.vec(g_rb.g, visitGuide);
    ar.vec(g_rb.mods, visitMod);
    ar.pod(g_rb.height); ar.pod(g_ctrlThick);
    ar.vec(g_rb.retired, [&](int& x) { ar.pod(x); });
    {
        uint32_t t2 = ar.load ? 0u : 0x31544b53u;
        ar.pod(t2);
        if (!ar.load || t2 == 0x31544b53u) {
            uint32_t nm = (uint32_t)g_rb.mods.size(); ar.pod(nm);
            for (uint32_t i = 0; i < nm; i++) { bool b = i < g_rb.mods.size() ? g_rb.mods[i].ikFingers : false; ar.pod(b); if (ar.load && i < g_rb.mods.size()) g_rb.mods[i].ikFingers = b; }
            ar.vec(g_sockets, [&](Socket& k) { ar.pod(k); });
        } else if (ar.load) { ar.pos -= sizeof(t2); g_sockets.clear(); }
    }
    // Several characters (Stager 1.1): which one the builder is on, every spine IK, the other characters' guides
    {
        uint32_t t3 = ar.load ? 0u : 0x32435242u;
        ar.pod(t3);
        if (!ar.load || t3 == 0x32435242u) {
            ar.pod(g_rbOwner); ar.pod(g_rb.origin);
            ar.vec(g_spineIKs, [&](RigSpineIK& sp) { ar.vec(sp.joints, [&](int& x) { ar.pod(x); }); ar.pod(sp.hips); ar.pod(sp.mid); ar.pod(sp.chest); });
            if (!ar.load) g_rbChars.erase(g_rbOwner);
            uint32_t nc = (uint32_t)g_rbChars.size(); ar.pod(nc);
            if (ar.load) { g_rbChars.clear(); if (nc > 1000) nc = 0; }
            auto it = g_rbChars.begin();
            for (uint32_t i = 0; i < nc; i++) {
                int ow = ar.load ? 0 : it->first;
                ar.pod(ow);
                RBCharGuides& c = ar.load ? g_rbChars[ow] : it->second;
                ar.vec(c.g, visitGuide);
                ar.vec(c.mods, visitMod);
                for (RBModule& m : c.mods) ar.pod(m.ikFingers);
                ar.pod(c.height); ar.pod(c.origin);
                if (!ar.load) ++it;
            }
        } else if (ar.load) {
            ar.pos -= sizeof(t3);
            g_rbOwner = 0; g_rbChars.clear();
            const int pg = rbFind("pelvis");
            g_rb.origin.x = pg >= 0 ? g_rb.g[pg].pos.x : 0.0f;
        }
    }
    curvesVisit(ar);
    // guides saved before the thumb lost its tip guide
    if (ar.load) g_rb.g.erase(std::remove_if(g_rb.g.begin(), g_rb.g.end(), [](const RBGuide& g) { return g.name.rfind("thumb_04", 0) == 0; }), g_rb.g.end());
    // corrective joints (1.1)
    {
        uint32_t t4 = ar.load ? 0u : 0x32524F43u;
        ar.pod(t4);
        if (!ar.load || t4 == 0x32524F43u) ar.vec(g_correctives, [&](RigCorrective& c) { ar.pod(c); });
        else if (t4 == 0x524F4352u) {
            std::vector<RigCorrectiveV1> old;
            ar.vec(old, [&](RigCorrectiveV1& c) { ar.pod(c); });
            g_correctives.clear();
            for (const RigCorrectiveV1& o : old) {
                RigCorrective c; c.node = o.node; c.parent = o.parent; c.pivot = o.pivot; c.child = o.child; c.follow = o.follow; c.push = o.push;
                c.restLocal = o.restLocal; c.mode = o.mode; c.restLocal2 = o.restLocal2;
                g_correctives.push_back(c);
            }
        }
        else if (ar.load) { ar.pos -= sizeof(t4); g_correctives.clear(); }
    }
    {
        // custom control shapes (CVs)
        uint32_t t6 = ar.load ? 0u : 0x48535643u;
        ar.pod(t6);
        if (!ar.load || t6 == 0x48535643u) {
            uint32_t n = (uint32_t)g_ctrlCVs.size(); ar.pod(n);
            if (ar.load) g_ctrlCVs.clear();
            auto it = g_ctrlCVs.begin();
            for (uint32_t q = 0; q < n && q < 100000; q++) {
                int idx = ar.load ? 0 : it->first; ar.pod(idx);
                std::vector<CVLoop>& loops = ar.load ? g_ctrlCVs[idx] : it->second;
                ar.vec(loops, [&](CVLoop& L) { ar.vec(L.p, [&](Vec3& v) { ar.pod(v); }); ar.pod(L.closed); ar.pod(L.linear); });
                if (!ar.load) ++it;
            }
        } else if (ar.load) { ar.pos -= sizeof(t6); g_ctrlCVs.clear(); }
    }
    {
        // hand modules' metacarpals (1.1)
        uint32_t t5 = ar.load ? 0u : 0x4154454Du;
        ar.pod(t5);
        if (!ar.load || t5 == 0x4154454Du) {
            uint32_t nm = (uint32_t)g_rb.mods.size(); ar.pod(nm);
            for (uint32_t i = 0; i < nm; i++) { bool b = i < g_rb.mods.size() ? g_rb.mods[i].metacarpals : false; ar.pod(b); if (ar.load && i < g_rb.mods.size()) g_rb.mods[i].metacarpals = b; }
        } else if (ar.load) ar.pos -= sizeof(t5);
    }
    if (ar.load) {
        Scene& sc = app.scene;
        // set-aside joints: back to their own character, then the ones on the list aside again
        for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].owner == -1) rbSetJointOwner(sc, j, std::max(0, sc.nodeOwner(sc.joints[j].node)));
        for (int j : g_rb.retired) rbSetJointOwner(sc, j, -1);
        g_rb.drag = g_rb.hover = g_rb.sel = -1;
    }
}

void g_rbResetAdded() { g_rb.added.clear(); g_rb.firstAddedNode = -1; g_rb.retired.clear(); g_rbBackup.clear(); }

void rbWriteOps(App& app, FILE* f, const std::function<std::string(const std::string&)>& ref) {
    size_t ai = 0;
    const auto& ops = app.scene.ops;
    for (size_t i = 0; i <= ops.size(); i++) {
        while (ai < g_rb.added.size() && g_rb.added[ai].opPos <= (int)i) fprintf(f, "rigjoint=%s\n", rbJointLine(g_rb.added[ai++]).c_str());
        if (i == ops.size()) break;
        const Scene::Op& op = ops[i];
        fprintf(f, "op=%d|%d|%s\n", op.type, op.type >= 3 ? op.target : (op.srgb ? 1 : 0), (op.path.rfind("mem:", 0) == 0 || op.path.rfind("dup:", 0) == 0) ? op.path.c_str() : ref(op.path).c_str());
    }
}

void rbResetAll() { g_sockets.clear(); g_rbResetAdded(); g_rb.g.clear(); g_rb.mods.clear(); g_rb.editing = false; g_rb.drag = g_rb.hover = g_rb.sel = -1; g_rbChars.clear(); g_rbOwner = 0; g_rb.origin = Vec3(0, 0, 0); }

bool rbGuideSelected() { return g_rb.editing && g_rb.show && g_rb.sel >= 0 && g_rb.sel < (int)g_rb.g.size(); }

// Sockets: the panel (Rigging) and the viewport markers / gizmo
static bool g_showSockets = true;

static Mat4 socketWorld(App& app, const Socket& so) {
    const Mat4 jw = so.node >= 0 && so.node < (int)app.nodeWorld.size() ? orthoNormal(app.nodeWorld[so.node]) : Mat4::identity();
    return jw * so.offset;
}

bool socketOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (g_sockets.empty() || !(g_showSockets && (g_workspace == 7 || g_selSocket >= 0))) return false;
    if (g_selSocket >= (int)g_sockets.size()) g_selSocket = -1;
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    bool used = false;
    if (g_selSocket >= 0 && app.gizmoOp != 3) {
        Socket& so = g_sockets[g_selSocket];
        const Mat4 jw = so.node >= 0 && so.node < (int)app.nodeWorld.size() ? orthoNormal(app.nodeWorld[so.node]) : Mat4::identity();
        float view[16], pr[16], m16[16];
        toGL(cam.view, view); toGL(cam.proj, pr); toGL(jw * so.offset, m16);
        ImGuizmo::OPERATION op = app.gizmoOp == 1 ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
        ImGuizmo::PushID(4444);
        if (ImGuizmo::Manipulate(view, pr, op, ImGuizmo::LOCAL, m16)) {
            const Mat4 old = so.offset;
            so.offset = inverse(jw) * fromGL(m16);
            socketMoved(app, g_selSocket, old);
            app.timeJumped = true;
        }
        const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
        g_overlayGizmoBusy |= busy;
        ImGuizmo::PopID();
        if (busy) return true;
    }
    const Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    int hover = -1;
    for (size_t i = 0; i < g_sockets.size(); i++) {
        const Socket& so = g_sockets[i];
        const Mat4 w = socketWorld(app, so);
        const Vec3 p = w.translation();
        ImVec2 c;
        if (!proj(p, c)) continue;
        const bool sel = (int)i == g_selSocket;
        // its axes (X red, Y green, Z blue) and a diamond
        const Vec3 ax[3] = { Vec3(w.m[0][0], w.m[1][0], w.m[2][0]), Vec3(w.m[0][1], w.m[1][1], w.m[2][1]), Vec3(w.m[0][2], w.m[1][2], w.m[2][2]) };
        const ImU32 ac[3] = { IM_COL32(235, 70, 60, 255), IM_COL32(90, 210, 100, 255), IM_COL32(80, 140, 250, 255) };
        for (int a = 0; a < 3; a++) { ImVec2 e; if (proj(p + normalize(ax[a]) * so.size, e)) dl->AddLine(c, e, ac[a], 2.0f * dpi); }
        const float r = (sel ? 7.0f : 5.5f) * dpi;
        ImVec2 d[4] = { ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y) };
        dl->AddConvexPolyFilled(d, 4, sel ? IM_COL32(255, 200, 60, 255) : IM_COL32(200, 120, 255, 230));
        dl->AddPolyline(d, 4, IM_COL32(0, 0, 0, 220), ImDrawFlags_Closed, 1.5f * dpi);
        dl->AddText(ImVec2(c.x + r + 3 * dpi, c.y - ImGui::GetFontSize() * 0.5f), IM_COL32(230, 210, 255, 230), so.name);
        if (hovered && std::hypot(io.MousePos.x - c.x, io.MousePos.y - c.y) < r + 4 * dpi) hover = (int)i;
    }
    if (hover >= 0 && hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_selSocket = hover;
        if (app.gizmoOp == 3 || app.gizmoOp == 2) app.gizmoOp = 0;
        used = true;
    } else if (hovered && g_selSocket >= 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_selSocket = -1;
    return used;
}

void socketsPanel(App& app) {
    if (!beginSection("Sockets", false)) return;
    Scene& sc = app.scene;
    auto jointName = [&](int node) -> std::string {
        for (const Joint& j : sc.joints) if (j.node == node) return j.name;
        return node >= 0 && node < (int)sc.nodeNames.size() ? sc.nodeNames[node] : std::string("(none)");
    };
    auto findJoint = [&](const char* n) { for (const Joint& j : sc.joints) if (j.owner >= 0 && j.name == n) return j.node; return -1; };
    if (ImGui::Button("Add socket")) {
        Socket so;
        so.node = (g_selJoint >= 0 && g_selJoint < (int)sc.joints.size()) ? sc.joints[g_selJoint].node : findJoint("hand_r");
        if (so.node < 0 && !sc.joints.empty()) so.node = sc.joints[0].node;
        snprintf(so.name, sizeof(so.name), "%s_socket", jointName(so.node).c_str());
        g_sockets.push_back(so); g_selSocket = (int)g_sockets.size() - 1;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("On the joint selected in the outliner (or hand_r)");
    ImGui::SameLine();
    if (ImGui::Button("Add game sockets")) {
        struct D { const char* name; const char* joint; Vec3 t; Vec3 rDeg; };
        const D defs[] = { { "weapon_r", "hand_r", Vec3(0, 0, 0), Vec3(0, 0, 0) }, { "weapon_l", "hand_l", Vec3(0, 0, 0), Vec3(0, 0, 0) },
                           { "back_weapon", "spine_05", Vec3(0, 0, 0), Vec3(0, 0, 0) }, { "hip_r", "pelvis", Vec3(0, 0, 0), Vec3(0, 0, 0) }, { "head_attach", "head", Vec3(0, 0, 0), Vec3(0, 0, 0) } };
        int n = 0;
        for (const D& d : defs) {
            int node = findJoint(d.joint);
            if (node < 0 && std::string(d.joint) == "spine_05") { for (const char* alt : { "spine_04", "spine_03", "spine_02" }) if ((node = findJoint(alt)) >= 0) break; }
            if (node < 0) continue;
            bool have = false; for (const Socket& q : g_sockets) if (std::string(q.name) == d.name) have = true;
            if (have) continue;
            Socket so; snprintf(so.name, sizeof(so.name), "%s", d.name); so.node = node;
            // hips sit a little out to the side, the back one behind the chest
            if (std::string(d.name) == "hip_r" || std::string(d.name) == "back_weapon") {
                const Mat4 jw = orthoNormal(app.nodeWorld[node]);
                const Vec3 off = std::string(d.name) == "hip_r" ? Vec3(-0.18f, 0, 0) : Vec3(0, 0, -0.16f);
                so.offset = translation(inverse(jw).transformPoint(jw.translation() + off));
            }
            g_sockets.push_back(so); n++;
        }
        showToast(app, n ? std::to_string(n) + " sockets added" : std::string("No hand_r / hand_l / spine / pelvis / head joints found"));
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("weapon_r, weapon_l (hands), back_weapon, hip_r, head_attach on the Unreal-named joints");
    ImGui::SameLine(); ImGui::Checkbox("Show", &g_showSockets);
    int del = -1;
    for (size_t i = 0; i < g_sockets.size(); i++) {
        Socket& so = g_sockets[i];
        ImGui::PushID((int)i);
        const bool sel = (int)i == g_selSocket;
        if (ImGui::Selectable(so.name, sel, 0, ImVec2(ImGui::GetContentRegionAvail().x * 0.45f, 0))) g_selSocket = sel ? -1 : (int)i;
        ImGui::SameLine(); ImGui::TextDisabled("%s", jointName(so.node).c_str());
        ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight());
        if (ImGui::SmallButton("x")) del = (int)i;
        if (sel) {
            ImGui::Indent();
            ImGui::InputText("Name", so.name, sizeof(so.name));
            if (ImGui::BeginCombo("Joint", jointName(so.node).c_str(), ImGuiComboFlags_HeightLarge)) {
                for (const Joint& j : sc.joints) { if (j.owner < 0) continue; ImGui::PushID(j.node); if (ImGui::Selectable(j.name.c_str(), j.node == so.node)) { so.node = j.node; } ImGui::PopID(); }
                ImGui::EndCombo();
            }
            // offset as move / turn numbers
            float trs[9]; matrixTRS(so.offset, trs);
            const Mat4 old = so.offset;
            bool ch = ImGui::DragFloat3("Offset", trs, 0.002f, 0, 0, "%.3f");
            ch |= ImGui::DragFloat3("Rotation", trs + 3, 0.5f, 0, 0, "%.1f");
            if (ch) {
                float g[16]; ImGuizmo::RecomposeMatrixFromComponents(trs, trs + 3, trs + 6, g);
                so.offset = fromGL(g);
                socketMoved(app, (int)i, old);
            }
            ImGui::SliderFloat("Marker size", &so.size, 0.01f, 0.5f, "%.2f m");
            if (ImGui::Button("Reset offset")) { so.offset = Mat4::identity(); socketMoved(app, (int)i, old); }
            ImGui::SameLine();
            ImGui::BeginDisabled(app.selKind != App::SelMesh);
            if (ImGui::Button("Put the selected prop in it")) { attachToSocket(app, app.selIndex, (int)i, frameOf(app, app.time)); showToast(app, std::string("In ") + so.name); }
            ImGui::EndDisabled();
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    if (del >= 0) { g_sockets.erase(g_sockets.begin() + del); g_selSocket = -1; }
    endSection();
}

void rbWriteOptions(FILE* f) {
    fprintf(f, "opt.rb.correctives=%d\nopt.rb.keepWeights=%d\nopt.rb.ctrlStyle=%d\nopt.rb.clothCopy=%d\nopt.rb.rebindFile=%d\nopt.rb.showNames=%d\n",
            (int)g_rbCorrectives, (int)g_rbKeepWeights, g_rbCtrlStyle, (int)g_rbClothCopy, (int)g_rbRebindFile, (int)g_rbShowNames);
    fprintf(f, "opt.rb.rebindSet=%d\n", (int)g_rbRebindSet);
    fprintf(f, "opt.rb.symmetry=%d\nopt.rb.guideSize=%g\nopt.rb.bindSkin=%d\nopt.rb.fileSkeleton=%d\nopt.rb.show=%d\n",
            (int)g_rb.symmetry, g_rb.guideSize, (int)g_rb.bindSkin, (int)g_rb.useFileSkeleton, (int)g_rb.show);
}

bool rbReadOption(const std::string& k, const std::string& v) {
    const int i = std::atoi(v.c_str());
    if (k == "opt.rb.correctives") g_rbCorrectives = i != 0;
    else if (k == "opt.rb.keepWeights") g_rbKeepWeights = i != 0;
    else if (k == "opt.rb.ctrlStyle") g_rbCtrlStyle = i;
    else if (k == "opt.rb.clothCopy") g_rbClothCopy = i != 0;
    else if (k == "opt.rb.rebindFile") { g_rbRebindFile = i != 0; }
    else if (k == "opt.rb.rebindSet") g_rbRebindSet = i != 0;
    else if (k == "opt.rb.showNames") g_rbShowNames = i != 0;
    else if (k == "opt.rb.symmetry") g_rb.symmetry = i != 0;
    else if (k == "opt.rb.guideSize") g_rb.guideSize = (float)std::atof(v.c_str());
    else if (k == "opt.rb.bindSkin") g_rb.bindSkin = i != 0;
    else if (k == "opt.rb.fileSkeleton") g_rb.useFileSkeleton = i != 0;
    else if (k == "opt.rb.show") g_rb.show = i != 0;
    else return false;
    return true;
}
