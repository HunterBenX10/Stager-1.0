// Main menu bar, docking layout and the per-frame UI pass.
#include "StagerApp.h"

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

void drawUI(App& app) {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New stage", "Ctrl+N")) guardUnsaved(app, [&app] { newScene(app); });
            if (ImGui::MenuItem("Open...", "Ctrl+O")) guardUnsaved(app, [&app] { openSceneDialog(app); });
            if (ImGui::BeginMenu("Open recent", !g_recent.empty())) {
                std::string pick;
                for (const std::string& r : g_recent) if (ImGui::MenuItem(nameOf(r).c_str())) pick = r; else if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Clear list")) { g_recent.clear(); saveSettingsFile(savedBackground(app.settings.bgPreset)); }
                ImGui::EndMenu();
                if (!pick.empty()) { if (fileExists(pick)) guardUnsaved(app, [&app, pick] { openAny(app, pick); }); else app.message = "That file isn't there any more:\n" + pick; }
            }
            if (ImGui::MenuItem("Scene setup...", nullptr, app.showSceneSetup)) app.showSceneSetup = !app.showSceneSetup;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Say what each object is (character, prop, set, cloth, VFX), dress them with materials,\nand bring in the lights / cameras from a Maya or Blender scene (FBX).");
            if (ImGui::MenuItem("Save stage", "Ctrl+S")) saveScene(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("A .stage file holds the whole scene and every file it uses (character, animations, objects,\ntextures, HDRI) - send just that one file to anyone with Stager.");
            if (ImGui::MenuItem("Save stage as...", "Ctrl+Shift+S")) saveSceneAs(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Import (FBX / OBJ)...", "Ctrl+I")) importDialog(app);
            if (ImGui::MenuItem("Import animation onto skeleton...")) importAnimationDialog(app);
            if (ImGui::MenuItem("Add object / prop (static mesh)...")) importPropDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Adds the meshes of an FBX / OBJ as props: static objects (no skin, no animation)\nnext to your character - a chair, a sword, a set piece.");
            if (ImGui::MenuItem("Load HDRI sky...")) hdriDialog(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Export web viewer (.html)...")) exportWebViewerDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("One web page anyone can open in a browser: orbit the character, play and scrub the animation,\nturntable - like a Marmoset Viewer file, for your portfolio site or to send.");
            if (ImGui::MenuItem("Export animation (FBX)...", nullptr, false, !app.scene.joints.empty())) exportAnimationDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The skeleton with a key on every frame of the playing clip, as Stager plays it.\nImport it in Maya next to the original to compare.");
            if (ImGui::MenuItem("Reload", "Ctrl+R", false, !app.scene.path.empty())) loadFile(app, std::string(app.scene.path));
            if (ImGui::BeginMenu("Demo scenes")) {
                if (ImGui::MenuItem("Material spheres")) loadDemo(app, false);
                if (ImGui::MenuItem("Cloth on a ball")) loadDemo(app, true);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(app.outputFormat == 1 ? "Render frames" : "Render MP4", nullptr, false, !app.job.active)) startExport(app, false);
            if (ImGui::MenuItem("Render still (PNG)")) startExport(app, true);
            if (ImGui::MenuItem("Render turnaround sheet")) renderTurnaround(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) PostQuitMessage(0);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            char u[64], r[64];
            snprintf(u, sizeof(u), "Undo  (%zu)", app.undoStack.size());
            snprintf(r, sizeof(r), "Redo  (%zu)", app.redoStack.size());
            if (ImGui::MenuItem(u, "Ctrl+Z", false, !app.undoStack.empty())) undo(app);
            if (ImGui::MenuItem(r, "Ctrl+Y", false, !app.redoStack.empty())) redo(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Hide selected", "H", false, app.selKind == App::SelMesh)) app.scene.meshes[app.selIndex].visible = false;
            if (ImGui::MenuItem("Show everything", "Shift+H")) for (Mesh& m : app.scene.meshes) m.visible = true;
            if (ImGui::MenuItem("Delete selected", "Del")) deleteSelected(app);
            if (ImGui::MenuItem("Deselect", "Esc")) { app.selKind = App::SelNone; app.selIndex = -1; }
            ImGui::Separator();
            if (ImGui::MenuItem("Preferences...", "Ctrl+,")) app.showPrefs = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Add")) { addMenuItems(app); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::BeginMenu("Panels")) {
                ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
                ImGui::MenuItem("Outliner", nullptr, &app.showScene);
                ImGui::MenuItem("Lights", nullptr, &app.showLook);
                ImGui::MenuItem("Visuals", nullptr, &app.showVisuals);
                ImGui::MenuItem("Materials", nullptr, &app.showMaterials);
                ImGui::MenuItem("Physics", nullptr, &app.showPhysics);
                ImGui::MenuItem("Render", nullptr, &app.showExport);
                ImGui::MenuItem("Timeline", nullptr, &app.showTimeline);
                ImGui::PopItemFlag();
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            ImGui::MenuItem("Helper grid", "G", &app.settings.grid);
            ImGui::MenuItem("Joints", "J", &app.settings.showJoints);
            ImGui::MenuItem("Joints X-ray", nullptr, &app.settings.jointsXRay);
            bool floor = app.settings.floorStyle == 1;
            if (ImGui::MenuItem("Floor", nullptr, &floor)) app.settings.floorStyle = floor ? 1 : 0;
            ImGui::MenuItem("Textures", nullptr, &app.settings.textures);
            bool wire = app.settings.wireframe > 0;
            if (ImGui::MenuItem("Wireframe", nullptr, &wire)) app.settings.wireframe = wire ? 1 : 0;
            ImGui::MenuItem("Show render frame", nullptr, &app.matchRenderAspect);
            ImGui::PopItemFlag();
            if (ImGui::BeginMenu("Background")) {
                const char* names[] = { "Dark", "Light grey", "Off-white", "Navy (reel)", "", "Studio (backdrop)" };
                for (int i : { 5, 0, 2, 3 })
                    if (ImGui::MenuItem(names[i], nullptr, app.settings.bgPreset == i)) setBackground(app.settings, i);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Frame model", "F")) frameCamera(app);
            ImGui::Separator();
            ImGui::MenuItem("Get started card", nullptr, &app.showStartCard);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::TextDisabled("Workspaces");
            for (int o = 0; o < kWorkspaceCount; o++) { const int i = kWorkspaceOrder[o]; if (ImGui::MenuItem(kWorkspaces[i], nullptr, g_workspace == i)) setWorkspace(app, i); }
            ImGui::Separator();
            ImGui::TextDisabled("Panels");
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            ImGui::MenuItem("Outliner", nullptr, &app.showScene);
            ImGui::MenuItem("Lighting", nullptr, &app.showLook);
            ImGui::MenuItem("Visuals", nullptr, &app.showVisuals);
            ImGui::MenuItem("Materials", nullptr, &app.showMaterials);
            ImGui::MenuItem("Physics", nullptr, &app.showPhysics);
            ImGui::MenuItem("Render", nullptr, &app.showExport);
            ImGui::MenuItem("Timeline", nullptr, &app.showTimeline);
            ImGui::MenuItem("Sequencer", nullptr, &app.showSequencer);
            ImGui::MenuItem("Graph Editor", nullptr, &app.showGraph);
            ImGui::MenuItem("Modeling Toolkit", nullptr, &app.showModeling);
            ImGui::MenuItem("UV Editor", nullptr, &app.showUV);
            ImGui::MenuItem("Rigging Toolkit", nullptr, &app.showRigging);
            ImGui::PopItemFlag();
            ImGui::Separator();
            if (ImGui::MenuItem("Reset this layout")) setWorkspace(app, g_workspace);
            ImGui::TextDisabled("Drag a panel's tab out to float it; drop it on an edge to dock it.");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("Beginner's guide"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Documentation"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Save animation import report...", nullptr, false, !app.scene.lastRetargetReport.empty())) {
                std::string p = saveFileDialog(app.hwnd, L"Text file (*.txt)\0*.txt\0", L"txt", "stager_import_report.txt");
                if (!p.empty()) {
                    FILE* f = _wfopen(toWide(p).c_str(), L"wb");
                    if (f) { fwrite(app.scene.lastRetargetReport.data(), 1, app.scene.lastRetargetReport.size(), f); fclose(f); app.message = "Saved the report:\n" + p + "\n\nSend it (with the two FBX files if you can) to get the retarget fixed."; }
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How every joint of the last imported animation was matched - for troubleshooting.");
            if (ImGui::MenuItem("About Stager")) g_showAbout = true;
            ImGui::Separator();
            ImGui::TextUnformatted(
                "Viewport\n"
                "  Click ............ select object\n"
                "  Left drag ........ box select (Ctrl: add)\n"
                "  Alt+left / middle  orbit\n"
                "  Alt+middle / Shift+middle  pan\n"
                "  Right drag/wheel . zoom (also Alt+right)\n"
                "  Shift+left drag .. rotate key light\n"
                "  Ctrl+left drag ... pull cloth / hair\n"
                "  Axis widget ...... X / Y / Z: orthographic views\n"
                "  Numpad 5 ......... perspective / orthographic\n"
                "  4 / 5 / 6 ........ wireframe / shaded / textured\n"
                "  1 / 2 / 3 ........ smooth preview off / 1 / 2 levels\n"
                "  F ................ frame model\n"
                "  G / J ............ grid / joints\n"
                "  B ................ cycle background\n"
                "  Q / W / E / R .... select / move / rotate / scale\n"
                "  D (hold) ......... move the pivot\n"
                "  X / V (hold) ..... snap to grid / vertex\n"
                "  + / - ............ gizmo size\n"
                "  H / Shift+H ...... hide selected / show all\n"
                "  Esc / Del ........ deselect / delete\n"
                "  Shift+S .......... snapshot pose\n\n"
                "File\n"
                "  Ctrl+N / Ctrl+O .. new / open scene\n"
                "  Ctrl+I ........... import (add or replace)\n"
                "  Ctrl+S ........... save scene (Ctrl+Shift+S: save as)\n\n"
                "Edit\n"
                "  Ctrl+, ........... preferences\n"
                "  Ctrl+Z ........... undo\n"
                "  Ctrl+Y ........... redo (also Ctrl+Shift+Z)\n\n"
                "Timeline\n"
                "  Space ............ play / pause\n"
                "  Left / Right ..... step one frame\n"
                "  Home / End ....... first / last frame\n\n"
                "Sliders: double-click to type a value.\n"
                "Hover any setting's name for an explanation.");
            ImGui::EndMenu();
        }
        {
            float w = ImGui::GetFontSize() * 8.5f;
            ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x - 4);
            ImGui::SetNextItemWidth(w);
            if (ImGui::BeginCombo("##workspace", kWorkspaces[g_workspace])) {
                for (int o = 0; o < kWorkspaceCount; o++) { const int i = kWorkspaceOrder[o]; if (ImGui::Selectable(kWorkspaces[i], g_workspace == i)) setWorkspace(app, i); }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Workspace: panel layouts for showcasing, modeling, animation, texturing, rendering, lighting and physics.\nAlso in the Window menu.");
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
                if (ImGui::Selectable(buf, false, 0, ImVec2(ImGui::CalcTextSize(buf, nullptr, true).x, 0))) { app.physics.settings.enabled = false; app.message = "Physics paused - turn it back on in the Physics panel or click Physics in the footer."; }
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
                size_t tris = 0, verts = sceneVertexCount(app);
                for (const Mesh& m : app.scene.meshes) if (!m.deleted) tris += m.indices.size() / 3;
                ImGui::SameLine(0, 18);
                ImGui::TextDisabled("%s tris  |  %s verts  |  %s joints  |  %s meshes", withCommas(tris).c_str(), withCommas(verts).c_str(),
                                    withCommas(app.scene.joints.size()).c_str(), withCommas(app.scene.meshes.size()).c_str());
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
    if (app.resetLayout || !ImGui::DockBuilderGetNode(dock)) { buildDefaultLayout(dock); app.resetLayout = false; }
    ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport());

    viewportWindow(app);
    outlinerWindow(app);
    visualsWindow(app);
    lightsWindow(app);
    materialsWindow(app);
    physicsWindow(app);
    sequencerWindow(app);
    graphEditorWindow(app);
    modelingWindow(app);
    uvEditorWindow(app);
    sceneSetupWindow(app);
    riggingWindow(app);
    renderWindow(app);
    timelineWindow(app);
    aboutWindow(app);
    prefsWindow(app);
    importAskPopup(app);
    rayTracingPopup(app);
    eyedropperUpdate();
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
        if (!modelKeys && ImGui::IsKeyPressed(ImGuiKey_B, false)) { int b = app.settings.bgPreset; setBackground(app.settings, b == 5 ? 0 : b == 0 ? 2 : b == 2 ? 3 : 5); }
        if (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) takeSnapshot(app);
        // keys (Maya): S keys the selection (nothing selected: the camera), Shift+W / E / R only move / turn / scale
        if (!io.KeyShift && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_S, false)) keyObject(app, selChanObject(app), -1);
        if (io.KeyShift && !io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) keyObject(app, selChanObject(app), 0);
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) keyObject(app, selChanObject(app), 1);
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) keyObject(app, selChanObject(app), 2);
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
            if (io.KeyShift) { for (Mesh& m : app.scene.meshes) if (!m.deleted) m.visible = true; }
            else if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].visible = false;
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
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Comma, false)) app.showPrefs = true;
        if (!modelKeys && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { app.selKind = App::SelNone; app.selIndex = -1; }
        if (app.time != keyTimeBefore) app.timeJumped = true;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { app.playing = false; app.time = std::min(playEndFrame(app) * ft, (std::lround(app.time / ft) + 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { app.playing = false; app.time = std::max(playStartFrame(app) * ft, (std::lround(app.time / ft) - 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) app.time = playStartFrame(app) * ft;
        if (ImGui::IsKeyPressed(ImGuiKey_End, false)) app.time = playEndFrame(app) * ft;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) guardUnsaved(app, [&app] { openSceneDialog(app); });
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false)) importDialog(app);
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
        ImGui::EndPopup();
    }
}
