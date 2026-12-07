// Inbetweening (like Cascadeur's): fills the frames between key poses with motion that reads as natural,
// instead of curve-by-curve splines. It isn't a trained model - it's the rules animators use, applied per control:
//  - spacing: ease out of and into each pose, continuing the speed the neighbouring poses set
//  - overlap: parts further down a chain (forearm, hand, head) start a little later and catch up - drag
//  - arcs: turns travel along arcs (rotations blend as rotations, not as three separate curves)
//  - contacts: an IK foot or hand that doesn't move between the poses stays planted; one that does is
//    lifted on its way (Steps) and moves in the middle of the interval
//  - jumps: when both feet leave the ground, the hips follow a ballistic arc for the time in the air
// The frames it writes are keys marked as generated: run it again (after changing the poses) and they're
// made again; Clear removes them, leaving your poses.
#include "StagerApp.h"

static int g_ibStyle = 0;          // 0 natural, 1 steps (locomotion), 2 jump
static float g_ibEase = 0.6f;      // 0 keeps the speed through the poses, 1 settles into every pose
static float g_ibOverlap = 0.35f;  // drag down the chains
static float g_ibLift = 1.0f;      // step height
static int g_ibEvery = 1;          // a key every N frames

static const uint8_t kGenerated = 0x5A;   // Key::pad[0] on the frames made here

static Mat4 axisAngle(const Vec3& axis, float a) {
    Vec3 n = normalize(axis);
    float c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat4 r = Mat4::identity();
    r.m[0][0] = t * n.x * n.x + c;       r.m[0][1] = t * n.x * n.y - s * n.z; r.m[0][2] = t * n.x * n.z + s * n.y;
    r.m[1][0] = t * n.x * n.y + s * n.z; r.m[1][1] = t * n.y * n.y + c;       r.m[1][2] = t * n.y * n.z - s * n.x;
    r.m[2][0] = t * n.x * n.z - s * n.y; r.m[2][1] = t * n.y * n.z + s * n.x; r.m[2][2] = t * n.z * n.z + c;
    return r;
}
static float angleOf(const Mat4& r, Vec3& axis) {
    const float c = std::clamp((r.m[0][0] + r.m[1][1] + r.m[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f);
    const float a = std::acos(c);
    Vec3 v(r.m[2][1] - r.m[1][2], r.m[0][2] - r.m[2][0], r.m[1][0] - r.m[0][1]);
    if (length(v) < 1e-7f) { axis = Vec3(1, 0, 0); return a < 1e-3f ? 0.0f : a; }
    axis = normalize(v);
    return a;
}
static Mat4 rotOf(const Mat4& m) { Mat4 r = orthoNormal(m); r.m[0][3] = r.m[1][3] = r.m[2][3] = 0; return r; }

// a 0..1 Hermite: starts with slope m0, ends with slope m1 (0 = eases in / out)
static float hermite01(float u, float m0, float m1) {
    const float u2 = u * u, u3 = u2 * u;
    return (-2 * u3 + 3 * u2) + m0 * (u3 - 2 * u2 + u) + m1 * (u3 - u2);
}

// the pose key times of a set of curves (not the generated frames)
static std::vector<double> poseTimes(const std::map<std::string, Curve>& curves, const std::set<std::string>& ids) {
    std::set<double> ts;
    for (const std::string& id : ids) {
        auto it = curves.find(id);
        if (it == curves.end()) continue;
        for (const Key& k : it->second.keys) if (k.pad[0] != kGenerated) ts.insert(std::round(k.t * 1e4) / 1e4);
    }
    return std::vector<double>(ts.begin(), ts.end());
}

// a curve without its generated keys (what the poses alone say)
static Curve posesOnly(const Curve& c) {
    Curve o = c;
    o.keys.erase(std::remove_if(o.keys.begin(), o.keys.end(), [](const Key& k) { return k.pad[0] == kGenerated; }), o.keys.end());
    o.update();
    return o;
}

struct CtrlChans { int ctrl; std::string obj; std::vector<std::string> trs; std::vector<std::string> floats; int depth = 0; int kind = 0; };

// The rig's animated controls, with the channels that have keys
static std::vector<CtrlChans> animatedControls(App& app) {
    std::vector<CtrlChans> out;
    const int nC = (int)g_rig.controls.size();
    for (int i = 0; i < nC; i++) {
        CtrlChans cc; cc.ctrl = i; cc.obj = "ctrl:" + std::to_string(i);
        for (const ChanInfo& ch : objectChannels(cc.obj)) {
            auto it = app.curves.find(ch.id);
            if (it == app.curves.end() || it->second.keys.empty()) continue;
            std::string o, a; splitChan(ch.id, o, a);
            (trsIndex(a) >= 0 ? cc.trs : cc.floats).push_back(ch.id);
        }
        if (cc.trs.empty() && cc.floats.empty()) continue;
        for (int p = g_rig.controls[i].parent; p >= 0 && p < nC; p = g_rig.controls[p].parent) cc.depth++;
        cc.kind = i < (int)g_rigX.size() ? g_rigX[i].kind : 0;
        out.push_back(cc);
    }
    return out;
}

// a control's local matrix at t, from the pose curves (channels without keys keep the control's value)
static Mat4 localAt(App& app, const CtrlChans& cc, const std::map<std::string, Curve>& pc, double t) {
    float trs[9];
    const int ro = chanRotOrder(cc.obj);
    matrixTRS(g_rig.controls[cc.ctrl].local, trs, ro);
    for (const std::string& id : cc.trs) {
        std::string o, a; splitChan(id, o, a);
        auto it = pc.find(id);
        if (it != pc.end() && !it->second.keys.empty()) trs[trsIndex(a)] = it->second.eval(t);
    }
    (void)app;
    return trsMatrix(trs, ro);
}

// The frames between two pose times
static int inbetweenInterval(App& app, const std::vector<CtrlChans>& ctrls, const std::map<std::string, Curve>& pc,
                             double tP, double t0, double t1, double tN, float groundY, float H) {
    const double fps = std::max(1.0, app.scene.fps);
    const int f0 = (int)std::llround(t0 * fps), f1 = (int)std::llround(t1 * fps);
    if (f1 - f0 < 2) return 0;
    const float T = (float)(t1 - t0);
    int maxDepth = 1;
    for (const CtrlChans& c : ctrls) maxDepth = std::max(maxDepth, c.depth);
    // the feet: planted (not moving between the poses) or stepping; both off the ground = a jump
    bool airborne = g_ibStyle == 2;
    int written = 0;
    for (const CtrlChans& cc : ctrls) {
        const Mat4 A = localAt(app, cc, pc, t0), B = localAt(app, cc, pc, t1);
        const Mat4 P = localAt(app, cc, pc, tP), N = localAt(app, cc, pc, tN);
        const Mat4 pw = ctrlParentWorld(cc.ctrl);
        const Vec3 pa = A.translation(), pb = B.translation();
        const Vec3 wa = pw.transformPoint(pa), wb = pw.transformPoint(pb);
        // speed through the poses: what the neighbouring poses carry, eased by g_ibEase
        auto ratio = [&](float dPrev, double dtPrev, float dHere) {
            if (dtPrev <= 1e-6 || dHere < 1e-6f) return 0.0f;
            return std::clamp((float)(dPrev / dtPrev) / (dHere / T), 0.0f, 2.5f);
        };
        Vec3 ax; const float ang = angleOf(rotOf(B) * inverse(rotOf(A)), ax);
        Vec3 axP; const float angP = angleOf(rotOf(A) * inverse(rotOf(P)), axP);
        Vec3 axN; const float angN = angleOf(rotOf(N) * inverse(rotOf(B)), axN);
        const float dist = length(pb - pa);
        const float m0r = (1 - g_ibEase) * ratio(angP, t0 - tP, ang), m1r = (1 - g_ibEase) * ratio(angN, tN - t1, ang);
        const float m0t = (1 - g_ibEase) * ratio(length(pa - P.translation()), t0 - tP, dist), m1t = (1 - g_ibEase) * ratio(length(N.translation() - pb), tN - t1, dist);
        // drag: further down a chain starts later (and so moves faster to land on time)
        const float lag = (cc.kind == 0 ? g_ibOverlap * 0.3f * (float)cc.depth / maxDepth : 0.0f);
        const bool isFoot = cc.kind == 8, isHandle = cc.kind == 1;
        const bool planted = (isFoot || isHandle) && length(wb - wa) < 0.01f * H;
        const float horiz = length(Vec3(wb.x - wa.x, 0, wb.z - wa.z));
        bool isHips = std::string(g_rig.controls[cc.ctrl].name).find("COG") != std::string::npos;
        for (const RigSpineIK& sp : g_spineIKs) if (sp.hips == cc.ctrl) isHips = true;
        const int ro = chanRotOrder(cc.obj);
        float prevTRS[9]; matrixTRS(A, prevTRS, ro);
        for (int f = f0 + g_ibEvery; f < f1; f += g_ibEvery) {
            const double t = f / fps;
            const float u = (float)((t - t0) / (t1 - t0));
            // spacing
            float ur = std::clamp((u - lag) / std::max(0.2f, 1 - lag), 0.0f, 1.0f);
            float sR = hermite01(ur, m0r, m1r);
            float sT = hermite01(u, m0t, m1t);
            Vec3 pos;
            if (planted) pos = pa;
            else if ((isFoot || isHandle) && g_ibStyle == 1) {
                // a step: the foot leaves after the first fifth and lands before the last, lifted on the way
                const float w = std::clamp((u - 0.15f) / 0.7f, 0.0f, 1.0f);
                const float s = w * w * (3 - 2 * w);
                Vec3 wp = wa + (wb - wa) * s;
                if (isFoot) wp.y += std::min(horiz * 0.35f, 0.12f * H) * g_ibLift * std::sin(kPi * w);
                pos = inverse(pw).transformPoint(wp);
                sR = s;
            } else {
                Vec3 wp = wa + (wb - wa) * sT;
                if (isHandle && horiz > 0.02f * H) {
                    // hands travel on arcs: out from the line, away from the body (up a little)
                    wp.y += horiz * 0.12f * std::sin(kPi * u);
                }
                if (isHips && airborne) {
                    // ballistic: steady across, a parabola up and down for the time in the air
                    const float g = 9.81f * (H / 1.75f);
                    Vec3 lin = wa + (wb - wa) * u;
                    lin.y += 0.5f * g * T * T * u * (1 - u);
                    wp = lin;
                }
                pos = inverse(pw).transformPoint(wp);
            }
            Mat4 m = axisAngle(ax, ang * sR) * rotOf(A);
            if (ang < 1e-5f) m = rotOf(A);
            // keep the scale of the poses
            float sa[9], sb[9]; matrixTRS(A, sa, ro); matrixTRS(B, sb, ro);
            Mat4 full = m; full.m[0][3] = pos.x; full.m[1][3] = pos.y; full.m[2][3] = pos.z;
            float trs[9]; matrixTRS(full, trs, ro);
            for (int k = 6; k < 9; k++) trs[k] = sa[k] + (sb[k] - sa[k]) * sT;
            for (int k = 3; k < 6; k++) trs[k] = unwrapNear(trs[k], prevTRS[k]);
            for (int k = 0; k < 9; k++) prevTRS[k] = trs[k];
            for (const std::string& id : cc.trs) {
                std::string o, a; splitChan(id, o, a);
                Curve& cv = app.curves[id];
                const int ki = cv.setKey(t, trs[trsIndex(a)], TanLinear);
                if (ki >= 0) cv.keys[ki].pad[0] = kGenerated;
                written++;
            }
            // attributes (IK/FK, foot roll, fingers ...): eased; Space stays stepped
            for (const std::string& id : cc.floats) {
                std::string o, a; splitChan(id, o, a);
                auto it = pc.find(id);
                if (it == pc.end()) continue;
                const float va = it->second.eval(t0), vb = it->second.eval(t1);
                const float v = a == "space" ? (u < 1.0f ? va : vb) : va + (vb - va) * hermite01(u, 0, 0);
                Curve& cv = app.curves[id];
                const int ki = cv.setKey(t, v, TanLinear);
                if (ki >= 0) cv.keys[ki].pad[0] = kGenerated;
            }
        }
    }
    return written;
}

static void clearGenerated(App& app, double from, double to) {
    for (auto& kv : app.curves) {
        if (kv.first.rfind("ctrl:", 0) != 0) continue;
        auto& ks = kv.second.keys;
        const size_t before = ks.size();
        ks.erase(std::remove_if(ks.begin(), ks.end(), [&](const Key& k) { return k.pad[0] == kGenerated && k.t > from - 1e-6 && k.t < to + 1e-6; }), ks.end());
        if (ks.size() != before) kv.second.update();
    }
}

// Inbetween the interval at the playhead (all = every interval between poses)
static void runInbetween(App& app, bool all) {
    std::vector<CtrlChans> ctrls = animatedControls(app);
    if (ctrls.empty()) { app.message = "Key two or more poses on the rig's controls first."; return; }
    std::set<std::string> ids;
    for (const CtrlChans& c : ctrls) { for (auto& s : c.trs) ids.insert(s); for (auto& s : c.floats) ids.insert(s); }
    std::vector<double> ts = poseTimes(app.curves, ids);
    if (ts.size() < 2) { app.message = "Key two or more poses on the rig's controls first."; return; }
    // what the poses alone say
    std::map<std::string, Curve> pc;
    for (const std::string& id : ids) pc[id] = posesOnly(app.curves[id]);
    // the character's size and the floor
    float y0 = 1e30f, y1 = -1e30f;
    for (const Joint& j : app.scene.joints) if (j.owner == 0 && j.node >= 0 && j.node < (int)app.nodeWorld.size()) { y0 = std::min(y0, app.nodeWorld[j.node].m[1][3]); y1 = std::max(y1, app.nodeWorld[j.node].m[1][3]); }
    const float H = y1 > y0 ? std::max(0.3f, y1 - y0) : 1.75f;
    rigControlWorlds();
    int n = 0, intervals = 0;
    auto doOne = [&](size_t k) {
        const double tP = k > 0 ? ts[k - 1] : ts[k], t0 = ts[k], t1 = ts[k + 1], tN = k + 2 < ts.size() ? ts[k + 2] : ts[k + 1];
        clearGenerated(app, t0 + 1e-4, t1 - 1e-4);
        n += inbetweenInterval(app, ctrls, pc, tP, t0, t1, tN, app.scene.groundHeight, H);
        intervals++;
    };
    if (all) for (size_t k = 0; k + 1 < ts.size(); k++) doOne(k);
    else {
        size_t k = 0;
        while (k + 2 < ts.size() && ts[k + 1] <= app.time + 1e-6) k++;
        doOne(k);
    }
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    updateKeyRange(app);
    app.timeJumped = true;
    showToast(app, intervals == 1 ? std::string("Inbetweened the interval") : "Inbetweened " + std::to_string(intervals) + " intervals");
}

void inbetweenPanel(App& app) {
    const char* styles[] = { "Natural", "Steps (walk / run)", "Jump" };
    lCombo("Style", &g_ibStyle, styles, 3);
    lSliderFloat("Ease into poses", &g_ibEase, 0.0f, 1.0f, "%.2f");
    lSliderFloat("Overlap", &g_ibOverlap, 0.0f, 1.0f, "%.2f");
    if (g_ibStyle == 1) lSliderFloat("Step height", &g_ibLift, 0.0f, 2.0f, "%.2fx");
    lSliderInt("Key every", &g_ibEvery, 1, 4, g_ibEvery == 1 ? "frame" : "%d frames");
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3.0f;
    if (ImGui::Button("This interval", ImVec2(bw, 0))) runInbetween(app, false);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Between the poses either side of the playhead");
    ImGui::SameLine();
    if (ImGui::Button("All", ImVec2(bw, 0))) runInbetween(app, true);
    ImGui::SameLine();
    if (ImGui::Button("Clear", ImVec2(bw, 0))) { clearGenerated(app, -1e9, 1e9); g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear(); app.timeJumped = true; showToast(app, "Back to your poses"); }
}
