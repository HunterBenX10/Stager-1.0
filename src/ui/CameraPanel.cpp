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
                if (ImGui::SmallButton("Pick a point instead")) { s.focusDistance = 1.0f; g_pickFocus = true; }
            }
            lSliderFloat("Aperture", &s.fStop, 1.0f, 22.0f, "f/%.1f", ImGuiSliderFlags_Logarithmic);
            helpMarker("f/1.4: a creamy, very blurred background. f/8 - f/16: most things sharp.");
            // the bokeh's shape: the lens aperture's blades (Marmoset: Aperture shape)
            {
                leftLabel("Bokeh");
                static const int bl[6] = { 0, 5, 6, 7, 8, 9 };
                static const char* bn[6] = { "Round", "5", "6", "7", "8", "9" };
                const float w6 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 5) / 6;
                for (int b = 0; b < 6; b++) {
                    if (b) ImGui::SameLine();
                    const bool on = g_lens.bokehBlades == bl[b];
                    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                    if (ImGui::Button(bn[b], ImVec2(w6, 0))) g_lens.bokehBlades = bl[b];
                    if (on) ImGui::PopStyleColor();
                }
                g_labelPending = false;
                helpMarker("The aperture's blade count: a round disc, or a 5-9 sided polygon (the shape of out-of-focus highlights)");
                if (g_lens.bokehBlades >= 3) {
                    lSliderInt("Blades", &g_lens.bokehBlades, 3, 12);
                    lSliderFloatR("Blade rotation", &g_lens.bokehRotation, 0.0f, 0.0f, 360.0f, "%.0f deg");
                    lSliderFloatR("Roundness", &g_lens.bokehRoundness, 0.0f, 0.0f, 1.0f, "%.2f");
                }
            }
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
    // colour correction of the final image (Marmoset's camera Color), each with a reset arrow
    if (beginSection("Color", g_lens.ccOn())) {
        lSliderFloatR("Brightness", &g_lens.ccBrightness, 1.0f, 0.0f, 2.0f, "%.2f");
        lSliderFloatR("Contrast", &g_lens.ccContrast, 1.0f, 0.0f, 2.0f, "%.2f");
        lSliderFloatR("Saturation", &g_lens.ccSaturation, 1.0f, 0.0f, 2.0f, "%.2f");
        lSliderFloatR("Hue", &g_lens.ccHue, 0.0f, -180.0f, 180.0f, "%.0f deg");
        lSliderFloatR("Temperature", &g_lens.ccTemperature, 0.0f, -1.0f, 1.0f, "%.2f");
        helpMarker("Cooler (blue) to warmer (orange)");
        lSliderFloatR("Tint", &g_lens.ccTint, 0.0f, -1.0f, 1.0f, "%.2f");
        helpMarker("Green to magenta");
        endSection();
    }
    if (beginSection("Lens effects", s.chromatic > 0 || s.lensFlare > 0 || s.bloom > 0 || s.paperGrain > 0)) {
        lSliderFloat("Bloom", &s.bloom, 0.0f, 2.0f);
        if (s.bloom > 0) {
            lSliderFloat("Bloom threshold", &s.bloomThreshold, 0.3f, 1.0f);
            lSliderFloatR("Bloom size", &g_lens.bloomSize, 0.5f, 0.0f, 1.0f, "%.2f");
            helpMarker("Tight glow around bright spots, up to a wide soft haze");
            lColor3("Bloom color", g_lens.bloomColor);
        }
        lSliderFloat("Lens flare", &s.lensFlare, 0.0f, 1.0f);
        if (s.lensFlare > 0.0f && subFold("Flare", true)) {
            lSliderFloat("Flare threshold", &s.flareThreshold, 0.3f, 0.98f);
            lSliderInt("Ghosts", &g_lens.flareGhosts, 0, 8);
            if (g_lens.flareGhosts > 0) {
                lSliderFloatR("Ghost spacing", &g_lens.flareSpacing, 0.38f, 0.05f, 1.0f, "%.2f");
                lSliderFloatR("Chromatic", &g_lens.flareChromatic, 0.4f, 0.0f, 1.0f, "%.2f");
            }
            lSliderFloatR("Halo", &g_lens.flareHalo, 0.8f, 0.0f, 2.0f, "%.2f");
            {
                leftLabel("Streaks");
                static const int sv[5] = { 0, 1, 2, 3, 4 };
                static const char* sn[5] = { "None", "One", "Cross", "6-star", "8-star" };
                const float w5 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 4) / 5;
                for (int b = 0; b < 5; b++) {
                    if (b) ImGui::SameLine();
                    const bool on = g_lens.flareStreaks == sv[b];
                    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                    if (ImGui::Button(sn[b], ImVec2(w5, 0))) g_lens.flareStreaks = sv[b];
                    if (on) ImGui::PopStyleColor();
                }
                g_labelPending = false;
            }
            if (g_lens.flareStreaks > 0) {
                lSliderFloatR("Streak amount", &g_lens.flareStreakAmount, 0.5f, 0.0f, 2.0f, "%.2f");
                lSliderFloatR("Streak length", &g_lens.flareStreakLength, 0.5f, 0.05f, 2.0f, "%.2f");
                lSliderFloatR("Streak angle", &g_lens.flareStreakAngle, 0.0f, -90.0f, 90.0f, "%.0f deg");
            }
            lColor3("Flare tint", g_lens.flareTint);
        }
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
    if (g_focusTab && std::strcmp(g_focusTab, "###camera") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_CAMERA, "Camera###camera"), &app.showCamera)) { ImGui::End(); return; }
    cameraPanel(app);
    ImGui::End();
}
