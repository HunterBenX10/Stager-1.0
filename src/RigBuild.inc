// ============================================================================
// Rig Builder (included into main.cpp after RigUI.inc). Like AccuRIG / Auto-Rig Pro, but modular:
//   1. Guides: a template of circles (spine, neck / head, arms, hands, legs, face, extra chains) fitted to
//      the mesh, dragged into place in the front / side views (mirrored left <-> right).
//   2. Build: joints from the guides (Unreal names, twist joints, face joints), skin bound by distance.
//   3. Controls: global, COG, IK or FK spine, neck / head (space switch), arms and legs with FK + IK
//      (IK/FK blend, pole, space switch, bendy mid controls, foot roll), fingers, face (jaw, eye aim, lids,
//      brow and lip ribbons, cheeks, nose), extra chains.
// ============================================================================
enum RBModType { RBSpine = 0, RBNeck, RBArm, RBHand, RBLeg, RBFace, RBChain, RBModCount };
static const char* kRBModNames[RBModCount] = { "Spine", "Neck / head", "Arm", "Hand", "Leg", "Face", "Chain" };
struct RBGuide { std::string name; Vec3 pos; int parent = -1; int mirror = -1; int side = 0; int mod = -1; bool face = false; };
struct RBModule {
    int type = 0, side = 0;            // side: 0 centre, 1 left, 2 right
    bool on = true;
    int count = 3;                     // spine / neck joints, chain length
    int twist = 2;                     // twist joints per segment (arms / legs)
    bool bendy = true, ikfk = true, ikSpine = true;
    bool fingers[5] = { true, true, true, true, true };
    bool ikFingers = false;            // hand: an IK handle per finger too (FK / IK blend like the arms)
    std::string name;
    std::string parentGuide;           // chain: what it hangs from
};
struct RigBuilder {
    std::vector<RBGuide> g;
    std::vector<RBModule> mods;
    bool editing = false, symmetry = true, show = true;
    float guideSize = 1.0f;
    int hover = -1, drag = -1, sel = -1;   // sel: the guide with the move gizmo (W)
    Vec3 dragPlaneN, dragOff;
    float height = 1.8f;
    Vec3 origin = Vec3(0, 0, 0);       // where the template's (0, 0, 0) went (the fit)
    bool bindSkin = true;
    int firstAddedNode = -1;           // joints the builder added (saved with the stage)
    struct Added { std::string name; int parent = -1; Mat4 world; int opPos = 0; };
    std::vector<Added> added;          // every joint the builder made, in order, and how many ops came before it
    std::vector<int> retired;          // joints of the old skeleton, set aside when the rig was built
};
static RigBuilder g_rb;

static int rbFind(const std::string& n) { for (int i = 0; i < (int)g_rb.g.size(); i++) if (g_rb.g[i].name == n) return i; return -1; }
static std::string rbSide(int side) { return side == 1 ? "_l" : side == 2 ? "_r" : ""; }

// ---- the template (height 1, feet at 0, facing +Z, the character's left at +X)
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
            for (int k = 0; k < 4; k++) {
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
        if (g_rb.mods[mi].type != RBChain)   // (chains start from their parent guide, already in place)
            for (size_t k = first; k < g_rb.g.size(); k++) g_rb.g[k].pos = g_rb.origin + g_rb.g[k].pos * H;   // template is height 1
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

// ---- Fit the template to the character's meshes (like AccuRIG's auto placement)
static void rbMeshPoints(App& app, std::vector<Vec3>& pts) {
    pts.clear();
    std::vector<Vec3> wp;
    bool anyChar = false;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted && m.visible && m.stage == 0 && m.role == 0) anyChar = true;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        if (m.deleted || !m.visible || m.stage != 0 || (anyChar && m.role != 0)) continue;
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
    // the middle of the body (x) from the hips' slice, its depth from the torso
    float cx = 0, cz = 0; int nc = 0;
    for (const Vec3& p : P) if (std::fabs(p.y - (mn.y + 0.6f * H)) < 0.05f * H) { cx += p.x; cz += p.z; nc++; }
    if (nc) { cx /= nc; cz /= nc; } else { cx = (mn.x + mx.x) * 0.5f; cz = (mn.z + mx.z) * 0.5f; }
    g_rb.origin = Vec3(cx, mn.y, cz);
    // the arm: from the shoulder to the farthest fingertip on the left (+X) - works for T- and A-poses
    Vec3 tip(cx + 0.556f * H, mn.y + 0.815f * H, cz);
    {
        float best = -1e30f;
        for (const Vec3& p : P) if (p.y > mn.y + 0.40f * H && p.x - cx > best) { best = p.x - cx; tip = p; }
    }
    const Vec3 shoulder(cx + 0.085f * H, mn.y + 0.815f * H, cz);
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
        if (arm && g.side != 2) {   // along the measured arm line (the template's arm lies along +X at 0.815)
            const float t = (std::fabs(g.pos.x) - 0.085f) / (0.556f - 0.085f);
            Vec3 along = shoulder + armDir * t;
            // the template's small offsets (finger spread, thumb) turned with the arm
            Vec3 dir = normalize(armDir);
            Vec3 upv = normalize(cross(Vec3(0, 0, 1), dir)); if (upv.y < 0) upv = upv * -1.0f;
            const float k = armLen / (0.471f * H);
            g.pos = along + upv * ((g.pos.y - 0.815f) * H * k) + Vec3(0, 0, g.pos.z * H * k);
        } else g.pos = Vec3(cx + g.pos.x * H, mn.y + g.pos.y * H, cz + g.pos.z * H);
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

// ---- Editing guides in the viewport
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
static bool guideViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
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
    const ImVec2 mp = io.MousePos;
    const int pgM = rbFind("pelvis");
    const float mirX2 = pgM >= 0 ? 2.0f * g_rb.g[pgM].pos.x : 0.0f;   // mirror across the body's middle
    // move a guide (and its mirror; Shift: with everything below it) to np
    auto moveGuide = [&](int gi, const Vec3& np, bool withChildren) {
        RBGuide& g = g_rb.g[gi];
        if (withChildren) {
            Vec3 d = np - g.pos;
            std::vector<char> under(g_rb.g.size(), 0); under[gi] = 1;
            for (int pass = 0; pass < 8; pass++) for (size_t k = 0; k < g_rb.g.size(); k++) if (g_rb.g[k].parent >= 0 && under[g_rb.g[k].parent]) under[k] = 1;
            for (size_t k = 0; k < g_rb.g.size(); k++) if (under[k]) {
                g_rb.g[k].pos = g_rb.g[k].pos + d;
                int m = g_rb.g[k].mirror;
                if (g_rb.symmetry && m >= 0 && !under[m]) g_rb.g[m].pos = Vec3(mirX2 - g_rb.g[k].pos.x, g_rb.g[k].pos.y, g_rb.g[k].pos.z);
            }
        } else {
            g.pos = np;
            if (g_rb.symmetry && g.mirror >= 0) g_rb.g[g.mirror].pos = Vec3(mirX2 - g.pos.x, g.pos.y, g.pos.z);
        }
    };
    if (g_rb.sel >= (int)g_rb.g.size()) g_rb.sel = -1;
    // the move gizmo on the selected guide (W; like any other object)
    if (g_rb.sel >= 0 && g_rb.drag < 0 && app.gizmoOp != 3) {
        float view[16], pr[16], m16[16];
        Mat4 m = Mat4::identity();
        m.m[0][3] = g_rb.g[g_rb.sel].pos.x; m.m[1][3] = g_rb.g[g_rb.sel].pos.y; m.m[2][3] = g_rb.g[g_rb.sel].pos.z;
        toGL(cam.view, view); toGL(cam.proj, pr); toGL(m, m16);
        ImGuizmo::PushID(4343);
        if (ImGuizmo::Manipulate(view, pr, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, m16)) {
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
    }
    if (g_rb.hover >= 0 && hovered && g_rb.drag < 0) ImGui::SetTooltip("%s", g_rb.g[g_rb.hover].name.c_str());
    // drag: in the plane facing the camera through the guide
    if (hovered && g_rb.hover < 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_rb.sel = -1;   // clicked off: no guide selected
    if (hovered && g_rb.hover >= 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_rb.drag = g_rb.hover;
        g_rb.sel = g_rb.hover;
        if (app.gizmoOp == 3 || app.gizmoOp != 0) app.gizmoOp = 0;   // guides only move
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
                moveGuide(g_rb.drag, hit + g_rb.dragOff, io.KeyShift);   // Shift: the guide and everything below it
            }
        } else g_rb.drag = -1;
        return true;
    }
    return g_rb.hover >= 0 && hovered;
}
static void rbView(App& app, int which) {   // 0 front, 1 side (from the character's left), 2 perspective
    setActiveOrbit(app);
    if (which == 2) { app.orthoView = false; app.orthoAxis = -1; return; }
    app.orbit.yaw = which == 0 ? 0.0f : 90.0f; app.orbit.pitch = 0.0f;
    app.orthoView = true; app.orthoAxis = which == 0 ? 4 : 0;
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (const RBGuide& g : g_rb.g) { mn = vmin(mn, g.pos); mx = vmax(mx, g.pos); }
    if (!g_rb.g.empty()) frameBox(app, mn, mx);
    app.orbit.yaw = which == 0 ? 0.0f : 90.0f; app.orbit.pitch = 0.0f;
}

// ---- Build ---------------------------------------------------------------------------------------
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
static Vec3 rbCatmull(const std::vector<Vec3>& pts, float u) {   // through the points, u 0..1
    const int n = (int)pts.size();
    if (n == 1) return pts[0];
    float f = std::clamp(u, 0.0f, 1.0f) * (n - 1);
    int i = std::min((int)f, n - 2); float t = f - i;
    Vec3 p0 = pts[std::max(0, i - 1)], p1 = pts[i], p2 = pts[i + 1], p3 = pts[std::min(n - 1, i + 2)];
    float t2 = t * t, t3 = t2 * t;
    return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
}
static void rbBuild(App& app) {
    Scene& sc = app.scene;
    if (g_rb.g.empty()) { app.message = "Place the guides first (Start guides)."; return; }
    if (!sc.extras.empty()) { app.message = "The Rig Builder works on the main character only - remove the added characters first."; return; }
    auto G = [&](const std::string& n) -> const RBGuide* { int i = rbFind(n); return i >= 0 ? &g_rb.g[i] : nullptr; };
    if (!G("pelvis") || !G("chest")) { app.message = "The Spine module is needed (pelvis and chest guides)."; return; }
    // 1. Set the old skeleton aside: skinned character meshes keep their current shape as static meshes
    g_rig.on = false;
    computePose(app, app.time, 0.0f);
    for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
        Mesh& m = sc.meshes[mi];
        if (m.deleted || m.stage != 0 || m.role != 0) continue;
        if (m.skinned) unbindSkin(app, mi);
        m.prop = false;
    }
    g_rb.retired.clear();
    for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].owner == 0) { sc.joints[j].owner = -1; g_rb.retired.push_back(j); }
    g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1;
    if (g_rb.firstAddedNode < 0) g_rb.firstAddedNode = sc.nodeCount();
    // 2. Joints
    std::map<std::string, int> node;   // guide / joint name -> node
    auto mk = [&](const std::string& name, const std::string& parent, const Vec3& p, const Vec3& aim, const Vec3& up) {
        int pn = -1;
        auto it = node.find(parent); if (it != node.end()) pn = it->second;
        Mat4 w = rbAim(p, aim, up);
        int j = sc.addJointNode(name, pn, w);
        if (j < 0) return -1;
        g_rb.added.push_back({ name, pn, w, (int)sc.ops.size() });
        node[name] = sc.joints[j].node;
        return sc.joints[j].node;
    };
    const Vec3 UP(0, 1, 0), FWD(0, 0, 1);
    const float H = g_rb.height;
    const Vec3 pel = G("pelvis")->pos;
    mk("root", "", Vec3(pel.x, sc.groundHeight, pel.z), Vec3(pel.x, sc.groundHeight + 1, pel.z), FWD);
    // spine: pelvis .. chest along the curve through the guides
    int spineN = 3; bool ikSpine = true;
    for (const RBModule& m : g_rb.mods) if (m.type == RBSpine) { spineN = std::clamp(m.count, 1, 6); ikSpine = m.ikSpine; }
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
            RigTwist tw; tw.node = n; tw.start = node[a]; tw.end = node[b]; tw.t = mode == 0 ? t : t; tw.mode = mode;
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
            for (int f = 0; f < 5; f++) {
                if (!m.fingers[f]) continue;
                std::string prev = "hand" + s;
                for (int k = 1; k <= 4; k++) {
                    std::string nm = std::string(fn[f]) + "_0" + std::to_string(k) + s;
                    const RBGuide* g = G(nm); if (!g) break;
                    const RBGuide* nx = G(std::string(fn[f]) + "_0" + std::to_string(k + 1) + s);
                    Vec3 aim = nx ? nx->pos : g->pos + (g->pos - G(prev)->pos);
                    mk(nm, prev, g->pos, aim, UP);
                    prev = nm;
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
    std::vector<std::pair<std::vector<std::string>, std::vector<float>>> ribbonJoints;   // built after controls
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
                        mk(std::string("eye") + lid + q, "head", G("eye" + q)->pos, G(std::string(lid) + q)->pos, UP);   // pivots at the eye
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
    g_twists = twists;
    app.nodeWorld.resize(sc.nodeCount());
    app.physics.setup(sc);
    computePose(app, app.time, 0.0f);
    // 3. Skin
    if (g_rb.bindSkin)
        for (int mi = 0; mi < (int)sc.meshes.size(); mi++) {
            Mesh& m = sc.meshes[mi];
            if (m.deleted || !m.visible || m.stage != 0 || m.role != 0 || m.skinned) continue;
            bindSkin(app, mi);
        }
    // 4. Controls
    computePose(app, app.time, 0.0f);
    auto N = [&](const std::string& n) { auto it = node.find(n); return it == node.end() ? -1 : it->second; };
    const float yel[3] = { 1.0f, 0.92f, 0.0f };
    int global = addLocator("global_ctrl", Vec3(pel.x, sc.groundHeight, pel.z), 4, H * 0.32f, yel, -1);
    if (N("root") >= 0) {   // the global control carries the root joint (root motion for Unreal)
        rigControlWorlds();
        RigControl& gc = g_rig.controls[global];
        gc.joint = N("root"); gc.con = 1;
        gc.offset = inverse(g_ctrlWorld[global]) * app.nodeWorld[N("root")];
    }
    int cog = addControl(app, N("pelvis"), 1, 0, H * 0.17f, "COG");
    g_rig.controls[cog].parent = global;
    { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[N("pelvis")]); g_rig.controls[cog].local = g_rig.controls[cog].bindLocal = inverse(g_ctrlWorld[global]) * cw; g_rig.controls[cog].offset = inverse(cw) * app.nodeWorld[N("pelvis")]; }
    int chestC = -1;
    if (ikSpine && spineN >= 2) {
        rigControlWorlds();
        Vec3 midP = app.nodeWorld[N(spineNames[spineNames.size() / 2])].translation();
        int mid = addLocator("spine_mid_ctrl", midP, 1, H * 0.12f, yel, cog);
        g_rig.controls[mid].axis = 1;
        rx(mid).kind = 4; rx(mid).sub = 1;
        chestC = addControl(app, N(chestJ), 0, 1, H * 0.15f, "chest_ctrl");
        g_rig.controls[chestC].parent = cog;
        { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[N(chestJ)]); g_rig.controls[chestC].local = g_rig.controls[chestC].bindLocal = inverse(g_ctrlWorld[cog]) * cw; g_rig.controls[chestC].offset = inverse(cw) * app.nodeWorld[N(chestJ)]; }
        g_rig.controls[chestC].axis = 1;
        rx(chestC).kind = 4; rx(chestC).sub = 2;
        g_spineIK.joints.clear();
        for (const std::string& n : spineNames) g_spineIK.joints.push_back(N(n));
        g_spineIK.hips = cog; g_spineIK.mid = mid; g_spineIK.chest = chestC;
        // the mid control rides between the hips and the chest
        g_rig.controls[mid].parent = cog;
    } else {
        for (size_t k = 1; k < spineNames.size(); k++) { int c = addControl(app, N(spineNames[k]), 2, 0, H * 0.13f); if (spineNames[k] == chestJ) chestC = c; }
    }
    int headC = -1;
    for (int k = 1; k <= 4; k++) if (N("neck_0" + std::to_string(k)) >= 0) addControl(app, N("neck_0" + std::to_string(k)), 2, 0, H * 0.06f);
    if (N("head") >= 0) {
        headC = addControl(app, N("head"), 2, 2, H * 0.07f);
        rx(headC).spaces[1] = -2; rx(headC).spaces[2] = chestC; rx(headC).spaces[3] = cog;
    }
    for (const RBModule& m : g_rb.mods) {
        if (!m.on) continue;
        const std::string s = rbSide(m.side);
        if (m.type == RBArm && N("hand" + s) >= 0) {
            addControl(app, N("clavicle" + s), 2, 0, H * 0.05f);
            int fu = addControl(app, N("upperarm" + s), 2, 0, H * 0.05f);
            int fl = addControl(app, N("lowerarm" + s), 2, 0, H * 0.042f);
            int fh = addControl(app, N("hand" + s), 2, 0, H * 0.045f);
            if (m.ikfk) {
                int ik = addIK(app, N("upperarm" + s), N("lowerarm" + s), N("hand" + s), H * 0.045f, global);
                RigControlX& x = rx(ik); x.kind = 1; x.fk[0] = fu; x.fk[1] = fl; x.fk[2] = fh; x.ikfk = 0.0f;   // arms start in FK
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
            for (int f = 0; f < 5; f++) for (int k = 1; k <= 3; k++) {
                int n = N(std::string(fn[f]) + "_0" + std::to_string(k) + s);
                if (n < 0) continue;
                int c = addControl(app, n, 2, 0, H * 0.012f);
                if (k == 1) {   // the finger roots ride on the hand joint (so IK hands carry them)
                    rx(c).sub = 0;
                    rx(c).joint2 = N("hand" + s);
                    rx(c).pad[0] = 1.0f;   // follow joint2
                    rigControlWorlds();
                    g_rig.controls[c].parent = -1;
                    g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(orthoNormal(app.nodeWorld[N("hand" + s)])) * orthoNormal(app.nodeWorld[n]);
                }
                fingerFK[f][k - 1] = c;
            }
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
        if (m.type == RBLeg && N("foot" + s) >= 0) {
            int fu = addControl(app, N("thigh" + s), 2, 0, H * 0.06f);
            int fl = addControl(app, N("calf" + s), 2, 0, H * 0.05f);
            int ff = addControl(app, N("foot" + s), 2, 0, H * 0.045f);
            int ft = N("ball" + s) >= 0 ? addControl(app, N("ball" + s), 2, 0, H * 0.035f) : -1;
            if (ft >= 0) {   // the toes ride on the foot joint (IK or FK)
                rx(ft).joint2 = N("foot" + s); rx(ft).pad[0] = 1.0f;
                g_rig.controls[ft].parent = -1;
                g_rig.controls[ft].local = g_rig.controls[ft].bindLocal = inverse(orthoNormal(app.nodeWorld[N("foot" + s)])) * orthoNormal(app.nodeWorld[N("ball" + s)]);
            }
            if (m.ikfk) {
                int ik = addIK(app, N("thigh" + s), N("calf" + s), N("foot" + s), H * 0.05f, global);
                RigControlX& x = rx(ik); x.kind = 8; x.fk[0] = fu; x.fk[1] = fl; x.fk[2] = ff; x.ikfk = 1.0f; x.joint2 = N("ball" + s);
                x.spaces[1] = -2; x.spaces[2] = cog;
                rx(g_rig.controls[ik].pole).kind = 2;
                // the IK foot: a flat box under the foot, facing forward
                g_rig.controls[ik].shape = 1; g_rig.controls[ik].axis = 1;
                Mat4 fw = translation(app.nodeWorld[N("foot" + s)].translation());   // world-aligned handle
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
        const float fz = 0.03f * H;   // face controls float a little in front of the skin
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
                // (kind 7 keeps joint2 = the lid; it follows the head through pad[1])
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
            if (ur >= 0) du.push_back({ ur, 0.25f }); if (ul >= 0) du.push_back({ ul, 0.75f });
            if (lr >= 0) dl.push_back({ lr, 0.25f }); if (ll >= 0) dl.push_back({ ll, 0.75f });
            ribbon(lipUpJ, { 0, 1 / 6.0f, 2 / 6.0f, 0.5f, 4 / 6.0f, 5 / 6.0f, 1.0f }, du);
            ribbon(lipLowJ, { 1 / 6.0f, 2 / 6.0f, 0.5f, 4 / 6.0f, 5 / 6.0f }, dl);
        }
    }
    // remember every control's rest
    rigControlWorlds();
    for (int i = 0; i < (int)g_rig.controls.size(); i++) if (rx(i).kind != 6 || rx(i).sub < 0) rx(i).rest = g_ctrlWorld[i];
    g_rig.on = true;
    g_rig.show = true;
    g_rb.editing = false;
    app.settings.showJoints = false;
    app.timeJumped = true;
    app.physics.setup(sc); app.physics.markDirty();
    int nj = 0; for (const Joint& j : sc.joints) if (j.owner == 0) nj++;
    char b[256];
    snprintf(b, sizeof(b), "Rig built: %d joints, %d controls%s.\nSelect a control to pose it (S keys it). IK/FK, spaces and foot roll: Rigging > Controls.",
             nj, (int)g_rig.controls.size(), g_rb.bindSkin ? ", skin bound by distance (paint weights to fix)" : "");
    app.message = b;
}

// ---- IK / FK matching and space switching (keep the pose where it is)
static void rbMatchIKtoFK(App& app, int ik) {   // put the IK handle and pole where the FK arm / leg is
    const RigControl& c = g_rig.controls[ik];
    if (c.joint < 0 || c.joint >= (int)app.nodeWorld.size()) return;
    rigControlWorlds();
    Mat4 hw = app.nodeWorld[c.joint] * inverse(c.offset);
    g_rig.controls[ik].local = inverse(ctrlParentWorld(ik)) * hw;
    if (c.pole >= 0) {
        Vec3 pa = app.nodeWorld[c.ikUpper].translation(), pb = app.nodeWorld[c.ikLower].translation(), pc = app.nodeWorld[c.joint].translation();
        Vec3 out = pb - (pa + pc) * 0.5f;
        if (length(out) > 1e-5f) {
            Vec3 pp = pb + normalize(out) * (length(pb - pa) + length(pc - pb)) * 0.6f;
            g_rig.controls[c.pole].local = inverse(ctrlParentWorld(c.pole)) * translation(pp);
        }
    }
    rx(ik).ikfk = 1.0f;
    app.timeJumped = true;
}
static void rbMatchFKtoIK(App& app, int ik) {   // turn the FK controls to where the IK has the joints
    const RigControlX& x = rx(ik);
    const RigControl& c = g_rig.controls[ik];
    const int nodes[3] = { c.ikUpper, c.ikLower, c.joint };
    for (int k = 0; k < 3; k++) {
        const int f = x.fk[k];
        if (f < 0 || nodes[k] < 0) continue;
        rigControlWorlds();
        Mat4 want = app.nodeWorld[nodes[k]] * inverse(g_rig.controls[f].offset);
        g_rig.controls[f].local = inverse(ctrlParentWorld(f)) * want;
    }
    rx(ik).ikfk = 0.0f;
    app.timeJumped = true;
}
static void rbSetSpace(App& app, int i, int slot) {
    rigControlWorlds();
    Mat4 keep = g_ctrlWorld[i];
    rx(i).space = (float)slot;
    g_rig.controls[i].local = inverse(ctrlParentWorld(i)) * keep;
    if (app.autoKey) { setKey(app, "ctrl:" + std::to_string(i) + ".space", app.time); }
    app.timeJumped = true;
}

// ---- The panel --------------------------------------------------------------------------------
static void rigBuilderPanel(App& app) {
    if (!beginSection("Rig Builder (guides -> skeleton -> controls)")) return;
    ImGui::TextWrapped("1. Start guides: circles fitted to the character. 2. Drag them into place in the front / side views. 3. Build: joints, skin and controls.");
    if (g_rb.mods.empty()) rbDefaultModules();
    const float w3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    if (ImGui::Button(g_rb.g.empty() ? "Start guides" : "Fit to mesh", ImVec2(w3, 0))) {
        if (g_rb.g.empty()) rbRegenerate();
        rbFit(app); g_rb.editing = true; g_rb.show = true; rbView(app, 0);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Places every guide on the character from its height, arm span and shape.");
    ImGui::SameLine();
    if (ImGui::Button("Front view", ImVec2(w3, 0))) rbView(app, 0);
    ImGui::SameLine();
    if (ImGui::Button("Side view", ImVec2(w3, 0))) rbView(app, 1);
    if (!g_rb.g.empty()) {
        lCheckbox("Edit guides", &g_rb.editing);
        helpMarker("Drag a circle to move it (mirrored to the other side). Shift-drag moves it and everything below it.\nAlt + mouse still orbits / pans. Blue = left, red = right, yellow = centre.");
        lCheckbox("Symmetry", &g_rb.symmetry);
        lSliderFloat("Guide size", &g_rb.guideSize, 0.5f, 2.5f, "%.1fx");
    }
    // modules (Auto-Rig Pro style): each part on / off with its options
    if (ImGui::TreeNodeEx("Modules", ImGuiTreeNodeFlags_DefaultOpen)) {
        bool changed = false;
        int remove = -1;
        for (int mi = 0; mi < (int)g_rb.mods.size(); mi++) {
            RBModule& m = g_rb.mods[mi];
            ImGui::PushID(mi);
            std::string label = std::string(kRBModNames[m.type]) + (m.side == 1 ? " (left)" : m.side == 2 ? " (right)" : "") + (m.type == RBChain ? " - " + m.name : "");
            changed |= ImGui::Checkbox("##on", &m.on);
            ImGui::SameLine();
            bool open = ImGui::TreeNode(label.c_str());
            if (m.type == RBChain) { ImGui::SameLine(); if (ImGui::SmallButton("x")) remove = mi; }
            if (open) {
                if (m.type == RBSpine) {
                    changed |= ImGui::SliderInt("Spine joints", &m.count, 1, 6);
                    ImGui::Checkbox("IK spine (hips / mid / chest)", &m.ikSpine);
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
                if (m.type == RBFace) ImGui::TextDisabled("Jaw, eyes (aim), lids, brows and lips (ribbons), cheeks, nose.");
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (remove >= 0) { g_rb.mods.erase(g_rb.mods.begin() + remove); changed = true; }
        if (ImGui::Button("+ Chain (tail, hair, cape, ears...)")) {
            RBModule m; m.type = RBChain; m.count = 4; m.name = "chain_" + std::to_string(g_rb.mods.size());
            m.parentGuide = g_rb.g.empty() ? std::string("pelvis") : g_rb.g[0].name;
            g_rb.mods.push_back(m); changed = true;
        }
        if (changed && !g_rb.g.empty()) rbRegenerate();
        ImGui::TreePop();
    }
    ImGui::Separator();
    lCheckbox("Bind skin", &g_rb.bindSkin);
    helpMarker("Binds the character's meshes to the new joints by distance (Maya: closest distance).\nTidy it up with Paint Skin Weights below.");
    lSliderFloat("Control thickness", &g_ctrlThick, 0.5f, 3.0f, "%.1fx");
    if (ImGui::Button(g_rig.controls.empty() ? "Build rig" : "Rebuild rig from guides", ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.4f))) rbBuild(app);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Joints (Unreal names) + skin + controls. A skinned character is set aside first (in its current pose),\nso build from the bind / T-pose frame.");
    endSection();
}

// ---- Saving: the joints the builder made (they aren't in the character's file), and its settings
static std::string rbJointLine(const RigBuilder::Added& a) {
    std::string nm = a.name;
    for (char& c : nm) if (c == '|' || c == '\n') c = '_';
    char b[64];
    std::string out = nm + "|" + std::to_string(a.parent) + "|" + std::to_string(a.opPos);
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { snprintf(b, sizeof(b), "|%.7g", a.world.m[r][c]); out += b; }
    return out;
}
static void rbReadJoint(App& app, const std::string& v) {
    std::vector<std::string> f;
    size_t st = 0;
    for (;;) { size_t e = v.find('|', st); f.push_back(v.substr(st, e == std::string::npos ? std::string::npos : e - st)); if (e == std::string::npos) break; st = e + 1; }
    if (f.size() < 19) return;
    RigBuilder::Added a;
    a.name = f[0]; a.parent = std::atoi(f[1].c_str()); a.opPos = std::atoi(f[2].c_str());
    for (int k = 0; k < 16; k++) a.world.m[k / 4][k % 4] = (float)std::atof(f[3 + k].c_str());
    if (g_rb.firstAddedNode < 0) g_rb.firstAddedNode = app.scene.nodeCount();
    if (app.scene.addJointNode(a.name, a.parent, a.world) >= 0) g_rb.added.push_back(a);
}
static void rbVisit(App& app, Archive& ar) {
    uint32_t tag = ar.load ? 0u : 0x31585247u;   // "GRX1"
    ar.pod(tag);
    if (ar.load && tag != 0x31585247u) { ar.pos -= sizeof(tag); return; }
    uint32_t n = (uint32_t)g_rigX.size(); ar.pod(n);
    if (ar.load) { if (n > 100000) n = 0; g_rigX.resize(n); }
    for (uint32_t i = 0; i < n; i++) ar.pod(g_rigX[i]);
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
    ar.vec(g_spineIK.joints, [&](int& x) { ar.pod(x); });
    ar.pod(g_spineIK.hips); ar.pod(g_spineIK.mid); ar.pod(g_spineIK.chest);
    // the builder: guides, modules, the skeleton set aside
    ar.vec(g_rb.g, [&](RBGuide& g) { ar.str(g.name); ar.pod(g.pos); ar.pod(g.parent); ar.pod(g.mirror); ar.pod(g.side); ar.pod(g.mod); ar.pod(g.face); });
    ar.vec(g_rb.mods, [&](RBModule& m) {
        ar.pod(m.type); ar.pod(m.side); ar.pod(m.on); ar.pod(m.count); ar.pod(m.twist); ar.pod(m.bendy); ar.pod(m.ikfk); ar.pod(m.ikSpine);
        for (bool& f : m.fingers) ar.pod(f);
        ar.str(m.name); ar.str(m.parentGuide);
    });
    ar.pod(g_rb.height); ar.pod(g_ctrlThick);
    ar.vec(g_rb.retired, [&](int& x) { ar.pod(x); });
    {   // 0.28: IK fingers, sockets
        uint32_t t2 = ar.load ? 0u : 0x31544b53u;   // "SKT1"
        ar.pod(t2);
        if (!ar.load || t2 == 0x31544b53u) {
            uint32_t nm = (uint32_t)g_rb.mods.size(); ar.pod(nm);
            for (uint32_t i = 0; i < nm; i++) { bool b = i < g_rb.mods.size() ? g_rb.mods[i].ikFingers : false; ar.pod(b); if (ar.load && i < g_rb.mods.size()) g_rb.mods[i].ikFingers = b; }
            ar.vec(g_sockets, [&](Socket& k) { ar.pod(k); });
        } else if (ar.load) { ar.pos -= sizeof(t2); g_sockets.clear(); }
    }
    if (ar.load) {
        for (Joint& j : app.scene.joints) if (j.owner == -1) j.owner = 0;
        for (int j : g_rb.retired) if (j >= 0 && j < (int)app.scene.joints.size()) app.scene.joints[j].owner = -1;
    }
}

static void g_rbResetAdded() { g_rb.added.clear(); g_rb.firstAddedNode = -1; g_rb.retired.clear(); }
static void rbWriteOps(App& app, FILE* f, const std::function<std::string(const std::string&)>& ref) {
    size_t ai = 0;
    const auto& ops = app.scene.ops;
    for (size_t i = 0; i <= ops.size(); i++) {
        while (ai < g_rb.added.size() && g_rb.added[ai].opPos <= (int)i) fprintf(f, "rigjoint=%s\n", rbJointLine(g_rb.added[ai++]).c_str());
        if (i == ops.size()) break;
        const Scene::Op& op = ops[i];
        fprintf(f, "op=%d|%d|%s\n", op.type, op.type >= 3 ? op.target : (op.srgb ? 1 : 0), op.path.rfind("mem:", 0) == 0 ? op.path.c_str() : ref(op.path).c_str());
    }
}
static void rbResetAll() { g_sockets.clear(); g_rbResetAdded(); g_rb.g.clear(); g_rb.mods.clear(); g_rb.editing = false; g_rb.drag = g_rb.hover = g_rb.sel = -1; }
static bool rbGuideSelected() { return g_rb.editing && g_rb.show && g_rb.sel >= 0 && g_rb.sel < (int)g_rb.g.size(); }

// ---- Sockets: the panel (Rigging) and the viewport markers / gizmo
static bool g_showSockets = true;
static Mat4 socketWorld(App& app, const Socket& so) {
    const Mat4 jw = so.node >= 0 && so.node < (int)app.nodeWorld.size() ? orthoNormal(app.nodeWorld[so.node]) : Mat4::identity();
    return jw * so.offset;
}
static bool socketOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (g_sockets.empty() || !(g_showSockets && (g_workspace == 7 || g_selSocket >= 0))) return false;
    if (g_selSocket >= (int)g_sockets.size()) g_selSocket = -1;
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    bool used = false;
    if (g_selSocket >= 0 && app.gizmoOp != 3) {   // move / rotate the socket (W / E), like Unreal's socket preview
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
static void socketsPanel(App& app) {
    if (!beginSection("Sockets (weapons, props)", false)) return;
    ImGui::TextWrapped("Named attach points on joints, like Unreal's. Click one in the viewport to move (W) or turn (E) it.\nA prop goes in with Details > Follow a joint > Socket, or the button below.");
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
    if (ImGui::Button("Add game sockets")) {   // the usual set (Unreal mannequin names)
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
                const Vec3 off = std::string(d.name) == "hip_r" ? Vec3(-0.18f, 0, 0) : Vec3(0, 0, -0.16f);   // (world: right of / behind the body)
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
