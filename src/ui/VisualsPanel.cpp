// Visuals panel: renderer, style, display and background.
#include "StagerApp.h"

// Visuals panel: style, renderer, display, background, environment, joints, performance
// The page's contents: in its own window, or in the Properties when its Stage row is selected
void visualsPanel(App& app) {
    RenderSettings& s = app.settings;

    if (beginSection("Style & renderer")) {
        leftLabel("Style");
        // Three looks, one choice: real-time PBR, ray traced (path traced) PBR, or toon
        if (ImGui::RadioButton("Real-time##style", s.mode == 0 && !s.rayTraced)) { s.mode = 0; s.rayTraced = false; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Realistic materials drawn instantly every frame - fast enough to scrub and play.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Ray traced##style", s.mode == 0 && s.rayTraced)) { s.mode = 0; setRayTraced(app, true); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Path traced lighting: soft shadows from every light's size, real reflections and bounce light.\n"
                              "The image refines while nothing moves.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Stylized##style", s.mode == 1)) { s.mode = 1; s.rayTraced = false; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Toon shading: flat tones, rim light and outlines.");
        if (s.rayTraced && s.mode == 0) {
            if (app.renderer.rtPreparing()) ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.47f, 1.0f), "Preparing the ray tracer...");
            else ImGui::TextDisabled("Ray tracing settings: the Render panel");
        }
        lCheckbox("Textures", &s.textures);
        helpMarker("Show texture maps. Off = plain material colours (cut-out hair still works).");
        lCheckbox("Clay override", &s.clay);
        helpMarker("Every material becomes one clay colour, like an animation playblast.");
        if (s.clay) {
            lColor3("Clay colour", s.clayColor);
            lSliderFloat("Clay roughness", &s.clayRoughness, 0.0f, 1.0f);
        }
        endSection();
    }
    if (beginSection("Display")) {
        int sm = shadingMode(s);
        const char* shades[] = { "Wireframe (4)", "Shaded (5)", "Textured (6)" };
        if (lCombo("Shading", &sm, shades, 3)) setShadingMode(s, sm);
        helpMarker("Like Maya: 4 wireframe, 5 shaded without textures, 6 textured.");
        bool wos = s.wireframe == 1;
        if (s.wireframe != 2 && lCheckbox("Wireframe on shaded", &wos)) s.wireframe = wos ? 1 : 0;
        lColor3("Wire colour", s.wireColor);
        lSliderFloat("Wire opacity", &s.wireOpacity, 0.05f, 1.0f);
        helpMarker("How solid the wireframe lines are. Lines behind other surfaces stay hidden.");
        endSection();
    }
    if (beginSection("Motion smear", s.smear)) {
        lCheckbox("Smear fast motion", &s.smear);
        helpMarker("2D animation smear frames in 3D: the parts that move fastest stretch back along their motion,\n"
                   "in jagged bands like speed lines. Automatic - it follows the animation. Real-time renderer.");
        if (s.smear) {
            lSliderFloat("Strength##smear", &s.smearStrength, 0.0f, 3.0f);
            lSliderFloat("Trail length", &s.smearLength, 0.5f, 8.0f, "%.1f frames");
            lSliderFloat("Starts at", &s.smearThreshold, 0.0f, 0.1f, "%.3f m/frame");
            helpMarker("How fast a part must move before it smears. Raise it so only the fastest swings (fists, feet) smear.");
            lSliderFloat("Jaggedness", &s.smearJagged, 0.0f, 1.0f);
            helpMarker("0: a smooth stretched trail. 1: zig-zag bands of different lengths (the 'seismograph' look).");
            lSliderFloat("Bands", &s.smearDensity, 2.0f, 60.0f, "%.0f per m");
            {
                const bool meshSel = app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
                const bool has = meshSel && smearSet(app.scene.meshes[app.selIndex]) >= 0;
                ImGui::BeginDisabled(!meshSel);
                if (ImGui::Button(app.paint.active && app.paint.target == 1 ? "Painting... (Done)" : has ? "Paint smear mask" : "Paint where it smears")) {
                    if (app.paint.active) endPaint(app); else startPaint(app, app.selIndex, 1);
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip(meshSel ? "Paint on the selected mesh where the smear may stretch it:\nwhite smears, black stays put (the face, a weapon...)." : "Select a mesh first.");
                if (has) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Remove mask")) {
                        Mesh& m = app.scene.meshes[app.selIndex];
                        int k = smearSet(m);
                        const size_t sets = m.colorSetNames.size();
                        if (m.colors.size() >= m.vertices.size() * sets * 4) {
                            std::vector<float> c;
                            c.reserve(m.vertices.size() * (sets - 1) * 4);
                            for (size_t v = 0; v < m.vertices.size(); v++) for (size_t q = 0; q < sets; q++) if ((int)q != k) c.insert(c.end(), &m.colors[(v * sets + q) * 4], &m.colors[(v * sets + q) * 4] + 4);
                            m.colors.swap(c);
                        }
                        m.colorSetNames.erase(m.colorSetNames.begin() + k);
                        if (app.selIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[app.selIndex].colorSet > k) app.physics.clothMeshes[app.selIndex].colorSet--;
                        app.renderer.uploadSmearMask(app.scene, app.selIndex);
                    }
                }
            }
        }
        endSection();
    }
    if (beginSection("Stylized", s.mode == 1)) {
        lSliderInt("Tones", &s.toonBands, 2, 3);
        lSliderFloat("Edge softness", &s.toonSoftness, 0.0f, 0.3f);
        lColor3("Shadow tint", s.toonShadowTint);
        helpMarker("The colour the shade takes: multiplied with each material. Try a blue or purple for a painted look.");
        lCheckbox("Two shadow tones", &s.toonTwoTone);
        helpMarker("A second, deeper tone in the core of the shadow and in cast shadows, like a painted cel.");
        if (s.toonTwoTone) {
            lColor3("Deep tone", s.toonDeepTint);
            lSliderFloat("Deep starts", &s.toonDeepStart, 0.0f, 1.0f);
            lCheckbox("Cast shadows deep", &s.toonCastDeep);
        }
        lSliderFloat("Light colour in shade", &s.toonColorBleed, 0.0f, 1.0f);
        helpMarker("The key light's colour bleeds into the shadows (an orange key gives warm shade).");
        lSliderFloat("Rim width", &s.rimWidth, 0.0f, 1.0f);
        lSliderFloat("Rim softness", &s.rimSoftness, 0.005f, 0.4f);
        lSliderFloat("Rim strength", &s.rimStrength, 0.0f, 2.0f);
        lColor3("Rim colour", s.toonRimColor);
        helpMarker("Tints the rim light's own colour. The rim only shows where the Rim light is on.");
        lSliderFloat("Highlight size", &s.specSize, 0.0f, 1.0f);
        lSliderFloat("Highlight edge", &s.toonSpecSoftness, 0.0f, 0.2f);
        endSection();
    }
    if (beginSection("Look filter", s.filter > 0 || s.bloom > 0 || s.paperGrain > 0)) {
        lCombo("Filter", &s.filter, kFilterNames, IM_ARRAYSIZE(kFilterNames));
        helpMarker("A finishing pass over the whole image (like a compositor):\n"
                   "Painterly - Kuwahara: flattens detail into smooth paint strokes, keeps edges sharp (oil / gouache).\n"
                   "Halftone - shadows become printed dots.\nPosterize - a few flat tones.\n"
                   "Ink & paper - one ink colour in a few tones on paper, inked edges (a drawn look).\n"
                   "Comic dots - flat colours, Ben-Day dots in the shadows and ink lines (Spider-Verse style).");
        if (s.filter > 0) {
            lSliderFloat("Amount##filter", &s.filterStrength, 0.0f, 1.0f);
            if (s.filter == 1 || s.filter == 2 || s.filter == 5) lSliderFloat("Size##filter", &s.filterSize, 1.0f, 24.0f, "%.0f px");
            if (s.filter == 3 || s.filter == 4) lSliderFloat("Tones", &s.filterLevels, 2.0f, 10.0f, "%.0f");
            if (s.filter == 4) { lColor3("Ink colour", s.filterTint); lSliderFloat("Keep colour", &s.inkTint, 0.0f, 1.0f); }
        }
        lSliderFloat("Bloom", &s.bloom, 0.0f, 2.0f);
        helpMarker("Bright parts (rim lights, emissive) glow softly.");
        if (s.bloom > 0) lSliderFloat("Bloom threshold", &s.bloomThreshold, 0.3f, 1.0f);
        lSliderFloat("Paper grain", &s.paperGrain, 0.0f, 1.0f);
        helpMarker("Film / paper grain over the image.");
        endSection();
    }
    if (beginSection("Outlines (ink lines)", outlinesShown(s))) {
        { bool o = outlinesShown(s); if (lCheckbox("Outlines", &o)) setOutlines(s, o); }
        if (s.mode == 1) lCheckbox("In every renderer", &s.outlineEverywhere);
        lSliderFloat("Width", &s.outlineWidth, 0.0f, 8.0f, "%.1f px");
        lColor3("Colour##outline", s.outlineColor);
        helpMarker("Each object can have its own colour / width or no line: select it, Details > Outline.");
        lSliderFloat("Hand-drawn", &s.outlineWobble, 0.0f, 1.0f);
        helpMarker("The line gets thicker and thinner along its length, like pen pressure in a drawing.");
        if (s.outlineWobble > 0) lSliderFloat("Wobble scale", &s.outlineWobbleScale, 1.0f, 40.0f, "%.0f");
        lSliderFloat("Thinner far away", &s.outlineDepthThin, 0.0f, 1.0f);
        endSection();
    }
}

// Ray tracing settings (the Render panel): bounces, samples, the denoiser, status
void rayTracingFields(App& app) {
    RenderSettings& s = app.settings;
        if (s.mode == 1) ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "Ray tracing works with the Real-time materials only.");
        lSliderInt("Bounces", &s.rtBounces, 1, 8);
        helpMarker("How many times light bounces. 2-3 is plenty for characters; more is slower.");
        lSliderInt("Viewport samples", &s.rtMaxSamples, 16, 4096);
        helpMarker("The viewport stops refining here (and your GPU gets to rest).");
        lSliderFloat("Resolution scale", &s.rtScale, 0.25f, 1.0f, "%.2fx");
    lCheckbox("Fast while moving", &app.renderer.rtFastPreview);
    helpMarker("While the camera moves: half resolution and 2 bounces, so the view keeps up. Full quality a moment after it stops. Renders always use full quality.");
        helpMarker("Traces fewer pixels in the viewport and scales up. 0.5 is 4x faster.");
        {
            // the denoiser (Open Image Denoise, like Blender's): GPU on NVIDIA cards, CPU for the most detail
            Renderer& r = app.renderer;
            int dn = r.rtDenoise;
            const char* dns[] = { "Off", "GPU (fast)", "CPU (high detail)" };
            if (lCombo("Denoiser", &dn, dns, 3)) { r.rtDenoise = dn; r.rtRedenoise(); }
            helpMarker("Cleans the grain out of the ray-traced image (Intel Open Image Denoise, as in Blender).\nGPU: on an NVIDIA card, a fraction of a second. CPU: keeps the most fine detail and hair, slower.\nIt runs at 16, 64, 256... samples and when the samples are done; exports are denoised too.");
            if (r.rtDenoise > 0) {
                int q = r.rtDenoiseQuality;
                const char* qs[] = { "Fast", "Balanced", "High" };
                if (lCombo("Quality", &q, qs, 3)) { r.rtDenoiseQuality = q; r.rtRedenoise(); }
                lSliderFloat("Strength", &r.rtDenoiseStrength, 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemDeactivatedAfterEdit()) r.rtRedenoise();
                helpMarker("How much of the denoised image shows over the samples. Lower it at high sample counts\nif textures look too smooth (as in Marmoset).");
                if (!r.rtDenoiseStatus.empty()) ImGui::TextDisabled("%s", r.rtDenoiseStatus.c_str());
            }
        }
        leftLabel("Status");
        if (!app.renderer.rtError().empty()) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Unavailable");
        else ImGui::Text("%d / %d samples, %.0f ms each, %d tris", app.renderer.rtSampleCount(), s.rtMaxSamples, app.renderer.rtLastSampleMs, app.renderer.rtTriangles);
    
}

void visualsWindow(App& app) {
    if (!app.showVisuals) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###visuals") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_EYE, "Viewport###visuals"), &app.showVisuals)) { ImGui::End(); return; }
    visualsPanel(app);
    ImGui::End();
}
