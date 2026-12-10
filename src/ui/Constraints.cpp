// Constraints (Maya's Constrain menu): any joint, control or mesh follows one or more targets - joints,
// controls or meshes - blended by weight. Parent (move + turn), Point (move), Orient (turn), Scale, Aim
// (point an axis at the targets, an up axis kept up) and Pole vector (an IK handle's elbow / knee aims at
// an object). With Maintain offset the driven keeps where it was relative to each target when made.
//
// When they run: constraints on controls right after the controls are placed (so the rig then poses the
// joints from them); on joints at the end of the rig (after IK, twists and ribbons); on meshes after the
// pose. References keep the name of what they point at, so they survive rebuilds and renumbering.
#include "StagerApp.h"
#include "UndoState.h"

static const char* kConsNames[6] = { "Parent", "Point", "Orient", "Scale", "Aim", "Pole vector" };
static const char* kAxisNames[6] = { "+X", "+Y", "+Z", "-X", "-Y", "-Z" };

static Mat4 rotPart(const Mat4& m) { Mat4 r = orthoNormal(m); r.m[0][3] = r.m[1][3] = r.m[2][3] = 0; return r; }
static Vec3 scalePart(const Mat4& m) {
    return Vec3(length(Vec3(m.m[0][0], m.m[1][0], m.m[2][0])), length(Vec3(m.m[0][1], m.m[1][1], m.m[2][1])), length(Vec3(m.m[0][2], m.m[1][2], m.m[2][2])));
}
// quaternion from / to a rotation matrix (for blending turns by weight)
static void toQuat(const Mat4& R, float q[4]) {
    const float tr = R.m[0][0] + R.m[1][1] + R.m[2][2];
    if (tr > 0) { const float s = std::sqrt(tr + 1.0f) * 2; q[3] = 0.25f * s; q[0] = (R.m[2][1] - R.m[1][2]) / s; q[1] = (R.m[0][2] - R.m[2][0]) / s; q[2] = (R.m[1][0] - R.m[0][1]) / s; }
    else if (R.m[0][0] > R.m[1][1] && R.m[0][0] > R.m[2][2]) { const float s = std::sqrt(1.0f + R.m[0][0] - R.m[1][1] - R.m[2][2]) * 2; q[3] = (R.m[2][1] - R.m[1][2]) / s; q[0] = 0.25f * s; q[1] = (R.m[0][1] + R.m[1][0]) / s; q[2] = (R.m[0][2] + R.m[2][0]) / s; }
    else if (R.m[1][1] > R.m[2][2]) { const float s = std::sqrt(1.0f + R.m[1][1] - R.m[0][0] - R.m[2][2]) * 2; q[3] = (R.m[0][2] - R.m[2][0]) / s; q[0] = (R.m[0][1] + R.m[1][0]) / s; q[1] = 0.25f * s; q[2] = (R.m[1][2] + R.m[2][1]) / s; }
    else { const float s = std::sqrt(1.0f + R.m[2][2] - R.m[0][0] - R.m[1][1]) * 2; q[3] = (R.m[1][0] - R.m[0][1]) / s; q[0] = (R.m[0][2] + R.m[2][0]) / s; q[1] = (R.m[1][2] + R.m[2][1]) / s; q[2] = 0.25f * s; }
}
static Mat4 fromQuat(const float qi[4]) {
    float n = std::sqrt(qi[0] * qi[0] + qi[1] * qi[1] + qi[2] * qi[2] + qi[3] * qi[3]);
    if (n < 1e-8f) return Mat4::identity();
    const float x = qi[0] / n, y = qi[1] / n, z = qi[2] / n, w = qi[3] / n;
    Mat4 R = Mat4::identity();
    R.m[0][0] = 1 - 2 * (y * y + z * z); R.m[0][1] = 2 * (x * y - z * w); R.m[0][2] = 2 * (x * z + y * w);
    R.m[1][0] = 2 * (x * y + z * w); R.m[1][1] = 1 - 2 * (x * x + z * z); R.m[1][2] = 2 * (y * z - x * w);
    R.m[2][0] = 2 * (x * z - y * w); R.m[2][1] = 2 * (y * z + x * w); R.m[2][2] = 1 - 2 * (x * x + y * y);
    return R;
}
static Vec3 axisVec(int a) { Vec3 v(0, 0, 0); (&v.x)[a % 3] = a < 3 ? 1.0f : -1.0f; return v; }

// what a reference points at now (fixing its index from its name if things were renumbered)
static bool resolve(App& app, RigRef& r) {
    const Scene& sc = app.scene;
    if (r.kind == 0) {
        if (r.index >= 0 && r.index < sc.nodeCount() && sc.nodeNames[r.index] == r.name) return true;
        for (int n = 0; n < sc.nodeCount(); n++) if (sc.nodeNames[n] == r.name) { r.index = n; return true; }
    } else if (r.kind == 1) {
        if (r.index >= 0 && r.index < (int)g_rig.controls.size() && std::strcmp(g_rig.controls[r.index].name, r.name) == 0) return true;
        for (int i = 0; i < (int)g_rig.controls.size(); i++) if (std::strcmp(g_rig.controls[i].name, r.name) == 0) { r.index = i; return true; }
    } else if (r.kind == 2) {
        if (r.index >= 0 && r.index < (int)sc.meshes.size() && !sc.meshes[r.index].deleted && sc.meshes[r.index].name == r.name) return true;
        for (int i = 0; i < (int)sc.meshes.size(); i++) if (!sc.meshes[i].deleted && sc.meshes[i].name == r.name) { r.index = i; return true; }
    }
    return false;
}

static Mat4 meshPlace(const App& app, const Mesh& m, const std::vector<Mat4>& W) {
    return m.instanceNodes.empty() ? m.userXform : m.userXform * instanceWorld(W, m, 0);
}

static bool refWorld(App& app, RigRef& r, const std::vector<Mat4>& W, Mat4& out) {
    if (!resolve(app, r)) return false;
    if (r.kind == 0) { if (r.index >= (int)W.size()) return false; out = W[r.index]; return true; }
    if (r.kind == 1) { if (r.index >= (int)g_ctrlWorld.size()) return false; out = g_ctrlWorld[r.index]; return true; }
    if (r.kind == 2) { out = meshPlace(app, app.scene.meshes[r.index], W); return true; }
    return false;
}

static std::string refLabel(const RigRef& r) {
    static const char* k[3] = { "joint", "control", "mesh" };
    if (r.kind < 0 || r.kind > 2) return "(nothing)";
    return std::string(r.name) + "  (" + k[r.kind] + ")";
}

// where the constraint puts the driven (its world now: cur)
static bool solveOne(App& app, RigConstraint& c, const std::vector<Mat4>& W, const Mat4& cur, Mat4& out) {
    float wsum = 0; Vec3 p(0, 0, 0), s(0, 0, 0); float q[4] = { 0, 0, 0, 0 }, q0[4] = { 0, 0, 0, 1 };
    bool first = true;
    for (int t = 0; t < c.nT && t < 4; t++) {
        Mat4 tw;
        if (c.w[t] <= 0 || !refWorld(app, c.tgt[t], W, tw)) continue;
        const Mat4 x = (c.maintain && c.type != 4) ? tw * c.off[t] : tw;
        const float w = c.w[t];
        wsum += w;
        p += x.translation() * w;
        s += scalePart(x) * w;
        float qt[4]; toQuat(rotPart(x), qt);
        if (first) { std::memcpy(q0, qt, sizeof(q0)); first = false; }
        if (qt[0] * q0[0] + qt[1] * q0[1] + qt[2] * q0[2] + qt[3] * q0[3] < 0) for (float& v : qt) v = -v;
        for (int k = 0; k < 4; k++) q[k] += qt[k] * w;
    }
    if (wsum <= 1e-6f) return false;
    p = p * (1.0f / wsum); s = s * (1.0f / wsum);
    const Mat4 R = fromQuat(q);
    const Vec3 cp = cur.translation(), cs = scalePart(cur);
    Mat4 cr = rotPart(cur);
    auto build = [&](const Mat4& rot, const Vec3& sc3, const Vec3& pos) {
        Mat4 m = rot;
        for (int col = 0; col < 3; col++) for (int r = 0; r < 3; r++) m.m[r][col] *= (&sc3.x)[col];
        m.m[0][3] = pos.x; m.m[1][3] = pos.y; m.m[2][3] = pos.z;
        return m;
    };
    switch (c.type) {
    case 0: out = build(R, cs, p); break;
    case 1: out = build(cr, cs, p); break;
    case 2: out = build(R, cs, cp); break;
    case 3: out = build(cr, s, cp); break;
    case 4: {
        // aim: the aim axis at the targets, the up axis as close to the world's up as it can be
        Vec3 aim = p - cp;
        if (length(aim) < 1e-6f) return false;
        aim = normalize(aim);
        const Vec3 la = axisVec(c.aimAxis), lu = axisVec(c.upAxis);
        Vec3 up(0, 1, 0);
        if (std::fabs(dot(up, aim)) > 0.99f) up = Vec3(0, 0, 1);
        Vec3 side = normalize(cross(aim, up));
        up = cross(side, aim);
        // world frame (aim, up, side) <- local frame (la, lu, la x lu)
        const Vec3 ls = cross(la, lu);
        if (length(ls) < 0.5f) return false;
        Mat4 Wf = Mat4::identity(), Lf = Mat4::identity();
        for (int r = 0; r < 3; r++) { Wf.m[r][0] = (&aim.x)[r]; Wf.m[r][1] = (&up.x)[r]; Wf.m[r][2] = (&side.x)[r]; Lf.m[r][0] = (&la.x)[r]; Lf.m[r][1] = (&lu.x)[r]; Lf.m[r][2] = (&ls.x)[r]; }
        out = build(Wf * inverse(Lf), cs, cp);
        break;
    }
    default: return false;
    }
    return true;
}

bool constraintsApply(App& app, std::vector<Mat4>& W, int drivenKind) {
    if (g_constraints.empty()) return false;
    Scene& sc = app.scene;
    bool any = false;
    for (RigConstraint& c : g_constraints) {
        if (!c.on || c.driven.kind != drivenKind || c.type == 5) continue;
        if (!resolve(app, c.driven)) continue;
        Mat4 cur;
        if (drivenKind == 0) { if (c.driven.index >= (int)W.size()) continue; cur = W[c.driven.index]; }
        else if (drivenKind == 1) { if (c.driven.index >= (int)g_ctrlWorld.size()) continue; cur = g_ctrlWorld[c.driven.index]; }
        else { const Mesh& m = sc.meshes[c.driven.index]; if (m.skinned) continue; cur = meshPlace(app, m, W); }
        Mat4 nw;
        if (!solveOne(app, c, W, cur, nw)) continue;
        if (drivenKind == 0) setNodeWorld(sc, W, c.driven.index, nw);
        else if (drivenKind == 1) { g_ctrlOverride[c.driven.index] = nw; g_ctrlWorld[c.driven.index] = nw; }
        else {
            Mesh& m = sc.meshes[c.driven.index];
            m.userXform = m.instanceNodes.empty() ? nw : nw * inverse(instanceWorld(W, m, 0));
        }
        any = true;
    }
    return any;
}

// ---- making them ----
static RigConstraint g_draft;
static int g_draftType = 0;

static bool refFromSelection(App& app, RigRef& r) {
    const Scene& sc = app.scene;
    r = RigRef();
    if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size()) { r.kind = 1; r.index = g_rig.sel; snprintf(r.name, sizeof(r.name), "%s", g_rig.controls[g_rig.sel].name); return true; }
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)sc.meshes.size()) { r.kind = 2; r.index = app.selIndex; snprintf(r.name, sizeof(r.name), "%s", sc.meshes[app.selIndex].name.c_str()); return true; }
    if (g_selJoint >= 0 && g_selJoint < (int)sc.joints.size() && sc.joints[g_selJoint].node >= 0) {
        const int n = sc.joints[g_selJoint].node;
        r.kind = 0; r.index = n; snprintf(r.name, sizeof(r.name), "%s", sc.nodeNames[n].c_str()); return true;
    }
    return false;
}

static bool makeConstraint(App& app, RigConstraint c, std::string& err) {
    if (c.driven.kind < 0) { err = "Pick what's driven first."; return false; }
    if (c.nT == 0) { err = "Add at least one target."; return false; }
    for (int t = 0; t < c.nT; t++) if (c.tgt[t].kind == c.driven.kind && std::strcmp(c.tgt[t].name, c.driven.name) == 0) { err = "Something can't follow itself."; return false; }
    if (c.type == 5) {
        // pole vector: the IK handle's elbow / knee aims at the target control
        if (c.driven.kind != 1 || !resolve(app, c.driven) || g_rig.controls[c.driven.index].ikUpper < 0) { err = "Pole vector: the driven has to be an IK handle (an IK hand or foot control)."; return false; }
        if (c.tgt[0].kind != 1 || !resolve(app, c.tgt[0])) { err = "Pole vector: the target has to be a control (add one with Add control)."; return false; }
        g_rig.controls[c.driven.index].pole = c.tgt[0].index;
        app.timeJumped = true;
        return true;
    }
    // the offsets: where the driven is now relative to each target
    computePose(app, app.time, 0.0f);
    rigControlWorlds();
    Mat4 dw;
    if (!refWorld(app, c.driven, app.nodeWorld, dw)) { err = "Couldn't find the driven."; return false; }
    for (int t = 0; t < c.nT; t++) {
        Mat4 tw;
        if (!refWorld(app, c.tgt[t], app.nodeWorld, tw)) { err = std::string("Couldn't find ") + c.tgt[t].name + "."; return false; }
        c.off[t] = inverse(tw) * dw;
    }
    c.type = std::clamp(c.type, 0, 4);
    g_constraints.push_back(c);
    app.timeJumped = true;
    return true;
}

void constraintsPanel(App& app) {
    if (!beginSection("Constraints", false)) return;
    ImGui::TextWrapped("Make anything follow anything - joints, controls, meshes. Pick it in the viewport or the Scene list (joints: Skeleton in the Scene list).");
    // what's driven
    leftLabel("Driven");
    ImGui::TextUnformatted(refLabel(g_draft.driven).c_str());
    if (ImGui::Button("Driven = selection")) { RigRef r; if (refFromSelection(app, r)) g_draft.driven = r; else showToast(app, "Pick a control, mesh or joint first"); }
    ImGui::SameLine();
    if (ImGui::Button("Add selection as target") && g_draft.nT < 4) {
        RigRef r;
        if (refFromSelection(app, r)) { g_draft.tgt[g_draft.nT] = r; g_draft.w[g_draft.nT] = 1.0f; g_draft.nT++; }
        else showToast(app, "Pick a control, mesh or joint first");
    }
    if (g_rigMulti.size() >= 2 && ImGui::Button("From picked controls (targets first, driven last - like Maya)")) {
        g_draft.nT = 0;
        for (size_t k = 0; k + 1 < g_rigMulti.size() && g_draft.nT < 4; k++) {
            RigRef& r = g_draft.tgt[g_draft.nT]; r.kind = 1; r.index = g_rigMulti[k]; snprintf(r.name, sizeof(r.name), "%s", g_rig.controls[g_rigMulti[k]].name);
            g_draft.w[g_draft.nT++] = 1.0f;
        }
        RigRef& d = g_draft.driven; d.kind = 1; d.index = g_rigMulti.back(); snprintf(d.name, sizeof(d.name), "%s", g_rig.controls[g_rigMulti.back()].name);
    }
    for (int t = 0; t < g_draft.nT; t++) {
        ImGui::PushID(t);
        ImGui::BulletText("%s", refLabel(g_draft.tgt[t]).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) { for (int k = t; k + 1 < g_draft.nT; k++) { g_draft.tgt[k] = g_draft.tgt[k + 1]; g_draft.w[k] = g_draft.w[k + 1]; } g_draft.nT--; ImGui::PopID(); break; }
        ImGui::PopID();
    }
    lCombo("Type", &g_draftType, kConsNames, 6);
    if (g_draftType == 4) {
        lCombo("Aim axis", &g_draft.aimAxis, kAxisNames, 6);
        lCombo("Up axis", &g_draft.upAxis, kAxisNames, 6);
    }
    if (g_draftType != 4 && g_draftType != 5) { bool mo = g_draft.maintain != 0; if (lCheckbox("Maintain offset", &mo)) g_draft.maintain = mo ? 1 : 0; }
    helpMarker("Parent: moves and turns with the targets. Point: moves. Orient: turns. Scale: scales. Aim: points an axis at the targets with another axis kept up. Pole vector: an IK hand / foot's elbow or knee aims at the target control.\n"
               "Several targets: blended by their weights (space switching by keying the weights).\nMaintain offset: it stays where it is now, relative to the targets.");
    if (ImGui::Button("Create constraint", ImVec2(-FLT_MIN, 0))) {
        RigConstraint c = g_draft; c.type = g_draftType;
        std::string err;
        if (makeConstraint(app, c, err)) { showToast(app, std::string(kConsNames[g_draftType]) + " constraint made"); g_draft.nT = 0; }
        else app.message = err;
    }
    // the ones made
    if (!g_constraints.empty()) {
        subHeading("In the scene");
        int remove = -1;
        for (int i = 0; i < (int)g_constraints.size(); i++) {
            RigConstraint& c = g_constraints[i];
            ImGui::PushID(i);
            bool on = c.on != 0;
            if (ImGui::Checkbox("##on", &on)) { c.on = on ? 1 : 0; app.timeJumped = true; }
            ImGui::SameLine();
            const bool open = ImGui::TreeNode("##c", "%s: %s", kConsNames[std::clamp(c.type, 0, 5)], c.driven.name);
            ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight());
            if (ImGui::SmallButton("x")) remove = i;
            if (open) {
                for (int t = 0; t < c.nT; t++) {
                    ImGui::PushID(t);
                    if (lSliderFloat(c.tgt[t].name, &c.w[t], 0.0f, 1.0f, "%.2f")) app.timeJumped = true;
                    ImGui::PopID();
                }
                if (c.type == 4) { lCombo("Aim axis", &c.aimAxis, kAxisNames, 6); lCombo("Up axis", &c.upAxis, kAxisNames, 6); }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (remove >= 0) { g_constraints.erase(g_constraints.begin() + remove); app.timeJumped = true; }
    }
    endSection();
}

// saved with the rig (after its offset groups)
void constraintsVisit(Archive& ar) {
    uint32_t tag = ar.load ? 0u : 0x534E4F43u;   // "CONS"
    ar.pod(tag);
    if (ar.load && tag != 0x534E4F43u) { ar.pos -= sizeof(tag); g_constraints.clear(); return; }
    uint32_t n = (uint32_t)g_constraints.size(); ar.pod(n);
    if (ar.load) { if (n > 100000) n = 0; g_constraints.assign(n, RigConstraint()); }
    for (uint32_t k = 0; k < n; k++) ar.pod(g_constraints[k]);
}
