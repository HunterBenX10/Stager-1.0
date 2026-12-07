// Export animation (skeleton + baked keys) as ASCII FBX 7.4.
#include "StagerApp.h"

// Export the playing clip as an FBX (ASCII 7.4): the skeleton with a key on every frame, the
// way Stager plays it (after retargeting). Import it in Maya to compare with the original.
static void eulerXYZ(const Mat4& m, Vec3& outDeg) {
    // Columns normalised (drop scale). FBX / Maya "XYZ" order: R = Rz * Ry * Rx.
    Vec3 c0 = normalize(Vec3(m.m[0][0], m.m[1][0], m.m[2][0]));
    Vec3 c1 = normalize(Vec3(m.m[0][1], m.m[1][1], m.m[2][1]));
    Vec3 c2 = normalize(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    float r20 = c0.z, r21 = c1.z, r22 = c2.z, r10 = c0.y, r00 = c0.x, r01 = c1.x, r11 = c1.y;
    float x, y, z;
    if (std::fabs(r20) < 0.99999f) {
        y = std::asin(-std::clamp(r20, -1.0f, 1.0f));
        x = std::atan2(r21, r22);
        z = std::atan2(r10, r00);
    } else {
        y = r20 < 0 ? kPi * 0.5f : -kPi * 0.5f;
        z = 0;
        x = std::atan2(r20 < 0 ? r01 : -r01, r11);
    }
    outDeg = Vec3(x, y, z) * (180.0f / kPi);
}

static bool exportAnimationFbx(App& app, const std::string& path, std::string& error) {
    const Scene& sc = app.scene;
    // the skeleton in use (not one the Rig Builder set aside), parents re-numbered
    std::vector<Joint> js;
    {
        std::vector<int> remap(sc.joints.size(), -1);
        for (size_t j = 0; j < sc.joints.size(); j++) if (sc.joints[j].owner >= 0) { remap[j] = (int)js.size(); js.push_back(sc.joints[j]); }
        for (Joint& j : js) j.parent = j.parent >= 0 ? remap[j.parent] : -1;
    }
    if (js.empty()) { error = "There's no skeleton to export."; return false; }
    const double fps = sc.fps > 0 ? sc.fps : 30.0;
    const int first = frameOf(app, sc.timeBegin()), last = std::max(first, frameOf(app, sc.timeEnd()));
    const int F = last - first + 1;
    const size_t J = js.size();
    // Sample every frame: local translation (cm), rotation (degrees, XYZ), scale
    std::vector<Vec3> T(J * F), R(J * F), S(J * F);
    std::vector<Mat4> world;
    // What you see: the clip plus your keys, the rig, the ragdoll and spring / hair joints (simulated from
    // the first frame), without the character's own placement in the stage.
    const Mat4 unplace = inverse(app.modelXform);
    const int mainN = sc.mainNodeCount();
    for (int f = 0; f < F; f++) {
        computePose(app, (first + f) / fps, 0.0f);
        simulate(app, 1.0 / fps, f == 0);
        world = app.nodeWorld;
        for (int i = 0; i < mainN && i < (int)world.size(); i++) world[i] = unplace * world[i];
        for (size_t j = 0; j < J; j++) {
            const Joint& jt = js[j];
            Mat4 parent = jt.parent >= 0 ? world[js[jt.parent].node] : Mat4::identity();
            Mat4 local = inverse(parent) * world[jt.node];
            Vec3 e;
            eulerXYZ(local, e);
            if (f > 0) {
                const Vec3& p = R[(size_t)(f - 1) * J + j];
                auto wrapNear = [](float v, float ref) { while (v - ref > 180.0f) v -= 360.0f; while (v - ref < -180.0f) v += 360.0f; return v; };
                e = Vec3(wrapNear(e.x, p.x), wrapNear(e.y, p.y), wrapNear(e.z, p.z));
            }
            size_t k = (size_t)f * J + j;
            T[k] = local.translation() * 100.0f;
            R[k] = e;
            S[k] = Vec3(length(Vec3(local.m[0][0], local.m[1][0], local.m[2][0])), length(Vec3(local.m[0][1], local.m[1][1], local.m[2][1])),
                        length(Vec3(local.m[0][2], local.m[1][2], local.m[2][2])));
        }
    }
    computePose(app, app.time, app.turntableAngle);
    app.timeJumped = true;
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file (is it open in another program?)."; return false; }
    const long long ktSec = 46186158000LL;
    const long long tStart = (long long)std::llround(first * (double)ktSec / fps), tStop = (long long)std::llround(last * (double)ktSec / fps);
    std::string clipName = sc.currentClip >= 0 && sc.currentClip < (int)sc.clips.size() ? sc.clips[sc.currentClip].name : std::string("Take 001");
    for (char& c : clipName) if (c == '"') c = '\'';
    long long nextId = 1000000;
    auto id = [&]() { return nextId++; };

    fprintf(f, "; FBX 7.4.0 project file\n; Exported from Stager %s\n\n", kVersion);
    fprintf(f, "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n\tCreator: \"Stager %s\"\n}\n", kVersion);
    fprintf(f, "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
               "\t\tP: \"UpAxis\", \"int\", \"Integer\", \"\",1\n\t\tP: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n\t\tP: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n\t\tP: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",1\n\t\tP: \"OriginalUnitScaleFactor\", \"double\", \"Number\", \"\",1\n"
               "\t\tP: \"TimeMode\", \"enum\", \"\", \"\",14\n\t\tP: \"CustomFrameRate\", \"double\", \"Number\", \"\",%g\n"
               "\t\tP: \"TimeSpanStart\", \"KTime\", \"Time\", \"\",%lld\n\t\tP: \"TimeSpanStop\", \"KTime\", \"Time\", \"\",%lld\n\t}\n}\n",
            fps, tStart, tStop);
    const size_t curves = J * 9;
    fprintf(f, "Definitions:  {\n\tVersion: 100\n\tCount: %zu\n", 2 + J * 2 + J * 3 + curves);
    fprintf(f, "\tObjectType: \"GlobalSettings\" {\n\t\tCount: 1\n\t}\n");
    fprintf(f, "\tObjectType: \"Model\" {\n\t\tCount: %zu\n\t}\n", J);
    fprintf(f, "\tObjectType: \"NodeAttribute\" {\n\t\tCount: %zu\n\t}\n", J);
    fprintf(f, "\tObjectType: \"AnimationStack\" {\n\t\tCount: 1\n\t}\n\tObjectType: \"AnimationLayer\" {\n\t\tCount: 1\n\t}\n");
    fprintf(f, "\tObjectType: \"AnimationCurveNode\" {\n\t\tCount: %zu\n\t}\n\tObjectType: \"AnimationCurve\" {\n\t\tCount: %zu\n\t}\n}\n", J * 3, curves);

    std::vector<long long> modelId(J), attrId(J);
    std::string conn;
    char line[512];
    fprintf(f, "Objects:  {\n");
    for (size_t j = 0; j < J; j++) {
        modelId[j] = id(); attrId[j] = id();
        std::string nm = js[j].name;
        for (char& c : nm) if (c == '"') c = '_';
        const Vec3& t = T[j]; const Vec3& r = R[j]; const Vec3& s = S[j];
        fprintf(f, "\tNodeAttribute: %lld, \"NodeAttribute::%s\", \"LimbNode\" {\n\t\tTypeFlags: \"Skeleton\"\n\t}\n", attrId[j], nm.c_str());
        fprintf(f, "\tModel: %lld, \"Model::%s\", \"LimbNode\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n"
                   "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t\tP: \"Lcl Rotation\", \"Lcl Rotation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t\tP: \"Lcl Scaling\", \"Lcl Scaling\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t}\n\t\tShading: Y\n\t\tCulling: \"CullingOff\"\n\t}\n",
                modelId[j], nm.c_str(), t.x, t.y, t.z, r.x, r.y, r.z, s.x, s.y, s.z);
        int p = js[j].parent;
        snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OO\",%lld,%lld\n", modelId[j], p >= 0 ? modelId[p] : 0LL, attrId[j], modelId[j]);
        conn += line;
    }
    long long stackId = id(), layerId = id();
    fprintf(f, "\tAnimationStack: %lld, \"AnimStack::%s\", \"\" {\n\t\tProperties70:  {\n"
               "\t\t\tP: \"LocalStart\", \"KTime\", \"Time\", \"\",%lld\n\t\t\tP: \"LocalStop\", \"KTime\", \"Time\", \"\",%lld\n"
               "\t\t\tP: \"ReferenceStart\", \"KTime\", \"Time\", \"\",%lld\n\t\t\tP: \"ReferenceStop\", \"KTime\", \"Time\", \"\",%lld\n\t\t}\n\t}\n",
            stackId, clipName.c_str(), tStart, tStop, tStart, tStop);
    fprintf(f, "\tAnimationLayer: %lld, \"AnimLayer::BaseLayer\", \"\" {\n\t}\n", layerId);
    snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n", layerId, stackId);
    conn += line;
    static const char* chanName[3] = { "T", "R", "S" };
    static const char* propName[3] = { "Lcl Translation", "Lcl Rotation", "Lcl Scaling" };
    static const char* axis[3] = { "X", "Y", "Z" };
    std::string times;
    for (int k = 0; k < F; k++) {
        if (k) times += ',';
        times += std::to_string((long long)std::llround((first + k) * (double)ktSec / fps));
    }
    for (size_t j = 0; j < J; j++) {
        for (int c = 0; c < 3; c++) {
            const std::vector<Vec3>& src = c == 0 ? T : c == 1 ? R : S;
            long long cn = id();
            const Vec3& d0 = src[j];
            fprintf(f, "\tAnimationCurveNode: %lld, \"AnimCurveNode::%s\", \"\" {\n\t\tProperties70:  {\n"
                       "\t\t\tP: \"d|X\", \"Number\", \"\", \"A\",%.6f\n\t\t\tP: \"d|Y\", \"Number\", \"\", \"A\",%.6f\n\t\t\tP: \"d|Z\", \"Number\", \"\", \"A\",%.6f\n\t\t}\n\t}\n",
                    cn, chanName[c], d0.x, d0.y, d0.z);
            snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OP\",%lld,%lld, \"%s\"\n", cn, layerId, cn, modelId[j], propName[c]);
            conn += line;
            for (int a = 0; a < 3; a++) {
                long long cv = id();
                fprintf(f, "\tAnimationCurve: %lld, \"AnimCurve::\", \"\" {\n\t\tDefault: %.6f\n\t\tKeyVer: 4009\n\t\tKeyTime: *%d {\n\t\t\ta: %s\n\t\t}\n\t\tKeyValueFloat: *%d {\n\t\t\ta: ",
                        cv, (&d0.x)[a], F, times.c_str(), F);
                for (int k = 0; k < F; k++) fprintf(f, k ? ",%.6g" : "%.6g", (&src[(size_t)k * J + j].x)[a]);
                fprintf(f, "\n\t\t}\n\t\tKeyAttrFlags: *1 {\n\t\t\ta: 24836\n\t\t}\n\t\tKeyAttrDataFloat: *4 {\n\t\t\ta: 0,0,218434821,0\n\t\t}\n"
                           "\t\tKeyAttrRefCount: *1 {\n\t\t\ta: %d\n\t\t}\n\t}\n", F);
                snprintf(line, sizeof(line), "\tC: \"OP\",%lld,%lld, \"d|%s\"\n", cv, cn, axis[a]);
                conn += line;
            }
        }
    }
    fprintf(f, "}\nConnections:  {\n%s}\n", conn.c_str());
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing the file failed (disk full?).";
    return ok;
}

void exportAnimationDialog(App& app) {
    if (app.scene.joints.empty()) { app.message = "There's no skeleton to export."; return; }
    std::string clip = app.scene.currentClip >= 0 && app.scene.currentClip < (int)app.scene.clips.size() ? app.scene.clips[app.scene.currentClip].name : "animation";
    std::string p = saveFileDialog(app.hwnd, L"FBX animation (*.fbx)\0*.fbx\0", L"fbx", stemName(clip) + ".fbx");
    if (p.empty()) return;
    std::string err;
    if (exportAnimationFbx(app, p, err)) app.message = "Exported the animation as you see it - the clip with your keys, rig edits, ragdoll and\nhair / spring joints baked on - as the skeleton with a key on every frame, in cm, to:\n" + p +
                                                       "\n\nUnreal: import it onto your character's skeleton (Import Animations).";
    else app.message = "Could not export the animation:\n\n" + err;
}

void importAnimationDialog(App& app) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err;
    int matched = 0, total = 0;
    int added = app.scene.importAnimation(p, err, matched, total);
    if (added == 0) { app.message = "Could not use that animation:\n\n" + err; return; }
    app.scene.selectClip((int)app.scene.clips.size() - added);
    app.time = app.scene.timeBegin();
    afterAnimationImported(app);
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    app.playing = true;
    app.timeJumped = true;
    char buf[256];
    const int mainMissing = (int)app.scene.lastRetargetMissing.size();
    const int helpers = std::max(0, total - matched - mainMissing);
    snprintf(buf, sizeof(buf), "%d of %d joints follow the animation", matched, total);
    app.retargetReport = buf;
    std::string msg = std::string("Added the animation. ") + buf + ".";
    if (helpers > 0) {
        char h[400];
        snprintf(h, sizeof(h), "\n\n%d of your joints have no partner in that file - usually helper joints a Mixamo-style skeleton doesn't have: "
                               "twist and roll joints, IK / pole targets, finger tips and end joints, face, props, attach points. "
                               "They keep their rest pose relative to their parent, so they still move with the body. That's normal.", helpers);
        msg += h;
    }
    if (mainMissing > 0) {
        std::string list;
        for (int i = 0; i < mainMissing && i < 12; i++) list += "\n  - " + app.scene.lastRetargetMissing[i];
        if (mainMissing > 12) list += "\n  ... and " + std::to_string(mainMissing - 12) + " more";
        msg += "\n\nThese main joints had no match (check their names):" + list +
               "\n\nMatching works by name: Mixamo, Unreal, Maya HumanIK and most custom names like L_UpperArm are understood.";
    }
    if (helpers > 0 || mainMissing > 0) app.message = msg;
}

// ZBrush Shift+S: leave a frozen copy of the current pose, then keep animating / moving the live model.
void takeSnapshot(App& app) {
    App::Snapshot sn;
    auto data = std::make_shared<App::SnapData>();
    data->world = app.nodeWorld;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
        const std::vector<Vertex>* c = app.physics.clothVertices(mi);
        data->cloth.push_back(c ? *c : std::vector<Vertex>());
    }
    sn.data = data;
    app.scene.computeBounds(app.nodeWorld, sn.bmin, sn.bmax);
    sn.center = (sn.bmin + sn.bmax) * 0.5f;
    sn.center.y = sn.bmin.y;
    char name[64];
    snprintf(name, sizeof(name), "Snapshot %zu  (frame %d)", app.snapshots.size() + 1, frameOf(app, app.time));
    sn.name = name;
    app.snapshots.push_back(std::move(sn));
}
