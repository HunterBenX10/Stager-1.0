// Camera panel (Marmoset-style groups): Lens, Depth of field, Exposure, Lens effects, Safe frame.
#include "StagerApp.h"

static float fovDegFromFocal(float mm) { return 2.0f * std::atan(12.0f / std::max(mm, 1.0f)) * 180.0f / kPi; }   // vertical, 24 mm sensor height
static float focalFromFovDeg(float deg) { return 12.0f / std::tan(std::clamp(deg, 1.0f, 170.0f) * kPi / 360.0f); }

void cameraPanel(App& app) {
    RenderSettings& s = app.settings;
    if (beginSection("Lens")) {
        static const char* proj[] = { "Perspective", "Orthographic" };
        int p = app.orthoView ? 1 : 0;
        if (lCombo("Projection", &p, proj, 2)) app.orthoView = p == 1;
        if (!app.orthoView) {
            lSliderFloat("Focal length", &app.orbit.focalLength, 12.0f, 300.0f, "%.0f mm", ImGuiSliderFlags_Logarithmic);
            float fov = fovDegFromFocal(app.orbit.focalLength);
            if (lSliderFloat("Field of view", &fov, 5.0f, 120.0f, "%.1f\xC2\xB0")) app.orbit.focalLength = focalFromFovDeg(fov);
            leftLabel("Presets");
            for (int mm : { 24, 35, 50, 85, 135 }) {
                char b[16]; snprintf(b, sizeof(b), "%d", mm);
                if (ImGui::SmallButton(b)) app.orbit.focalLength = (float)mm;
                ImGui::SameLine();
            }
            ImGui::NewLine();
            g_labelPending = false;
        }
        endSection();
    }
    if (beginSection("Depth of field", s.dof)) {
        lCheckbox("Enabled", &s.dof);
        if (s.dof) {
            static const char* fm[] = { "The model", "Distance" };
            int mode = s.focusDistance <= 0.0f ? 0 : 1;
            if (lCombo("Focus on", &mode, fm, 2)) s.focusDistance = mode == 0 ? 0.0f : std::max(0.1f, length((app.boundsMin + app.boundsMax) * 0.5f - buildCamera(app, 1.0f).position));
            if (mode == 1) {
                leftLabel("Distance");
                const float pickW = ImGui::GetFrameHeight() * 1.3f;
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - pickW - ImGui::GetStyle().ItemSpacing.x);
                ImGui::SliderFloat("##fd", &s.focusDistance, 0.02f, 50.0f, "%.2f m", ImGuiSliderFlags_Logarithmic);
                g_labelPending = false;
                ImGui::SameLine();
                if (g_pickFocus) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
                if (ImGui::Button("\xEE\xA0\x9D##pickfocus", ImVec2(pickW, 0))) g_pickFocus = !g_pickFocus;   // location-pin glyph
                if (g_pickFocus) ImGui::PopStyleColor();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Pick the focus: click a point in the viewport");
            } else {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
                if (ImGui::SmallButton("Pick a point instead")) { s.focusDistance = 1.0f; g_pickFocus = true; }
            }
            lSliderFloat("Aperture", &s.fStop, 1.0f, 22.0f, "f/%.1f", ImGuiSliderFlags_Logarithmic);
            helpMarker("f/1.4: a creamy, very blurred background. f/8 - f/16: most things sharp.");
        }
        endSection();
    }
    if (beginSection("Exposure")) {
        lSliderFloat("Exposure", &s.exposure, 0.1f, 4.0f);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) s.exposure = 1.0f;
        static const char* tm[] = { "Linear", "Filmic (ACES)" };
        int t = s.aces ? 1 : 0;
        if (lCombo("Tone mapping", &t, tm, 2)) s.aces = t == 1;
        endSection();
    }
    if (beginSection("Lens effects", s.chromatic > 0 || s.lensFlare > 0 || s.bloom > 0 || s.paperGrain > 0)) {
        lSliderFloat("Bloom", &s.bloom, 0.0f, 2.0f);
        if (s.bloom > 0) lSliderFloat("Bloom threshold", &s.bloomThreshold, 0.3f, 1.0f);
        lSliderFloat("Lens flare", &s.lensFlare, 0.0f, 1.0f);
        if (s.lensFlare > 0.0f) lSliderFloat("Flare threshold", &s.flareThreshold, 0.3f, 0.98f);
        lSliderFloat("Chromatic aberration", &s.chromatic, 0.0f, 1.0f);
        lSliderFloat("Vignette", &s.vignette, 0.0f, 1.0f);
        lSliderFloat("Grain", &s.paperGrain, 0.0f, 1.0f);
        endSection();
    }
    if (beginSection("Safe frame", app.matchRenderAspect)) {
        lCheckbox("Show render frame", &app.matchRenderAspect);
        helpMarker("Shows exactly what a render at the Render tab's size will include.");
        endSection();
    }
}

void cameraWindow(App& app) {
    if (!app.showCamera) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###camera") == 0) { ImGui::SetNextWindowFocus(); g_focusTab = nullptr; }
    if (!ImGui::Begin(IL(IC_CAMERA, "Camera###camera"), &app.showCamera)) { ImGui::End(); return; }
    cameraPanel(app);
    ImGui::End();
}
