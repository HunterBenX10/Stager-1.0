// Keyframe channels: map "<object>.<attribute>" ids to the values they drive.
#include "StagerApp.h"

// Keyframed attributes. A channel id is "<object>.<attribute>":
//   cam (the view camera): tx ty tz (where it looks) yaw pitch dist focal focus
//   char / mesh:<i> / extra:<k> (move / turn / scale): tx ty tz rx ry rz sx sy sz
//   studio:<0 key, 1 fill, 2 rim>: yaw pitch intensity softness
//   light:<i> (added lights): tx ty tz yaw pitch intensity range cone r g b
Mat4* chanMatrix(App& app, const std::string& obj) {
    if (obj == "char") return &app.modelXform;
    if (obj.rfind("mesh:", 0) == 0) { int i = atoi(obj.c_str() + 5); if (i >= 0 && i < (int)app.scene.meshes.size() && app.scene.meshes[i].attachKeys.empty()) return &app.scene.meshes[i].userXform; return nullptr; }
    if (obj.rfind("extra:", 0) == 0) { int i = atoi(obj.c_str() + 6); if (i >= 0 && i < (int)app.scene.extras.size()) return &app.scene.extras[i].xform; return nullptr; }
    if (obj.rfind("ctrl:", 0) == 0) { int i = atoi(obj.c_str() + 5); if (i >= 0 && i < (int)g_rig.controls.size()) return &g_rig.controls[i].local; return nullptr; }
    return nullptr;
}

int trsIndex(const std::string& a) {
    static const char* n[9] = { "tx", "ty", "tz", "rx", "ry", "rz", "sx", "sy", "sz" };
    for (int i = 0; i < 9; i++) if (a == n[i]) return i;
    return -1;
}

void splitChan(const std::string& id, std::string& obj, std::string& attr) {
    size_t d = id.rfind('.');
    obj = d == std::string::npos ? id : id.substr(0, d);
    attr = d == std::string::npos ? std::string() : id.substr(d + 1);
}

void matrixTRS(const Mat4& m, float trs[9]) {
    float g[16];
    toGL(m, g);
    ImGuizmo::DecomposeMatrixToComponents(g, trs, trs + 3, trs + 6);
}

Mat4 trsMatrix(const float trs[9]) {
    float g[16];
    ImGuizmo::RecomposeMatrixFromComponents(trs, trs + 3, trs + 6, g);
    return fromGL(g);
}

// Rotate orders (Maya's rotateOrder): xyz, yzx, zxy, xzy, yxz, zyx - the first letter turns first.
// xyz is the order everything used before, so it keeps the original (ImGuizmo) maths exactly.
const char* const kRotOrderNames[6] = { "xyz", "yzx", "zxy", "xzy", "yxz", "zyx" };
static const int kRotAxes[6][3] = { { 0, 1, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 0, 2, 1 }, { 1, 0, 2 }, { 2, 1, 0 } };
static Mat4 axisRot(int axis, float deg) {
    const float a = deg * 3.14159265358979f / 180.0f, c = std::cos(a), s = std::sin(a);
    Mat4 r = Mat4::identity();
    const int i = (axis + 1) % 3, j = (axis + 2) % 3;
    r.m[i][i] = c; r.m[i][j] = -s; r.m[j][i] = s; r.m[j][j] = c;
    return r;
}
static Mat4 eulerMatrix(const float deg[3], int order) {
    const int* ax = kRotAxes[std::clamp(order, 0, 5)];
    // column vectors: the first axis applies first, so it's rightmost
    return axisRot(ax[2], deg[ax[2]]) * axisRot(ax[1], deg[ax[1]]) * axisRot(ax[0], deg[ax[0]]);
}
// Angles (degrees) for a rotation built as eulerMatrix(order). Relabels the axes so the order reads
// x, y, z; an odd relabelling mirrors the frame, which flips the angles' signs.
static void eulerFromMatrix(const Mat4& R, int order, float out[3]) {
    const int* ax = kRotAxes[std::clamp(order, 0, 5)];
    float M[3][3];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) M[r][c] = R.m[ax[r]][ax[c]];
    const bool odd = order >= 3;
    float a1, a2, a3;   // about the first, second, third axis (R = R3 * R2 * R1)
    const float sy = std::clamp(-M[2][0], -1.0f, 1.0f);
    a2 = std::asin(sy);
    if (std::fabs(sy) < 0.99999f) { a1 = std::atan2(M[2][1], M[2][2]); a3 = std::atan2(M[1][0], M[0][0]); }
    else { a3 = 0.0f; a1 = std::atan2(-M[1][2], M[1][1]); }
    const float k = 180.0f / 3.14159265358979f * (odd ? -1.0f : 1.0f);
    out[ax[0]] = a1 * k; out[ax[1]] = a2 * k; out[ax[2]] = a3 * k;
}

void matrixTRS(const Mat4& m, float trs[9], int order) {
    if (order <= 0) { matrixTRS(m, trs); return; }
    trs[0] = m.m[0][3]; trs[1] = m.m[1][3]; trs[2] = m.m[2][3];
    Mat4 R = Mat4::identity();
    for (int c = 0; c < 3; c++) {
        const float len = std::sqrt(m.m[0][c] * m.m[0][c] + m.m[1][c] * m.m[1][c] + m.m[2][c] * m.m[2][c]);
        trs[6 + c] = len;
        for (int r = 0; r < 3; r++) R.m[r][c] = len > 1e-12f ? m.m[r][c] / len : (r == c ? 1.0f : 0.0f);
    }
    eulerFromMatrix(R, order, trs + 3);
}

Mat4 trsMatrix(const float trs[9], int order) {
    if (order <= 0) return trsMatrix(trs);
    Mat4 m = eulerMatrix(trs + 3, order);
    for (int c = 0; c < 3; c++) for (int r = 0; r < 3; r++) m.m[r][c] *= trs[6 + c];
    m.m[0][3] = trs[0]; m.m[1][3] = trs[1]; m.m[2][3] = trs[2];
    return m;
}

// Euler filter (Maya's): a turn has two sets of angles - (a, b, c) and (a+180, 180-b, c+180) on the rotate order's
// first, middle and last axes. Of the two, each wrapped to its nearest 360 turn, keep the one closest to ref (the
// neighbouring key), so a key never jumps to the other solution and the frames between it never spin.
void eulerFilter(float rot[3], const float ref[3], int order) {
    const int* ax = kRotAxes[std::clamp(order, 0, 5)];
    float a[3] = { rot[0], rot[1], rot[2] }, b[3];
    b[ax[0]] = rot[ax[0]] + 180.0f; b[ax[1]] = 180.0f - rot[ax[1]]; b[ax[2]] = rot[ax[2]] + 180.0f;
    float da = 0, db = 0;
    for (int k = 0; k < 3; k++) { a[k] = unwrapNear(a[k], ref[k]); b[k] = unwrapNear(b[k], ref[k]); da += std::fabs(a[k] - ref[k]); db += std::fabs(b[k] - ref[k]); }
    const float* w = db < da - 1e-3f ? b : a;
    rot[0] = w[0]; rot[1] = w[1]; rot[2] = w[2];
}

// A keyable object's rotate order (rig controls have one; everything else is xyz)
int chanRotOrder(const std::string& obj) {
    if (obj.rfind("ctrl:", 0) != 0) return 0;
    const int i = atoi(obj.c_str() + 5);
    if (i < 0 || i >= (int)g_rig.controls.size()) return 0;
    return std::clamp((int)std::lround(rx(i).pad[3]), 0, 5);
}

float* chanFloat(App& app, const std::string& obj, const std::string& a) {
    RenderSettings& s = app.settings;
    if (obj == "cam" || obj.rfind("ucam:", 0) == 0) {
        OrbitCamera* cp = &app.perspOrbit;
        if (obj != "cam") { int i = atoi(obj.c_str() + 5); if (i < 0 || i >= (int)app.userCameras.size()) return nullptr; cp = &app.userCameras[i].orbit; }
        OrbitCamera& c = *cp;
        const std::pair<const char*, float*> attrs[] = {
            { "tx", &c.target.x }, { "ty", &c.target.y }, { "tz", &c.target.z }, { "yaw", &c.yaw }, { "pitch", &c.pitch },
            { "dist", &c.distance }, { "focal", &c.focalLength }, { "focus", &s.focusDistance }, { "shake", &app.camShake } };
        for (const auto& [name, value] : attrs) if (a == name) return value;
        return nullptr;
    }
    if (obj.rfind("ctrl:", 0) == 0) {
        int i = atoi(obj.c_str() + 5);
        if (i < 0 || i >= (int)g_rig.controls.size()) return nullptr;
        if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size());
        if (a == "ikfk") { const int k = g_rigX[i].kind == 9 ? handSwitchIK(i) : i; return k >= 0 ? &g_rigX[k].ikfk : nullptr; }
        if (a == "space") return &g_rigX[i].space;
        if (a == "roll") return &g_rigX[i].roll;
        if (a == "pathU") return curvePathU(i);
        RigLook& lk = rigLook(i);
        const std::pair<const char*, float*> attrs[] = {
            { "fist", &lk.fist }, { "cup", &lk.cup }, { "spread", &lk.spread }, { "relax", &lk.relax },
            { "bank", &lk.bank }, { "heelTwist", &lk.heelTwist }, { "toeTwist", &lk.toeTwist }, { "toeTap", &lk.toeTap }, { "ballRoll", &lk.spare2[0] }, { "toeRoll", &lk.spare2[1] }, { "heelRoll", &lk.spare2[2] }, { "spineFK", &lk.spare2[0] },
            { "thumbCurl", &lk.fingerCurl[0] }, { "indexCurl", &lk.fingerCurl[1] }, { "middleCurl", &lk.fingerCurl[2] }, { "ringCurl", &lk.fingerCurl[3] }, { "pinkyCurl", &lk.fingerCurl[4] },
            { "upperLen", &lk.upperLen }, { "lowerLen", &lk.lowerLen } };
        for (const auto& [name, value] : attrs) if (a == name) return value;
        return nullptr;
    }
    if (obj.rfind("studio:", 0) == 0) {
        LightSettings* l = studioLight(app, atoi(obj.c_str() + 7));
        if (!l) return nullptr;
        const std::pair<const char*, float*> attrs[] = { { "yaw", &l->yaw }, { "pitch", &l->pitch }, { "intensity", &l->intensity }, { "softness", &l->softness } };
        for (const auto& [name, value] : attrs) if (a == name) return value;
        return nullptr;
    }
    if (obj.rfind("light:", 0) == 0) {
        int i = atoi(obj.c_str() + 6);
        if (i < 0 || i >= s.lightCount) return nullptr;
        ExtraLight& l = s.lights[i];
        const std::pair<const char*, float*> attrs[] = {
            { "tx", &l.pos[0] }, { "ty", &l.pos[1] }, { "tz", &l.pos[2] }, { "yaw", &l.yaw }, { "pitch", &l.pitch },
            { "intensity", &l.intensity }, { "range", &l.range }, { "cone", &l.spotAngle },
            { "r", &l.color[0] }, { "g", &l.color[1] }, { "b", &l.color[2] } };
        for (const auto& [name, value] : attrs) if (a == name) return value;
    }
    return nullptr;
}

bool chanGet(App& app, const std::string& id, float& v) {
    std::string obj, a; splitChan(id, obj, a);
    if (Mat4* m = chanMatrix(app, obj)) { int k = trsIndex(a); if (k >= 0) { float trs[9]; matrixTRS(*m, trs, chanRotOrder(obj)); v = trs[k]; return true; } }
    if (float* f = chanFloat(app, obj, a)) { v = *f; return true; }
    return false;
}

std::string selChanObject(const App& app) {
    if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size()) return "ctrl:" + std::to_string(g_rig.sel);
    switch (app.selKind) {
    case App::SelCharacter: return "char";
    case App::SelMesh: return "mesh:" + std::to_string(app.selIndex);
    case App::SelExtra: return "extra:" + std::to_string(app.selIndex);
    case App::SelStudioLight: return "studio:" + std::to_string(app.selIndex);
    case App::SelLight: return "light:" + std::to_string(app.selIndex);
    case App::SelCamera: if (app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size()) return "ucam:" + std::to_string(app.selIndex); return "cam";
    case App::SelNone: return "cam";
    default: return "";
    }
}

std::vector<ChanInfo> objectChannels(const std::string& obj) {
    std::vector<ChanInfo> c;
    auto add = [&](const char* a, const char* l) { c.push_back({ obj + "." + a, l }); };
    if (obj.rfind("ucam:", 0) == 0) { add("tx", "Aim X"); add("ty", "Aim Y"); add("tz", "Aim Z"); add("yaw", "Orbit"); add("pitch", "Tilt"); add("dist", "Distance"); add("focal", "Lens (mm)"); }
    else if (obj == "cam") { add("tx", "Aim X"); add("ty", "Aim Y"); add("tz", "Aim Z"); add("yaw", "Orbit"); add("pitch", "Tilt"); add("dist", "Distance"); add("focal", "Lens (mm)"); add("focus", "Focus distance"); add("shake", "Shake"); }
    else if (obj == "char" || obj.rfind("mesh:", 0) == 0 || obj.rfind("extra:", 0) == 0 || obj.rfind("ctrl:", 0) == 0) {
        add("tx", "Translate X"); add("ty", "Translate Y"); add("tz", "Translate Z");
        // a hinge (elbow, knee) turns about one axis only: the others aren't listed or keyed
        int hinge = 0;
        if (obj.rfind("ctrl:", 0) == 0) { const int ci = atoi(obj.c_str() + 5); if (ci >= 0 && ci < (int)g_rigLook.size()) hinge = (int)std::lround(g_rigLook[ci].spare3[1]); }
        if (hinge == 0 || hinge == 1) add("rx", "Rotate X");
        if (hinge == 0 || hinge == 2) add("ry", "Rotate Y");
        if (hinge == 0 || hinge == 3) add("rz", "Rotate Z");
        add("sx", "Scale X"); add("sy", "Scale Y"); add("sz", "Scale Z");
        if (obj.rfind("ctrl:", 0) == 0) {
            int i = atoi(obj.c_str() + 5);
            if (i >= 0 && i < (int)g_rigX.size()) {
                if (g_rigX[i].kind == 1 || g_rigX[i].kind == 8) { add("ikfk", "IK / FK"); add("upperLen", "Upper length"); add("lowerLen", "Lower length"); }
                if (g_rigX[i].spaces[1] != -1 || g_rigX[i].spaces[2] != -1) add("space", "Space");
                if (g_rigX[i].kind == 8) { add("roll", "Foot roll"); add("bank", "Bank"); add("heelTwist", "Heel twist"); add("toeTwist", "Toe twist"); add("toeTap", "Toe tap"); add("ballRoll", "Ball roll"); add("toeRoll", "Toe roll"); add("heelRoll", "Heel roll"); }
                if (curvePathU(i)) add("pathU", "Path position");
                if (g_rigX[i].kind == 9 && handSwitchIK(i) >= 0) add("ikfk", "IK / FK");
                if (g_rigX[i].kind == 9) { add("fist", "Fist"); add("cup", "Cup"); add("spread", "Spread"); add("relax", "Relax");
                    add("thumbCurl", "Thumb curl"); add("indexCurl", "Index curl"); add("middleCurl", "Middle curl"); add("ringCurl", "Ring curl"); add("pinkyCurl", "Pinky curl"); }
            }
        }
    } else if (obj.rfind("studio:", 0) == 0) { add("intensity", "Intensity"); add("yaw", "Turn"); add("pitch", "Height"); add("softness", "Softness"); }
    else if (obj.rfind("light:", 0) == 0) {
        add("tx", "Position X"); add("ty", "Position Y"); add("tz", "Position Z"); add("intensity", "Intensity"); add("yaw", "Turn"); add("pitch", "Tilt");
        add("range", "Range"); add("cone", "Cone"); add("r", "Colour R"); add("g", "Colour G"); add("b", "Colour B");
    }
    return c;
}

std::string chanLabel(const std::string& id) {
    std::string obj, a; splitChan(id, obj, a);
    for (const ChanInfo& c : objectChannels(obj)) if (c.id == id) return c.label;
    return a;
}

// What the curves last put there: a different value means you changed it (auto-key, or held until the frame changes)
float unwrapNear(float v, float ref) {
    while (v - ref > 180.0f) v -= 360.0f;
    while (v - ref < -180.0f) v += 360.0f;
    return v;
}

double keyFrameTime(const App& app, double t) { const double fps = std::max(1.0, app.scene.fps); return std::round(t * fps) / fps; }

void updateKeyRange(App& app) {
    double last = 0;
    for (auto& kv : app.curves) if (!kv.second.keys.empty()) last = std::max(last, kv.second.keys.back().t);
    // a still scene with keys gets 5 seconds to work in; keys past the clip's end lengthen the timeline
    app.scene.keyRange = app.curves.empty() ? 0.0 : std::max(last, app.scene.clips.empty() && !app.scene.sequenceOn ? 5.0 : 0.0);
}

void setKey(App& app, const std::string& id, double t) {
    float v;
    if (!chanGet(app, id, v)) return;
    std::string obj, a; splitChan(id, obj, a);
    Curve& c = app.curves[id];
    int k = trsIndex(a);
    if (k >= 3 && k < 6 && chanMatrix(app, obj)) {
        // all three angles together, filtered against the curves there (or the angles last applied)
        float trs[9]; matrixTRS(*chanMatrix(app, obj), trs, chanRotOrder(obj));
        float ref[3];
        for (int q = 0; q < 3; q++) {
            const std::string rid = obj + "." + std::string("rx\0ry\0rz" + q * 3);
            auto it = app.curves.find(rid);
            ref[q] = it != app.curves.end() && !it->second.keys.empty() ? it->second.eval(t) : trs[3 + q];
            auto ap = g_keyApplied.find(rid);
            if (ap != g_keyApplied.end()) ref[q] = ap->second;
        }
        eulerFilter(trs + 3, ref, chanRotOrder(obj));
        v = trs[k];
    }
    const int ki = c.setKey(keyFrameTime(app, t), v);
    if (ki >= 0) c.keys[ki].pad[0] = 0;   // a key you set is a pose (not an inbetween to make again)
    g_keyApplied[id] = v;
    g_keyDirty = true;
    updateKeyRange(app);
}

void keyObject(App& app, const std::string& obj, int which /* -1 all, 0 t, 1 r, 2 s */) {
    const double t = app.time;
    int n = 0;
    for (const ChanInfo& c : objectChannels(obj)) {
        std::string o, a; splitChan(c.id, o, a);
        int k = trsIndex(a);
        if (which >= 0 && (k < 0 || k / 3 != which)) continue;
        float v;
        if (!chanGet(app, c.id, v)) continue;
        setKey(app, c.id, t); n++;
    }
    if (Mat4* m = chanMatrix(app, obj)) g_keyAppliedM[obj] = *m;
    if (n) showToast(app, "Key set at frame " + std::to_string(frameOf(app, t)));
    else showToast(app, "Nothing to key here (select an object, a light, or nothing for the camera)");
}

bool objectHasKeys(const App& app, const std::string& obj) {
    for (auto& kv : app.curves) if (kv.first.compare(0, obj.size() + 1, obj + ".") == 0 && !kv.second.keys.empty()) return true;
    return false;
}

void evalKeys(App& app, double t) {
    if (app.curves.empty()) return;
    const bool sameTime = std::fabs(t - g_keyTime) < 1e-9 && !g_keyDirty;
    // Objects driven by curves: group per matrix
    std::map<std::string, std::vector<std::pair<int, const Curve*>>> mats;
    for (auto& kv : app.curves) {
        if (kv.second.keys.empty()) continue;
        std::string obj, a; splitChan(kv.first, obj, a);
        if (Mat4* m = chanMatrix(app, obj)) {
            int k = trsIndex(a);
            (void)m;
            if (k >= 0) { mats[obj].push_back({ k, &kv.second }); continue; }
        }
        float* f = chanFloat(app, obj, a);
        if (!f) continue;
        auto ap = g_keyApplied.find(kv.first);
        if (sameTime) {
            if (app.autoKey && ap != g_keyApplied.end() && std::fabs(*f - ap->second) > 1e-6f) {
                kv.second.setKey(keyFrameTime(app, t), *f);
                ap->second = *f;
                updateKeyRange(app);
            }
            continue;
        }
        *f = kv.second.eval(t);
        g_keyApplied[kv.first] = *f;
    }
    for (auto& mo : mats) {
        Mat4* m = chanMatrix(app, mo.first);
        const int ro = chanRotOrder(mo.first);
        auto ap = g_keyAppliedM.find(mo.first);
        if (sameTime) {
            if (app.autoKey && ap != g_keyAppliedM.end() && std::memcmp(&ap->second, m, sizeof(Mat4)) != 0) {
                float trs[9]; matrixTRS(*m, trs, ro);
                {
                    float ref[3]; float old[9]; matrixTRS(ap->second, old, ro);
                    for (int q = 0; q < 3; q++) ref[q] = old[3 + q];
                    for (auto& kc : mo.second) if (kc.first >= 3 && kc.first < 6) ref[kc.first - 3] = kc.second->eval(t);
                    eulerFilter(trs + 3, ref, ro);
                }
                for (auto& kc : mo.second) {
                    std::string id = mo.first + "." + std::string("tx\0ty\0tz\0rx\0ry\0rz\0sx\0sy\0sz" + kc.first * 3);
                    float v = trs[kc.first];
                    const_cast<Curve*>(kc.second)->setKey(keyFrameTime(app, t), v);
                }
                ap->second = *m;
                updateKeyRange(app);
            }
            continue;
        }
        float trs[9]; matrixTRS(*m, trs, ro);
        if (ap != g_keyAppliedM.end()) {
            float old[9]; matrixTRS(ap->second, old, ro);
            eulerFilter(trs + 3, old + 3, ro);
        }
        for (auto& kc : mo.second) trs[kc.first] = kc.second->eval(t);
        *m = trsMatrix(trs, ro);
        g_keyAppliedM[mo.first] = *m;
    }
    if (!sameTime) app.timeJumped = true;
    g_keyTime = t;
    g_keyDirty = false;
}

// Box / Ctrl / Shift selection of several items: the gizmo moves the clicked one, the rest follow.
void applyMultiDelta(App& app, const Mat4& delta) {
    if (app.multi.size() < 2) return;
    static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
    const bool lights = app.multiKind == App::GroupLights && (app.selKind == App::SelLight || app.selKind == App::SelStudioLight);
    if (app.multiKind < 0 || app.multiKind > 3 || (kindSel[app.multiKind] != app.selKind && !lights)) return;
    // lights: the studio lights are -1 key, -2 fill, -3 rim in the selection
    const int selCode = app.selKind == App::SelStudioLight ? -1 - app.selIndex : app.selIndex;
    for (int m : app.multi) {
        if (m == (lights ? selCode : app.selIndex)) continue;
        if (lights && m < 0) {
            // a sun turns by the gizmo's turn
            if (LightSettings* l = studioLight(app, -1 - m)) l->yaw += std::atan2(delta.m[0][2], delta.m[0][0]) * -180.0f / 3.14159265f;
            continue;
        }
        switch (app.multiKind) {
        case App::GroupMeshes: if (m >= 0 && m < (int)app.scene.meshes.size()) app.scene.meshes[m].userXform = delta * app.scene.meshes[m].userXform; break;
        case App::GroupColliders: if (m >= 0 && m < (int)app.colliders.size() && app.colliders[m].linkedMesh < 0) app.colliders[m].xform = delta * app.colliders[m].xform; break;
        case App::GroupSnapshots: if (m >= 0 && m < (int)app.snapshots.size()) app.snapshots[m].root = delta * app.snapshots[m].root; break;
        case App::GroupLights:
            if (m >= 0 && m < app.settings.lightCount) {
                ExtraLight& l = app.settings.lights[m];
                Vec3 p = delta.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
                l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
            }
            break;
        }
    }
}

// Moves every member of the selected group by "delta" (a world-space change from the gizmo).
void applyGroupDelta(App& app, const Mat4& delta) {
    if (app.selKind != App::SelGroup || app.selIndex < 0 || app.selIndex >= (int)app.groups.size()) return;
    App::Group& g = app.groups[app.selIndex];
    for (int m : g.members) {
        switch (g.kind) {
        case App::GroupMeshes: if (m >= 0 && m < (int)app.scene.meshes.size()) app.scene.meshes[m].userXform = delta * app.scene.meshes[m].userXform; break;
        case App::GroupColliders: if (m >= 0 && m < (int)app.colliders.size() && app.colliders[m].linkedMesh < 0) app.colliders[m].xform = delta * app.colliders[m].xform; break;
        case App::GroupSnapshots: if (m >= 0 && m < (int)app.snapshots.size()) app.snapshots[m].root = delta * app.snapshots[m].root; break;
        case App::GroupLights:
            if (m >= 0 && m < app.settings.lightCount) {
                ExtraLight& l = app.settings.lights[m];
                Vec3 p = delta.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
                l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
            }
            break;
        default: break;
        }
    }
}

// An item was deleted: drop it from groups and shift the indices after it.
void groupsItemRemoved(App& app, int kind, int index) {
    for (App::Group& g : app.groups) {
        if (g.kind != kind) continue;
        std::vector<int> keep;
        for (int m : g.members) if (m != index) keep.push_back(m > index ? m - 1 : m);
        g.members.swap(keep);
    }
    app.multi.clear();
}

void toGL(const Mat4& m, float* out) { for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out[c * 4 + r] = m.m[r][c]; }

Mat4 fromGL(const float* in) { Mat4 m; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m.m[r][c] = in[c * 4 + r]; return m; }
