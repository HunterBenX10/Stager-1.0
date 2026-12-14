// Lighting panel.
#include "StagerApp.h"
#include "../app/Picking.h"

// Lights panel
// Lighting, in one place: the setup, every light, what the sky does, the background and floor.
// The page's contents: in its own window, or in the Properties when its Stage row is selected
// The sky light's settings (the Lighting panel, and the Scene panel's Properties when the sky is picked)
void skyLightFields(App& app) {
    RenderSettings& s = app.settings;
    int mode = s.hdri ? 2 : s.skyLighting ? 1 : 0;
    leftLabel("Sky");
    if (ImGui::RadioButton("None##sky", mode == 0)) { s.hdri = false; s.skyLighting = false; }
    ImGui::SameLine();
    if (ImGui::RadioButton("Studio##sky", mode == 1)) { s.hdri = false; s.skyLighting = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("HDRI##sky", mode == 2)) { s.skyLighting = true; if (app.envPath.empty()) hdriDialog(app); else s.hdri = true; }
    helpMarker("None: only your lights light the model.\nStudio: a soft gradient from above and a bounce from the floor.\nHDRI: a 360 photo of a real place lights the model and shows in reflections.");
    if (mode == 1) {
        lColor3("Sky colour", s.skyColor);
        lColor3("Floor bounce", s.groundColor);
        helpMarker("A soft, fixed colour from below (ambient). The live bounce from your lights is 'Bounce light' below.");
        lSliderFloat("Strength##sky", &s.ambient, 0.0f, 2.0f);
    } else if (mode == 2) {
        leftLabel("Image");
        if (ImGui::Button(app.envPath.empty() ? "Load .hdr..." : s.hdriName, ImVec2(-FLT_MIN, 0))) hdriDialog(app);
        helpMarker("An equirectangular .hdr photo (free ones at polyhaven.com).");
        lSliderFloat("Strength##hdri", &s.hdriIntensity, 0.0f, 5.0f);
        lSliderFloat("Rotation##hdri", &s.hdriRotation, -180.0f, 180.0f, "%.0f deg");
        // the sky as the backdrop too (Marmoset keeps these on its Sky)
        lCheckbox("Show as background", &s.hdriBackground);
        if (s.hdriBackground) lSliderFloat("Background blur", &s.hdriBlur, 0.0f, 1.0f);
    }
    {
        int b = s.bounce > 200 ? 100 : s.bounce;
        if (lSliderInt("Bounce light", &b, 0, 200, "%d%%")) s.bounce = (uint8_t)std::clamp(b, 0, 200);
        helpMarker("Live bounce: your lights hit the floor (or the studio backdrop) and that light comes back up onto the model,\nin the floor's colour, darker where the model's own shadow lies. It follows the lights as you move them.\nReal-time only (ray tracing bounces light for real). Needs 'Sky lights the model'.");
    }
    lSliderFloat("Reflections", &s.reflections, 0.0f, 2.0f);
}

void lightsPanel(App& app) {
    RenderSettings& s = app.settings;
    const float dpi = ImGui::GetStyle().FontScaleDpi;

    // 1. Setup: a starting point, and how the lights move
    {
        leftLabel("Setup");
        if (ImGui::BeginCombo("##setup", kPresetNames[std::clamp(g_lastPreset, 0, kPresetCount - 1)])) {
            for (int i = 0; i < kPresetCount; i++) {
                if (ImGui::Selectable(kPresetNames[i], g_lastPreset == i)) applyPreset(app, i);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPresetTips[i]);
            }
            ImGui::EndCombo();
        }
        helpMarker("A lighting setup: the key / fill / rim lights, sky and background. Pick one, then change anything below.\nIt doesn't change the renderer (real-time / ray traced / stylized).");
        // Where the lights live - one switch for the whole rig, as buttons so it's plain to see
        int follow = s.lightsFollowCamera ? 1 : s.lightsFollowModel ? 2 : 0;
        leftLabel("Lights move with");
        const char* fl[] = { "Nothing", "Camera", "Model" };
        const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        for (int k = 0; k < 3; k++) {
            if (k) ImGui::SameLine();
            const bool cur = follow == k;
            if (cur) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
            if (ImGui::Button(fl[k], ImVec2(bw, 0))) { s.lightsFollowCamera = k == 1; s.lightsFollowModel = k == 2; }
            if (cur) ImGui::PopStyleColor();
        }
        g_labelPending = false;
        helpMarker("Nothing: the lights stay put, like a real studio (the default).\nCamera: the side you look at stays lit.\nModel: the whole setup turns with the character (its rotation and the turntable).\nTip: Shift + left-drag in the viewport turns the key light.");
        // single lights set to follow the model on their own
        int own = (s.key.follow ? 1 : 0) + (s.fill.follow ? 1 : 0) + (s.rim.follow ? 1 : 0);
        for (int i = 0; i < s.lightCount; i++) own += s.lights[i].follow ? 1 : 0;
        if (own > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.3f, 1), "%d light%s turn%s with the model", own, own == 1 ? "" : "s", own == 1 ? "s" : "");
            ImGui::SameLine();
            if (ImGui::SmallButton("Keep them still")) {
                s.key.follow = s.fill.follow = s.rim.follow = false;
                for (int i = 0; i < s.lightCount; i++) s.lights[i].follow = false;
            }
        }
    }

    // 2. Lights: one row each - on/off, name (click to edit on the left), brightness
    if (beginSection("Lights")) {
        auto row = [&](const char* id, int icon, const char* name, bool* on, float* intensity, float* color, bool selected, App::SelKind kind, int index) {
            ImGui::PushID(id);
            ImGui::Checkbox("##on", on);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On / off");
            ImGui::SameLine();
            iconImage(icon, ImGui::GetTextLineHeight());
            ImGui::SameLine();
            float rest = ImGui::GetContentRegionAvail().x;
            float nameW = std::max(60.0f * dpi, rest * 0.42f);
            if (ImGui::Selectable(name, selected, 0, ImVec2(nameW, 0))) selectItem(app, kind, index);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Click to edit it (direction, softness...) in Transform on the left, or with the gizmo.");
            ImGui::SameLine();
            ImGui::ColorEdit3("##c", color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::SliderFloat("##i", intensity, 0.0f, 10.0f, "%.2f");
            ImGui::PopID();
        };
        const char* names[3] = { "Key", "Fill", "Rim" };
        LightSettings* st[3] = { &s.key, &s.fill, &s.rim };
        for (int i = 0; i < 3; i++) {
            if (st[i]->removed) continue;
            char id[8]; snprintf(id, sizeof(id), "s%d", i);
            row(id, Icon_sun, names[i], &st[i]->enabled, &st[i]->intensity, st[i]->color, app.selKind == App::SelStudioLight && app.selIndex == i, App::SelStudioLight, i);
        }
        for (int i = 0; i < s.lightCount; i++) {
            ExtraLight& l = s.lights[i];
            char id[8]; snprintf(id, sizeof(id), "e%d", i);
            row(id, lightIcon(l.type), l.name, &l.enabled, &l.intensity, l.color,
                app.selKind == App::SelLight && app.selIndex == i, App::SelLight, i);
        }
        if (ImGui::Button("+ Add light")) ImGui::OpenPopup("##addlightpop");
        {
            bool anyStudio = false;
            for (int i = 0; i < 3; i++) if (st[i] && !st[i]->removed) anyStudio = true;
            if (anyStudio) {
                ImGui::SameLine();
                if (ImGui::Button("Make lights editable")) {
                    int n = convertStudioLights(app);
                    showToast(app, std::to_string(n) + " preset lights turned into normal lights - move, rotate and scale them freely");
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turns the preset's key/fill/rim into ordinary lights you can move, rotate, scale, rename and delete");
            }
        }
        if (ImGui::BeginPopup("##addlightpop")) {
            if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
            if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
            if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
            if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
            for (int i = 0; i < 3; i++)
                if (st[i]->removed) {
                    std::string l = std::string(names[i]) + " light (bring back)";
                    if (ImGui::MenuItem(l.c_str())) st[i]->removed = false;
                }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Shadows", &s.shadows);
        endSection();
    }

    // 3. Sky: soft light from all around (none, the studio gradient, or an HDRI photo)
    if (beginSection("Sky light")) {
        skyLightFields(app);
        endSection();
    }

    // 4. Background & floor (what's behind the model; the floor only catches shadows unless shown)
    if (beginSection("Background & floor")) {
        const char* names[] = { "Studio (backdrop)", "Dark", "Off-white", "Navy (reel)", "Custom" };
        const int toPreset[] = { 5, 0, 2, 3, 4 };
        int preset = s.bgPreset == 5 ? 0 : s.bgPreset == 0 ? 1 : s.bgPreset == 2 ? 2 : s.bgPreset == 3 ? 3 : 4;
        if (s.hdri && s.hdriBackground) ImGui::TextDisabled("The HDRI is the background (Sky light > Show as background)");
        if (!(s.hdri && s.hdriBackground)) {
            if (lCombo("Background", &preset, names, 5)) setBackground(s, toPreset[preset]);
            helpMarker("Studio: a seamless paper backdrop mesh that curves up behind the character, and a mirror ball, in a dark room.\nThe backdrop is a locked prop in the Scene panel - give it any material in the Materials panel.\nDark: the plain dark gradient.");
            int* toCustom = s.bgPreset == 5 ? nullptr : &s.bgPreset;
            lColor3(s.bgPreset == 5 ? "Room top" : "Top colour", s.bgTop, toCustom);
            lColor3(s.bgPreset == 5 ? "Room bottom" : "Bottom colour", s.bgBottom, toCustom);
        }
        lSliderFloat("Vignette", &s.vignette, 0.0f, 1.0f);
        bool floor = s.floorStyle == 1;
        if (s.bgPreset == 5) {
            bool mb = mirrorBallShown(app);
            if (lCheckbox("Mirror ball", &mb)) setMirrorBall(app, mb);
            helpMarker("A chrome reference ball beside the character: shows where every light sits.\nIt's a prop - move it with the gizmo. Add > Shape has a matte grey ball too.");
            int bd = -1;
            for (int i = 0; i < (int)app.scene.meshes.size(); i++) if (app.scene.meshes[i].stage == 1 && !app.scene.meshes[i].deleted) { bd = i; break; }
            if (bd >= 0 && !app.scene.meshes[bd].parts.empty()) {
                const int mi = app.scene.meshes[bd].parts[0].material;
                if (mi >= 0 && mi < (int)app.scene.materials.size()) {
                    Material& bm = app.scene.materials[mi];
                    lColor3("Backdrop colour", bm.baseColor);
                    lSliderFloat("Backdrop roughness", &bm.roughness, 0.04f, 1.0f);
                }
                if (ImGui::Button("Fit backdrop to character", ImVec2(-1, 0))) {
                    Mesh& m = app.scene.meshes[bd];
                    updateBounds(app);
                    const float k = std::max(1.0f, (app.boundsMax.y - app.boundsMin.y) / 1.8f);
                    const Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
                    Mat4 sc = Mat4::identity(); sc.m[0][0] = sc.m[1][1] = sc.m[2][2] = k;
                    m.userXform = translation(Vec3(c.x, app.scene.groundHeight, c.z)) * sc;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Centres the backdrop under the character again and sizes it to them.");
            }
        } else {
        if (lCheckbox("Show floor", &floor)) s.floorStyle = floor ? 1 : 0;
        helpMarker("An endless floor that melts into the background. Off = invisible, it only catches the shadow.");
        lCheckbox("Floor shadow", &s.groundShadow);
        if (s.groundShadow) lSliderFloat("Shadow strength", &s.groundShadowOpacity, 0.0f, 1.0f);
        }
        if (s.floorStyle == 1 && s.bgPreset != 5) {
            {
                bool link = s.floorLink == 1;
                if (lCheckbox("Floor = bottom colour", &link)) s.floorLink = link ? 1 : 0;
                helpMarker("On: the floor is the background's bottom colour, shaded the same, so they always match\n(only shadows and the spotlight show on it). Off: pick its own colour and how it's lit.");
                if (!link) {
                    lColor3("Floor colour", s.floorColor);
                    bool match = s.floorMatch == 1;
                    if (lCheckbox("Match background", &match)) s.floorMatch = match ? 1 : 0;
                    helpMarker("On: the floor shows the colour you picked whatever the lights do. Off: it's lit by your lights.");
                }
            }
            lSliderFloat("Floor spotlight", &s.floorPool, 0.0f, 1.0f);
            helpMarker("Darkens the floor away from the model, like a stage spot. 0 = evenly lit.");
            lSliderFloat("Floor reach", &s.floorFog, 2.0f, 40.0f, s.floorFog >= 39.5f ? "endless" : "%.0fx model");
            helpMarker("How far the floor goes before it melts into the background. All the way right: endless, to the horizon.");
            lSliderFloat("Atmosphere", &s.atmosphere, 0.0f, 1.0f);
            helpMarker("How quickly the floor fades into the background past its reach.");
            lSliderFloat("Grid lines", &s.floorLines, 0.0f, 1.5f);
            lSliderFloat("Tile size", &s.floorTile, 0.1f, 5.0f, "%.2f m");
            helpMarker("Size of the floor's grid squares (the checker and lines scale with it).");
        }
        endSection();
    }

    // 5. Shadow quality (rarely needed)
    if (beginSection("Shadow quality", false)) {
        lSliderFloat("Key softness", &s.key.softness, 0.0f, 60.0f, "%.1f deg");
        helpMarker("Size of the key light. Bigger = softer shadows (ray tracing uses each light's own size).");
        const int shadowValues[] = { 512, 1024, 2048, 4096 };
        const char* shadowNames[] = { "512", "1024", "2048", "4096" };
        int shIdx = 2;
        for (int i = 0; i < 4; i++) if (s.shadowSize == shadowValues[i]) shIdx = i;
        if (lCombo("Shadow map", &shIdx, shadowNames, 4)) s.shadowSize = shadowValues[shIdx];
        helpMarker("Real-time shadow sharpness. 1024 is fast, 4096 is crisp.");
        lSliderFloat("Highlight softness", &s.highlightSoftness, -0.5f, 0.5f, "%+.2f");
        helpMarker("Softens (+) or sharpens (-) the highlights on every material at once.");
        endSection();
    }
}

void lightsWindow(App& app) {
    if (!app.showLook) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###lights") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_LIGHT, "Lighting###lights"), &app.showLook)) { ImGui::End(); return; }
    lightsPanel(app);
    ImGui::End();
}
