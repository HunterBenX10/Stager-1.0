// Unreal Control Rig export: a Python script that rebuilds the rig in Unreal 5 (Tools > Execute Python Script).
// The script (assets/control_rig_builder.py, built in) carries the rig as JSON: every control with its
// name, parent, shape, colour, size, where it sits, the bone it drives and how (parent / orient / point),
// and each IK limb (upper, lower, end bones, handle, pole, IK/FK switch). Unreal's own bone transforms
// place the FK controls; the rest are mapped from Stager's space by fitting the joints onto the bones.
#include <functional>
#include "StagerApp.h"
#include "io/ControlRigExport.h"

static std::string jsonStr(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o + "\"";
}
static std::string num(float v) { char b[32]; snprintf(b, sizeof(b), "%.6g", std::isfinite(v) ? v : 0.0f); return b; }
static std::string vec3(const Vec3& v) { return "[" + num(v.x) + "," + num(v.y) + "," + num(v.z) + "]"; }
static std::string bare(const std::string& n) { size_t c = n.find_last_of(':'); return c == std::string::npos ? n : n.substr(c + 1); }

bool exportControlRigPy(App& app, const std::string& path, std::string& err) {
    const Scene& sc = app.scene;
    const int nC = (int)g_rig.controls.size();
    if (nC == 0) { err = "There's no rig to export. Build one in the Rig Builder first."; return false; }
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    const int owner = g_rig.sel >= 0 ? ctrlOwner(g_rig.sel) : 0;
    auto rest = [&](int n) { return n >= 0 && n < sc.nodeCount() ? sc.restWorld(n) : Mat4::identity(); };
    // every control's world at the bind pose
    std::vector<Mat4> bw(nC, Mat4::identity());
    std::vector<char> done(nC, 0);
    std::function<void(int, int)> eval = [&](int i, int depth) {
        if (done[i] || depth > 64) return;
        const RigControl& c = g_rig.controls[i];
        const RigControlX& x = g_rigX[i];
        Mat4 pw = Mat4::identity();
        if (x.pad[0] > 0.5f && x.joint2 >= 0) pw = orthoNormal(rest(x.joint2));
        else if (c.parent >= 0 && c.parent < nC && c.parent != i) { eval(c.parent, depth + 1); pw = bw[c.parent]; }
        bw[i] = pw * ctrlZero(i) * c.bindLocal;
        done[i] = 1;
    };
    for (int i = 0; i < nC; i++) eval(i, 0);
    // what goes: this character's controls, minus the ones Unreal gets another way
    std::vector<char> skip(nC, 0);
    std::set<int> spineMid;
    for (const RigSpineIK& sp : g_spineIKs) if (sp.mid >= 0) spineMid.insert(sp.mid);
    for (int i = 0; i < nC; i++) {
        const int k = g_rigX[i].kind;
        if (ctrlOwner(i) != owner) skip[i] = 1;
        if (k == 3 || k == 5 || k == 6 || k == 7 || k == 9 || spineMid.count(i)) skip[i] = 1;   // bends, face drivers, eye aims, lids, hand settings, spine mid
    }
    // unique, Unreal-safe names
    std::vector<std::string> name(nC);
    std::set<std::string> used;
    for (int i = 0; i < nC; i++) {
        std::string n;
        for (char ch : std::string(g_rig.controls[i].name)) n += (std::isalnum((unsigned char)ch) || ch == '_') ? ch : '_';
        if (n.empty()) n = "ctrl";
        std::string u = n; int k = 2;
        while (used.count(u)) u = n + "_" + std::to_string(k++);
        used.insert(u); name[i] = u;
    }
    static const char* shapes[] = { "circle", "square", "box", "sphere", "arrows", "diamond", "cross", "target", "circle", "circle" };
    std::string js = "{\n\"source\": " + jsonStr(sc.path) + ",\n\"controls\": [\n";
    bool first = true;
    auto emit = [&](const std::string& nm, const std::string& parent, const std::string& parentType, const std::string& bone, const std::string& con,
                    const std::string& kind, int shape, const float* col, float size, const float* scl, int axis, const Vec3& pos) {
        if (!first) js += ",\n";
        first = false;
        js += "{\"name\":" + jsonStr(nm) + ",\"parent\":" + jsonStr(parent) + ",\"parentType\":" + jsonStr(parentType) + ",\"bone\":" + jsonStr(bone) +
              ",\"con\":" + jsonStr(con) + ",\"kind\":" + jsonStr(kind) + ",\"shape\":" + jsonStr(shapes[std::clamp(shape, 0, 9)]) +
              ",\"color\":[" + num(col[0]) + "," + num(col[1]) + "," + num(col[2]) + "],\"size\":" + num(size) +
              ",\"scale\":[" + num(scl[0]) + "," + num(scl[1]) + "," + num(scl[2]) + "],\"axis\":" + std::to_string(axis) + ",\"pos\":" + vec3(pos) + "}";
    };
    // the IK spine becomes FK controls on its joints in Unreal (the hips and chest controls stay)
    std::map<int, std::string> spineChestParent;
    // parents first (a leg's pole rides on its foot, which comes later in Stager's list)
    std::vector<int> order; std::vector<char> placed(nC, 0);
    std::function<void(int, int)> place = [&](int i, int depth) {
        if (placed[i] || depth > 64) return;
        const int p = g_rig.controls[i].parent;
        if (p >= 0 && p < nC && p != i) place(p, depth + 1);
        if (!placed[i]) { placed[i] = 1; order.push_back(i); }
    };
    for (int i = 0; i < nC; i++) place(i, 0);
    for (int i : order) {
        if (skip[i]) continue;
        const RigControl& c = g_rig.controls[i];
        const RigControlX& x = g_rigX[i];
        const RigLook& lk = rigLook(i);
        std::string parent, parentType;
        if (x.pad[0] > 0.5f && x.joint2 >= 0) { parent = bare(sc.nodeNames[x.joint2]); parentType = "Bone"; }
        else if (c.parent >= 0 && c.parent < nC && !skip[c.parent]) { parent = name[c.parent]; parentType = "Control"; }
        auto cs = spineChestParent.find(i);
        if (cs != spineChestParent.end()) { parent = cs->second; parentType = "Control"; }
        std::string bone, con;
        if (c.joint >= 0 && c.joint < sc.nodeCount()) {
            bone = bare(sc.nodeNames[c.joint]);
            con = c.ikUpper >= 0 ? "ik" : c.con == 1 ? "parent" : c.con == 2 ? "orient" : c.con == 3 ? "point" : "";
            if (x.kind == 4 && x.sub == 2) con = "parent";   // the IK spine's chest drives the chest in Unreal
        }
        const std::string kind = x.kind == 1 ? "ik" : x.kind == 2 ? "pole" : x.kind == 8 ? "foot" : x.kind == 4 ? "spine" : "";
        const float scl = std::max({ lk.scl[0], lk.scl[1], lk.scl[2], 0.05f });
        const float sc3[3] = { lk.scl[0] / scl, lk.scl[1] / scl, lk.scl[2] / scl };
        emit(name[i], parent, parentType, bone, con, kind, c.shape, c.color, c.size * scl * 100.0f, sc3, c.axis, bw[i].translation());
        // after the hips control: FK controls on the IK spine's joints between the hips and the chest
        for (const RigSpineIK& sp : g_spineIKs) {
            if (sp.hips != i || sp.joints.size() < 3) continue;
            std::string prev = name[i];
            for (size_t k = 1; k + 1 < sp.joints.size(); k++) {
                const int j = sp.joints[k];
                const std::string jn = bare(sc.nodeNames[j]);
                const std::string cn = jn + "_fk_ctrl";
                const float yel[3] = { 1.0f, 0.92f, 0.0f }, one[3] = { 1, 1, 1 };
                emit(cn, prev, "Control", jn, "parent", "", 0, yel, c.size * 0.8f * 100.0f, one, 1, rest(j).translation());
                prev = cn;
            }
            if (sp.chest >= 0) spineChestParent[sp.chest] = prev;
        }
    }
    js += "\n],\n\"iks\": [\n";
    first = true;
    for (int i = 0; i < nC; i++) {
        if (skip[i]) continue;
        const RigControl& c = g_rig.controls[i];
        if (c.ikUpper < 0 || c.ikLower < 0 || c.joint < 0) continue;
        if (!first) js += ",\n";
        first = false;
        const std::string pole = c.pole >= 0 && c.pole < nC && !skip[c.pole] ? name[c.pole] : "";
        js += "{\"ctrl\":" + jsonStr(name[i]) + ",\"upper\":" + jsonStr(bare(sc.nodeNames[c.ikUpper])) + ",\"lower\":" + jsonStr(bare(sc.nodeNames[c.ikLower])) +
              ",\"end\":" + jsonStr(bare(sc.nodeNames[c.joint])) + ",\"pole\":" + jsonStr(pole) + ",\"switch\":" + jsonStr(name[i] + "_IKFK") +
              ",\"ikfk\":" + num(std::clamp(g_rigX[i].ikfk, 0.0f, 1.0f)) + "}";
    }
    js += "\n],\n\"joints\": [\n";
    first = true;
    for (const Joint& j : sc.joints) {
        if (j.owner != owner || j.node < 0) continue;
        if (!first) js += ",\n";
        first = false;
        js += "{\"name\":" + jsonStr(bare(sc.nodeNames[j.node])) + ",\"pos\":" + vec3(rest(j.node).translation()) + "}";
    }
    js += "\n]\n}";
    std::string tpl(loadResource(IDR_CR_PY));
    const size_t at = tpl.find("@RIG_JSON@");
    if (tpl.empty() || at == std::string::npos) { err = "The Control Rig builder script is missing from this build."; return false; }
    tpl.replace(at, 10, js);
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { err = "Couldn't write " + path; return false; }
    fwrite(tpl.data(), 1, tpl.size(), f);
    fclose(f);
    return true;
}

void exportControlRigDialog(App& app) {
    if (g_rig.controls.empty()) { app.message = "There's no rig to export. Build one in the Rig Builder first."; return; }
    std::string p = saveFileDialog(app.hwnd, L"Unreal Python script (*.py)\0*.py\0", L"py", stemName(app.scene.path.empty() ? std::string("character") : app.scene.path) + "_ControlRig.py");
    if (p.empty()) return;
    std::string err;
    if (exportControlRigPy(app, p, err))
        app.message = "Saved the Unreal Control Rig builder:\n" + p +
                      "\n\nIn Unreal 5: import the same character, select its skeletal mesh in the Content Browser, then\n"
                      "Tools > Execute Python Script... and pick this file. It makes <mesh>_CtrlRig with the same controls,\n"
                      "FK driving the bones, Basic IK limbs with their poles, and an IK/FK switch (0..1) under each IK handle.";
    else app.message = "Could not export the Control Rig:\n\n" + err;
}
