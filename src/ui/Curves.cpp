// Curves: draw them in the viewport, edit their points, and use them in the rig -
// as a control's shape, a motion path, a spline IK chain, or a curve joints ride on (lips, brows).
// Smooth curves pass through their points (Catmull-Rom, like Maya's EP curve tool).
#include "StagerApp.h"

// ---------------------------------------------------------------------------------------------
// Evaluation

struct CurveCache { std::vector<Vec3> p; std::vector<float> len; };   // samples along the curve, arc length at each
static std::vector<CurveCache> g_cache;
static const std::vector<Mat4>* g_curveW = nullptr;
static bool g_drawing = false;      // Draw curve: clicks add points
static int g_cvSel = -1;            // the selected point of the selected curve

static Mat4 curveSpace(const RigCurve& c) {
    if (c.parentCtrl >= 0 && c.parentCtrl < (int)g_ctrlWorld.size()) return g_ctrlWorld[c.parentCtrl];
    if (c.parentNode >= 0 && g_curveW && c.parentNode < (int)g_curveW->size()) return orthoNormal((*g_curveW)[c.parentNode]);
    return Mat4::identity();
}
static Mat4 cvSpace(const RigCurve& c, int k) {
    const int d = k < (int)c.cvCtrl.size() ? c.cvCtrl[k] : -1;
    if (d >= 0 && d < (int)g_ctrlWorld.size()) return g_ctrlWorld[d];
    return curveSpace(c);
}
static Vec3 cvWorld(const RigCurve& c, int k) { return cvSpace(c, k).transformPoint(c.pts[k]); }

static void sampleCurve(const RigCurve& c, CurveCache& out) {
    out.p.clear(); out.len.clear();
    const int n = (int)c.pts.size();
    if (n == 0) return;
    std::vector<Vec3> P(n);
    for (int k = 0; k < n; k++) P[k] = cvWorld(c, k);
    if (n == 1) { out.p = { P[0] }; out.len = { 0 }; return; }
    const bool closed = c.closed && n >= 3;
    const int segs = closed ? n : n - 1;
    auto at = [&](int k) { if (closed) return P[((k % n) + n) % n]; return P[std::clamp(k, 0, n - 1)]; };
    const int per = c.smooth ? 12 : 1;
    for (int s = 0; s < segs; s++) {
        Vec3 p0 = at(s - 1), p1 = at(s), p2 = at(s + 1), p3 = at(s + 2);
        // open ends: mirror the neighbour so the curve leaves straight
        if (!closed && s == 0) p0 = p1 * 2.0f - p2;
        if (!closed && s == segs - 1) p3 = p2 * 2.0f - p1;
        for (int i = 0; i < per; i++) {
            const float t = (float)i / per, t2 = t * t, t3 = t2 * t;
            Vec3 q = c.smooth ? (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 + (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f : p1;
            out.p.push_back(q);
        }
    }
    out.p.push_back(closed ? P[0] : P[n - 1]);
    out.len.resize(out.p.size());
    out.len[0] = 0;
    for (size_t k = 1; k < out.p.size(); k++) out.len[k] = out.len[k - 1] + length(out.p[k] - out.p[k - 1]);
}

// position and direction at u (0..1 by length)
static bool curveAt(int ci, float u, Vec3& pos, Vec3& tan) {
    if (ci < 0 || ci >= (int)g_cache.size()) return false;
    const CurveCache& cc = g_cache[ci];
    if (cc.p.empty()) return false;
    if (cc.p.size() == 1) { pos = cc.p[0]; tan = Vec3(0, 0, 1); return true; }
    const float L = cc.len.back();
    const float want = std::clamp(u, 0.0f, 1.0f) * L;
    size_t k = 1;
    while (k + 1 < cc.len.size() && cc.len[k] < want) k++;
    const float seg = std::max(1e-9f, cc.len[k] - cc.len[k - 1]);
    const float t = std::clamp((want - cc.len[k - 1]) / seg, 0.0f, 1.0f);
    pos = cc.p[k - 1] + (cc.p[k] - cc.p[k - 1]) * t;
    tan = cc.p[k] - cc.p[k - 1];
    tan = length(tan) > 1e-9f ? normalize(tan) : Vec3(0, 0, 1);
    return true;
}

static float nearestU(int ci, const Vec3& p) {
    if (ci < 0 || ci >= (int)g_cache.size() || g_cache[ci].p.size() < 2) return 0;
    const CurveCache& cc = g_cache[ci];
    float best = 1e30f, bu = 0;
    for (size_t k = 1; k < cc.p.size(); k++) {
        const Vec3 a = cc.p[k - 1], d = cc.p[k] - a;
        const float l2 = dot(d, d);
        const float t = l2 > 1e-12f ? std::clamp(dot(p - a, d) / l2, 0.0f, 1.0f) : 0.0f;
        const float dist = length(a + d * t - p);
        if (dist < best) { best = dist; bu = (cc.len[k - 1] + (cc.len[k] - cc.len[k - 1]) * t) / std::max(1e-9f, cc.len.back()); }
    }
    return bu;
}

void curvesUpdate(App& app, const std::vector<Mat4>& W) {
    (void)app;
    g_curveW = &W;
    g_cache.resize(g_curves.size());
    for (size_t i = 0; i < g_curves.size(); i++) sampleCurve(g_curves[i], g_cache[i]);
}

// motion path: the frame a path control rides in (along the curve; facing down it when it follows)
bool curvePathFrame(int ctrl, Mat4& out) {
    for (const RigCurvePath& p : g_curvePaths) {
        if (p.ctrl != ctrl) continue;
        Vec3 pos, tan;
        if (!curveAt(p.curve, p.u, pos, tan)) return false;
        Mat4 f = Mat4::identity();
        if (p.follow) {
            // Z down the curve, Y as close to up as it can be
            Vec3 z = tan, up(0, 1, 0);
            if (std::fabs(dot(z, up)) > 0.98f) up = Vec3(1, 0, 0);
            Vec3 x = normalize(cross(up, z)), y = cross(z, x);
            f.m[0][0] = x.x; f.m[1][0] = x.y; f.m[2][0] = x.z;
            f.m[0][1] = y.x; f.m[1][1] = y.y; f.m[2][1] = y.z;
            f.m[0][2] = z.x; f.m[1][2] = z.y; f.m[2][2] = z.z;
        }
        f.m[0][3] = pos.x; f.m[1][3] = pos.y; f.m[2][3] = pos.z;
        out = f;
        return true;
    }
    return false;
}

float* curvePathU(int ctrl) { for (RigCurvePath& p : g_curvePaths) if (p.ctrl == ctrl) return &p.u; return nullptr; }

static Mat4 rotPart(const Mat4& m) { Mat4 r = orthoNormal(m); r.m[0][3] = r.m[1][3] = r.m[2][3] = 0; return r; }
static Vec3 rotVec(const Mat4& m, const Vec3& v) { return m.transformPoint(v) - m.transformPoint(Vec3(0, 0, 0)); }

// spline IK: the chain lies along the curve by length (stretching to its length if asked), each bone aimed down it
void curvesApplyIK(App& app, std::vector<Mat4>& W) {
    const Scene& sc = app.scene;
    const int nN = (int)W.size();
    for (const RigCurveIK& ik : g_curveIKs) {
        const int n = (int)ik.joints.size();
        if (n < 2 || ik.curve < 0 || ik.curve >= (int)g_cache.size() || g_cache[ik.curve].p.size() < 2) continue;
        bool ok = true; for (int j : ik.joints) if (j < 0 || j >= nN) ok = false;
        if (!ok) continue;
        std::vector<Vec3> rp(n); std::vector<float> rl(n, 0);
        for (int k = 0; k < n; k++) rp[k] = sc.restWorld(ik.joints[k]).translation();
        for (int k = 1; k < n; k++) rl[k] = rl[k - 1] + length(rp[k] - rp[k - 1]);
        const float total = std::max(1e-6f, rl[n - 1]);
        const float clen = std::max(1e-6f, g_cache[ik.curve].len.back());
        // what the chain's parent turned since rest
        const int par = ik.joints[0] < (int)sc.nodeParents.size() ? sc.nodeParents[ik.joints[0]] : -1;
        const Mat4 D = par >= 0 && par < nN ? rotPart(W[par]) * inverse(rotPart(sc.restWorld(par))) : Mat4::identity();
        std::vector<Vec3> pos(n);
        for (int k = 0; k < n; k++) { Vec3 t; curveAt(ik.curve, ik.stretch ? rl[k] / total : std::min(1.0f, rl[k] / clen), pos[k], t); }
        for (int k = 0; k < n; k++) {
            const Mat4 restR = rotPart(sc.restWorld(ik.joints[k]));
            Mat4 R = D * restR;
            if (k + 1 < n) {
                const Vec3 rd = rotVec(D, rp[k + 1] - rp[k]), nd = pos[k + 1] - pos[k];
                if (length(rd) > 1e-7f && length(nd) > 1e-7f) R = rotPart(rotBetween(rd, nd)) * R;
            } else if (k > 0) {
                const Vec3 rd = rotVec(D, rp[k] - rp[k - 1]), nd = pos[k] - pos[k - 1];
                if (length(rd) > 1e-7f && length(nd) > 1e-7f) R = rotPart(rotBetween(rd, nd)) * R;
            }
            Mat4 nw = R;
            nw.m[0][3] = pos[k].x; nw.m[1][3] = pos[k].y; nw.m[2][3] = pos[k].z;
            setNodeWorld(sc, W, ik.joints[k], nw);
        }
    }
}

// point on curve: each joint moves as its spot on the curve moves
void curvesApplyAttach(App& app, std::vector<Mat4>& W) {
    const Scene& sc = app.scene;
    for (const RigCurveAttach& a : g_curveAttach) {
        if (a.node < 0 || a.node >= (int)W.size()) continue;
        Vec3 p, t;
        if (!curveAt(a.curve, a.u, p, t)) continue;
        const Vec3 d = p - a.restPos;
        if (length(d) < 1e-7f) continue;
        Mat4 nw = W[a.node];
        nw.m[0][3] += d.x; nw.m[1][3] += d.y; nw.m[2][3] += d.z;
        setNodeWorld(sc, W, a.node, nw);
    }
}

// ---------------------------------------------------------------------------------------------
// Bookkeeping: controls renumbered / removed, joints inserted, a character's rig removed, saving

void curvesRemapControls(const std::vector<int>& map) {
    auto fix = [&](int& r) { if (r >= 0) r = r < (int)map.size() ? map[r] : -1; };
    for (RigCurve& c : g_curves) {
        if (c.parentCtrl >= 0) {
            const int was = c.parentCtrl;
            fix(c.parentCtrl);
            if (c.parentCtrl < 0 && was >= 0) { c.asShape = false; }
        }
        for (int& d : c.cvCtrl) fix(d);
    }
    for (RigCurvePath& p : g_curvePaths) fix(p.ctrl);
    g_curvePaths.erase(std::remove_if(g_curvePaths.begin(), g_curvePaths.end(), [](const RigCurvePath& p) { return p.ctrl < 0; }), g_curvePaths.end());
}

void curvesNodesInserted(int atNode) {
    auto n = [&](int& v) { if (v >= atNode) v++; };
    for (RigCurve& c : g_curves) if (c.parentNode >= 0) n(c.parentNode);
    for (RigCurveIK& ik : g_curveIKs) for (int& j : ik.joints) n(j);
    for (RigCurveAttach& a : g_curveAttach) n(a.node);
}

static void deleteCurve(int ci) {
    if (ci < 0 || ci >= (int)g_curves.size()) return;
    g_curves.erase(g_curves.begin() + ci);
    auto fix = [&](int& r) { if (r == ci) r = -1; else if (r > ci) r--; };
    for (RigCurveIK& ik : g_curveIKs) fix(ik.curve);
    for (RigCurveAttach& a : g_curveAttach) fix(a.curve);
    for (RigCurvePath& p : g_curvePaths) fix(p.curve);
    g_curveIKs.erase(std::remove_if(g_curveIKs.begin(), g_curveIKs.end(), [](const RigCurveIK& k) { return k.curve < 0; }), g_curveIKs.end());
    g_curveAttach.erase(std::remove_if(g_curveAttach.begin(), g_curveAttach.end(), [](const RigCurveAttach& k) { return k.curve < 0; }), g_curveAttach.end());
    g_curvePaths.erase(std::remove_if(g_curvePaths.begin(), g_curvePaths.end(), [](const RigCurvePath& k) { return k.curve < 0; }), g_curvePaths.end());
    if (g_curveSel == ci) g_curveSel = -1; else if (g_curveSel > ci) g_curveSel--;
    g_cvSel = -1;
    if (ci < (int)g_cache.size()) g_cache.erase(g_cache.begin() + ci);
}

void curvesRemoveOwner(App& app, int owner) {
    (void)app;
    for (int i = (int)g_curves.size() - 1; i >= 0; i--) if (g_curves[i].owner == owner) deleteCurve(i);
}

void curvesVisit(Archive& ar) {
    uint32_t tag = ar.load ? 0u : 0x56525543u;
    ar.pod(tag);
    if (ar.load && tag != 0x56525543u) { ar.pos -= sizeof(tag); g_curves.clear(); g_curveIKs.clear(); g_curveAttach.clear(); g_curvePaths.clear(); g_curveSel = -1; return; }
    ar.vec(g_curves, [&](RigCurve& c) {
        ar.str(c.name);
        ar.vec(c.pts, [&](Vec3& p) { ar.pod(p); });
        ar.vec(c.cvCtrl, [&](int& d) { ar.pod(d); });
        ar.pod(c.parentCtrl); ar.pod(c.parentNode); ar.pod(c.closed); ar.pod(c.smooth); ar.pod(c.visible); ar.pod(c.asShape);
        ar.pod(c.color); ar.pod(c.owner);
        if (ar.load) c.cvCtrl.resize(c.pts.size(), -1);
    });
    ar.vec(g_curveIKs, [&](RigCurveIK& k) { ar.pod(k.curve); ar.vec(k.joints, [&](int& j) { ar.pod(j); }); ar.pod(k.stretch); });
    ar.vec(g_curveAttach, [&](RigCurveAttach& a) { ar.pod(a); });
    ar.vec(g_curvePaths, [&](RigCurvePath& p) { ar.pod(p); });
    if (ar.load) { if (g_curveSel >= (int)g_curves.size()) g_curveSel = -1; g_cvSel = -1; }
}

// ---------------------------------------------------------------------------------------------
// Viewport

void overlayStrip(const CameraView& cam, int viewportH, std::vector<OverlayVertex>& out, const Vec3& a, const Vec3& b, float px, const float* col) {
    const Vec3 camFwd = normalize(Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]));
    const float tanH = std::tan(cam.fovY * 0.5f), vh = (float)std::max(1, viewportH);
    auto pxWorld = [&](const Vec3& p) { if (cam.ortho) return cam.orthoHeight / vh; return 2.0f * std::max(1e-4f, dot(p - cam.position, camFwd)) * tanH / vh; };
    const Vec3 va = cam.ortho ? camFwd : normalize(a - cam.position), vb = cam.ortho ? camFwd : normalize(b - cam.position);
    const Vec3 d = b - a;
    const float L = length(d);
    if (L < 1e-9f) return;
    Vec3 sa = cross(d, va), sb = cross(d, vb);
    if (length(sa) < 1e-12f || length(sb) < 1e-12f) return;
    const float wa = pxWorld(a), wb = pxWorld(b);
    sa = normalize(sa) * (px * 0.5f * wa); sb = normalize(sb) * (px * 0.5f * wb);
    const Vec3 e = d * (1.0f / L);
    const Vec3 A = a - e * (px * 0.5f * wa) - va * (wa * 3.0f), B = b + e * (px * 0.5f * wb) - vb * (wb * 3.0f);
    const Vec3 q[6] = { A - sa, A + sa, B + sb, A - sa, B + sb, B - sb };
    for (const Vec3& p : q) out.push_back({ { p.x, p.y, p.z }, { col[0], col[1], col[2], col[3] } });
}

// where a click lands: on a mesh if it hits one, else on a plane facing the camera through `through`
static Vec3 clickPoint(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mp, const Vec3& through) {
    const float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
    Vec3 o, d; mouseRay(cam, nx, ny, o, d);
    float best = 1e30f;
    std::vector<Vec3> wp;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        if (!m.visible || m.deleted || m.stage != 0) continue;
        meshWorldPoints(app, mi, wp);
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
            float h;
            if (m.indices[t] >= wp.size() || m.indices[t + 1] >= wp.size() || m.indices[t + 2] >= wp.size()) continue;
            if (rayTriangle(o, d, wp[m.indices[t]], wp[m.indices[t + 1]], wp[m.indices[t + 2]], h) && h > 0 && h < best) best = h;
        }
    }
    if (best < 1e29f) return o + d * best;
    const Vec3 n = normalize(Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]));
    const float den = dot(d, n);
    if (std::fabs(den) < 1e-6f) return through;
    const float t = dot(through - o, n) / den;
    return o + d * std::max(0.0f, t);
}

static int newCurve(App& app) {
    RigCurve c;
    c.name = "curve" + std::to_string(g_curves.size() + 1);
    c.owner = 0;
    (void)app;
    g_curves.push_back(c);
    g_curveSel = (int)g_curves.size() - 1;
    g_cvSel = -1;
    return g_curveSel;
}

static void addPointWorld(RigCurve& c, const Vec3& w, int after) {
    const Mat4 sp = curveSpace(c);
    const Vec3 local = inverse(sp).transformPoint(w);
    const int at = after < 0 ? (int)c.pts.size() : after + 1;
    c.pts.insert(c.pts.begin() + at, local);
    c.cvCtrl.insert(c.cvCtrl.begin() + at, -1);
}

bool curveViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (g_curves.empty() && !g_drawing) return false;
    if (g_cache.size() != g_curves.size()) curvesUpdate(app, app.nodeWorld);
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        const float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        const float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        const float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    const ImVec2 mp = io.MousePos;
    std::vector<char> hid;
    rigModeHidden(hid);
    // draw every curve; find the one under the mouse
    int hoverCurve = -1; float hd = 6.0f * dpi;
    for (int ci = 0; ci < (int)g_curves.size() && ci < (int)g_cache.size(); ci++) {
        const RigCurve& c = g_curves[ci];
        if (!c.visible) continue;
        float col[4] = { c.color[0], c.color[1], c.color[2], 1.0f };
        float th = 1.25f * dpi;
        std::vector<OverlayVertex>* out = &g_ctrlTrisTop;
        if (c.asShape && c.parentCtrl >= 0 && c.parentCtrl < (int)g_rig.controls.size()) {
            const RigControl& pc = g_rig.controls[c.parentCtrl];
            if (!pc.visible || (c.parentCtrl < (int)hid.size() && hid[c.parentCtrl]) || !g_rig.show) continue;
            for (int k = 0; k < 3; k++) col[k] = pc.color[k];
            col[3] = std::clamp(rigLook(c.parentCtrl).opacity, 0.05f, 1.0f);
            if (g_rig.sel == c.parentCtrl) { col[0] = col[1] = col[2] = col[3] = 1.0f; th = 2.0f * dpi; }
            out = (g_rig.sel == c.parentCtrl || ctrlDrawnOnTop(c.parentCtrl)) ? &g_ctrlTrisTop : &g_ctrlTris;
        } else if (ci == g_curveSel) { th = 2.0f * dpi; col[0] = std::min(1.0f, col[0] * 0.5f + 0.5f); col[1] = std::min(1.0f, col[1] * 0.5f + 0.5f); col[2] = std::min(1.0f, col[2] * 0.5f + 0.5f); }
        const std::vector<Vec3>& p = g_cache[ci].p;
        for (size_t k = 0; k + 1 < p.size(); k++) {
            overlayStrip(cam, app.viewportH, *out, p[k], p[k + 1], th, col);
            ImVec2 a, b;
            if (!proj(p[k], a) || !proj(p[k + 1], b)) continue;
            const float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
            const float t = l2 > 0 ? std::clamp(((mp.x - a.x) * vx + (mp.y - a.y) * vy) / l2, 0.0f, 1.0f) : 0;
            const float d = std::hypot(a.x + vx * t - mp.x, a.y + vy * t - mp.y);
            if (d < hd) { hd = d; hoverCurve = ci; }
        }
    }
    bool used = false;
    // Draw curve: each click adds a point (on the mesh under the mouse, else level with the last point)
    if (g_drawing) {
        if (g_curveSel < 0 || g_curveSel >= (int)g_curves.size()) newCurve(app);
        RigCurve& c = g_curves[g_curveSel];
        if (hovered) {
            ImGui::SetTooltip("Click to add points  -  Enter or right-click to finish");
            const Vec3 through = c.pts.empty() ? cam.position + normalize(Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2])) * 2.0f : cvWorld(c, (int)c.pts.size() - 1);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) { addPointWorld(c, clickPoint(app, cam, origin, mp, through), -1); g_cvSel = (int)c.pts.size() - 1; curvesUpdate(app, app.nodeWorld); used = true; }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { g_drawing = false; used = true; }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_drawing = false;
        if (!g_drawing && c.pts.size() < 2) { deleteCurve(g_curveSel); }
        return used;
    }
    // the selected curve's points: squares, the selected one white with a move gizmo
    if (g_curveSel >= 0 && g_curveSel < (int)g_curves.size() && !g_curves[g_curveSel].asShape) {
        RigCurve& c = g_curves[g_curveSel];
        int hoverCV = -1; float cd = 7.0f * dpi;
        for (int k = 0; k < (int)c.pts.size(); k++) {
            ImVec2 s; if (!proj(cvWorld(c, k), s)) continue;
            const float r = 3.5f * dpi;
            const bool driven = k < (int)c.cvCtrl.size() && c.cvCtrl[k] >= 0;
            dl->AddRectFilled(ImVec2(s.x - r, s.y - r), ImVec2(s.x + r, s.y + r), k == g_cvSel ? IM_COL32(255, 255, 255, 255) : driven ? IM_COL32(255, 200, 60, 255) : IM_COL32(200, 80, 255, 255));
            const float d = std::hypot(s.x - mp.x, s.y - mp.y);
            if (d < cd) { cd = d; hoverCV = k; }
        }
        if (g_cvSel >= 0 && g_cvSel < (int)c.pts.size() && app.gizmoOp == 0) {
            const Mat4 sp = cvSpace(c, g_cvSel);
            float view[16], pr[16], m16[16];
            toGL(cam.view, view); toGL(cam.proj, pr); toGL(translation(sp.transformPoint(c.pts[g_cvSel])), m16);
            ImGuizmo::PushID(5151);
            if (ImGuizmo::Manipulate(view, pr, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, m16)) {
                c.pts[g_cvSel] = inverse(sp).transformPoint(fromGL(m16).translation());
                curvesUpdate(app, app.nodeWorld);
                app.timeJumped = true;
            }
            const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
            g_overlayGizmoBusy |= busy;
            ImGuizmo::PopID();
            if (busy) return true;
        }
        if (hovered && hoverCV >= 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { g_cvSel = hoverCV; if (app.gizmoOp != 0) app.gizmoOp = 0; return true; }
        if (hovered && !io.WantTextInput && g_cvSel >= 0 && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) && c.pts.size() > 2) {
            c.pts.erase(c.pts.begin() + g_cvSel); c.cvCtrl.erase(c.cvCtrl.begin() + g_cvSel);
            g_cvSel = -1; curvesUpdate(app, app.nodeWorld);
            return true;
        }
    }
    if (hoverCurve >= 0 && hovered && !io.KeyAlt) {
        const RigCurve& c = g_curves[hoverCurve];
        ImGui::SetTooltip("%s", c.asShape && c.parentCtrl >= 0 ? g_rig.controls[c.parentCtrl].name : c.name.c_str());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (c.asShape && c.parentCtrl >= 0) { g_rig.sel = c.parentCtrl; g_curveSel = -1; app.selKind = App::SelNone; app.selIndex = -1; if (app.gizmoOp == 3) app.gizmoOp = 1; }
            else { g_curveSel = hoverCurve; g_cvSel = -1; g_rig.sel = -1; }
            used = true;
        }
    } else if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && g_curveSel >= 0) {
        g_curveSel = -1; g_cvSel = -1;
    }
    return used;
}

// ---------------------------------------------------------------------------------------------
// Panel

static int jointCombo(const char* label, App& app, int cur) {
    const Scene& sc = app.scene;
    const char* preview = cur >= 0 && cur < (int)sc.nodeNames.size() ? sc.nodeNames[cur].c_str() : "-";
    leftLabel(label);
    ImGui::SetNextItemWidth(-1);
    int out = cur;
    if (ImGui::BeginCombo((std::string("##") + label).c_str(), preview, ImGuiComboFlags_HeightLarge)) {
        static char filter[48] = "";
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##jf", "Search", filter, sizeof(filter));
        for (const Joint& j : sc.joints) {
            if (j.node < 0 || j.owner < 0) continue;
            const std::string& n = sc.nodeNames[j.node];
            if (filter[0] && n.find(filter) == std::string::npos) continue;
            if (ImGui::Selectable(n.c_str(), j.node == cur)) out = j.node;
        }
        ImGui::EndCombo();
    }
    g_labelPending = false;
    return out;
}

// the joints from `a` down to `b` (b's ancestors up to a), parents first
static std::vector<int> chainBetween(const Scene& sc, int a, int b) {
    std::vector<int> ch;
    for (int n = b; n >= 0; n = sc.nodeParents[n]) { ch.push_back(n); if (n == a) { std::reverse(ch.begin(), ch.end()); return ch; } }
    return {};
}

void curvesPanel(App& app) {
    Scene& sc = app.scene;
    if (g_cache.size() != g_curves.size()) curvesUpdate(app, app.nodeWorld);
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (g_drawing) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    if (ImGui::Button(g_drawing ? "Finish curve" : "Draw curve", ImVec2(bw, 0))) {
        if (g_drawing) { g_drawing = false; if (g_curveSel >= 0 && g_curves[g_curveSel].pts.size() < 2) deleteCurve(g_curveSel); }
        else { newCurve(app); g_drawing = true; }
    }
    if (g_drawing) ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::BeginDisabled(g_curveSel < 0);
    if (ImGui::Button("Delete curve", ImVec2(bw, 0))) deleteCurve(g_curveSel);
    ImGui::EndDisabled();
    if (!g_curves.empty() && ImGui::BeginListBox("##curves", ImVec2(-1, std::min(6, (int)g_curves.size()) * ImGui::GetFrameHeightWithSpacing() + 4))) {
        for (int i = 0; i < (int)g_curves.size(); i++) {
            std::string l = g_curves[i].name + (g_curves[i].asShape ? "  (shape)" : "") + "##c" + std::to_string(i);
            if (ImGui::Selectable(l.c_str(), i == g_curveSel)) { g_curveSel = i; g_cvSel = -1; }
        }
        ImGui::EndListBox();
    }
    if (g_curveSel < 0 || g_curveSel >= (int)g_curves.size()) return;
    RigCurve& c = g_curves[g_curveSel];
    char nm[64]; snprintf(nm, sizeof(nm), "%s", c.name.c_str());
    if (lInputText("Name", nm, sizeof(nm))) c.name = nm;
    bool changed = false;
    changed |= lCheckbox("Smooth", &c.smooth);
    changed |= lCheckbox("Closed", &c.closed);
    lColor3("Colour", c.color);
    lCheckbox("Visible", &c.visible);
    // what carries it
    {
        const char* rides = c.parentCtrl >= 0 ? g_rig.controls[c.parentCtrl].name : c.parentNode >= 0 ? sc.nodeNames[c.parentNode].c_str() : "World";
        leftLabel("Rides on"); ImGui::TextUnformatted(rides); g_labelPending = false;
        auto reparent = [&](int ctrl, int node) {
            std::vector<Vec3> w(c.pts.size());
            for (int k = 0; k < (int)c.pts.size(); k++) w[k] = cvWorld(c, k);
            c.parentCtrl = ctrl; c.parentNode = node;
            for (int k = 0; k < (int)c.pts.size(); k++) c.pts[k] = inverse(cvSpace(c, k)).transformPoint(w[k]);
            changed = true;
        };
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        ImGui::BeginDisabled(g_rig.sel < 0);
        if (ImGui::SmallButton("Selected control")) reparent(g_rig.sel, -1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("World")) { reparent(-1, -1); c.asShape = false; }
        const int j = jointCombo("Or a joint", app, c.parentNode);
        if (j != c.parentNode) reparent(-1, j);
    }
    // points
    subHeading("Points");
    {
        ImGui::BeginDisabled(c.pts.size() < 2);
        if (ImGui::Button("Insert point", ImVec2(bw, 0))) {
            const int k = g_cvSel >= 0 ? g_cvSel : (int)c.pts.size() - 2;
            const int k2 = (k + 1) % (int)c.pts.size();
            addPointWorld(c, (cvWorld(c, k) + cvWorld(c, k2)) * 0.5f, k);
            g_cvSel = k + 1; changed = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(g_cvSel < 0 || c.pts.size() <= 2);
        if (ImGui::Button("Delete point", ImVec2(bw, 0))) { c.pts.erase(c.pts.begin() + g_cvSel); c.cvCtrl.erase(c.cvCtrl.begin() + g_cvSel); g_cvSel = -1; changed = true; }
        ImGui::EndDisabled();
        if (ImGui::Button("Controls for points", ImVec2(bw, 0))) {
            // a small control on each point (Maya: a cluster per CV), carried by what carries the curve
            rigControlWorlds();
            const float H = std::max(0.3f, sceneRadius(app));
            for (int k = 0; k < (int)c.pts.size(); k++) {
                if (c.cvCtrl[k] >= 0) continue;
                const Vec3 w = cvWorld(c, k);
                const int i = addLocator((c.name + "_pt" + std::to_string(k + 1) + "_ctrl").c_str(), w, 3, H * 0.012f, c.color, c.parentCtrl);
                if (c.parentNode >= 0 && c.parentCtrl < 0) {
                    if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size());
                    g_rigX[i].joint2 = c.parentNode; g_rigX[i].pad[0] = 1.0f;
                    g_rig.controls[i].local = g_rig.controls[i].bindLocal = inverse(orthoNormal(app.nodeWorld[c.parentNode])) * translation(w);
                }
                rigControlWorlds();
                c.cvCtrl[k] = i;
                c.pts[k] = inverse(g_ctrlWorld[i]).transformPoint(w);
            }
            g_rig.on = true; g_rig.show = true;
            changed = true;
            showToast(app, "A control on each point");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror copy", ImVec2(bw, 0))) {
            // across the character's centre (x = 0 in its space)
            RigCurve m = c;
            m.name = c.name + "_mirror";
            m.parentCtrl = -1; m.parentNode = c.parentNode; m.asShape = false;
            m.cvCtrl.assign(c.pts.size(), -1);
            for (int k = 0; k < (int)c.pts.size(); k++) { Vec3 w = cvWorld(c, k); w.x = -w.x; m.pts[k] = inverse(curveSpace(m)).transformPoint(w); }
            std::swap(m.color[0], m.color[2]);
            g_curves.push_back(m);
            g_curveSel = (int)g_curves.size() - 1; g_cvSel = -1;
            changed = true;
        }
    }
    // uses
    subHeading("Use it as");
    {
        const int sel = g_rig.sel;
        ImGui::BeginDisabled(sel < 0);
        if (ImGui::Button("Shape of the selected control", ImVec2(-1, 0))) {
            rigControlWorlds();
            std::vector<Vec3> w(c.pts.size());
            for (int k = 0; k < (int)c.pts.size(); k++) w[k] = cvWorld(c, k);
            // any other shape curve of that control stops being one
            for (RigCurve& o : g_curves) if (&o != &c && o.asShape && o.parentCtrl == sel) o.asShape = false;
            c.parentCtrl = sel; c.parentNode = -1; c.asShape = true;
            c.cvCtrl.assign(c.pts.size(), -1);
            for (int k = 0; k < (int)c.pts.size(); k++) c.pts[k] = inverse(g_ctrlWorld[sel]).transformPoint(w[k]);
            g_rig.controls[sel].shape = 9;
            changed = true;
            showToast(app, std::string("Shape of ") + g_rig.controls[sel].name);
        }
        if (ImGui::Button("Motion path for the selected control", ImVec2(-1, 0))) {
            g_curvePaths.erase(std::remove_if(g_curvePaths.begin(), g_curvePaths.end(), [&](const RigCurvePath& p) { return p.ctrl == sel; }), g_curvePaths.end());
            RigCurvePath p; p.ctrl = sel; p.curve = g_curveSel; p.u = nearestU(g_curveSel, g_ctrlWorld[sel].translation());
            g_curvePaths.push_back(p);
            // the control sits on the curve (keeping its turn)
            Mat4 f; curvePathFrame(sel, f);
            Mat4 keep = orthoNormal(g_ctrlWorld[sel]); keep.m[0][3] = f.m[0][3]; keep.m[1][3] = f.m[1][3]; keep.m[2][3] = f.m[2][3];
            g_rig.controls[sel].local = g_rig.controls[sel].bindLocal = inverse(f) * keep;
            rigControlWorlds();
            app.timeJumped = true;
            showToast(app, "Key its Path position to move it along");
        }
        ImGui::EndDisabled();
        // spline IK on a chain
        static int ikA = -1, ikB = -1;
        static bool ikStretch = true;
        ikA = jointCombo("Spline IK from", app, ikA);
        ikB = jointCombo("to", app, ikB);
        lCheckbox("Stretch to the curve", &ikStretch);
        const std::vector<int> ch = ikA >= 0 && ikB >= 0 ? chainBetween(sc, ikA, ikB) : std::vector<int>();
        ImGui::BeginDisabled(ch.size() < 2);
        if (ImGui::Button(ch.size() >= 2 ? ("Spline IK on " + std::to_string(ch.size()) + " joints").c_str() : "Spline IK (pick a chain)", ImVec2(-1, 0))) {
            g_curveIKs.erase(std::remove_if(g_curveIKs.begin(), g_curveIKs.end(), [&](const RigCurveIK& k) { for (int j : k.joints) for (int q : ch) if (j == q) return true; return false; }), g_curveIKs.end());
            RigCurveIK k; k.curve = g_curveSel; k.joints = ch; k.stretch = ikStretch;
            g_curveIKs.push_back(k);
            g_rig.on = true;
            app.timeJumped = true;
            showToast(app, "Move the curve's points (or their controls) to bend the chain");
        }
        ImGui::EndDisabled();
        // point on curve: the joints near it ride on it (lips, brows)
        static float radius = 0.02f;
        lSliderFloat("Reach", &radius, 0.002f, 0.2f, "%.3f m", ImGuiSliderFlags_Logarithmic);
        if (ImGui::Button("Joints near it ride on it", ImVec2(-1, 0))) {
            int n = 0;
            for (const Joint& j : sc.joints) {
                if (j.node < 0 || j.owner < 0 || j.node >= (int)app.nodeWorld.size()) continue;
                const Vec3 p = app.nodeWorld[j.node].translation();
                const float u = nearestU(g_curveSel, p);
                Vec3 cp, t; if (!curveAt(g_curveSel, u, cp, t)) continue;
                if (length(cp - p) > radius) continue;
                g_curveAttach.erase(std::remove_if(g_curveAttach.begin(), g_curveAttach.end(), [&](const RigCurveAttach& a) { return a.node == j.node; }), g_curveAttach.end());
                RigCurveAttach a; a.curve = g_curveSel; a.node = j.node; a.u = u; a.restPos = cp;
                g_curveAttach.push_back(a);
                n++;
            }
            g_rig.on = true;
            showToast(app, std::to_string(n) + (n == 1 ? " joint rides on " : " joints ride on ") + c.name);
        }
        // what uses this curve
        int nIK = 0, nAt = 0, nPath = 0;
        for (const RigCurveIK& k : g_curveIKs) if (k.curve == g_curveSel) nIK++;
        for (const RigCurveAttach& a : g_curveAttach) if (a.curve == g_curveSel) nAt++;
        for (const RigCurvePath& p : g_curvePaths) if (p.curve == g_curveSel) nPath++;
        if (nIK + nAt + nPath > 0) {
            ImGui::TextDisabled("Used by: %d spline IK, %d joints riding, %d paths", nIK, nAt, nPath);
            if (ImGui::SmallButton("Release them")) {
                const int ci = g_curveSel;
                g_curveIKs.erase(std::remove_if(g_curveIKs.begin(), g_curveIKs.end(), [&](const RigCurveIK& k) { return k.curve == ci; }), g_curveIKs.end());
                g_curveAttach.erase(std::remove_if(g_curveAttach.begin(), g_curveAttach.end(), [&](const RigCurveAttach& k) { return k.curve == ci; }), g_curveAttach.end());
                g_curvePaths.erase(std::remove_if(g_curvePaths.begin(), g_curvePaths.end(), [&](const RigCurvePath& k) { return k.curve == ci; }), g_curvePaths.end());
                app.timeJumped = true;
            }
        }
    }
    if (changed) { curvesUpdate(app, app.nodeWorld); app.timeJumped = true; }
}

// a control on a motion path: where along it, and whether it turns with it
void curvesPathProperties(App& app, int ctrl) {
    for (RigCurvePath& p : g_curvePaths) {
        if (p.ctrl != ctrl) continue;
        subHeading("Motion path");
        leftLabel("Curve"); ImGui::TextUnformatted(p.curve >= 0 && p.curve < (int)g_curves.size() ? g_curves[p.curve].name.c_str() : "-"); g_labelPending = false;
        if (lSliderFloat("Path position", &p.u, 0.0f, 1.0f, "%.3f")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ctrl) + ".pathU", app.time); }
        if (lCheckbox("Follow", &p.follow)) app.timeJumped = true;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Off the path")) {
            rigControlWorlds();
            const Mat4 w = g_ctrlWorld[ctrl];
            g_curvePaths.erase(std::remove_if(g_curvePaths.begin(), g_curvePaths.end(), [&](const RigCurvePath& q) { return q.ctrl == ctrl; }), g_curvePaths.end());
            g_rig.controls[ctrl].local = inverse(ctrlParentWorld(ctrl)) * w;
            app.timeJumped = true;
        }
        return;
    }
}
