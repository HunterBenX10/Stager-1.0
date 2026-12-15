// Main menu bar, docking layout and the per-frame UI pass.
#include "StagerApp.h"
#include "../app/Picking.h"
#include "stb_image.h"

static void aboutWindow(App& app) {
    if (!g_showAbout) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::Begin("About Stager", &g_showAbout, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        float big = 128.0f * ImGui::GetStyle().FontScaleDpi;
        if (g_logo) ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(big, big));
        ImGui::SameLine();
        ImGui::BeginGroup();
        if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
        ImGui::Text("Stager %s", kVersion);
        if (g_fontBold) ImGui::PopFont();
        ImGui::TextDisabled("Character & animation showcase");
        ImGui::Spacing();
        ImGui::TextUnformatted("Made by Ben  -  eeb78120@gmail.com");
        ImGui::TextDisabled("GPU: %s", app.renderer.gpuName.c_str());
        ImGui::Spacing();
        if (ImGui::Button("Documentation"))
            ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n", nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::SameLine();
        if (ImGui::Button("Beginner's guide"))
            ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h", nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::TextDisabled("Built with Dear ImGui, ImGuizmo, ufbx and stb. MP4 via Windows Media Foundation.");
        ImGui::EndGroup();
    }
    ImGui::End();
}

// ---- Splash screen (like Blender's): banner art, New from a preset, Open recent. Click outside or Esc to close.
// The banner is splash.png next to Stager.exe (any size; it's drawn at 1000 x 400 proportions), else a plain gradient.
static ID3D11ShaderResourceView* g_splashArt = nullptr;
static ID3D11ShaderResourceView* g_bannerLogo = nullptr;
static float g_bannerLogoAspect = 0.8f;
static float g_splashAspect = 2.5f;
static void splashWindow(App& app) {
    static int shownAt = -1;
    if (!g_showSplash) { shownAt = -1; return; }
    if (shownAt < 0) shownAt = ImGui::GetFrameCount();   // the click that opened it doesn't close it
    static bool tried = false;
    if (!tried) {
        tried = true;
        const std::string p = exeDirectory() + "splash.png";
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load(p.c_str(), &w, &h, &n, 4);
        if (!px) {   // the built-in banner
            std::string_view png = loadResource(IDR_SPLASH_PNG);
            if (!png.empty()) px = stbi_load_from_memory((const stbi_uc*)png.data(), (int)png.size(), &w, &h, &n, 4);
        }
        if (px) {
            g_splashArt = app.renderer.createTexture(px, w, h);
            if (h > 0) g_splashAspect = (float)w / h;
            stbi_image_free(px);
        }
        std::string_view lp = loadResource(IDR_LOGO_BANNER);
        if (!lp.empty()) {
            if (unsigned char* lx = stbi_load_from_memory((const stbi_uc*)lp.data(), (int)lp.size(), &w, &h, &n, 4)) {
                g_bannerLogo = app.renderer.createTexture(lx, w, h);
                if (h > 0) g_bannerLogoAspect = (float)w / h;
                stbi_image_free(lx);
            }
        }
    }
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float W = 620 * dpi, bannerH = std::round(W / 2.5f);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6 * dpi);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.13f, 0.13f, 0.14f, 0.98f));
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##splash", nullptr, fl)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImVec2 p1(p0.x + W, p0.y + bannerH);
        // banner: the art (cropped to fill), or a gradient; the name on a soft dark fade at the left
        if (g_splashArt) {
            const float a = g_splashAspect, want = W / bannerH;
            ImVec2 uv0(0, 0), uv1(1, 1);
            if (a > want) { const float k = want / a; uv0.x = (1 - k) * 0.5f; uv1.x = 1 - uv0.x; }
            else { const float k = a / want; uv0.y = (1 - k) * 0.5f; uv1.y = 1 - uv0.y; }
            dl->AddImageRounded((ImTextureID)(intptr_t)g_splashArt, p0, p1, uv0, uv1, IM_COL32_WHITE, 6 * dpi, ImDrawFlags_RoundCornersTop);
        } else {
            dl->AddRectFilledMultiColor(p0, p1, IM_COL32(52, 40, 30, 255), IM_COL32(28, 30, 40, 255), IM_COL32(16, 17, 22, 255), IM_COL32(30, 24, 20, 255));
        }
        {
            // vignette: every edge darkens towards the border (the corners get both)
            {
                const float ex = W * 0.22f, ey = bannerH * 0.30f;
                const ImU32 dark = IM_COL32(0, 0, 0, 120), clear = IM_COL32(0, 0, 0, 0);
                dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + ey), dark, dark, clear, clear);
                dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - ey), p1, clear, clear, dark, dark);
                dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + ex, p1.y), dark, clear, clear, dark);
                dl->AddRectFilledMultiColor(ImVec2(p1.x - ex, p0.y), p1, clear, dark, dark, clear);
            }
            // the art's subject on the left third, the name on a soft fade at the bottom right
            const float fadeW = W * 0.45f;
            dl->AddRectFilledMultiColor(ImVec2(p1.x - fadeW, p0.y), p1, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 150), IM_COL32(0, 0, 0, 150), IM_COL32(0, 0, 0, 0));
            dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - bannerH * 0.35f), p1, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 120), IM_COL32(0, 0, 0, 120));
            ImFont* tf = g_fontTitle ? g_fontTitle : g_fontBold;
            // Poppins' line height is 1.4 em: caps start 0.33 em below the top and sit on the baseline at 1.05 em
            const float em = bannerH * 0.20f, size = em * 1.40f;
            const float top = p1.y - em - 22 * dpi;
            const float capTop = top + 0.33f * em, base = top + 1.05f * em, capH = base - capTop;
            if (tf) ImGui::PushFont(tf, size);
            const float textW = ImGui::CalcTextSize("STAGER").x;
            if (tf) ImGui::PopFont();
            // the figure stands on the same line as the letters: from the cap line to the baseline
            const float logoW = g_bannerLogo ? capH * g_bannerLogoAspect + 0.16f * capH : 0.0f;
            const float x0 = p1.x - 26 * dpi - textW - logoW;
            float tx = x0;
            if (g_bannerLogo) {
                const float lh = capH, lw = lh * g_bannerLogoAspect;
                dl->AddImage((ImTextureID)(intptr_t)g_bannerLogo, ImVec2(x0, capTop), ImVec2(x0 + lw, base));
                tx = x0 + lw + 0.16f * capH;
            }
            if (tf) ImGui::PushFont(tf, size);
            // a soft shadow (a few faint copies around a small offset), then the name
            for (int k = 0; k < 8; k++) {
                const float ang = k * 0.785398f, rr = 2.2f * dpi;
                dl->AddText(ImVec2(tx + 1 * dpi + std::cos(ang) * rr, top + 2 * dpi + std::sin(ang) * rr), IM_COL32(0, 0, 0, 22), "STAGER");
            }
            dl->AddText(ImVec2(tx + 1 * dpi, top + 2 * dpi), IM_COL32(0, 0, 0, 40), "STAGER");
            dl->AddText(ImVec2(tx, top), IM_COL32(246, 244, 240, 255), "STAGER");
            if (tf) ImGui::PopFont();
        }
        // version, bottom right of the banner
        {
            char v[32]; snprintf(v, sizeof(v), "%s beta", kVersion);
            ImVec2 ts = ImGui::CalcTextSize(v);
            (void)ts;
            dl->AddText(ImVec2(p0.x + 12 * dpi, p1.y - ImGui::GetFontSize() - 8 * dpi), IM_COL32(255, 255, 255, 150), v);
        }
        // close (x), top right
        {
            const float r = 11 * dpi;
            ImVec2 c(p1.x - r - 8 * dpi, p0.y + r + 8 * dpi);
            ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
            if (ImGui::InvisibleButton("##splashclose", ImVec2(r * 2, r * 2))) g_showSplash = false;
            const bool hot = ImGui::IsItemHovered();
            dl->AddCircleFilled(c, r, hot ? IM_COL32(220, 60, 50, 230) : IM_COL32(0, 0, 0, 120));
            const float k = r * 0.38f;
            dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), IM_COL32_WHITE, 1.6f * dpi);
            dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), IM_COL32_WHITE, 1.6f * dpi);
        }
        // two columns: New | Open recent
        ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
        ImGui::Dummy(ImVec2(W, 10 * dpi));
        const float pad = 22 * dpi, colW = (W - pad * 3) * 0.5f;
        auto heading = [&](const char* t) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.62f, 0.64f, 1));
            ImGui::TextUnformatted(t);
            ImGui::PopStyleColor();
            ImGui::Spacing();
        };
        auto row = [&](const char* icon, const char* label, const char* tip) {
            std::string l = std::string(g_icons && icon ? icon : "") + (g_icons && icon ? "   " : "") + label;
            bool hit = ImGui::Selectable(l.c_str(), false, 0, ImVec2(colW, 0));
            if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip);
            return hit;
        };
        bool close = false;
        ImGui::SetCursorPosX(pad);
        ImGui::BeginGroup();
        heading("New");
        if (row(IC_ADD, "Empty Stage", nullptr)) { guardUnsaved(app, [&app] { newScene(app); }); close = true; }
        for (int i = 0; i < kStagePresetCount; i++)
            if (row(IC_PICTURE, kStagePresetNames[i], nullptr)) { const int k = i; guardUnsaved(app, [&app, k] { newFromPreset(app, k); }); close = true; }
        ImGui::EndGroup();
        ImGui::SameLine(pad * 2 + colW);
        ImGui::BeginGroup();
        heading("Open Recent");
        int shown = 0;
        for (const std::string& r : g_recent) {
            if (shown++ >= 6) break;
            ImGui::PushID(shown);
            if (row(IC_FOLDER, nameOf(r).c_str(), r.c_str())) {
                if (fileExists(r)) { const std::string pick = r; guardUnsaved(app, [&app, pick] { openAny(app, pick); }); }
                else app.message = "That file isn't there any more:\n" + r;
                close = true;
            }
            ImGui::PopID();
        }
        if (g_recent.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]); ImGui::TextUnformatted("-"); ImGui::PopStyleColor(); }
        ImGui::Spacing();
        if (row(IC_FOLDER, "Open...", nullptr)) { guardUnsaved(app, [&app] { openSceneDialog(app); }); close = true; }
        if (row(IC_ADD, "Import FBX / OBJ...", nullptr)) { importDialog(app); close = true; }
        ImGui::EndGroup();
        ImGui::Dummy(ImVec2(W, 16 * dpi));
        // it closes with its x (or by picking something in it)
        if (close) g_showSplash = false;
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

static bool g_showShortcuts = false;
// Help > Keyboard shortcuts (F1): two columns, grouped
static void shortcutsWindow() {
    if (!g_showShortcuts) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34, ImGui::GetFontSize() * 30), ImGuiCond_Appearing);
    if (!ImGui::Begin("Keyboard shortcuts", &g_showShortcuts, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    struct K { const char* key; const char* what; };
    auto group = [](const char* title, std::initializer_list<K> keys) {
        if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
        ImGui::TextUnformatted(title);
        if (g_fontBold) ImGui::PopFont();
        if (ImGui::BeginTable(title, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (const K& k : keys) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", k.key);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(k.what);
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
    };
    group("Viewport", { { "Alt + left / middle drag", "Orbit" }, { "Alt + middle, Shift + middle", "Pan" }, { "Right drag, wheel", "Zoom" },
                        { "F / A", "Frame selection / all" }, { "Q W E R", "Select, move, rotate, scale" }, { "D (hold)", "Move the pivot" },
                        { "X / V (hold)", "Snap to grid / vertex" }, { "4 / 5 / 6", "Wireframe / shaded / textured" }, { "1 / 2 / 3", "Smooth preview" },
                        { "G / J / B", "Grid / joints / background" }, { "Shift + left drag", "Turn the key light" }, { "Ctrl + left drag", "Pull cloth or hair" },
                        { "H / Shift+H", "Hide / show all" }, { "Shift+S", "Pose snapshot" }, { "Numpad 5", "Perspective / orthographic" } });
    group("Animation", { { "Space", "Play / pause" }, { "Left / Right", "Previous / next frame" }, { "Home / End", "First / last frame" },
                         { "S", "Key the selection" }, { "Shift + W / E / R", "Key move / rotate / scale" }, { ", / .", "Previous / next key" } });
    group("File", { { "Ctrl+N / Ctrl+O", "New / open" }, { "Ctrl+S", "Save (Shift: save as)" }, { "Ctrl+I", "Import" }, { "Ctrl+Z / Ctrl+Y", "Undo / redo" }, { "Ctrl+,", "Preferences" } });
    ImGui::End();
}

// S / Shift+W E R: key what's picked (every picked rig control)
static void keySelection(App& app, int which) {
    keyObject(app, selChanObject(app), which);
    for (int m : g_rigMulti) if (m != g_rig.sel && m >= 0 && m < (int)g_rig.controls.size()) keyObject(app, "ctrl:" + std::to_string(m), which);
}

void drawUI(App& app) {
    // Menus: each command once, where you'd look for it. Settings live in the Scene panel (Stage rows).
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New stage", "Ctrl+N")) guardUnsaved(app, [&app] { newScene(app); });
            if (ImGui::BeginMenu("New from preset")) {
                for (int i = 0; i < kStagePresetCount; i++)
                    if (ImGui::MenuItem(kStagePresetNames[i])) guardUnsaved(app, [&app, i] { newFromPreset(app, i); });
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Open...", "Ctrl+O")) guardUnsaved(app, [&app] { openSceneDialog(app); });
            if (ImGui::BeginMenu("Open recent", !g_recent.empty())) {
                std::string pick;
                for (const std::string& r : g_recent) if (ImGui::MenuItem(nameOf(r).c_str())) pick = r; else if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Clear list")) { g_recent.clear(); saveSettingsFile(savedBackground(app.settings.bgPreset)); }
                ImGui::EndMenu();
                if (!pick.empty()) { if (fileExists(pick)) guardUnsaved(app, [&app, pick] { openAny(app, pick); }); else app.message = "That file isn't there any more:\n" + pick; }
            }
            if (ImGui::MenuItem("Save", "Ctrl+S")) saveScene(app);
            if (ImGui::MenuItem("Save as...", "Ctrl+Shift+S")) saveSceneAs(app);
            ImGui::Separator();
            if (ImGui::BeginMenu("Import")) {
                if (ImGui::MenuItem("Model (FBX / OBJ)...", "Ctrl+I")) importDialog(app);
                if (ImGui::MenuItem("Animation onto skeleton...")) importAnimationDialog(app);
                if (ImGui::MenuItem("Prop (static mesh)...")) importPropDialog(app);
                if (ImGui::MenuItem("HDRI sky...")) hdriDialog(app);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Export")) {
                if (ImGui::MenuItem("Still (PNG)", nullptr, false, !app.job.active)) startExport(app, true);
                if (ImGui::MenuItem(app.outputFormat == 1 ? "Frames (PNG)" : "Video (MP4)", nullptr, false, !app.job.active)) startExport(app, false);
                if (ImGui::MenuItem("Turnaround sheet", nullptr, false, !app.job.active)) renderTurnaround(app);
                ImGui::Separator();
                if (ImGui::MenuItem("Web viewer (.html)...")) exportWebViewerDialog(app);
                if (ImGui::MenuItem("Character (FBX: meshes, skeleton, skin)...")) exportCharacterDialog(app);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("The rigged character for Maya, Unreal, Blender: every visible mesh, the skeleton and the skin weights, at the bind pose.");
                if (ImGui::MenuItem("Animation (FBX)...", nullptr, false, !app.scene.joints.empty())) exportAnimationDialog(app);
                if (ImGui::MenuItem("Unreal Control Rig (Python)...", nullptr, false, !g_rig.controls.empty())) exportControlRigDialog(app);
                if (ImGui::MenuItem("Maya rig (Python)...", nullptr, false, !g_rig.controls.empty() || !g_constraints.empty())) exportMayaRigDialog(app);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("A script that rebuilds this rig in Maya on the same character: controls in offset groups, FK, IK limbs with an ikFk switch, the spine, constraints and driven keys.");
                if (ImGui::MenuItem("Blender rig (Python)...", nullptr, false, !g_rig.controls.empty() || !g_constraints.empty())) exportBlenderRigDialog(app);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("A script that rebuilds this rig in Blender on the imported character: control bones with custom shapes, FK, IK with poles and an ikFk switch, the spine, constraints and driven keys (drivers).");
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Scene setup...", nullptr, app.showSceneSetup)) app.showSceneSetup = !app.showSceneSetup;
            if (ImGui::MenuItem("Reload", "Ctrl+R", false, !app.scene.path.empty())) loadFile(app, std::string(app.scene.path));
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) PostQuitMessage(0);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !app.undoStack.empty())) undo(app);
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !app.redoStack.empty())) redo(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete", "Del", false, app.selKind != App::SelNone)) deleteSelected(app);
            if (ImGui::MenuItem("Hide", "H", false, app.selKind == App::SelMesh)) app.scene.meshes[app.selIndex].visible = false;
            if (ImGui::MenuItem("Show all", "Shift+H")) for (Mesh& m : app.scene.meshes) if (!m.deleted) m.visible = true;
            if (ImGui::MenuItem("Deselect", "Esc")) { app.selKind = App::SelNone; app.selIndex = -1; }
            ImGui::Separator();
            if (ImGui::MenuItem("Preferences...", "Ctrl+,")) app.showPrefs = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Scene")) {
            addMenuItems(app);
            ImGui::Separator();
            for (int k = 0; k < 4; k++) {
                static const char* pages[4] = { "Render", "Lighting", "Viewport", "Physics" };
                if (ImGui::MenuItem(pages[k])) openStagePage(app, k);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            if (ImGui::MenuItem("Frame selection", "F")) frameSelected(app);
            if (ImGui::MenuItem("Frame all", "A")) frameCamera(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Annotate (pen)", "Ctrl+Shift+D", annotateOn())) annotateToggle();
            if (ImGui::MenuItem("Clear annotations", nullptr, false, annotateHasInk())) annotateClear();
            ImGui::Separator();
            ImGui::MenuItem("Grid", "G", &app.settings.grid);
            ImGui::MenuItem("Joints", "J", &app.settings.showJoints);
            ImGui::MenuItem("Joints X-ray", nullptr, &app.settings.jointsXRay);
            bool floor = app.settings.floorStyle == 1;
            if (ImGui::MenuItem("Floor", nullptr, &floor)) app.settings.floorStyle = floor ? 1 : 0;
            ImGui::MenuItem("Textures", nullptr, &app.settings.textures);
            bool wire = app.settings.wireframe > 0;
            if (ImGui::MenuItem("Wireframe", "4", &wire)) app.settings.wireframe = wire ? 1 : 0;
            ImGui::MenuItem("Render frame", nullptr, &app.matchRenderAspect);
            ImGui::PopItemFlag();
            if (ImGui::BeginMenu("Theme")) {
                for (int i = 0; i < kThemeCount; i++)
                    if (ImGui::MenuItem(kThemeNames[i], nullptr, g_theme == i)) { g_theme = i; applyThemeColors(i); saveSettingsFile(savedBackground(app.settings.bgPreset)); }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Background")) {
                const char* names[] = { "Dark", "Light grey", "Off-white", "Navy (reel)", "", "Studio (backdrop)" };
                for (int i : { 5, 0, 2, 3 })
                    if (ImGui::MenuItem(names[i], nullptr, app.settings.bgPreset == i)) setBackground(app.settings, i);
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            ImGui::MenuItem("Scene", nullptr, &app.showScene);
            ImGui::MenuItem("Materials", nullptr, &app.showMaterials);
            ImGui::MenuItem("Timeline", nullptr, &app.showTimeline);
            ImGui::MenuItem("Sequencer", nullptr, &app.showSequencer);
            ImGui::MenuItem("Graph Editor", nullptr, &app.showGraph);
            ImGui::MenuItem("Modeling Toolkit", nullptr, &app.showModeling);
            ImGui::MenuItem("UV Editor", nullptr, &app.showUV);
            ImGui::MenuItem("Rigging Toolkit", nullptr, &app.showRigging);
            ImGui::MenuItem("Script Editor", nullptr, &app.showScript);
            ImGui::Separator();
            ImGui::MenuItem("Render", nullptr, &app.showExport);
            ImGui::MenuItem("Lighting", nullptr, &app.showLook);
            ImGui::MenuItem("Camera", nullptr, &app.showCamera);
            ImGui::MenuItem("Viewport", nullptr, &app.showVisuals);
            ImGui::MenuItem("Physics", nullptr, &app.showPhysics);
            ImGui::PopItemFlag();
            ImGui::Separator();
            if (ImGui::MenuItem("Reset layout")) setWorkspace(app, g_workspace);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("Keyboard shortcuts", "F1")) g_showShortcuts = true;
            if (ImGui::MenuItem("Beginner's guide"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Documentation"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Save animation import report...", nullptr, false, !app.scene.lastRetargetReport.empty())) {
                std::string p = saveFileDialog(app.hwnd, L"Text file (*.txt)\0*.txt\0", L"txt", "stager_import_report.txt");
                if (!p.empty()) {
                    FILE* f = _wfopen(toWide(p).c_str(), L"wb");
                    if (f) { fwrite(app.scene.lastRetargetReport.data(), 1, app.scene.lastRetargetReport.size(), f); fclose(f); app.message = "Saved the report:\n" + p; }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Splash screen")) g_showSplash = true;
            if (ImGui::MenuItem("About Stager")) g_showAbout = true;
            ImGui::EndMenu();
        }
        // the steps, as tabs across the middle of the menu bar (Blender's workspace tabs): each opens just the
        // panels for that job - import & stage, model, UV, shade, rig, animate, render
        {
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            const float padX = 10 * dpi;
            float total = 0;
            for (int o = 0; o < kWorkspaceCount; o++) total += ImGui::CalcTextSize(kWorkspaces[kWorkspaceOrder[o]]).x + padX * 2;
            const float avail = ImGui::GetWindowContentRegionMax().x;
            const float x = std::max(ImGui::GetCursorPosX() + 16 * dpi, (avail - total) * 0.5f);
            ImGui::SameLine(x);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, ImGui::GetStyle().FramePadding.y));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            const ImVec4 bar = ImGui::GetStyle().Colors[ImGuiCol_MenuBarBg];
            for (int o = 0; o < kWorkspaceCount; o++) {
                const int i = kWorkspaceOrder[o];
                const bool on = g_workspace == i;
                ImGui::PushStyleColor(ImGuiCol_Button, on ? ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive) : bar);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive) : ImVec4(1, 1, 1, 0.08f));
                ImGui::PushStyleColor(ImGuiCol_Text, on ? ImVec4(1, 1, 1, 1) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                if (o) ImGui::SameLine();
                if (ImGui::Button(kWorkspaces[i])) { if (g_workspace != i) setWorkspace(app, i); }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Reset layout")) setWorkspace(app, i);
                    ImGui::EndPopup();
                }
                ImGui::PopStyleColor(3);
            }
            ImGui::PopStyleVar(2);
        }
        ImGui::EndMainMenuBar();
    }
    mainToolbar(app);
    modelShelf(app);

    // Status bar along the bottom edge: scene info left, GPU + version right.
    ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, ImGui::GetFrameHeight(), barFlags)) {
        if (ImGui::BeginMenuBar()) {
            ImGuiIO& sio = ImGui::GetIO();
            {
                float fps = sio.Framerate;
                ImVec4 col = fps >= 50 ? ImVec4(0.45f, 0.85f, 0.5f, 1) : fps >= 25 ? ImVec4(0.95f, 0.8f, 0.3f, 1) : ImVec4(1.0f, 0.4f, 0.35f, 1);
                ImGui::TextColored(col, "%.0f FPS", fps);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%.1f ms per frame. The viewport is capped at your monitor's refresh rate.", 1000.0f / std::max(fps, 1.0f));
            }
            if (app.physics.settings.enabled && app.physics.active()) {
                ImGui::SameLine(0, 14);
                bool slow = app.physicsMs > 20.0f;
                char buf[64];
                snprintf(buf, sizeof(buf), "Physics %.1f ms%s##phys", app.physicsMs, slow ? " (slow)" : "");
                ImGui::PushStyleColor(ImGuiCol_Text, slow ? ImVec4(1.0f, 0.45f, 0.35f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                if (ImGui::Selectable(buf, false, 0, ImVec2(ImGui::CalcTextSize(buf, nullptr, true).x, 0))) { app.physics.settings.enabled = false; app.message = "Physics paused - click Physics off in the status bar (or the Physics tab) to turn it back on."; }
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Time the cloth / hair simulation takes each frame. Click to pause physics.\n"
                                      "If it's slow: lower Cloth > Resolution in Physics, or Bake the simulation once.");
            } else if (!app.physics.settings.enabled && (app.physics.clothCount() > 0 || app.physics.springJointCount() > 0)) {
                ImGui::SameLine(0, 14);
                if (ImGui::Selectable("Physics off##phys", false, 0, ImVec2(ImGui::CalcTextSize("Physics off").x, 0))) { app.physics.settings.enabled = true; app.timeJumped = true; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to turn physics back on.");
            }
            {
                size_t tris = 0, verts = sceneVertexCount(app), liveMeshes = 0;
                for (const Mesh& m : app.scene.meshes) if (!m.deleted) { tris += m.indices.size() / 3; liveMeshes++; }
                ImGui::SameLine(0, 18);
                ImGui::TextDisabled("%s tris  |  %s verts  |  %s joints  |  %s meshes", withCommas(tris).c_str(), withCommas(verts).c_str(),
                                    withCommas(app.scene.joints.size()).c_str(), withCommas(liveMeshes).c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vertices count each point once (UV seams and hard edges don't add extra).");
            }
            ImGui::SameLine(0, 18);
            ImGui::TextDisabled("%s", app.activeCamera >= 0 ? app.scene.cameras[app.activeCamera].name.c_str() : "Orbit camera");
            if (app.selKind != App::SelNone) { ImGui::SameLine(0, 18); ImGui::TextDisabled("Selected: %s", selectionName(app)); }
            char right[300];
            snprintf(right, sizeof(right), "GPU: %s     Stager %s", app.renderer.gpuName.c_str(), kVersion);
            float w = ImGui::CalcTextSize(right).x;
            float x = ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x - 6;
            if (x > ImGui::GetCursorPosX() + 18) { ImGui::SameLine(x); ImGui::TextDisabled("%s", right); }
            ImGui::EndMenuBar();
        }
    }
    ImGui::End();

    ImGuiID dock = ImGui::GetID("MainDockSpace");
    {
        static bool wasAnimated = false;
        const bool animated = !app.scene.clips.empty() || !app.curves.empty();
        if (animated && !wasAnimated && g_workspace == 0 && !app.showTimeline) setWorkspace(app, 0);
        wasAnimated = animated;
    }
    if (app.resetLayout || !ImGui::DockBuilderGetNode(dock)) { buildDefaultLayout(dock); app.resetLayout = false; }
    ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport());

    viewportWindow(app);
    outlinerWindow(app);
    visualsWindow(app);
    cameraWindow(app);
    lightsWindow(app);
    materialsWindow(app);
    physicsWindow(app);
    sequencerWindow(app);
    graphEditorWindow(app);
    modelingWindow(app);
    uvEditorWindow(app);
    sceneSetupWindow(app);
    riggingWindow(app);
    scriptEditorWindow(app);
    renderWindow(app);
    timelineWindow(app);
    aboutWindow(app);
    splashWindow(app);
    shortcutsWindow();
    prefsWindow(app);
    importAskPopup(app);
    rayTracingPopup(app);
    eyedropperUpdate();
    annotateFrame(app);
    if (app.settings.rayTraced && !app.renderer.rtError().empty() && app.message.empty()) {
        app.message = app.renderer.rtError();
        app.settings.rayTraced = false;
    }

    // Keyboard shortcuts (not while typing in a text field)
    ImGuiIO& io = ImGui::GetIO();
    const double keyTimeBefore = app.time;
    if (!io.WantTextInput && !g_eye.active) {
        const double ft = 1.0 / app.scene.fps;
        const bool modelKeys = modelingKeys(app) || rigKeys(app) || modelingActive() || g_rig.sel >= 0;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, true)) { if (io.KeyShift) redo(app); else undo(app); }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, true)) redo(app);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false) && app.multi.size() > 1) newGroup(app, app.multiKind, app.multi);
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) app.playing = !app.playing;
        if (!g_graphHovered && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) frameSelected(app);
        if (!g_graphHovered && !io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false)) frameCamera(app);
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad5, false)) { app.orthoView = !app.orthoView; app.orthoAxis = -1; }
        if (!io.KeyCtrl && !io.KeyShift && !io.KeyAlt) {
            if (ImGui::IsKeyPressed(ImGuiKey_4, false)) setShadingMode(app.settings, 0);
            if (ImGui::IsKeyPressed(ImGuiKey_5, false)) setShadingMode(app.settings, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_6, false)) setShadingMode(app.settings, 2);
            if (ImGui::IsKeyPressed(ImGuiKey_1, false)) setSmoothPreview(app, 0);
            if (ImGui::IsKeyPressed(ImGuiKey_2, false)) setSmoothPreview(app, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_3, false)) setSmoothPreview(app, 2);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_G, false) && !io.KeyCtrl) app.settings.grid = !app.settings.grid;
        if (ImGui::IsKeyPressed(ImGuiKey_J, false)) app.settings.showJoints = !app.settings.showJoints;
        if (!modelKeys && !app.paint.active && !texturePainting() && ImGui::IsKeyPressed(ImGuiKey_B, false)) { int b = app.settings.bgPreset; setBackground(app.settings, b == 5 ? 0 : b == 0 ? 2 : b == 2 ? 3 : 5); }
        if (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) takeSnapshot(app);
        // keys (Maya): S keys the selection (nothing selected: the camera), Shift+W / E / R only move / turn / scale
        if (!io.KeyShift && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_S, false)) keySelection(app, -1);
        if (io.KeyShift && !io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) keySelection(app, 0);
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) keySelection(app, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) keySelection(app, 2);
        }
        // Ctrl+C / Ctrl+V outside the Graph Editor: the selection's keys on this frame (copy a pose to another frame / object)
        if (io.KeyCtrl && !g_graphFocused && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            int n = copyKeys(app, false, selChanObject(app), keyFrameTime(app, app.time), false);
            showToast(app, n ? (std::to_string(n) + " keys copied from this frame") : std::string("No keys on this frame to copy"));
        }
        if (io.KeyCtrl && !g_graphFocused && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            int n = pasteKeys(app, keyFrameTime(app, app.time), selChanObject(app));
            showToast(app, n ? (std::to_string(n) + " keys pasted") : std::string("Nothing copied"));
        }
        if (!io.KeyCtrl && !(modelKeys && io.KeyShift) && (ImGui::IsKeyPressed(ImGuiKey_Period, false) || ImGui::IsKeyPressed(ImGuiKey_Comma, false))) {
            const bool next = ImGui::IsKeyPressed(ImGuiKey_Period, false);
            const std::string obj = selChanObject(app);
            double best = next ? 1e30 : -1e30;
            const bool own = objectHasKeys(app, obj);
            for (auto& kv : app.curves) {
                if (own && kv.first.compare(0, obj.size() + 1, obj + ".") != 0) continue;
                for (const Key& k : kv.second.keys) {
                    if (next && k.t > app.time + 1e-6 && k.t < best) best = k.t;
                    if (!next && k.t < app.time - 1e-6 && k.t > best) best = k.t;
                }
            }
            if (std::fabs(best) < 1e29) { app.time = best; app.playing = false; }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_H, false) && !io.KeyCtrl) {
            if (io.KeyShift) {
                for (Mesh& m : app.scene.meshes) if (!m.deleted) m.visible = true;
                for (RigControl& c : g_rig.controls) c.visible = true;
                g_rig.show = true;
                for (int k = 0; k < app.settings.lightCount; k++) app.settings.lights[k].enabled = true;
                for (int k = 0; k < 3; k++) if (LightSettings* ls = studioLight(app, k)) if (!ls->removed) ls->enabled = true;
            }
            else if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size()) {
                // H on picked controls hides them (Shift+H brings everything back), like Maya
                g_rig.controls[g_rig.sel].visible = false;
                for (int m : g_rigMulti) if (m >= 0 && m < (int)g_rig.controls.size()) g_rig.controls[m].visible = false;
                g_rig.sel = -1; g_rigMulti.clear();
            }
            else {
                // H hides what's picked (Maya): every picked mesh, a character's or group's meshes, lights
                Scene& sc = app.scene;
                auto hideMesh = [&](int k) { if (k >= 0 && k < (int)sc.meshes.size()) sc.meshes[k].visible = false; };
                if (app.selKind == App::SelMesh) {
                    hideMesh(app.selIndex);
                    if (app.multiKind == App::GroupMeshes) for (int k : app.multi) hideMesh(k);
                } else if (app.selKind == App::SelCharacter || app.selKind == App::SelExtra) {
                    const int owner = app.selKind == App::SelCharacter ? 0 : app.selIndex + 1;
                    for (int k = 0; k < (int)sc.meshes.size(); k++) if (!sc.meshes[k].deleted && !sc.meshes[k].prop && std::max(0, sc.meshes[k].owner) == owner) hideMesh(k);
                } else if (app.selKind == App::SelGroup && app.selIndex >= 0 && app.selIndex < (int)app.groups.size()) {
                    for (int k : app.groups[app.selIndex].members) hideMesh(k);
                } else if (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) {
                    app.settings.lights[app.selIndex].enabled = false;
                    if (app.multiKind == App::GroupLights) for (int k : app.multi) if (k >= 0 && k < app.settings.lightCount) app.settings.lights[k].enabled = false;
                } else if (app.selKind == App::SelStudioLight) {
                    if (LightSettings* ls = studioLight(app, app.selIndex)) ls->enabled = false;
                }
            }
        }
        if (!io.KeyCtrl && !io.KeyShift) {
            if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) app.gizmoOp = 3;
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) app.gizmoOp = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) app.gizmoOp = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) app.gizmoOp = 2;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, true)) app.gizmoSize = std::min(0.35f, app.gizmoSize * 1.15f);
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, true)) app.gizmoSize = std::max(0.04f, app.gizmoSize / 1.15f);
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !g_graphFocused && !modelKeys) deleteSelected(app);
        if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_D, false) && !g_graphFocused && !modelKeys && !io.WantTextInput) duplicateSelected(app);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Comma, false)) app.showPrefs = true;
        if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) g_showShortcuts = !g_showShortcuts;
        if (!modelKeys && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { app.selKind = App::SelNone; app.selIndex = -1; }
        if (app.time != keyTimeBefore) app.timeJumped = true;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { app.playing = false; app.time = std::min(playEndFrame(app) * ft, (std::lround(app.time / ft) + 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { app.playing = false; app.time = std::max(playStartFrame(app) * ft, (std::lround(app.time / ft) - 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) app.time = playStartFrame(app) * ft;
        if (ImGui::IsKeyPressed(ImGuiKey_End, false)) app.time = playEndFrame(app) * ft;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) guardUnsaved(app, [&app] { openSceneDialog(app); });
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false)) importDialog(app);
        else if (!io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_I, false)) app.showIcons = !app.showIcons;   // the lights stay on
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) guardUnsaved(app, [&app] { newScene(app); });
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) { if (io.KeyShift) saveSceneAs(app); else saveScene(app); }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false) && !app.scene.path.empty()) loadFile(app, std::string(app.scene.path));
    }

    overwritePrompt(app);
    unsavedPrompt(app);
    if (!app.message.empty() && !ImGui::IsPopupOpen("Message")) ImGui::OpenPopup("Message");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(900, 700));
    if (ImGui::BeginPopupModal("Message", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40);
        ImGui::TextUnformatted(app.message.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("OK", ImVec2(120, 0))) { app.message.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Copy", ImVec2(80, 0))) ImGui::SetClipboardText(app.message.c_str());
        ImGui::EndPopup();
    }
}
