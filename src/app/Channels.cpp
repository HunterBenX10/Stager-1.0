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
        if (a == "ikfk") return &g_rigX[i].ikfk;
        if (a == "space") return &g_rigX[i].space;
        if (a == "roll") return &g_rigX[i].roll;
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
    if (Mat4* m = chanMatrix(app, obj)) { int k = trsIndex(a); if (k >= 0) { float trs[9]; matrixTRS(*m, trs); v = trs[k]; return true; } }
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
        add("rx", "Rotate X"); add("ry", "Rotate Y"); add("rz", "Rotate Z");
        add("sx", "Scale X"); add("sy", "Scale Y"); add("sz", "Scale Z");
        if (obj.rfind("ctrl:", 0) == 0) {
            int i = atoi(obj.c_str() + 5);
            if (i >= 0 && i < (int)g_rigX.size()) {
                if (g_rigX[i].kind == 1 || g_rigX[i].kind == 8) add("ikfk", "IK / FK");
                if (g_rigX[i].spaces[1] != -1 || g_rigX[i].spaces[2] != -1) add("space", "Space");
                if (g_rigX[i].kind == 8) add("roll", "Foot roll");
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
        float ref = c.keys.empty() ? v : c.eval(t);
        auto it = g_keyApplied.find(id);
        if (it != g_keyApplied.end()) ref = it->second;
        v = unwrapNear(v, ref);
    }
    c.setKey(keyFrameTime(app, t), v);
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
        auto ap = g_keyAppliedM.find(mo.first);
        if (sameTime) {
            if (app.autoKey && ap != g_keyAppliedM.end() && std::memcmp(&ap->second, m, sizeof(Mat4)) != 0) {
                float trs[9]; matrixTRS(*m, trs);
                for (auto& kc : mo.second) {
                    std::string id = mo.first + "." + std::string("tx\0ty\0tz\0rx\0ry\0rz\0sx\0sy\0sz" + kc.first * 3);
                    float v = trs[kc.first];
                    if (kc.first >= 3 && kc.first < 6) v = unwrapNear(v, kc.second->eval(t));
                    const_cast<Curve*>(kc.second)->setKey(keyFrameTime(app, t), v);
                }
                ap->second = *m;
                updateKeyRange(app);
            }
            continue;
        }
        float trs[9]; matrixTRS(*m, trs);
        if (ap != g_keyAppliedM.end()) {
            float old[9]; matrixTRS(ap->second, old);
            for (int k = 3; k < 6; k++) trs[k] = unwrapNear(trs[k], old[k]);
        }
        for (auto& kc : mo.second) trs[kc.first] = kc.second->eval(t);
        *m = trsMatrix(trs);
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
    if (app.multiKind < 0 || app.multiKind > 3 || kindSel[app.multiKind] != app.selKind) return;
    for (int m : app.multi) {
        if (m == app.selIndex) continue;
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
