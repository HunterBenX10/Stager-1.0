// Viewport: drawing, navigation, selection and the transform gizmo.
#include "StagerApp.h"

static bool g_freeRotBusy = false;   // the mouse is on / dragging the free-rotate area of the gizmo

// Viewport
// Shading modes (Maya's 4 / 5 / 6): 0 wireframe, 1 shaded (no textures), 2 textured
int shadingMode(const RenderSettings& s) { return s.wireframe == 2 ? 0 : s.textures ? 2 : 1; }

void setShadingMode(RenderSettings& s, int m) {
    if (m == 0) s.wireframe = 2;
    else { if (s.wireframe == 2) s.wireframe = 0; s.textures = m == 2; }
}

// Smooth preview (Maya's 1 / 2 / 3) on the selected mesh, or every mesh when none is selected
void setSmoothPreview(App& app, int level) {
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size()) app.scene.meshes[app.selIndex].subdivLevel = level;
    else for (Mesh& m : app.scene.meshes) m.subdivLevel = level;
}

static void setSmoothMode(App& app, int mode) {
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size()) app.scene.meshes[app.selIndex].subdivMode = mode;
    else for (Mesh& m : app.scene.meshes) m.subdivMode = mode;
}

static void viewportToolbar(App& app, ImVec2 origin) {
    RenderSettings& s = app.settings;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8 * dpi, origin.y + 8 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 20.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * dpi, 3 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4 * dpi, 4 * dpi));
    ImGui::BeginGroup();
    // Ticking items keeps these menus open so you can see each change straight away
    auto stayOpen = []() { ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false); };
    auto popStay = []() { ImGui::PopItemFlag(); };

    // View: which camera, framing, lens
    std::string camLabel = std::string(app.cameraLocked ? "[locked] " : "") + (app.activeCamera >= 0 ? app.scene.cameras[app.activeCamera].name : app.viewCam >= 0 && app.viewCam < (int)app.userCameras.size() ? app.userCameras[app.viewCam].name : std::string(app.orthoView ? "Ortho" : "Persp"));
    if (toolDropdown(camLabel.c_str(), "##tbCam", "View: camera, orthographic, frame, lens")) {
        if (ImGui::MenuItem("Perspective (orbit camera)", nullptr, app.activeCamera < 0 && app.viewCam < 0 && !app.orthoView)) { setActiveOrbit(app); app.orthoView = false; }
        if (ImGui::MenuItem("Orthographic", "Numpad 5", app.orthoView)) { app.orthoView = !app.orthoView; app.orthoAxis = -1; setActiveOrbit(app); }
        for (int i = 0; i < (int)app.scene.cameras.size(); i++)
            if (ImGui::MenuItem(app.scene.cameras[i].name.c_str(), nullptr, app.activeCamera == i)) pickFileCamera(app, i);
        for (size_t i = 0; i < app.userCameras.size(); i++) {
            ImGui::PushID((int)i);
            if (ImGui::MenuItem(app.userCameras[i].name.c_str(), nullptr, app.viewCam == (int)i && app.activeCamera < 0)) { setViewCam(app, (int)i); app.orthoView = false; }
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save current view as camera")) addCameraFromView(app);
        if (ImGui::MenuItem("Frame model", "F")) frameCamera(app);

        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Lens", &app.orbit.focalLength, 12.0f, 200.0f, "%.0f mm");
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Chromatic aberration", &s.chromatic, 0.0f, 1.0f);
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // Shading: how the models are drawn (like Maya's 4 / 5 / 6 and 1 / 2 / 3)
    static const char* shadeNames[] = { "Wireframe", "Shaded", "Textured" };
    if (toolDropdown(shadeNames[shadingMode(s)], "##tbShade", "Shading: wireframe / shaded / textured, smooth preview, components")) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6 * dpi, 3 * dpi));
        stayOpen();
        static const char* keys[] = { "4", "5", "6" };
        for (int i = 0; i < 3; i++) if (ImGui::MenuItem(shadeNames[i], keys[i], shadingMode(s) == i)) setShadingMode(s, i);
        bool wos = s.wireframe == 1;
        if (ImGui::MenuItem("Wireframe on shaded", nullptr, &wos, s.wireframe != 2)) s.wireframe = wos ? 1 : 0;
        if (s.wireframe > 0) {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
            ImGui::SliderFloat("Wire opacity##menu", &s.wireOpacity, 0.05f, 1.0f, "%.2f");
        }
        ImGui::MenuItem("Clay (grey material)", nullptr, &s.clay);
        ImGui::Separator();
        int lvl = 0, mode = 0;
        if (app.selKind == App::SelMesh && app.selIndex >= 0) { lvl = app.scene.meshes[app.selIndex].subdivLevel; mode = app.scene.meshes[app.selIndex].subdivMode; }
        else for (const Mesh& m : app.scene.meshes) { lvl = std::max(lvl, m.subdivLevel); mode = m.subdivMode; }
        static const char* modes[] = { "Catmull-Clark", "PN triangles", "Flat" };
        char smoothLabel[96];
        snprintf(smoothLabel, sizeof(smoothLabel), "Smooth preview (%s)", app.selKind == App::SelMesh ? "selected mesh" : "all meshes");
        if (ImGui::BeginMenu(smoothLabel)) {
            stayOpen();
            if (ImGui::MenuItem("Off (base mesh)", "1", lvl == 0)) setSmoothPreview(app, 0);
            if (ImGui::MenuItem("Smooth", "2", lvl == 1)) setSmoothPreview(app, 1);
            if (ImGui::MenuItem("Smoother", "3", lvl >= 2)) setSmoothPreview(app, 2);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Smoothing method")) {
            stayOpen();
        static const char* modeTips[] = { "Rounds quads like Maya's smooth preview / Marmoset's Catmull-Clark.",
                                          "Curves the surface from its normals; keeps the outline of low-poly game meshes.",
                                          "Just more triangles, same shape (for displacement)." };
            for (int i = 0; i < 3; i++) {
                if (ImGui::MenuItem(modes[i], nullptr, mode == i)) setSmoothMode(app, i);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", modeTips[i]);
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::TextDisabled("Modeling (selected mesh)");
        modelingMenuItems(app);
        popStay();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // Renderer: real-time / ray traced / toon
    const char* styleName = s.mode == 1 ? "Stylized" : s.rayTraced ? "Ray traced" : "Real-time";
    if (toolDropdown(styleName, "##tbStyle", "Renderer: real-time, ray traced or stylized (toon)")) {
        stayOpen();
        if (ImGui::MenuItem("Real-time", nullptr, s.mode == 0 && !s.rayTraced)) { s.mode = 0; s.rayTraced = false; }
        if (ImGui::MenuItem("Ray traced", nullptr, s.mode == 0 && s.rayTraced)) { s.mode = 0; setRayTraced(app, true); }
        if (ImGui::MenuItem("Stylized (toon)", nullptr, s.mode == 1)) { s.mode = 1; s.rayTraced = false; }
        if (s.mode == 0 && s.rayTraced) {
            // the denoiser, right here (its other settings: the Viewport panel > Style & renderer)
            ImGui::Separator();
            ImGui::TextDisabled("Denoiser");
            Renderer& r = app.renderer;
            const char* dns[] = { "Off", "GPU (fast)", "CPU (high detail)" };
            for (int d = 0; d < 3; d++) if (ImGui::MenuItem(dns[d], nullptr, r.rtDenoise == d)) { r.rtDenoise = d; r.rtRedenoise(); }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Look filter");
        for (int i = 0; i < IM_ARRAYSIZE(kFilterNames); i++) if (ImGui::MenuItem(kFilterNames[i], nullptr, s.filter == i)) s.filter = i;
        { bool o = outlinesShown(s); if (ImGui::MenuItem("Outlines", nullptr, &o)) setOutlines(s, o); }
        popStay();
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // Lighting: lighting setups, background, what lights the model
    const char* bgNames[] = { "Dark", "Grey", "White", "Navy", "Custom", "Studio" };
    std::string lightLabel = std::string(kPresetNames[std::clamp(g_lastPreset, 0, kPresetCount - 1)]) + " / " + ((s.hdri && s.hdriBackground) ? "HDRI" : bgNames[std::clamp(s.bgPreset, 0, 5)]);
    if (toolDropdown(lightLabel.c_str(), "##tbBg", "Lighting setup and background (B cycles backgrounds)")) {
        ImGui::TextDisabled("Lighting setup");
        for (int i = 0; i < kPresetCount; i++) {
            if (ImGui::MenuItem(kPresetNames[i], nullptr, g_lastPreset == i)) applyPreset(app, i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPresetTips[i]);
        }
        ImGui::Separator();
        stayOpen();
        ImGui::MenuItem("Sky lights the model", nullptr, &s.skyLighting);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The studio sky / floor colours add soft light.\nOff: only your lights (and an HDRI) light the model.");
        if (s.hdri) ImGui::MenuItem("HDRI as background", nullptr, &s.hdriBackground);
        if (ImGui::MenuItem("Lights follow camera", nullptr, s.lightsFollowCamera)) { s.lightsFollowCamera = !s.lightsFollowCamera; if (s.lightsFollowCamera) s.lightsFollowModel = false; }
        if (ImGui::MenuItem("Lights follow model", nullptr, s.lightsFollowModel)) { s.lightsFollowModel = !s.lightsFollowModel; if (s.lightsFollowModel) s.lightsFollowCamera = false; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The lights turn with the character (turntable / its rotation), keeping the setup.\nOff: lights stay fixed in the world.");
        ImGui::Separator();
        ImGui::TextDisabled("Background");
        const char* names[] = { "Dark", "Light grey", "Off-white", "Navy (reel)", "", "Studio (backdrop)" };
        for (int i : { 5, 0, 2, 3 }) {
            if (ImGui::MenuItem(names[i], nullptr, s.bgPreset == i && !(s.hdri && s.hdriBackground))) { setBackground(s, i); s.hdriBackground = false; }
            if (i == 5 && ImGui::IsItemHovered()) ImGui::SetTooltip("A seamless paper backdrop that curves up behind the character, and a mirror ball,\nin a dark room - like a photo studio. The backdrop catches the real shadows.");
        }
        if (s.bgPreset == 5) { bool mb = mirrorBallShown(app); if (ImGui::MenuItem("Mirror ball", nullptr, &mb)) setMirrorBall(app, mb); }
        ImGui::Separator();
        if (ImGui::MenuItem("Viewmodel set (FPS camera + cubes)")) addViewmodelSet(app, false);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Adds a locked first-person camera at eye height and the reference cubes to this scene\n(New from preset > Viewmodel makes a fresh stage with a rigged placeholder pistol too).");
        bool floor = s.floorStyle == 1;
        if (s.bgPreset != 5 && ImGui::MenuItem("Floor", nullptr, &floor)) s.floorStyle = floor ? 1 : 0;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Endless floor that melts into the background.\nOff = invisible floor that only catches the shadow.");
        popStay();
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Atmosphere", &s.atmosphere, 0.0f, 1.0f);
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Light pool", &s.floorPool, 0.0f, 1.0f);
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // Show: helpers
    if (toolDropdown("Show", "##tbShow", "Viewport helpers")) {
        stayOpen();
        ImGui::MenuItem("Helper grid", "G", &s.grid);
        bool wire = s.wireframe > 0;
        if (ImGui::MenuItem("Wireframe", "4", &wire)) s.wireframe = wire ? 1 : 0;
        if (ImGui::MenuItem("Wireframe through meshes", nullptr, &s.wireXray) && s.wireXray && s.wireframe == 0) s.wireframe = 1;
        if (!g_rig.controls.empty() && ImGui::MenuItem("Rig controls", nullptr, &g_rig.show) && !g_rig.show) { g_rig.sel = -1; g_rigMulti.clear(); }
        if (!g_rig.controls.empty()) ImGui::MenuItem("Click picks meshes too (rig)", nullptr, &g_rigPickMeshes);
        ImGui::MenuItem("Joints", "J", &s.showJoints);
        ImGui::MenuItem("Joints X-ray", nullptr, &s.jointsXRay);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        ImGui::SliderFloat("Joint size", &s.jointSize, 0.05f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic);
        ImGui::MenuItem("Icons (lights, cameras, colliders)", "I", &app.showIcons);
        ImGui::MenuItem("Physics colliders", nullptr, &app.physics.settings.showColliders);
        ImGui::MenuItem("Render frame", nullptr, &app.matchRenderAspect);
        popStay();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    // viewport settings: a button like the dropdowns beside it, with a gear drawn at its exact centre
    if (toolButton("    ##vpsettings", false, "Viewport settings")) openStagePage(app, 2);
    {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        drawGear(ImGui::GetWindowDrawList(), c, (b.y - a.y) * 0.30f, IM_COL32(215, 215, 215, 255));
    }
    ImGui::EndGroup();
    ImGui::PopStyleVar(3);
}

// Orientation widget (top-right): X red, Y green, Z blue. Click an axis ball to look along it.
static bool navGizmo(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float R = 34.0f * dpi, ball = 9.0f * dpi;
    ImVec2 c(origin.x + app.viewportW - R - 18 * dpi, origin.y + R + 18 * dpi);
    ImGuiIO& io = ImGui::GetIO();
    float mdx = io.MousePos.x - c.x, mdy = io.MousePos.y - c.y;
    bool hover = mdx * mdx + mdy * mdy < (R + ball) * (R + ball) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    dl->AddCircleFilled(c, R + ball * 0.6f, hover ? IM_COL32(255, 255, 255, 30) : IM_COL32(0, 0, 0, 40));

    struct Ax { Vec3 dir; ImU32 col; const char* label; float yaw, pitch; ImVec2 p; float z; };
    float curYaw = app.orbit.yaw;
    Ax axes[6] = {
        { Vec3(1, 0, 0),  IM_COL32(230, 70, 70, 255),  "X", 90, 0, {}, 0 },
        { Vec3(-1, 0, 0), IM_COL32(150, 60, 60, 255),  nullptr, -90, 0, {}, 0 },
        { Vec3(0, 1, 0),  IM_COL32(110, 200, 80, 255), "Y", curYaw, 90, {}, 0 },
        { Vec3(0, -1, 0), IM_COL32(80, 130, 60, 255),  nullptr, curYaw, -90, {}, 0 },
        { Vec3(0, 0, 1),  IM_COL32(80, 130, 240, 255), "Z", 0, 0, {}, 0 },
        { Vec3(0, 0, -1), IM_COL32(60, 85, 150, 255),  nullptr, 180, 0, {}, 0 },
    };
    const Mat4& v = cam.view;
    for (Ax& a : axes) {
        float vx = v.m[0][0] * a.dir.x + v.m[0][1] * a.dir.y + v.m[0][2] * a.dir.z;
        float vy = v.m[1][0] * a.dir.x + v.m[1][1] * a.dir.y + v.m[1][2] * a.dir.z;
        a.z = v.m[2][0] * a.dir.x + v.m[2][1] * a.dir.y + v.m[2][2] * a.dir.z;
        a.p = ImVec2(c.x + vx * R * 0.82f, c.y - vy * R * 0.82f);
    }
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    std::sort(order, order + 6, [&](int a, int b) { return axes[a].z < axes[b].z; });
    int hot = -1;
    for (int k = 5; k >= 0 && hover; k--) {
        const Ax& a = axes[order[k]];
        float dx = io.MousePos.x - a.p.x, dy = io.MousePos.y - a.p.y;
        if (dx * dx + dy * dy < (ball + 3) * (ball + 3)) { hot = order[k]; break; }
    }
    for (int k = 0; k < 6; k++) {
        const Ax& a = axes[order[k]];
        bool pos = a.label != nullptr;
        if (pos) dl->AddLine(c, a.p, a.col, 2.0f * dpi);
        float r = pos ? ball : ball * 0.75f;
        dl->AddCircleFilled(a.p, r, a.col);
        if (order[k] == hot) dl->AddCircle(a.p, r + 1.5f, IM_COL32(255, 255, 255, 255), 0, 1.5f);
        if (pos) {
            ImVec2 ts = ImGui::CalcTextSize(a.label);
            dl->AddText(ImVec2(a.p.x - ts.x * 0.5f, a.p.y - ts.y * 0.5f), IM_COL32(20, 20, 20, 255), a.label);
        }
    }
    if (hot >= 0 && ImGui::IsWindowHovered()) {
        static const char* names[6] = { "Right view (+X)", "Left view (-X)", "Top view (+Y)", "Bottom view (-Y)", "Front view (+Z)", "Back view (-Z)" };
        ImGui::SetTooltip("%s - orthographic\nOrbit to go back to perspective", names[hot]);
    }
    if (allowClick && hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        app.activeCamera = -1;
        app.animFromYaw = app.orbit.yaw; app.animFromPitch = app.orbit.pitch;
        app.animToYaw = axes[hot].yaw; app.animToPitch = axes[hot].pitch;
        app.animT = 0; app.camAnim = true;
        app.orthoView = true; app.orthoAxis = hot;
        return true;
    }
    return false;
}

static void updateCameraAnim(App& app) {
    if (!app.camAnim) return;
    app.animT += ImGui::GetIO().DeltaTime / 0.25f;
    float t = std::min(app.animT, 1.0f);
    t = t * t * (3 - 2 * t);
    float dy = std::fmod(app.animToYaw - app.animFromYaw + 540.0f, 360.0f) - 180.0f;
    app.orbit.yaw = app.animFromYaw + dy * t;
    app.orbit.pitch = app.animFromPitch + (app.animToPitch - app.animFromPitch) * t;
    if (app.animT >= 1.0f) app.camAnim = false;
}

// An empty stage: where to start, quietly in the middle of the viewport
static void emptyStage(App& app, ImVec2 origin) {
    for (const Mesh& m : app.scene.meshes) if (!m.deleted) return;
    for (const Joint& j : app.scene.joints) if (j.owner >= 0) return;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const char* title = "Empty stage";
    const char* hint = "Drop an FBX or OBJ here";
    const float bw = 120 * dpi, gap = 8 * dpi, rowW = bw * 3 + gap * 2;
    const float cx = origin.x + app.viewportW * 0.5f, cy = origin.y + app.viewportH * 0.46f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImVec2 ts = ImGui::CalcTextSize(title);
    dl->AddText(ImVec2(cx - ts.x * 0.5f, cy - ts.y - 30 * dpi), IM_COL32(200, 200, 200, 200), title);
    if (g_fontBold) ImGui::PopFont();
    ImVec2 hs = ImGui::CalcTextSize(hint);
    dl->AddText(ImVec2(cx - hs.x * 0.5f, cy - hs.y - 10 * dpi), IM_COL32(150, 150, 150, 170), hint);
    ImGui::SetCursorScreenPos(ImVec2(cx - rowW * 0.5f, cy + 4 * dpi));
    // a child window of its own, so the buttons take the clicks (not the viewport under them)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##emptystage", ImVec2(rowW, ImGui::GetFrameHeight() + 2 * dpi), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    if (ImGui::Button("Import...", ImVec2(bw, 0))) importDialog(app);
    ImGui::SameLine(0, gap);
    if (ImGui::Button("Open stage...", ImVec2(bw, 0))) guardUnsaved(app, [&app] { openSceneDialog(app); });
    ImGui::SameLine(0, gap);
    if (ImGui::Button("Presets", ImVec2(bw, 0))) ImGui::OpenPopup("##emptypresets");
    if (ImGui::BeginPopup("##emptypresets")) {
        for (int i = 0; i < kStagePresetCount; i++) if (ImGui::MenuItem(kStagePresetNames[i])) newFromPreset(app, i);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// A mesh that cloth / hair collide with by its real surface (Physics > Colliders > Meshes)
bool isMeshCollider(const App& app, int mi) { return mi >= 0 && mi < (int)app.physics.meshColliders.size() && app.physics.meshColliders[mi]; }

void setMeshCollider(App& app, int mi, bool on) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    if (app.physics.meshColliders.size() < app.scene.meshes.size()) app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    app.physics.meshColliders[mi] = on ? 1 : 0;
    showToast(app, on ? "Cloth and hair now collide with " + app.scene.meshes[mi].name : app.scene.meshes[mi].name + " is no longer a cloth collider");
}

// Right-click in the viewport: what you can do with the thing under the mouse
static void viewportContextMenu(App& app) {
    if (!ImGui::BeginPopup("##vpctx")) return;
    Scene& sc = app.scene;
    switch (app.selKind) {
    case App::SelMesh: {
        if (app.selIndex < 0 || app.selIndex >= (int)sc.meshes.size()) break;
        Mesh& m = sc.meshes[app.selIndex];
        ImGui::TextDisabled("%s", m.name.c_str());
        modelingMenuItems(app);
        ImGui::Separator();
        if (ImGui::MenuItem("Frame", "F")) frameSelected(app);
        if (ImGui::MenuItem("Hide")) m.visible = false;
        if (ImGui::MenuItem(m.locked ? "Unlock" : "Lock (can't be clicked)")) m.locked = !m.locked;
        if (ImGui::BeginMenu("Smooth preview")) {
            if (ImGui::MenuItem("Off", "1", m.subdivLevel == 0)) setSmoothPreview(app, 0);
            if (ImGui::MenuItem("Smooth", "2", m.subdivLevel == 1)) setSmoothPreview(app, 1);
            if (ImGui::MenuItem("Smoother", "3", m.subdivLevel >= 2)) setSmoothPreview(app, 2);
            ImGui::EndMenu();
        }
        if (!m.parts.empty() && ImGui::MenuItem("Edit its material")) { app.showMaterials = true; app.selMaterial = m.parts[0].material; }
        ImGui::Separator();
        bool isCloth = app.selIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[app.selIndex].enabled;
        if (!isCloth && ImGui::MenuItem("Convert to cloth")) makeMeshCloth(app, app.selIndex);
        { bool mc = isMeshCollider(app, app.selIndex); if (!isCloth && ImGui::MenuItem("Cloth collider (this mesh's surface)", nullptr, mc)) setMeshCollider(app, app.selIndex, !mc); }
        if (ImGui::BeginMenu("Type")) {
            for (int r = 0; r < 5; r++) if (ImGui::MenuItem(kRoleNames[r], nullptr, app.scene.meshes[app.selIndex].role == r)) setMeshRole(app, app.selIndex, r);
            ImGui::EndMenu();
        }
        if (isCloth && ImGui::MenuItem("Stop simulating as cloth")) { app.physics.clothMeshes[app.selIndex].enabled = false; app.physics.markDirty(); }
        if (m.skinned && ImGui::MenuItem("Paint cloth weights")) startPaint(app, app.selIndex);
        if (ImGui::MenuItem("Paint smear mask")) startPaint(app, app.selIndex, 1);
        if (m.skinned && ImGui::MenuItem("Paint skin weights")) startPaint(app, app.selIndex, 2);
        if (!m.skinned && !sc.joints.empty() && ImGui::MenuItem("Bind skin (to the skeleton)")) { app.showRigging = true; bindSkin(app, app.selIndex); }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    }
    case App::SelLight: {
        if (app.selIndex < 0 || app.selIndex >= app.settings.lightCount) break;
        ExtraLight& l = app.settings.lights[app.selIndex];
        ImGui::TextDisabled("%s", l.name);
        if (ImGui::BeginMenu("Type")) {
            const char* names[] = { "Sun (directional)", "Spot", "Point", "Area (soft panel)" };
            const int order[] = { LightOmni, LightSpot, LightDirectional, LightArea };
            for (int t : order) if (ImGui::MenuItem(names[t], nullptr, l.type == t)) { l.type = t; if (t == LightArea && l.radius < 0.1f) l.radius = 0.5f; }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(l.enabled ? "Turn off" : "Turn on")) l.enabled = !l.enabled;
        if (ImGui::MenuItem("Aim at the model")) aimLight(app, l);
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    }
    case App::SelExtra:
        if (app.selIndex < 0 || app.selIndex >= (int)sc.extras.size()) break;
        ImGui::TextDisabled("%s", sc.extras[app.selIndex].name.c_str());
        if (ImGui::MenuItem("Import animation onto it...")) importAnimationForDialog(app, app.selIndex);
        if (ImGui::MenuItem("Remove from the scene", "Del")) deleteSelected(app);
        break;
    case App::SelCollider:
        ImGui::TextDisabled("Collider");
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    default:
        if (ImGui::BeginMenu("Add")) { addMenuItems(app); ImGui::EndMenu(); }
        if (ImGui::MenuItem("Frame everything", "F")) frameCamera(app);
        if (ImGui::MenuItem("Show everything")) for (Mesh& m : sc.meshes) if (!m.deleted) m.visible = true;
        break;
    }
    ImGui::EndPopup();
}

void viewportWindow(App& app) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(IL(IC_VIEW, "Viewport###viewport"), nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 size = avail;
    if (app.matchRenderAspect) {
        float aspect = (float)app.exportW / app.exportH;
        if (avail.x / std::max(1.0f, avail.y) > aspect) size.x = avail.y * aspect; else size.y = avail.x / aspect;
        origin.x += (avail.x - size.x) * 0.5f;
        origin.y += (avail.y - size.y) * 0.5f;
    }
    app.viewportW = std::max(16, (int)size.x);
    app.viewportH = std::max(16, (int)size.y);
    app.renderer.ensureTarget(app.viewportRT, app.viewportW, app.viewportH, app.settings.msaa);
    updateCameraAnim(app);

    // ImGuizmo only grabs the mouse when no ImGui item is hovered. So while the mouse is over the
    // gizmo, the viewport's click-catcher steps aside (a plain Dummy) and the gizmo gets the click.
    static bool cameraDrag = false;
    static ImVec2 pressPos;
    ImVec2 vpMax(origin.x + app.viewportW, origin.y + app.viewportH);
    ImGui::SetCursorScreenPos(origin);
    bool hovered, active;
    if (app.gizmoHot) {
        ImGui::Dummy(ImVec2((float)app.viewportW, (float)app.viewportH));
        hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, vpMax);
        active = false;
    } else {
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##viewport", ImVec2((float)app.viewportW, (float)app.viewportH),
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        hovered = ImGui::IsItemHovered();
        active = ImGui::IsItemActive();
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_MAT")) {
                const int mat = *(const int*)pl->Data;
                CameraView pc = buildCamera(app, (float)app.viewportW / app.viewportH);
                ImVec2 mp = ImGui::GetIO().MousePos;
                float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
                int inst = -1, mesh = -1;
                pick(app, pc, nx, ny, inst, mesh);
                if (mesh >= 0 && mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, mesh, mat, ImGui::GetIO().KeyShift ? -1 : (int)g_pickIndex);
            }
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_PRESET")) {
                const int preset = *(const int*)pl->Data;
                CameraView pc = buildCamera(app, (float)app.viewportW / app.viewportH);
                ImVec2 mp = ImGui::GetIO().MousePos;
                float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
                int inst = -1, mesh = -1;
                pick(app, pc, nx, ny, inst, mesh);
                if (mesh >= 0) dropPreset(app, mesh, preset, ImGui::GetIO().KeyShift ? -1 : (int)g_pickIndex);
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (app.viewportRT.colorSRV)
        dl->AddImage((ImTextureID)(intptr_t)app.viewportRT.colorSRV, origin, vpMax, ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, 255));

    // Gizmo on the selected object
    CameraView cam = buildCamera(app, (float)app.viewportW / app.viewportH);
    Mat4* xform = nullptr;
    Mat4 anchor;
    ImGuizmo::SetDrawlist(dl);
    ImGuizmo::SetRect(origin.x, origin.y, (float)app.viewportW, (float)app.viewportH);
    ImGuizmo::SetOrthographic(cam.ortho);
    bool hasGizmo = app.gizmoOp != 3 && !app.paint.active && !modelingActive() && g_rig.sel < 0 && !rbGuideSelected() && g_selSocket < 0 && selectionMatrices(app, xform, anchor);
    // A gizmo sitting on (or behind) the view - e.g. a camera made from this view - would cover the whole
    // viewport and swallow every click, so the selection could never be cleared. No gizmo then.
    if (hasGizmo && !cam.ortho) {
        Vec3 vp = cam.view.transformPoint((*xform * anchor).translation());
        if (vp.z > -0.05f * std::max(0.1f, sceneRadius(app))) hasGizmo = false;
    }
    ImGuiIO& gio = ImGui::GetIO();
    const bool typing = gio.WantTextInput;
    // Maya: Insert toggles pivot editing (holding D still works while held)
    if (!typing && ImGui::IsKeyPressed(ImGuiKey_Insert, false)) app.pivotMode = !app.pivotMode;
    const bool pivotEdit = (app.pivotMode || (!typing && ImGui::IsKeyDown(ImGuiKey_D) && !ImGui::GetIO().KeyCtrl)) &&
                           (app.selKind == App::SelMesh || app.selKind == App::SelCharacter || app.selKind == App::SelSnapshot ||
                            app.selKind == App::SelExtra || app.selKind == App::SelGroup);
    const bool snapG = app.snapGrid || (!typing && ImGui::IsKeyDown(ImGuiKey_X));
    const bool snapV = app.snapVertex || (!typing && ImGui::IsKeyDown(ImGuiKey_V));
    ImGuizmo::SetGizmoSizeClipSpace(app.gizmoSize);
    if (hasGizmo) {
        float view[16], proj[16], m[16];
        toGL(cam.view, view);
        toGL(cam.proj, proj);
        toGL(*xform * anchor, m);
        int opIdx = pivotEdit ? 0 : app.gizmoOp;   // lights move, rotate (aim) and scale (size) like anything else
        ImGuizmo::OPERATION op = opIdx == 0 ? ImGuizmo::TRANSLATE : opIdx == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        ImGuizmo::MODE mode = (app.gizmoLocal || opIdx == 2) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
        float snap[3] = { app.snapStep, app.snapStep, app.snapStep };
        if (opIdx == 1) snap[0] = snap[1] = snap[2] = app.rotSnap;
        if (opIdx == 2) snap[0] = snap[1] = snap[2] = 0.1f;
        const bool freeOK = opIdx == 1 && !pivotEdit && app.selKind != App::SelLight && app.selKind != App::SelStudioLight;
        const bool core = freeOK && hovered && !ImGuizmo::IsUsing() && freeRotateCore(app, cam, origin, fromGL(m));
        if (core) ImGuizmo::Enable(false);
        bool changed = ImGuizmo::Manipulate(view, proj, op, mode, m, nullptr, snapG ? snap : nullptr);
        if (core) ImGuizmo::Enable(true);
        // free rotate (trackball) inside the rings, like Maya
        if (!changed && freeOK) {
            Mat4 w = fromGL(m);
            if (freeRotate(app, dl, cam, origin, w, 1, hovered, !core && (ImGuizmo::IsUsing() || ImGuizmo::IsOver()), g_freeRotBusy)) { toGL(w, m); changed = true; }
        } else g_freeRotBusy = false;
        if (changed) {
            Mat4 nm = fromGL(m);
            if (opIdx == 0 && snapG && app.snapAbsolute)
                for (int k = 0; k < 3; k++) nm.m[k][3] = std::round(nm.m[k][3] / app.snapStep) * app.snapStep;
            if (opIdx == 0 && snapV) {
                int exInst = -2, exMesh = -1;
                if (app.selKind == App::SelMesh) { exInst = 0; exMesh = app.selIndex; }
                else if (app.selKind == App::SelCharacter) exInst = 0;
                else if (app.selKind == App::SelSnapshot) exInst = 1 + app.selIndex;
                Vec3 v;
                if (nearestVertex(app, cam, origin, gio.MousePos, exInst, exMesh, v)) { nm.m[0][3] = v.x; nm.m[1][3] = v.y; nm.m[2][3] = v.z; }
            }
            if (pivotEdit) {
                Vec3 local = inverse(*xform).transformPoint(nm.translation());
                Vec3 old = anchor.translation();
                if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].pivotOffset += local - old;
                else if (app.selKind == App::SelCharacter) app.turntablePivot = local;
                else if (app.selKind == App::SelSnapshot) app.snapshots[app.selIndex].center = local;
                else if (app.selKind == App::SelExtra) { auto& e = app.scene.extras[app.selIndex]; e.pivot = local; e.pivotSet = true; }
                else if (app.selKind == App::SelGroup) app.groups[app.selIndex].pivotOffset += nm.translation() - xform->transformPoint(old);
            } else {
                Mat4 before = *xform;
                *xform = nm * inverse(anchor);
                if (app.selKind == App::SelGroup) applyGroupDelta(app, *xform * inverse(before));
                else applyMultiDelta(app, *xform * inverse(before));
                if (app.selKind == App::SelLight || app.selKind == App::SelStudioLight) lightFromGizmo(app);
            }
        }
    }
    g_lightDragging = hasGizmo && ImGuizmo::IsUsing() && (app.selKind == App::SelLight || app.selKind == App::SelStudioLight);
    bool gizmoBusy = hasGizmo && (ImGuizmo::IsUsing() || ImGuizmo::IsOver() || g_freeRotBusy);
    app.gizmoHot = (gizmoBusy || g_overlayGizmoBusy) && !cameraDrag && hovered;
    g_overlayGizmoBusy = false;

    ImGuiIO& io = ImGui::GetIO();
    bool navHit = navGizmo(app, dl, origin, cam, hovered && !gizmoBusy);
    navHit |= paintViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= modelViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= guideViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= socketOverlay(app, dl, origin, cam, hovered && !navHit);
    navHit |= curveViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= rigViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= physicsOverlay(app, dl, origin, cam, hovered && !navHit);
    if (!app.job.active) cameraOverlay(app, dl, origin, cam);
    componentOverlay(app, dl, origin, cam);
    navHit |= sceneIcons(app, dl, origin, cam, hovered && !gizmoBusy && !navHit);

    // Ctrl + left drag: grab cloth / hair and pull it
    auto rayAtMouse = [&](Vec3& o, Vec3& d) {
        float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
        float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
        mouseRay(cam, nx, ny, o, d);
    };
    if (!app.grabbing && hovered && !gizmoBusy && !navHit && io.KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        Vec3 o, d;
        rayAtMouse(o, d);
        if (app.physics.beginGrab(o, d, sceneRadius(app) * 0.08f)) app.grabbing = true;
    }
    if (app.grabbing) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) { Vec3 o, d; rayAtMouse(o, d); app.physics.updateGrab(o, d); }
        else { app.physics.endGrab(); app.grabbing = false; }
    }

    // Mouse (Maya + Blender): click = select, drag = box select, Alt+LMB or MMB = orbit,
    //      Alt+MMB or Shift+MMB = pan, RMB / Alt+RMB = dolly, wheel = zoom, Shift+LMB drag = key light,
    //      Shift+click = add to / take out of the selection
    OrbitCamera& o = app.orbit;
    static bool boxSel = false;
    if (hovered && !gizmoBusy && !navHit && !app.grabbing &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        cameraDrag = true;
        pressPos = io.MousePos;
        boxSel = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt && !io.KeyShift;
    }
    auto toScreen = [&](const Vec3& p, ImVec2& out) {
        Mat4 vp = cam.proj * cam.view;
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    const float dragDist2 = (io.MousePos.x - pressPos.x) * (io.MousePos.x - pressPos.x) + (io.MousePos.y - pressPos.y) * (io.MousePos.y - pressPos.y);
    if (cameraDrag && boxSel && ImGui::IsMouseDown(ImGuiMouseButton_Left) && dragDist2 >= 16.0f) {
        ImVec2 a(std::min(pressPos.x, io.MousePos.x), std::min(pressPos.y, io.MousePos.y)), b(std::max(pressPos.x, io.MousePos.x), std::max(pressPos.y, io.MousePos.y));
        dl->AddRectFilled(a, b, IM_COL32(90, 150, 255, 40));
        dl->AddRect(a, b, IM_COL32(120, 170, 255, 200), 0, 0, 1.0f);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (cameraDrag && boxSel && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && dragDist2 >= 16.0f) {
            // Box select: meshes with any vertex inside the box (else lights, colliders, snapshots)
            ImVec2 a(std::min(pressPos.x, io.MousePos.x), std::min(pressPos.y, io.MousePos.y)), b(std::max(pressPos.x, io.MousePos.x), std::max(pressPos.y, io.MousePos.y));
            auto inside = [&](const Vec3& p) { ImVec2 sp; return toScreen(p, sp) && sp.x >= a.x && sp.x <= b.x && sp.y >= a.y && sp.y <= b.y; };
            std::vector<int> hit;
            // rig controls first (Maya: the controls are what an animator boxes): their pivots in the box
            bool tookControls = false;
            if (g_rig.show && !g_rig.controls.empty() && (int)g_ctrlWorld.size() == (int)g_rig.controls.size()) {
                std::vector<char> hid; rigModeHidden(hid);
                std::vector<int> ch;
                for (int i = 0; i < (int)g_rig.controls.size(); i++)
                    if (g_rig.controls[i].visible && !(i < (int)hid.size() && hid[i]) && ctrlTouches(i, inside)) ch.push_back(i);
                if (!ch.empty()) {
                    if (!io.KeyCtrl) g_rigMulti.clear();
                    else if (g_rigMulti.empty() && g_rig.sel >= 0) g_rigMulti.push_back(g_rig.sel);
                    for (int i : ch) if (std::find(g_rigMulti.begin(), g_rigMulti.end(), i) == g_rigMulti.end()) g_rigMulti.push_back(i);
                    g_rig.sel = g_rigMulti.back();
                    app.selKind = App::SelNone; app.selIndex = -1; app.multi.clear();
                    tookControls = true;
                }
            }
            if (!tookControls) {
            int kind = App::GroupMeshes;
            forEachPosedMesh(app, [&](int inst, int mi, const std::vector<Vec3>& pos) {
                if (inst != 0 || app.scene.meshes[mi].locked || app.scene.meshes[mi].deleted) return;
                if (g_workspace == 7 && g_rig.show && !g_rig.controls.empty() && !g_rigPickMeshes && app.scene.meshes[mi].skinned) return;
                if (std::find(hit.begin(), hit.end(), mi) != hit.end()) return;
                size_t step = std::max<size_t>(1, pos.size() / 400);
                for (size_t v = 0; v < pos.size(); v += step) if (inside(pos[v])) { hit.push_back(mi); return; }
            });
            if (hit.empty()) {
                kind = App::GroupLights;
                for (int i = 0; i < app.settings.lightCount; i++) {
                    const ExtraLight& l = app.settings.lights[i];
                    Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
                    if (inside(p)) hit.push_back(i);
                }
            }
            if (hit.empty()) {
                kind = App::GroupColliders;
                for (int i = 0; i < (int)app.colliders.size(); i++)
                    if (app.colliders[i].linkedMesh < 0 && inside(colliderWorld(app, app.colliders[i]).a)) hit.push_back(i);
            }
            if (hit.empty()) {
                kind = App::GroupSnapshots;
                for (int i = 0; i < (int)app.snapshots.size(); i++)
                    if (inside(app.snapshots[i].root.transformPoint(app.snapshots[i].center))) hit.push_back(i);
            }
            static const App::SelKind kindSel[4] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot };
            if (io.KeyCtrl && app.multiKind == kind) {
                for (int h : hit) if (std::find(app.multi.begin(), app.multi.end(), h) == app.multi.end()) app.multi.push_back(h);
                if (!hit.empty()) { int keep = app.selKind == kindSel[kind] ? app.selIndex : hit[0]; selectItem(app, kindSel[kind], keep); }
            } else if (hit.empty()) {
                if (!io.KeyCtrl) { selectItem(app, App::SelNone, -1); app.multi.clear(); }
            } else {
                selectItem(app, kindSel[kind], hit[0]);
                app.multi = hit; app.multiKind = kind;
            }
            }
        } else if (cameraDrag && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !io.KeyAlt && !io.KeyCtrl && dragDist2 < 16.0f) {
            // A click that didn't drag = pick (colliders first if they're closer)
            float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
            float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
            int inst, mesh;
            pick(app, cam, nx, ny, inst, mesh);
            float meshT = g_pickDistance;
            Vec3 ro, rd;
            mouseRay(cam, nx, ny, ro, rd);
            int col = -1;
            float colT = 1e30f;
            for (int i = 0; i < (int)app.colliders.size(); i++) {
                if (!app.colliders[i].enabled || app.colliders[i].linkedMesh >= 0) continue;
                float t;
                if (rayCapsule(ro, rd, colliderWorld(app, app.colliders[i]), t) && t < colT) { colT = t; col = i; }
            }
            if (g_pickFocus) {
                // Camera > Depth of field > pick: focus where the click lands (the selection stays)
                if (mesh >= 0 && meshT < 1e29f) {
                    app.settings.focusDistance = std::max(0.02f, meshT);
                    app.settings.dof = true;
                    char b[64]; snprintf(b, sizeof(b), "Focus: %.2f m", app.settings.focusDistance);
                    showToast(app, b);
                }
                g_pickFocus = false;
            } else if (io.KeyShift && inst == 0 && mesh >= 0 && mesh < (int)app.scene.meshes.size()) {
                // Shift+click (Maya): add the mesh to the selection, or take it out if it's already in
                if (app.multiKind != App::GroupMeshes || app.multi.empty()) {
                    app.multi.clear();
                    if (app.selKind == App::SelMesh && app.selIndex >= 0) app.multi.push_back(app.selIndex);
                    app.multiKind = App::GroupMeshes;
                }
                auto it = std::find(app.multi.begin(), app.multi.end(), mesh);
                if (it != app.multi.end()) {
                    app.multi.erase(it);
                    if (app.multi.empty()) selectItem(app, App::SelNone, -1);
                    else if (app.selIndex == mesh || app.selKind != App::SelMesh) selectItem(app, App::SelMesh, app.multi.back());
                } else { app.multi.push_back(mesh); selectItem(app, App::SelMesh, mesh); }
            } else if (io.KeyShift) {
                // Shift+click on nothing keeps the selection
            } else {
            app.multi.clear();
            if (col >= 0 && colT < meshT) selectItem(app, App::SelCollider, col);
            // animating a rig (Rig workspace, controls showing): a click on the body doesn't take the selection
            // away from the controls - it just lets go of them (Maya's selection mask). Pick meshes in the Scene panel.
            else if (inst == 0 && g_workspace == 7 && g_rig.show && !g_rig.controls.empty() && !g_rigPickMeshes && mesh >= 0 && mesh < (int)app.scene.meshes.size() && app.scene.meshes[mesh].skinned)
                { g_rig.sel = -1; g_rigMulti.clear(); }
            else if (inst == 0) selectItem(app, App::SelMesh, mesh);
            else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
            else selectItem(app, App::SelNone, -1);
            }
        } else if (false) {
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            int light = -1; float best = 18.0f * dpi;
            for (int i = 0; i < app.settings.lightCount; i++) {
                const ExtraLight& l = app.settings.lights[i];
                Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
                ImVec2 sp;
                if (toScreen(p, sp)) { float d = std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y); if (d < best) { best = d; light = i; } }
            }
            if (light >= 0) selectItem(app, App::SelLight, light);
            else {
                float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
                float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
                int inst, mesh;
                pick(app, cam, nx, ny, inst, mesh);
                if (inst == 0 && mesh >= 0) {
                    const int owner = app.scene.meshes[mesh].owner;
                    if (!inMulti(app, App::GroupMeshes, mesh)) { app.multi.clear(); selectItem(app, App::SelMesh, mesh); }
                    (void)owner;
                } else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
                else { app.multi.clear(); selectItem(app, App::SelNone, -1); }
            }
            ImGui::OpenPopup("##vpctx");
        }
        cameraDrag = false;
        boxSel = false;
    }
    // Right mouse (Maya): press and hold = marking menu for what's under the mouse; a quick click = the full menu
    if (hovered && !gizmoBusy && !navHit && !app.grabbing && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        const float dpi = ImGui::GetStyle().FontScaleDpi;
        int light = -1; float best = 18.0f * dpi;
        for (int i = 0; i < app.settings.lightCount; i++) {
            const ExtraLight& l = app.settings.lights[i];
            Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
            ImVec2 sp;
            if (toScreen(p, sp)) { float d = std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y); if (d < best) { best = d; light = i; } }
        }
        if (light >= 0) selectItem(app, App::SelLight, light);
        else if (!(modelingActive() && app.selKind == App::SelMesh)) {
            float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
            float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
            int inst, mesh;
            pick(app, cam, nx, ny, inst, mesh);
            if (inst == 0 && mesh >= 0) { if (!inMulti(app, App::GroupMeshes, mesh)) { app.multi.clear(); selectItem(app, App::SelMesh, mesh); } }
            else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
            // empty space: keep the selection (its menu still applies, like Maya)
        }
        markingMenuPress(app, io.MousePos);
    }
    markingMenu(app);
    viewportContextMenu(app);
    // Shift+A: the Add menu at the mouse (Blender)
    if (hovered && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false) && !io.WantTextInput) ImGui::OpenPopup("##shiftA");
    if (ImGui::BeginPopup("##shiftA")) {
        ImGui::TextDisabled("Add");
        ImGui::Separator();
        addMenuItems(app);
        ImGui::EndPopup();
    }
    // a locked camera says so when you try to move it (instead of just not moving)
    {
        static bool told = false;
        const bool tryNav = cameraDrag && !boxSel && active && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) && (io.KeyAlt || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right));
        if (app.cameraLocked && (tryNav || (hovered && io.MouseWheel != 0))) {
            if (!told) showToast(app, "The camera is locked - click the lock on its row in the Scene list (Cameras) to move it again");
            told = true;
        }
        if (!cameraDrag && io.MouseWheel == 0) told = false;
    }
    if (cameraDrag && !boxSel && active && !app.cameraLocked && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        const bool lmb = ImGui::IsMouseDown(ImGuiMouseButton_Left), mmb = ImGui::IsMouseDown(ImGuiMouseButton_Middle), rmb = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        if (lmb && io.KeyShift && !io.KeyAlt) {
            // the key light (once a setup's lights are scene lights: the first directional one)
            int keyL = -1;
            if (app.settings.key.removed) for (int k = 0; k < app.settings.lightCount; k++) if (app.settings.lights[k].type == LightDirectional) { keyL = k; break; }
            if (keyL >= 0) {
                ExtraLight& kl = app.settings.lights[keyL];
                kl.yaw += io.MouseDelta.x * 0.4f;
                if (kl.yaw > 180) kl.yaw -= 360;
                if (kl.yaw < -180) kl.yaw += 360;
            } else {
            app.settings.key.yaw += io.MouseDelta.x * 0.4f;
            if (app.settings.key.yaw > 180) app.settings.key.yaw -= 360;
            if (app.settings.key.yaw < -180) app.settings.key.yaw += 360;
            }
        } else {
            if (app.activeCamera >= 0) app.activeCamera = -1;
            app.camAnim = false;
            const bool orbit = (lmb && io.KeyAlt) || (mmb && !io.KeyAlt && !io.KeyShift);
            const bool pan = mmb && (io.KeyAlt || io.KeyShift);
            if (orbit) {
                if (app.orthoAxis >= 0) { app.orthoView = false; app.orthoAxis = -1; }
                o.yaw -= io.MouseDelta.x * 0.3f * app.orbitSpeed;
                o.pitch = std::clamp(o.pitch + io.MouseDelta.y * 0.3f * app.orbitSpeed, -89.0f, 89.0f);
            } else if (pan) {
                float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
                Vec3 fwd(-std::cos(pitch) * std::sin(yaw), -std::sin(pitch), -std::cos(pitch) * std::cos(yaw));
                Vec3 right(std::cos(yaw), 0, -std::sin(yaw));
                Vec3 up = cross(right, fwd);
                float k = o.distance * 2.0f * std::tan(fovFromFocal(o.focalLength) * 0.5f) / app.viewportH;
                o.target += right * (-io.MouseDelta.x * k) + up * (io.MouseDelta.y * k);
            } else if (rmb && io.KeyAlt) {
                o.distance *= std::exp(-(io.MouseDelta.x + io.MouseDelta.y) * 0.005f * app.zoomSpeed);
            }
        }
    }
    if (hovered && io.MouseWheel != 0 && !app.cameraLocked) {
        if (app.activeCamera >= 0) app.activeCamera = -1;
        o.distance *= std::pow(0.88f, io.MouseWheel * app.zoomSpeed);
    }
    o.distance = std::max(o.distance, 1e-4f);

    // Overlays
    viewportToolbar(app, origin);
    paintPanel(app, origin);
    {
        std::string status;
        if (app.grabbing) status = "Pulling cloth / hair - release to let go";
        else if (pivotEdit && hasGizmo) status = "Editing the pivot (D)";
        else if (app.settings.rayTraced && app.settings.mode == 0) {
            char buf[160];
            if (!app.renderer.rtError().empty()) snprintf(buf, sizeof(buf), "Ray tracing unavailable");
            else if (app.renderer.rtPreparing()) {
                snprintf(buf, sizeof(buf), "Preparing the ray tracer...");
                // say it where you're looking, not only in the corner: until it's ready the view is the real-time one
                const char* msg = "Preparing the ray tracer - showing real time until it's ready";
                const float t = (float)ImGui::GetTime();
                const char* dots[4] = { "", ".", "..", "..." };
                std::string m2 = std::string(msg) + dots[(int)(t * 2.5f) % 4];
                ImVec2 ts = ImGui::CalcTextSize(msg);
                ImVec2 c(origin.x + app.viewportW * 0.5f, origin.y + 46 * ImGui::GetStyle().FontScaleDpi);
                dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 14, c.y - 8), ImVec2(c.x + ts.x * 0.5f + 26, c.y + ts.y + 8), IM_COL32(20, 20, 24, 215), 6);
                dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y), IM_COL32(255, 210, 120, 255), m2.c_str());
            }
            else snprintf(buf, sizeof(buf), "Ray traced  %d / %d samples%s", app.renderer.rtSampleCount(), app.settings.rtMaxSamples,
                          app.renderer.rtSampleCount() >= app.settings.rtMaxSamples ? "  (done)" : "");
            status = buf;
        }
        if (app.orthoView && app.activeCamera < 0) {
            static const char* names[6] = { "Right", "Left", "Top", "Bottom", "Front", "Back" };
            std::string v = app.orthoAxis >= 0 ? std::string(names[app.orthoAxis]) + " (orthographic)" : "Orthographic";
            status = status.empty() ? v : v + "   " + status;
        }
        if (snapG && !typing) status += status.empty() ? "Grid snap" : "   Grid snap";
        if (snapV && !typing) status += status.empty() ? "Vertex snap" : "   Vertex snap";
        if (!status.empty()) {
            ImVec2 p(origin.x + 12, vpMax.y - ImGui::GetFontSize() - 12);
            ImVec2 ts = ImGui::CalcTextSize(status.c_str());
            dl->AddRectFilled(ImVec2(p.x - 6, p.y - 3), ImVec2(p.x + ts.x + 6, p.y + ts.y + 3), IM_COL32(0, 0, 0, 120), 4);
            dl->AddText(p, IM_COL32(255, 210, 120, 235), status.c_str());
        }
    }
    // a render in progress: its progress and a Cancel (Esc) where you're looking - the render's camera is locked,
    // so the view can move freely meanwhile
    if (app.job.active) {
        ExportJob& j = app.job;
        char b[160];
        if (j.rtTarget > 0 && j.total() == 1) snprintf(b, sizeof(b), "Rendering  %d / %d samples", j.rtDone, j.rtTarget);
        else if (j.rtTarget > 0) snprintf(b, sizeof(b), "Rendering  frame %d / %d  (%d / %d samples)", j.index + 1, j.total(), j.rtDone, j.rtTarget);
        else snprintf(b, sizeof(b), "Rendering  frame %d / %d", std::min(j.index + 1, j.total()), j.total());
        const float dpi = ImGui::GetStyle().FontScaleDpi;
        ImVec2 ts = ImGui::CalcTextSize(b);
        const float bw = ImGui::CalcTextSize("Cancel (Esc)").x + 16 * dpi;
        const float w = ts.x + bw + 30 * dpi, hgt = ts.y + 14 * dpi;
        ImVec2 p0(origin.x + app.viewportW * 0.5f - w * 0.5f, origin.y + 12 * dpi);
        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + hgt), IM_COL32(20, 20, 24, 225), 6);
        dl->AddText(ImVec2(p0.x + 10 * dpi, p0.y + 7 * dpi), IM_COL32(255, 210, 120, 255), b);
        ImGui::SetCursorScreenPos(ImVec2(p0.x + w - bw - 6 * dpi, p0.y + 3 * dpi));
        if (ImGui::Button("Cancel (Esc)##rendercancel", ImVec2(bw, hgt - 6 * dpi)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            j.active = false;
            showToast(app, "Render cancelled");
        }
    }
    (void)&emptyStage;   // the splash screen (MainWindow) took over from the empty-stage card
    // lights moving with the camera / model: say so where you're looking, with the way to stop it
    {
        const RenderSettings& rs = app.settings;
        bool own = rs.key.follow || rs.fill.follow || rs.rim.follow;
        for (int i = 0; i < rs.lightCount; i++) own |= rs.lights[i].follow;
        const char* what = rs.lightsFollowCamera ? "Lights move with the camera" : rs.lightsFollowModel ? "Lights move with the model" : own ? "Some lights turn with the model" : nullptr;
        if (what && !app.job.active) {
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            char label[96]; snprintf(label, sizeof(label), "%s   x##lightsfollow", what);
            const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
            const ImVec2 sz(ts.x + 16 * dpi, ImGui::GetFrameHeight());
            ImGui::SetCursorScreenPos(ImVec2(vpMax.x - sz.x - 12 * dpi, vpMax.y - sz.y - 12 * dpi));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::BeginChild("##lightschip", sz, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.30f, 0.08f, 0.9f));
            if (ImGui::Button(label, sz)) {
                RenderSettings& w = app.settings;
                w.lightsFollowCamera = w.lightsFollowModel = false;
                w.key.follow = w.fill.follow = w.rim.follow = false;
                for (int i = 0; i < w.lightCount; i++) w.lights[i].follow = false;
                showToast(app, "Lights stay put now (Lighting > Lights move with)");
            }
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to keep every light still in the world.\nThe setting: Lighting > Lights move with.");
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
    }
    if (ImGui::GetTime() < app.toastUntil && !app.toast.empty()) {
        ImVec2 ts = ImGui::CalcTextSize(app.toast.c_str());
        ImVec2 p(origin.x + (app.viewportW - ts.x) * 0.5f, vpMax.y - ts.y - 40);
        dl->AddRectFilled(ImVec2(p.x - 12, p.y - 6), ImVec2(p.x + ts.x + 12, p.y + ts.y + 6), IM_COL32(20, 20, 20, 210), 6);
        dl->AddText(p, IM_COL32(255, 255, 255, 240), app.toast.c_str());
    }
    ImGui::End();
}

// The middle of the rotate gizmo belongs to free rotate (ImGuizmo's rings cross it and used to steal the click)
bool freeRotateCore(App& app, const CameraView& cam, ImVec2 origin, const Mat4& world) {
    const Mat4 pv = cam.proj * cam.view;
    const Vec3 c = world.translation();
    float clip[4];
    for (int r = 0; r < 4; r++) clip[r] = pv.m[r][0] * c.x + pv.m[r][1] * c.y + pv.m[r][2] * c.z + pv.m[r][3];
    if (clip[3] <= 1e-6f) return false;
    const ImVec2 sc(origin.x + (clip[0] / clip[3] * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - clip[1] / clip[3] * 0.5f) * app.viewportH);
    const float r = app.gizmoSize * app.viewportH * 0.5f;
    const ImVec2 m = ImGui::GetIO().MousePos;
    return std::hypot(m.x - sc.x, m.y - sc.y) < r * 0.86f;
}

bool freeRotate(App& app, ImDrawList* dl, const CameraView& cam, ImVec2 origin, Mat4& world, int id, bool hovered, bool ringBusy, bool& busy) {
    static int active = -1;
    static ImVec2 last;
    busy = false;
    const ImGuiIO& io = ImGui::GetIO();
    // where the gizmo is on screen and how big (ImGuizmo's size is a fraction of the view's height)
    const Mat4 pv = cam.proj * cam.view;
    const Vec3 c = world.translation();
    float clip[4];
    for (int r = 0; r < 4; r++) clip[r] = pv.m[r][0] * c.x + pv.m[r][1] * c.y + pv.m[r][2] * c.z + pv.m[r][3];
    if (clip[3] <= 1e-6f) { if (active == id) active = -1; return false; }
    const ImVec2 sc(origin.x + (clip[0] / clip[3] * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - clip[1] / clip[3] * 0.5f) * app.viewportH);
    const float r = app.gizmoSize * app.viewportH * 0.5f;
    const float d = std::hypot(io.MousePos.x - sc.x, io.MousePos.y - sc.y);
    if (active == id) {
        busy = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { active = -1; return false; }
        const float dx = io.MousePos.x - last.x, dy = io.MousePos.y - last.y;
        last = io.MousePos;
        dl->AddCircleFilled(sc, r * 0.86f, IM_COL32(220, 220, 220, 40));
        dl->AddCircle(sc, r * 0.86f, IM_COL32(255, 255, 255, 120), 0, 1.5f);
        if (std::fabs(dx) + std::fabs(dy) < 1e-3f) return false;
        // turn about the screen's axes: across = around the view's up, up / down = around its right
        const Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]), up(cam.view.m[1][0], cam.view.m[1][1], cam.view.m[1][2]);
        Vec3 axis = up * dx + right * dy;
        const float len = length(axis);
        if (len < 1e-6f) return false;
        axis = axis * (1.0f / len);
        const float a = std::hypot(dx, dy) * 0.008f, cs = std::cos(a), sn = std::sin(a), t = 1 - cs;
        Mat4 R = Mat4::identity();
        R.m[0][0] = t * axis.x * axis.x + cs;          R.m[0][1] = t * axis.x * axis.y - sn * axis.z; R.m[0][2] = t * axis.x * axis.z + sn * axis.y;
        R.m[1][0] = t * axis.x * axis.y + sn * axis.z; R.m[1][1] = t * axis.y * axis.y + cs;          R.m[1][2] = t * axis.y * axis.z - sn * axis.x;
        R.m[2][0] = t * axis.x * axis.z - sn * axis.y; R.m[2][1] = t * axis.y * axis.z + sn * axis.x; R.m[2][2] = t * axis.z * axis.z + cs;
        Mat4 rot = world;
        rot.m[0][3] = rot.m[1][3] = rot.m[2][3] = 0;
        rot = R * rot;
        rot.m[0][3] = c.x; rot.m[1][3] = c.y; rot.m[2][3] = c.z;
        world = rot;
        return true;
    }
    // always a faint disc, so the free-rotate area can be seen
    if (active < 0) dl->AddCircleFilled(sc, r * 0.86f, IM_COL32(200, 200, 200, 14));
    if (!hovered || ringBusy || active >= 0 || d > r * 0.86f) return false;
    busy = true;
    dl->AddCircleFilled(sc, r * 0.86f, IM_COL32(220, 220, 220, 45));
    dl->AddCircle(sc, r * 0.86f, IM_COL32(255, 255, 255, 90), 0, 1.2f);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) { active = id; last = io.MousePos; }
    return false;
}

// F (Maya): frame what's selected - components in a component mode, the selected mesh(es), a rig
// control - or everything when nothing is. A frames everything.
void frameSelected(App& app) {
    if (app.cameraLocked) { showToast(app, "The camera is locked (Scene list > Cameras: the lock on the camera you look through)"); return; }
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    bool any = false;
    auto grow = [&](const Vec3& p) { mn = vmin(mn, p); mx = vmax(mx, p); any = true; };
    if (msOn() && g_ms.mode > 0) {
        std::set<int> sel = msSelPoints();
        if (!sel.empty()) { std::vector<Vec3> wp; msWorld(app, wp); for (int p : sel) if (p >= 0 && p < (int)wp.size()) grow(wp[p]); }
    }
    if (!any && g_rig.sel >= 0 && g_rig.sel < (int)g_ctrlWorld.size()) {
        Vec3 p = g_ctrlWorld[g_rig.sel].translation();
        grow(p - Vec3(0.25f, 0.25f, 0.25f)); grow(p + Vec3(0.25f, 0.25f, 0.25f));
    }
    if (!any && app.selKind == App::SelMesh) {
        std::vector<int> ms;
        if (app.multiKind == App::GroupMeshes && app.multi.size() > 1) ms = app.multi; else ms.push_back(app.selIndex);
        std::vector<Vec3> pts;
        for (int mi : ms) { meshWorldPoints(app, mi, pts); for (const Vec3& p : pts) grow(p); }
    }
    if (!any && app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) {
        const ExtraLight& l = app.settings.lights[app.selIndex];
        if (l.type != LightDirectional) { Vec3 p(l.pos[0], l.pos[1], l.pos[2]); grow(p - Vec3(0.3f, 0.3f, 0.3f)); grow(p + Vec3(0.3f, 0.3f, 0.3f)); }
    }
    // a whole character: its own meshes, centred on screen (not the box around everything on the stage)
    if (!any && (app.selKind == App::SelCharacter || app.selKind == App::SelExtra)) {
        const int owner = app.selKind == App::SelCharacter ? 0 : app.selIndex + 1;
        std::vector<Vec3> pts;
        for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
            const Mesh& m = app.scene.meshes[mi];
            if (m.deleted || !m.visible || m.stage != 0 || m.owner != owner || (owner == 0 && m.prop)) continue;
            meshWorldPoints(app, mi, pts);
            for (const Vec3& p : pts) grow(p);
        }
    }
    if (any) frameBox(app, mn, mx); else frameCamera(app);
}
