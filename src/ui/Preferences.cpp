// Preferences window.
#include "StagerApp.h"

void prefsWindow(App& app) {
    if (!app.showPrefs) return;
    RenderSettings& s = app.settings;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowSize(ImVec2(440 * dpi, 560 * dpi), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Preferences###prefs", &app.showPrefs, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    if (beginSection("Interface")) {
        int pct = (int)std::lround(app.uiScale * 100);
        if (lSliderInt("Interface size", &pct, 70, 200, "%d%%")) app.uiScale = pct / 100.0f;
        helpMarker("Makes all text and controls bigger or smaller (on top of Windows' display scaling).");
        if (lCheckbox("Compact layout", &g_compact)) reapplyTheme();
        helpMarker("Dense panels like Marmoset Toolbag: smaller text, tight rows, less padding. Off: roomier.");
        if (ImGui::SmallButton("Open .stage files with Stager")) associateStageFiles(app);
        helpMarker("Double-clicking a .stage file in Explorer then opens it in this copy of Stager.");
        endSection();
    }
    if (beginSection("Viewport")) {
        lCheckbox("Helper grid", &s.grid);
        lSliderFloat("Grid opacity", &s.gridOpacity, 0.0f, 3.0f, "%.2f");
        helpMarker("How strong the grid lines are.");
        lSliderFloat("Grid reach", &s.gridReach, 20.0f, 2000.0f, "%.0f squares", ImGuiSliderFlags_Logarithmic);
        helpMarker("How far away the grid still shows before it fades out.");
        lSliderFloat("Gizmo size", &app.gizmoSize, 0.04f, 0.35f);
        helpMarker("Size of the move / rotate / scale handles. Shortcut: + and - keys.");
        lSliderFloat("Wire opacity", &s.wireOpacity, 0.05f, 1.0f);
        lCheckbox("Wireframe in renders", &s.wireInRenders);
        helpMarker("Keep the wireframe in rendered stills and videos when it's on in the viewport (real-time renders).");
        subHeading("Joints");
        lCheckbox("Show joints", &s.showJoints);
        lCheckbox("X-ray##joints", &s.jointsXRay);
        helpMarker("Draw joints through the mesh.");
        lSliderFloat("Joint size", &s.jointSize, 0.05f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic);
        lCheckbox("Joints in renders", &app.jointsInRenders);
        endSection();
    }
    if (beginSection("Tools")) {
        lSliderFloat("Grid snap step", &app.snapStep, 0.01f, 1.0f, "%.2f m");
        helpMarker("Distance moved per step while snapping (hold X, or the snap button in the toolbar).");
        lCheckbox("Snap to world grid", &app.snapAbsolute);
        helpMarker("Off: moves go in whole steps from where the object started (distance snapping).\nOn: the object lands exactly on the world grid lines.");
        lSliderFloat("Rotate snap step", &app.rotSnap, 1.0f, 90.0f, "%.0f deg");
        lCheckbox("Gizmo in local space", &app.gizmoLocal);
        helpMarker("Move / rotate along the object's own axes instead of the world's.");
        endSection();
    }
    if (beginSection("Camera")) {
        lCheckbox("Smooth playback", &app.smoothPlayback);
        helpMarker("Off (like Maya): playback shows whole frames, so the scene frame rate is what you see (12 fps looks steppy).\nOn: blends between frames for silky motion at any rate.");
        lSliderFloat("Orbit speed", &app.orbitSpeed, 0.2f, 3.0f, "%.2fx");
        lSliderFloat("Zoom speed", &app.zoomSpeed, 0.2f, 3.0f, "%.2fx");
        helpMarker("Right-drag dolly and the mouse wheel.");
        endSection();
    }
    if (beginSection("Simulation")) {
        lSliderInt("Cache memory", &app.cacheMB, 128, 8192, "%d MB");
        helpMarker("Most memory the cloth / hair cache (bake) may use. Lower it if your PC runs short of RAM.");
        endSection();
    }
    if (beginSection("Performance")) {
        {
            const char* fl[] = { "Monitor rate (vsync)", "Unlimited" };
            lCombo("Frame rate", &app.frameLimit, fl, 2);
            helpMarker("Monitor rate: smooth and cool, never faster than your screen (recommended on laptops).\n"
                       "Unlimited: as fast as the GPU goes - higher FPS numbers, more heat and fan noise.");
        }
        std::string current = g_gpuChoice == "auto" ? "Auto (fastest GPU)" : g_gpuChoice == "power" ? "Power saving GPU" : g_gpuChoice;
        if (lBeginCombo("GPU", current.c_str())) {
            auto pick = [&](const char* label, const std::string& value) {
                if (ImGui::Selectable(label, g_gpuChoice == value)) {
                    if (g_gpuChoice != value) app.gpuChanged = true;
                    g_gpuChoice = value;
                    saveSettingsFile(savedBackground(s.bgPreset));
                }
            };
            pick("Auto (fastest GPU)", "auto");
            pick("Power saving GPU", "power");
            for (const GpuInfo& g : g_gpus) {
                char label[300];
                snprintf(label, sizeof(label), "%s  (%zu MB)", g.name.c_str(), g.vramMB);
                pick(label, g.name);
            }
            ImGui::EndCombo();
        }
        helpMarker("Which graphics card renders. Auto picks the fastest. Takes effect after a restart.");
        if (app.gpuChanged) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1), "Restart the app to switch GPU.");
        const int msaaValues[] = { 1, 2, 4, 8 };
        const char* msaaNames[] = { "Off", "2x", "4x", "8x" };
        int msaaIdx = 0;
        for (int i = 0; i < 4; i++) if (s.msaa == msaaValues[i]) msaaIdx = i;
        if (lCombo("Anti-aliasing", &msaaIdx, msaaNames, 4)) s.msaa = msaaValues[msaaIdx];
        helpMarker("Smooths jagged edges (MSAA). Also makes cut-out hair soft (alpha to coverage).");
        lCheckbox("Backface culling", &s.backfaceCulling);
        lCheckbox("Power saver", &app.powerSaver);
        helpMarker("When nothing moves the viewport stops redrawing. Keeps laptops cool.");
        endSection();
    }
    ImGui::Separator();
    if (ImGui::Button("Reset to defaults")) {
        App d;
        app.gizmoSize = d.gizmoSize; app.snapStep = d.snapStep; app.rotSnap = d.rotSnap; app.orbitSpeed = d.orbitSpeed;
        app.zoomSpeed = d.zoomSpeed; app.uiScale = d.uiScale; app.cacheMB = d.cacheMB; app.gizmoLocal = true;
        RenderSettings rd;
        s.grid = rd.grid; s.gridOpacity = rd.gridOpacity; s.gridReach = rd.gridReach; s.jointSize = rd.jointSize; s.jointsXRay = rd.jointsXRay;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Saved automatically.");
    ImGui::End();
}
