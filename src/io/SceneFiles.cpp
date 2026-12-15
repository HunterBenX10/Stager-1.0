// Scene files (.stager) and packaged stages (.stage): new, open, save, recent files.
#include "StagerApp.h"
#include "../ui/RigBuilder.h"

static std::function<void()> g_afterSave;

static bool writeStage(App& app, const std::string& path, std::string& error);

// Scene files (.stager): New / Open / Save / Save As / Open Recent / Package for sharing
// A scene file stores where everything came from (the character file, imported animations,
// props, textures you added, the HDRI) plus all of Stager's own state (lights, materials,
// transforms, cameras, colliders, groups, snapshots, physics), so it reopens exactly.
static std::string toHex(const void* data, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s(n * 2, '0');
    const uint8_t* b = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) { s[i * 2] = d[b[i] >> 4]; s[i * 2 + 1] = d[b[i] & 15]; }
    return s;
}

static std::vector<uint8_t> fromHex(const std::string& s) {
    std::vector<uint8_t> out(s.size() / 2);
    auto v = [](char c) { return c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'; };
    for (size_t i = 0; i < out.size(); i++) out[i] = (uint8_t)(v(s[i * 2]) << 4 | v(s[i * 2 + 1]));
    return out;
}

bool fileExists(const std::string& p) { return !p.empty() && GetFileAttributesW(toWide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }

static std::string folderOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? std::string() : p.substr(0, s + 1); }

std::string nameOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? p : p.substr(s + 1); }

void addRecent(const std::string& path) {
    g_recent.erase(std::remove(g_recent.begin(), g_recent.end(), path), g_recent.end());
    g_recent.insert(g_recent.begin(), path);
    if (g_recent.size() > 8) g_recent.resize(8);
    saveSettingsFile(g_app ? savedBackground(g_app->settings.bgPreset) : 5);
}

// After meshes were added (props): GPU buffers, physics slots, undo history
void meshesChanged(App& app) {
    app.renderer.releaseScene();
    app.renderer.uploadScene(app.scene);
    app.physics.clothMeshes.resize(app.scene.meshes.size()); app.physics.wiggleMeshes.resize(app.scene.meshes.size()); app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    app.physics.markDirty();
    updateBounds(app);
}

void importPropDialog(App& app) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err;
    int n = app.scene.appendProps(p, err);
    if (n == 0) { app.message = "Could not add that prop:\n\n" + err; return; }
    meshesChanged(app);
    selectItem(app, App::SelMesh, (int)app.scene.meshes.size() - n);
    app.message.clear();
}

void newScene(App& app) {
    clearKeys(app);
    app.renderer.releaseScene();
    app.scene.makeEmpty();
    sceneLoaded(app);
    const int bg = savedBackground(app.settings.bgPreset);
    RenderSettings fresh;
    app.settings = fresh;
    applyPreset(app, 0);
    applyPrefs(app);
    (void)bg;
    // a truly empty stage: plain dark background, an invisible shadow floor, sky light only
    setBackground(app.settings, 0);
    app.settings.floorStyle = 0;
    app.settings.key.removed = app.settings.fill.removed = app.settings.rim.removed = true;
    app.settings.lightCount = 0;
    app.envPath.clear();
    app.scenePath.clear();
    app.showStartCard = false;
}

// Ready-made stages (File > New from preset). New stage itself is empty.
const char* const kStagePresetNames[kStagePresetCount] = { "Character showcase", "Animation", "Still life (material spheres)", "Cloth test", "Viewmodel (FPS gun reel)" };

// A first-person viewmodel set (gun / arms animation reels): the camera at eye height looking the way the
// front view does (-Z, so a viewmodel made in Maya lines up), a game's field of view, the 16:9 frame shown,
// and white reference cubes - a 3x3 grid far ahead (the centre one is the aim point) and bigger ones close
// in at the frame's corners and edges - so motion reads against fixed points. The cubes are locked (clicks
// go through them). withGun: a placeholder pistol in the viewmodel spot, rigged (root, slide, trigger).
void addViewmodelSet(App& app, bool withGun) {
    RenderSettings& s = app.settings;
    for (int k = 0; k < 3; k++) { s.bgTop[k] = 0.30f; s.bgBottom[k] = 0.30f; }
    s.grid = true;
    s.vignette = 0.0f;
    setMirrorBall(app, false);
    app.exportW = 1920; app.exportH = 1080;
    app.matchRenderAspect = true;   // the 16:9 frame the cubes are laid out in
    const Vec3 eye(0, 1.6f, 0);
    OrbitCamera o;
    o.distance = 0.25f; o.yaw = 0.0f; o.pitch = 0.0f; o.focalLength = 21.0f;   // looking down -Z, ~90 degrees across
    o.target = eye + Vec3(0, 0, -o.distance);
    const float fovY = 2.0f * std::atan(12.0f / o.focalLength), aspect = 16.0f / 9.0f;
    auto cube = [&](float fx, float fy, float dist, float sizeFrac) {
        std::string err;
        const int before = (int)app.scene.meshes.size();
        if (app.scene.appendProps("builtin:cube", err) == 0) return;
        const float hy = dist * std::tan(fovY * 0.5f), hx = hy * aspect;
        const float k = sizeFrac * hy / 0.5f;            // the built-in cube is 50 cm, standing on its base
        const Vec3 c = eye + Vec3(fx * hx, fy * hy, -dist);
        Mat4 m = Mat4::identity();
        m.m[0][0] = m.m[1][1] = m.m[2][2] = k;
        m.m[0][3] = c.x; m.m[1][3] = c.y - 0.25f * k; m.m[2][3] = c.z;
        for (int i = before; i < (int)app.scene.meshes.size(); i++) {
            Mesh& me = app.scene.meshes[i];
            me.userXform = m; me.locked = true; me.role = 2; me.prop = true; me.name = "Reference cube";
        }
    };
    const int firstCube = (int)app.scene.meshes.size();
    for (int r = -1; r <= 1; r++) for (int c = -1; c <= 1; c++) cube(c * 0.333f, r * 0.4f, 14.0f, 0.06f);
    const float ex = 0.86f, ey = 0.8f;   // inside the frame's edges
    cube(-ex, ey, 3.0f, 0.15f); cube(0, ey, 3.0f, 0.13f); cube(ex, ey, 3.0f, 0.15f);
    cube(-ex, 0, 3.0f, 0.15f); cube(ex, 0, 3.0f, 0.15f);
    cube(-ex, -ey, 3.0f, 0.15f);
    // the cubes as one locked group (a reference layer)
    {
        App::Group g; g.name = "Reference cubes"; g.kind = App::GroupMeshes; g.open = false;
        for (int i = firstCube; i < (int)app.scene.meshes.size(); i++) g.members.push_back(i);
        if (!g.members.empty()) app.groups.push_back(g);
    }
    if (withGun) {
        Scene& sc = app.scene;
        std::string err;
        const int before = (int)sc.meshes.size();
        if (sc.appendProps("builtin:gun", err) > 0) {
            // held low and to the right, pointing down -Z (the pistol is modelled along +X)
            Mat4 G = Mat4::identity();
            G.m[0][0] = 0; G.m[0][2] = 1; G.m[2][0] = -1; G.m[2][2] = 0;   // +X -> -Z
            const Vec3 at = eye + Vec3(0.13f, -0.17f, -0.38f);
            G.m[0][3] = at.x; G.m[1][3] = at.y; G.m[2][3] = at.z;
            for (int i = before; i < (int)sc.meshes.size(); i++) { sc.meshes[i].userXform = G; sc.meshes[i].prop = false; sc.meshes[i].role = 0; sc.meshes[i].owner = 0; }
            meshesChanged(app);
            // joints: root at the grip, the slide, the trigger
            auto P = [&](float x, float y, float z) { Mat4 m = G; const Vec3 p = G.transformPoint(Vec3(x, y, z)); m.m[0][3] = p.x; m.m[1][3] = p.y; m.m[2][3] = p.z; return m; };
            const int jr = sc.addJointNode("gun_root", -1, G, 0);
            const int nr = jr >= 0 ? sc.joints[jr].node : -1;
            const int js = nr >= 0 ? sc.addJointNode("gun_slide", nr, P(0.07f, 0.075f, 0), 0) : -1;
            const int jt = nr >= 0 ? sc.addJointNode("gun_trigger", nr, P(0.035f, 0.04f, 0), 0) : -1;
            if (jr >= 0 && js >= 0 && jt >= 0) {
                app.nodeWorld.resize(sc.nodeCount());
                computePose(app, app.time, 0.0f);
                auto J = [&](const char* nm) { for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].node >= 0 && sc.nodeNames[sc.joints[j].node] == nm) return j; return -1; };
                for (int i = before; i < (int)sc.meshes.size(); i++) {
                    std::string n = sc.meshes[i].name;
                    const int j = n.find("Slide") != std::string::npos || n.find("Barrel") != std::string::npos ? J("gun_slide")
                                : n.find("Trigger") != std::string::npos && n.find("guard") == std::string::npos ? J("gun_trigger") : J("gun_root");
                    if (j >= 0 && bindSkinToJoint(app, i, j)) {
                        // the placement moves into the bind (the joints are already where the gun is), so the
                        // joints move it from there - not from inside the placement
                        Mesh& m = sc.meshes[i];
                        for (size_t b = 0; b < m.boneNodes.size(); b++) {
                            const Mat4& Wb = app.nodeWorld[m.boneNodes[b]];
                            m.geometryToBone[b] = inverse(Wb) * m.userXform * Wb * m.geometryToBone[b];
                        }
                        m.userXform = Mat4::identity();
                        app.renderer.uploadMesh(sc, i);
                    }
                }
                // controls: the gun (moves and turns it all), the slide (pull it back), the trigger (turn it)
                const int first = (int)g_rig.controls.size();
                auto N = [&](const char* nm) { const int j = J(nm); return j >= 0 ? sc.joints[j].node : -1; };
                const int cr = addControl(app, N("gun_root"), 1, 2, 0.06f, "ctrl");
                const int cs = addControl(app, N("gun_slide"), 1, 0, 0.035f, "ctrl");
                const int ct = addControl(app, N("gun_trigger"), 1, 0, 0.02f, "ctrl");
                (void)cr; (void)cs; (void)ct;
                rigFreezeOffsets(first);
                g_rig.on = true; g_rig.show = true;
                app.settings.showJoints = false;
            }
        }
    }
    meshesChanged(app);
    // the camera last (adding things can reframe the view), saved, looked through, and locked
    app.orbit = o; app.perspOrbit = o;
    App::UserCamera uc; uc.name = "Viewmodel camera"; uc.orbit = o; app.userCameras.push_back(uc);
    app.viewCam = (int)app.userCameras.size() - 1;
    app.cameraLocked = true;
    app.timeJumped = true;
    app.message.clear();
    showToast(app, withGun ? "Viewmodel stage: a rigged placeholder pistol (gun, slide, trigger controls) - import your arms / gun to replace it. Camera locked (the lock on its row in Scene > Cameras)."
                           : "Viewmodel set added: camera at eye height looking down -Z, locked (Scene list > Cameras: the lock on the camera you look through)");
}

static void newViewmodelStage(App& app) {
    newScene(app);
    applyPreset(app, 0);
    setBackground(app.settings, 0);
    addViewmodelSet(app, true);
}

void newFromPreset(App& app, int preset) {
    auto dress = [&](int bg) { applyPreset(app, 0); setBackground(app.settings, bg); };
    if (preset == 4) { newViewmodelStage(app); return; }
    if (preset == 2) { newScene(app); loadDemo(app, false); dress(savedBackground(g_bgPresetSaved) == 5 ? 0 : savedBackground(g_bgPresetSaved)); return; }
    if (preset == 3) { newScene(app); loadDemo(app, true); dress(0); return; }
    const std::string sample = exeDirectory() + "samples\\Jigsaw.fbx";
    if (!fileExists(sample)) { app.message = "The sample character isn't next to Stager.exe (samples\\Jigsaw.fbx)."; return; }
    newScene(app);
    loadFile(app, sample);
    dress(5);
    app.settings.clay = true;
    app.settings.clayRoughness = 0.45f;
    app.playing = false;
    if (preset == 1) setWorkspace(app, 2);
}

// The look / material state is stored as a binary snapshot; this changes whenever its layout does,
// so a scene from a different layout skips it instead of reading garbage.
static uint32_t stateLayout() {
    uint32_t h = 6;
    for (size_t v : { sizeof(RenderSettings), (size_t)384, sizeof(PhysicsSettings), sizeof(ClothMeshSettings), sizeof(OrbitCamera), sizeof(Mat4) })
        h = h * 2654435761u + (uint32_t)v;
    return h;
}

static bool writeScene(App& app, const std::string& path, const std::string& packDir, std::string& error) {
    // packDir != "": copy every file used into that folder and store paths relative to the scene
    std::map<std::string, std::string> packed;
    std::set<std::string> usedNames;
    const std::string packFolder = packDir.empty() ? std::string() : nameOf(packDir.substr(0, packDir.size() - 1));
    auto ref = [&](const std::string& src) -> std::string {
        if (src.empty() || packDir.empty() || src.rfind("builtin:", 0) == 0 || src.rfind("clip:", 0) == 0 || src.rfind("mem:", 0) == 0) return src;
        auto it = packed.find(src);
        if (it != packed.end()) return it->second;
        std::string name = nameOf(src);
        size_t dot = name.find_last_of('.');
        std::string stem = dot == std::string::npos ? name : name.substr(0, dot), ext = dot == std::string::npos ? "" : name.substr(dot);
        for (int k = 2; usedNames.count(name); k++) name = stem + "_" + std::to_string(k) + ext;
        usedNames.insert(name);
        CopyFileW(toWide(src).c_str(), toWide(packDir + name).c_str(), FALSE);
        return packed[src] = packFolder + "\\" + name;
    };
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fprintf(f, "STAGER=1\nversion=%s\nlayout=%u\n", kVersion, stateLayout());
    fprintf(f, "source=%s\n", ref(app.scene.path).c_str());
    // meshes made in Stager (Quad Draw): their first OBJ, before the ops that add them
    for (const Scene::Op& op : app.scene.ops)
        if (op.type == 2 && op.path.rfind("mem:", 0) == 0) {
            auto it = Scene::memFiles().find(op.path);
            if (it != Scene::memFiles().end()) fprintf(f, "memobj=%s|%s\n", op.path.c_str(), toHex(it->second.data(), it->second.size()).c_str());
        }
    rbWriteOps(app, f, [&](const std::string& p) { return ref(p); });
    // geometry changed in Stager (modeling, UVs): the polygons, replacing what the file loads
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        if (!m.edited || m.deleted) continue;
        if (m.skinned) {
            std::vector<uint8_t> sb;
            uint32_t nb = (uint32_t)m.boneNodes.size();
            sb.insert(sb.end(), (uint8_t*)&nb, (uint8_t*)&nb + 4);
            sb.insert(sb.end(), (const uint8_t*)m.boneNodes.data(), (const uint8_t*)m.boneNodes.data() + nb * sizeof(int));
            sb.insert(sb.end(), (const uint8_t*)m.geometryToBone.data(), (const uint8_t*)m.geometryToBone.data() + nb * sizeof(Mat4));
            fprintf(f, "skin=%zu|%s\n", mi, toHex(sb.data(), sb.size()).c_str());
        }
        mdl::EditMesh em = mdl::fromMesh(m);
        std::vector<uint8_t> b;
        auto put = [&](const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); };
        uint32_t n = (uint32_t)em.P.size(); put(&n, 4); put(em.P.data(), n * sizeof(Vec3));
        n = (uint32_t)em.tmpl.size(); put(&n, 4); if (m.skinned) put(em.tmpl.data(), n * sizeof(Vertex)); else { n = 0; std::memcpy(&b[b.size() - 4], &n, 4); }
        n = (uint32_t)em.F.size(); put(&n, 4);
        for (const mdl::Face& fc : em.F) {
            put(&fc.mat, 4); uint32_t c = (uint32_t)fc.c.size(); put(&c, 4);
            for (const mdl::Corner& k : fc.c) { put(&k.p, 4); put(k.uv, 8); }
        }
        float ha = modelHardAngle((int)mi); put(&ha, 4);
        fprintf(f, "meshgeo=%zu|%s\n", mi, toHex(b.data(), b.size()).c_str());
    }
    if (app.settings.hdri && !app.envPath.empty()) fprintf(f, "hdri=%s\n", ref(app.envPath).c_str());
    fprintf(f, "clip=%d\ntime=%.6f\nfps=%g\nrange=%d|%d\n", app.scene.currentClip, app.time, app.scene.fpsOverride, app.playStart, app.playEnd);
    // Colour sets made in Stager (auto / painted cloth weights)
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        bool own = false;
        for (const std::string& n : m.colorSetNames) if (n.rfind("cloth (", 0) == 0 || n.rfind("smear (", 0) == 0) own = true;
        if (mi < app.physics.clothMeshes.size() && app.physics.clothMeshes[mi].enabled && !m.colorSetNames.empty()) own = true;
        if (!own) continue;
        const std::vector<float>& c = m.baseColors.empty() ? m.colors : m.baseColors;
        fprintf(f, "colorsets=%zu", mi);
        for (const std::string& n : m.colorSetNames) fprintf(f, "|%s", n.c_str());
        fprintf(f, "\ncolors=%zu|%s\n", mi, toHex(c.data(), c.size() * sizeof(float)).c_str());
    }
    // The rest of how the app was left, so the scene reopens exactly: the view and camera, export, the
    // rig builder's options. Named lines (not part of the binary state), so a newer Stager adding a field
    // never makes an older scene unreadable - unknown names are skipped, missing ones keep their defaults.
    {
        auto orbitHex = [&](const OrbitCamera& o) { uint32_t n = (uint32_t)sizeof(OrbitCamera); std::vector<uint8_t> b(4 + n); std::memcpy(b.data(), &n, 4); std::memcpy(b.data() + 4, &o, n); return toHex(b.data(), b.size()); };
        fprintf(f, "opt.view.orbit=%s\nopt.view.perspOrbit=%s\n", orbitHex(app.orbit).c_str(), orbitHex(app.perspOrbit).c_str());
        fprintf(f, "opt.view.viewCam=%d\nopt.view.activeCamera=%d\nopt.view.ortho=%d\nopt.view.orthoAxis=%d\nopt.view.locked=%d\n",
                app.viewCam, app.activeCamera, (int)app.orthoView, app.orthoAxis, (int)app.cameraLocked);
        fprintf(f, "opt.view.matchAspect=%d\nopt.view.turntable=%d\nopt.view.turntableSpeed=%g\nopt.view.icons=%d\nopt.view.fastPreview=%d\n",
                (int)app.matchRenderAspect, (int)app.turntable, app.turntableSpeed, (int)app.showIcons, (int)app.renderer.rtFastPreview);
        fprintf(f, "opt.export.w=%d\nopt.export.h=%d\nopt.export.start=%d\nopt.export.end=%d\nopt.export.hq=%d\nopt.export.format=%d\n",
                app.exportW, app.exportH, app.exportStart, app.exportEnd, (int)app.exportHQ, app.outputFormat);
        fprintf(f, "opt.export.turntable=%d\nopt.export.seamless=%d\nopt.export.ask=%d\nopt.export.quality=%d\nopt.export.loops=%d\n",
                (int)app.exportTurntable, (int)app.exportSeamless, (int)app.exportAsk, app.videoQuality, app.exportLoops);
        fprintf(f, "opt.export.folder=%s\nopt.export.name=%s\nopt.export.camera=%d\n", app.exportFolder, app.exportName, app.renderCam);
        rbWriteOptions(f);
    }
    App::UndoEntry e;
    saveState(app, e);
    fprintf(f, "state=%s\n", toHex(e.blob.data(), e.blob.size()).c_str());
    for (const auto& r : e.refs) {
        std::vector<uint8_t> b;
        auto put = [&](const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); };
        uint32_t nw = r ? (uint32_t)r->world.size() : 0, nc = r ? (uint32_t)r->cloth.size() : 0;
        put(&nw, 4); if (nw) put(r->world.data(), nw * sizeof(Mat4));
        put(&nc, 4);
        for (uint32_t i = 0; i < nc; i++) { uint32_t nv = (uint32_t)r->cloth[i].size(); put(&nv, 4); if (nv) put(r->cloth[i].data(), nv * sizeof(Vertex)); }
        fprintf(f, "snap=%s\n", toHex(b.data(), b.size()).c_str());
    }
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing the scene failed (disk full?).";
    return ok;
}

static bool isStagePath(const std::string& p) { return p.size() > 6 && (p.substr(p.size() - 6) == ".stage" || p.substr(p.size() - 6) == ".STAGE"); }

// Save as: a .stage holds the scene and every file it uses, so it can be sent as is
void saveSceneAs(App& app) {
    std::string base = app.scenePath.empty() ? stemName(app.scene.displayName) : stemName(nameOf(app.scenePath));
    std::string p = saveFileDialog(app.hwnd, L"Stager stage (*.stage)\0*.stage\0", L"stage", base + ".stage");
    if (p.empty()) return;
    std::string err;
    if (!writeStage(app, p, err)) { app.message = "Could not save the stage:\n\n" + err; return; }
    app.cleanPending = true; app.geoDirty = false;
    app.scenePath = p;
    addRecent(p);
    showToast(app, "Saved " + nameOf(p));
}

void saveScene(App& app) {
    if (app.scenePath.empty() || !isStagePath(app.scenePath)) { saveSceneAs(app); return; }
    std::string err;
    if (!writeStage(app, app.scenePath, err)) app.message = "Could not save the stage:\n\n" + err;
    else { app.cleanPending = true; app.geoDirty = false; showToast(app, "Saved " + nameOf(app.scenePath)); }
}

// "Save changes?" before closing / New / Open
void markClean(App& app) {
    App::UndoEntry e; saveState(app, e);
    app.savedBlob = std::move(e.blob);
    app.cleanPending = false;
}

bool docDirty(App& app) {
    if (app.cleanPending) return false;
    if (app.geoDirty) return true;
    App::UndoEntry e; saveState(app, e);
    return e.blob != app.savedBlob;
}

static bool g_askSave = false;

// Runs fn now, or after asking Save / Don't save / Cancel when there are unsaved changes
void guardUnsaved(App& app, std::function<void()> fn) {
    if (!docDirty(app)) { fn(); return; }
    g_afterSave = std::move(fn);
    g_askSave = true;
}

void unsavedPrompt(App& app) {
    if (g_askSave && !ImGui::IsPopupOpen("Save changes?")) ImGui::OpenPopup("Save changes?");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Save changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        std::string name = app.scenePath.empty() ? (app.scene.displayName.empty() ? std::string("this stage") : app.scene.displayName) : nameOf(app.scenePath);
        ImGui::Text("Save the changes to %s first?", name.c_str());
        ImGui::TextDisabled("Without saving, what you changed since it was last saved is lost.");
        ImGui::Spacing();
        const float w = ImGui::GetFontSize() * 7;
        if (ImGui::Button("Save", ImVec2(w, 0))) {
            saveScene(app);
            ImGui::CloseCurrentPopup(); g_askSave = false;
            if (app.cleanPending) { auto fn = std::move(g_afterSave); g_afterSave = nullptr; if (fn) fn(); }
            else g_afterSave = nullptr;
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't save", ImVec2(w, 0))) { ImGui::CloseCurrentPopup(); g_askSave = false; auto fn = std::move(g_afterSave); g_afterSave = nullptr; if (fn) fn(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(w, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ImGui::CloseCurrentPopup(); g_askSave = false; g_afterSave = nullptr; }
        ImGui::EndPopup();
    }
}

bool openScene(App& app, const std::string& path) {
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) { app.message = "Could not open:\n" + path; return false; }
    std::vector<std::pair<std::string, std::string>> kv;
    {
        std::string line;
        int c;
        while (true) {
            c = fgetc(f);
            if (c == EOF || c == '\n') {
                while (!line.empty() && line.back() == '\r') line.pop_back();
                size_t eq = line.find('=');
                if (eq != std::string::npos) kv.push_back({ line.substr(0, eq), line.substr(eq + 1) });
                line.clear();
                if (c == EOF) break;
            } else line += (char)c;
        }
    }
    fclose(f);
    if (kv.empty() || kv[0].first != "STAGER") { app.message = "That isn't a Stager scene file."; return false; }
    const std::string dir = folderOf(path);
    std::vector<std::string> missing;
    auto resolve = [&](const std::string& p) -> std::string {
        if (p.empty() || p.rfind("builtin:", 0) == 0 || p.rfind("clip:", 0) == 0 || p.rfind("mem:", 0) == 0 || p.rfind("dup:", 0) == 0) return p;
        bool absolute = p.size() > 1 && (p[1] == ':' || (p[0] == '\\' && p[1] == '\\'));
        if (!absolute && fileExists(dir + p)) return dir + p;
        if (fileExists(p)) return p;
        // Moved? Look next to the scene file and in its _files folder.
        std::string n = nameOf(p);
        std::string stem = nameOf(path); stem = stem.substr(0, stem.find_last_of('.'));
        for (const std::string& c : { dir + n, dir + stem + "_files\\" + n })
            if (fileExists(c)) return c;
        missing.push_back(p);
        return std::string();
    };
    std::string source;
    for (auto& [k, v] : kv) if (k == "source") source = v;
    std::string src = resolve(source);
    app.renderer.releaseScene();
    std::string err;
    if (!source.empty() && !src.empty()) {
        if (!app.scene.loadFile(src, err)) { app.message = "Could not load the scene's character:\n" + src + "\n\n" + err; app.scene.makeEmpty(); }
    } else app.scene.makeEmpty();
    sceneLoaded(app);
    app.showStartCard = false;
    // Replay what was added on top (meshes made in Stager first: their OBJ text)
    for (auto& [k, v] : kv)
        if (k == "memobj") {
            size_t bar = v.find('|');
            if (bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            Scene::memFiles()[v.substr(0, bar)] = std::string(b.begin(), b.end());
        }
    bool props = false;
    g_rbResetAdded();
    for (auto& [k, v] : kv) {
        if (k == "rigjoint") { rbReadJoint(app, v); continue; }
        if (k != "op") continue;
        size_t a = v.find('|'), b = v.find('|', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        int type = std::atoi(v.substr(0, a).c_str());
        const int mid = std::atoi(v.substr(a + 1, b - a - 1).c_str());
        bool srgb = mid == 1;
        std::string p = resolve(v.substr(b + 1));
        if (p.empty()) {
            if (type == 0) { TextureData t; t.name = "missing"; t.width = t.height = 1; t.rgba = { 255, 0, 255, 255 }; app.scene.textures.push_back(t); }
            continue;
        }
        int m = 0, t = 0;
        if (type == 0) app.scene.addTextureFromFile(p, srgb, err);
        else if (type == 1) app.scene.importAnimation(p, err, m, t);
        else if (type == 2) { app.scene.appendProps(p, err); props = true; }
        else if (type == 3) app.scene.appendCharacter(p, err);
        else if (type == 4) app.scene.importAnimationFor(mid, p, err, m, t);
        else if (type == 6) app.scene.duplicateMesh(mid);
        else if (type == 5 && p.rfind("clip:", 0) == 0) {
            Scene& target = (mid > 0 && mid <= (int)app.scene.extras.size() && app.scene.extras[mid - 1].scene) ? *app.scene.extras[mid - 1].scene : app.scene;
            for (int c = 0; c < (int)target.clips.size(); c++) if (target.clips[c].name == p.substr(5)) { target.removeClip(c); break; }
        }
    }
    meshesChanged(app);
    (void)props;
    int clip = -1; double time = 0;
    std::vector<uint8_t> state;
    uint32_t layout = 0;
    std::vector<std::shared_ptr<const App::SnapData>> refs;
    std::vector<std::pair<std::string, std::string>> opts;
    for (auto& [k, v] : kv) {
        if (k.rfind("opt.", 0) == 0) { opts.push_back({ k, v }); continue; }
        if (k == "hdri") { std::string p = resolve(v); if (!p.empty()) loadHdri(app, p); }
        else if (k == "clip") clip = std::atoi(v.c_str());
        else if (k == "time") time = std::atof(v.c_str());
        else if (k == "fps") app.scene.fpsOverride = std::atof(v.c_str());
        else if (k == "range") { size_t b = v.find('|'); if (b != std::string::npos) { app.playStart = std::atoi(v.substr(0, b).c_str()); app.playEnd = std::atoi(v.substr(b + 1).c_str()); } }
        else if (k == "skin") {
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            uint32_t nb = 0;
            if (b.size() < 4) continue;
            std::memcpy(&nb, b.data(), 4);
            if (b.size() != 4 + nb * (sizeof(int) + sizeof(Mat4))) continue;
            Mesh& m = app.scene.meshes[mi];
            m.boneNodes.resize(nb); m.geometryToBone.resize(nb);
            std::memcpy(m.boneNodes.data(), b.data() + 4, nb * sizeof(int));
            std::memcpy(m.geometryToBone.data(), b.data() + 4 + nb * sizeof(int), nb * sizeof(Mat4));
            bool ok = true;
            for (int n : m.boneNodes) ok &= n >= 0 && n < (int)app.scene.nodeNames.size();
            if (!ok) { m.boneNodes.clear(); m.geometryToBone.clear(); continue; }
            m.skinned = true; m.instanceNodes.clear(); m.geometryToNode.clear(); m.boneBoxMin.clear(); m.boneBoxMax.clear();
        } else if (k == "meshgeo") {
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            size_t pos = 0; bool bad = false;
            auto get = [&](void* p, size_t n) { if (pos + n <= b.size()) std::memcpy(p, b.data() + pos, n); else bad = true; pos += n; };
            mdl::EditMesh em;
            uint32_t n = 0; get(&n, 4); if (n > 50000000) continue; em.P.resize(n); if (n) get(em.P.data(), n * sizeof(Vec3));
            uint32_t nt = 0; get(&nt, 4); if (nt > 50000000) continue;
            em.tmpl.resize(n);
            if (nt == n && nt) get(em.tmpl.data(), nt * sizeof(Vertex)); else for (Vertex& t : em.tmpl) { t = Vertex{}; t.weights[0] = 1; }
            uint32_t nf = 0; get(&nf, 4); if (nf > 50000000) continue;
            em.F.resize(nf);
            for (mdl::Face& fc : em.F) {
                get(&fc.mat, 4); uint32_t c = 0; get(&c, 4); if (bad || c > 1000) { bad = true; break; }
                fc.c.resize(c);
                for (mdl::Corner& k2 : fc.c) { get(&k2.p, 4); get(k2.uv, 8); if (k2.p < 0 || k2.p >= (int)n) bad = true; }
            }
            get(&em.hardAngle, 4);
            if (bad) continue;
            Mesh& m = app.scene.meshes[mi];
            m.colorSetNames.clear(); m.colors.clear();
            mdl::toMesh(em, m);
            m.edited = true;
            m.subdivLevel = 0;
            app.renderer.uploadMesh(app.scene, mi);
        } else if (k == "colorsets") {
            std::vector<std::string> parts;
            size_t s0 = 0, s1;
            while ((s1 = v.find('|', s0)) != std::string::npos) { parts.push_back(v.substr(s0, s1 - s0)); s0 = s1 + 1; }
            parts.push_back(v.substr(s0));
            int mi = std::atoi(parts[0].c_str());
            if (mi >= 0 && mi < (int)app.scene.meshes.size()) app.scene.meshes[mi].colorSetNames.assign(parts.begin() + 1, parts.end());
        } else if (k == "colors") {
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            Mesh& m = app.scene.meshes[mi];
            if (b.size() == m.vertices.size() * m.colorSetNames.size() * 4 * sizeof(float)) {
                m.colors.resize(b.size() / sizeof(float));
                std::memcpy(m.colors.data(), b.data(), b.size());
            }
        } else if (k == "state") state = fromHex(v);
        else if (k == "layout") layout = (uint32_t)std::strtoul(v.c_str(), nullptr, 10);
        else if (k == "snap") {
            std::vector<uint8_t> b = fromHex(v);
            auto d = std::make_shared<App::SnapData>();
            size_t pos = 0;
            auto get = [&](void* p, size_t n) { if (pos + n <= b.size()) std::memcpy(p, b.data() + pos, n); pos += n; };
            uint32_t nw = 0, nc = 0;
            get(&nw, 4); d->world.resize(nw); if (nw) get(d->world.data(), nw * sizeof(Mat4));
            get(&nc, 4); d->cloth.resize(nc);
            for (uint32_t i = 0; i < nc; i++) { uint32_t nv = 0; get(&nv, 4); d->cloth[i].resize(nv); if (nv) get(d->cloth[i].data(), nv * sizeof(Vertex)); }
            refs.push_back(d);
        }
    }
    if (clip >= 0 && clip < (int)app.scene.clips.size()) app.scene.selectClip(clip);
    bool stateSkipped = false;
    if (!state.empty() && layout != stateLayout()) { state.clear(); stateSkipped = true; }
    if (!state.empty()) {
        App::UndoEntry e;
        e.blob = std::move(state);
        e.refs = refs;
        bool hdriOn = app.settings.hdri;
        restoreState(app, e);
        if (app.envPath.empty()) app.settings.hdri = false; else app.settings.hdri = app.settings.hdri && hdriOn;
    }
    // how the app was left: view, cameras, export, rig builder options
    for (auto& [k, v] : opts) {
        const int i = std::atoi(v.c_str());
        auto orbit = [&](OrbitCamera& o) {
            std::vector<uint8_t> b = fromHex(v); uint32_t n = 0;
            if (b.size() >= 4) std::memcpy(&n, b.data(), 4);
            if (n == sizeof(OrbitCamera) && b.size() == 4 + n) std::memcpy(&o, b.data() + 4, n);
        };
        if (k == "opt.view.orbit") orbit(app.orbit);
        else if (k == "opt.view.perspOrbit") orbit(app.perspOrbit);
        else if (k == "opt.view.viewCam") app.viewCam = i >= 0 && i < (int)app.userCameras.size() ? i : -1;
        else if (k == "opt.view.activeCamera") app.activeCamera = i >= 0 && i < (int)app.scene.cameras.size() ? i : -1;
        else if (k == "opt.view.ortho") app.orthoView = i != 0;
        else if (k == "opt.view.orthoAxis") app.orthoAxis = i;
        else if (k == "opt.view.locked") app.cameraLocked = i != 0;
        else if (k == "opt.view.matchAspect") app.matchRenderAspect = i != 0;
        else if (k == "opt.view.turntable") app.turntable = i != 0;
        else if (k == "opt.view.turntableSpeed") app.turntableSpeed = (float)std::atof(v.c_str());
        else if (k == "opt.view.icons") app.showIcons = i != 0;
        else if (k == "opt.view.fastPreview") app.renderer.rtFastPreview = i != 0;
        else if (k == "opt.export.w") app.exportW = std::clamp(i, 16, 16384);
        else if (k == "opt.export.h") app.exportH = std::clamp(i, 16, 16384);
        else if (k == "opt.export.start") app.exportStart = i;
        else if (k == "opt.export.end") app.exportEnd = i;
        else if (k == "opt.export.hq") app.exportHQ = i != 0;
        else if (k == "opt.export.format") app.outputFormat = std::clamp(i, 0, 2);
        else if (k == "opt.export.turntable") app.exportTurntable = i != 0;
        else if (k == "opt.export.seamless") app.exportSeamless = i != 0;
        else if (k == "opt.export.ask") app.exportAsk = i != 0;
        else if (k == "opt.export.quality") app.videoQuality = std::clamp(i, 0, 2);
        else if (k == "opt.export.loops") app.exportLoops = std::max(1, i);
        else if (k == "opt.export.folder") snprintf(app.exportFolder, sizeof(app.exportFolder), "%s", v.c_str());
        else if (k == "opt.export.camera") app.renderCam = i;
        else if (k == "opt.export.name") snprintf(app.exportName, sizeof(app.exportName), "%s", v.c_str());
        else rbReadOption(k, v);
    }
    if (!opts.empty()) { if (app.viewCam < 0) app.perspOrbit = app.orbit; pullView(app); }   // look through what was looked through
    app.physics.markDirty();
    app.time = time;
    app.timeJumped = true;
    app.scenePath = path;
    addRecent(path);
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) app.renderer.uploadSmearMask(app.scene, (int)mi);
    if (!missing.empty()) {
        std::string m = "Opened, but these files are missing (moved or on another PC):\n";
        for (const std::string& x : missing) m += "\n  " + x;
        app.message = m + "\n\nPut them next to the .stager file (or use File > Package scene for sharing).";
    }
    if (stateSkipped)
        app.message += std::string(app.message.empty() ? "" : "\n\n") +
                       "This scene was saved by an older version of Stager. The character, animations, objects and textures\n"
                       "came back, but its look settings (materials, lights, positions) couldn't be read and were reset.\n"
                       "Save it again to keep it in the new format.";
    return true;
}

// Stages (.stage): one file with the scene AND every file it uses inside it - send it to anyone
// with Stager and it opens exactly the same. Inside: "STAGE1", the scene text, then the files.
static std::string tempFolder(const std::string& name) {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    std::string d = toUtf8(t) + name + "\\";
    std::filesystem::remove_all(std::filesystem::path(toWide(d)));
    std::filesystem::create_directories(std::filesystem::path(toWide(d)));
    return d;
}

static bool writeStage(App& app, const std::string& path, std::string& error) {
    const std::string tmp = tempFolder("stager_pack_" + std::to_string(GetCurrentProcessId()));
    const std::string files = tmp + "files\\";
    std::filesystem::create_directories(std::filesystem::path(toWide(files)));
    if (!writeScene(app, tmp + "scene.stager", files, error)) return false;
    auto readAll = [](const std::string& p, std::vector<uint8_t>& out) {
        FILE* f = _wfopen(toWide(p).c_str(), L"rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        out.resize(n > 0 ? (size_t)n : 0);
        bool ok = n <= 0 || fread(out.data(), 1, out.size(), f) == out.size();
        fclose(f);
        return ok;
    };
    std::vector<uint8_t> text;
    if (!readAll(tmp + "scene.stager", text)) { error = "Couldn't read the scene back."; return false; }
    std::string part = path + ".part";
    FILE* f = _wfopen(toWide(part).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fwrite("STAGE1\n", 1, 7, f);
    uint64_t tl = text.size();
    fwrite(&tl, 8, 1, f); fwrite(text.data(), 1, text.size(), f);
    std::vector<std::filesystem::path> list;
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::path(toWide(files)))) if (e.is_regular_file()) list.push_back(e.path());
    uint32_t n = (uint32_t)list.size();
    fwrite(&n, 4, 1, f);
    std::vector<uint8_t> data;
    for (auto& fp : list) {
        std::string name = toUtf8(fp.filename().wstring());
        uint32_t nl = (uint32_t)name.size();
        if (!readAll(toUtf8(fp.wstring()), data)) { fclose(f); error = "Couldn't read " + name; return false; }
        uint64_t sz = data.size();
        fwrite(&nl, 4, 1, f); fwrite(name.data(), 1, nl, f); fwrite(&sz, 8, 1, f); fwrite(data.data(), 1, data.size(), f);
    }
    bool ok = ferror(f) == 0;
    fclose(f);
    std::filesystem::remove_all(std::filesystem::path(toWide(tmp)));
    if (!ok) { error = "Writing the stage failed (disk full?)."; DeleteFileW(toWide(part).c_str()); return false; }
    MoveFileExW(toWide(part).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING);
    return true;
}

// Unpacks a stage into Stager's cache folder and opens it from there
bool openStage(App& app, const std::string& path) {
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) { app.message = "Could not open:\n" + path; return false; }
    char magic[7] = {};
    if (fread(magic, 1, 7, f) != 7 || std::memcmp(magic, "STAGE1\n", 7) != 0) { fclose(f); app.message = "That isn't a Stager stage file."; return false; }
    wchar_t base[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    uint64_t h = 1469598103934665603ull;
    for (char c : path) h = (h ^ (uint8_t)c) * 1099511628211ull;
    std::string stem = nameOf(path); stem = stem.substr(0, stem.find_last_of('.'));
    char hb[24]; snprintf(hb, sizeof(hb), "%08llx", (unsigned long long)(h & 0xffffffffull));
    std::string dir = toUtf8(base) + "\\Stager\\stages\\" + stem + "-" + hb + "\\";
    std::filesystem::remove_all(std::filesystem::path(toWide(dir)));
    std::filesystem::create_directories(std::filesystem::path(toWide(dir + "files")));
    bool ok = true;
    uint64_t tl = 0;
    ok = fread(&tl, 8, 1, f) == 1 && tl < (1ull << 31);
    std::vector<uint8_t> buf;
    if (ok) { buf.resize(tl); ok = fread(buf.data(), 1, tl, f) == tl; }
    if (ok) { FILE* o = _wfopen(toWide(dir + "scene.stager").c_str(), L"wb"); if (o) { fwrite(buf.data(), 1, buf.size(), o); fclose(o); } else ok = false; }
    uint32_t n = 0;
    if (ok) ok = fread(&n, 4, 1, f) == 1 && n < 100000;
    for (uint32_t i = 0; ok && i < n; i++) {
        uint32_t nl = 0; uint64_t sz = 0;
        ok = fread(&nl, 4, 1, f) == 1 && nl < 4096;
        std::string name(nl, '\0');
        if (ok) ok = fread(name.data(), 1, nl, f) == nl && fread(&sz, 8, 1, f) == 1;
        if (ok && (name.find("..") != std::string::npos || name.find_first_of("\\/:") != std::string::npos)) ok = false;
        if (!ok) break;
        FILE* o = _wfopen(toWide(dir + "files\\" + name).c_str(), L"wb");
        if (!o) { ok = false; break; }
        std::vector<uint8_t> chunk(1 << 20);
        while (sz > 0 && ok) {
            size_t k = (size_t)std::min<uint64_t>(sz, chunk.size());
            ok = fread(chunk.data(), 1, k, f) == k;
            fwrite(chunk.data(), 1, k, o);
            sz -= k;
        }
        fclose(o);
    }
    fclose(f);
    if (!ok) { app.message = "That stage file is damaged or incomplete:\n" + path; return false; }
    bool opened = openScene(app, dir + "scene.stager");
    app.scenePath = path;
    g_recent.erase(std::remove(g_recent.begin(), g_recent.end(), dir + "scene.stager"), g_recent.end());
    addRecent(path);
    return opened;
}

// Windows: open .stage files with this Stager when double-clicked
// .stage files open in Stager and show its icon. Done quietly at startup (per user, no admin);
// only written when the association points somewhere else (e.g. a copy you moved).
bool registerStageFiles(bool force) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"%1\"";
    std::wstring icon = L"\"" + std::wstring(exe) + L"\",-101";
    if (!force) {
        wchar_t cur[1024] = {}; DWORD sz = sizeof(cur);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, RRF_RT_REG_SZ, nullptr, cur, &sz) == ERROR_SUCCESS &&
            icon == cur) return true;
    }
    auto setKey = [](const wchar_t* key, const wchar_t* name, const std::wstring& value) {
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        RegCloseKey(k);
        return ok;
    };
    bool ok = setKey(L"Software\\Classes\\.stage", nullptr, L"Stager.Stage") &&
              setKey(L"Software\\Classes\\Stager.Stage", nullptr, L"Stager stage") &&
              setKey(L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, icon) &&
              setKey(L"Software\\Classes\\Stager.Stage\\shell\\open\\command", nullptr, cmd);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

void associateStageFiles(App& app) {
    bool ok0 = registerStageFiles(true);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"%1\"";
    std::wstring icon = L"\"" + std::wstring(exe) + L"\",-101";
    (void)ok0;
    auto setKey = [](const wchar_t* key, const wchar_t* name, const std::wstring& value) {
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        RegCloseKey(k);
        return ok;
    };
    bool ok = setKey(L"Software\\Classes\\.stage", nullptr, L"Stager.Stage") &&
              setKey(L"Software\\Classes\\Stager.Stage", nullptr, L"Stager stage") &&
              setKey(L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, icon) &&
              setKey(L"Software\\Classes\\Stager.Stage\\shell\\open\\command", nullptr, cmd);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    app.message = ok ? "Done: double-clicking a .stage file now opens it in this copy of Stager." : "Windows didn't allow changing the file association.";
}
