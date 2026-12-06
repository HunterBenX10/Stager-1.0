// Material presets, material balls and the material editor.
#include "StagerApp.h"

void applyMaterialPreset(Material& m, int p) {
    std::string name = m.name;
    int tex[TexSlotCount];
    std::memcpy(tex, m.tex, sizeof(tex));
    int baseTex = m.texture;
    float base[4];
    std::memcpy(base, m.baseColor, sizeof(base));
    Material d;
    m = d;
    m.name = name; std::memcpy(m.tex, tex, sizeof(tex)); m.texture = baseTex; std::memcpy(m.baseColor, base, sizeof(base));
    m.preset = p;
    switch (p) {
    case 1: m.roughness = 0.45f; m.specular = 0.7f; m.subsurface = 0.6f; m.subsurfaceRadius = 0.6f;
            m.translucency = 0.5f; m.translucencyDepth = 0.02f; m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.35f; m.translucencyColor[2] = 0.22f; break;
    case 2: m.roughness = 0.22f; m.specular = 1.0f; break;
    case 3: m.metallic = 1.0f; m.roughness = 0.3f; break;
    case 4: m.roughness = 0.45f; m.coat = 1.0f; m.coatRoughness = 0.04f; break;
    case 5: m.roughness = 0.9f; m.specular = 0.3f; m.sheen = 0.5f; m.sheenRoughness = 0.6f; break;
    case 6: m.shading = 1; m.roughness = 0.6f; m.specular = 0.6f; m.alphaCutout = true; m.alphaToCoverage = true; m.doubleSided = true;
            m.subsurface = 0.3f; m.subsurfaceRadius = 0.5f; m.subsurfaceColor[0] = 0.85f; m.subsurfaceColor[1] = 0.55f; m.subsurfaceColor[2] = 0.35f;
            m.translucency = 0.5f; m.translucencyDepth = 0.05f;
            m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.85f; m.translucencyColor[2] = 0.65f; break;
    case 7:
        m.shading = 2; m.roughness = 0.35f; m.doubleSided = true; m.fresnel = 0.12f; m.fresnelPower = 4.0f; m.shCut = 0.0f;
        m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f;
        break;
    case 8: m.roughness = 0.05f; m.coat = 1.0f; m.coatRoughness = 0.02f; m.specular = 1.2f; break;
    case 9: m.roughness = 0.85f; m.specular = 0.2f; m.sheen = 1.0f; m.sheenRoughness = 0.3f; break;
    case 10: m.roughness = 0.08f; m.specular = 1.0f; m.thinFilm = 1.0f; m.thinFilmThickness = 450.0f; m.thinFilmIOR = 1.33f; break;
    case 11: m.metallic = 1.0f; m.roughness = 0.25f; m.thinFilm = 0.8f; m.thinFilmThickness = 300.0f; m.thinFilmIOR = 1.8f; break;
    case 12: m.transmission = 1.0f; m.ior = 1.5f; m.roughness = 0.04f; m.specular = 1.0f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 13: m.transmission = 1.0f; m.ior = 2.42f; m.dispersion = 0.6f; m.roughness = 0.03f; m.specular = 1.2f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 14: m.transmission = 1.0f; m.ior = 1.33f; m.roughness = 0.05f; m.glassTint[0] = 0.85f; m.glassTint[1] = 0.95f; m.glassTint[2] = 1.0f; m.doubleSided = true; break;
    default: break;
    }
}

static uint64_t materialKey(Material& m, const RenderSettings& s, size_t textureCount) {
    std::vector<uint8_t> blob;
    std::vector<std::shared_ptr<const App::SnapData>> refs;
    Archive ar; ar.buf = &blob; ar.refs = &refs;
    visitMaterial(ar, m);
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : blob) h = (h ^ b) * 1099511628211ull;
    for (float g : { m.transmission, m.ior, m.dispersion, m.glassTint[0], m.glassTint[1], m.glassTint[2] }) { uint32_t u; std::memcpy(&u, &g, 4); h = (h ^ u) * 1099511628211ull; }
    const uint8_t* p = (const uint8_t*)&s.key;
    for (size_t i = 0; i < sizeof(LightSettings) * 3; i++) h = (h ^ p[i]) * 1099511628211ull;
    float more[6] = { s.exposure, s.ambient, (float)s.mode, s.textures ? 1.0f : 0.0f, s.hdri ? s.hdriRotation : -1.0f, s.clay ? 1.0f : 0.0f };
    p = (const uint8_t*)more;
    for (size_t i = 0; i < sizeof(more); i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ^ (textureCount * 0x9E3779B97F4A7C15ull);
}

// Materials panel: material balls + editor
// Material panel layout (Marmoset): main groups are bars that always show; the rest are lighter fold-outs.
static void matMainHeading(const char* text) {
    ImGui::Spacing();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetFrameHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(58, 60, 66, 255), 3.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 8, p.y + (h - ImGui::GetFontSize()) * 0.5f));
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted(text);
    if (g_fontBold) ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + ImGui::GetStyle().ItemSpacing.y));
}

static bool matSection(const char* label, bool defaultOpen = false) {
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.34f, 0.35f, 0.39f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.40f, 0.41f, 0.46f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.42f, 0.43f, 0.48f, 1));
    bool open = ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopStyleColor(3);
    if (open) ImGui::Indent(4.0f);
    return open;
}

static void matSectionEnd() { ImGui::Unindent(4.0f); ImGui::Spacing(); }

static void materialEditor(App& app, Material& m) {
    {
        leftLabel("Preset");
        if (ImGui::BeginCombo("##preset", m.preset >= 0 && m.preset < IM_ARRAYSIZE(kMaterialPresets) ? kMaterialPresets[m.preset] : "Apply a preset...")) {
            for (int i = 0; i < IM_ARRAYSIZE(kMaterialPresets); i++)
                if (ImGui::Selectable(kMaterialPresets[i], m.preset == i)) applyMaterialPreset(m, i);
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("Presets set the shading model too: Hair (realistic) and Stylized hair switch to their own hair shaders;\nevery other preset uses the standard one.");
    }
    // Marmoset-style: the main groups always show (Surface, Texture Maps), the rest fold away.
    const bool hairModel = m.shading == 1, stylized = m.shading == 2;
    auto notFor = [&](bool off, const char* why) {
        if (off) { ImGui::BeginDisabled(); }
        return [off, why]() { if (off) { ImGui::EndDisabled(); ImGui::TextDisabled("%s", why); } };
    };
    {
        const char* models[] = { "Standard (PBR)", "Hair (realistic)", "Hair (stylized)" };
        int sm = std::clamp(m.shading, 0, 2);
        if (lCombo("Shading model", &sm, models, 3)) m.shading = sm;
        helpMarker("Every material has the same settings. The hair models read the strands from the UVs;\nwhat a model doesn't use is greyed out.");
    }
    matMainHeading("Surface");
    lColor3("Base colour", m.baseColor);
    textureSlot(app, m, "Base colour map", TexBase, true, "Albedo / diffuse colour (sRGB).");
    if (m.texture >= 0) lCheckbox("Use maps", &m.useTexture);
    lSliderFloat("Roughness", &m.roughness, 0.04f, 1.0f);
    helpMarker("0 = sharp mirror-like highlight, 1 = broad chalky sheen. For hair: how wide the shine is.");
    { auto done = notFor(m.shading != 0, "(metal: Standard model only)"); lSliderFloat("Metallic", &m.metallic, 0.0f, 1.0f); done(); }
    lSliderFloat("Specular", &m.specular, 0.0f, 2.0f);
    helpMarker("How strong the highlight and reflections are (hair: the shine).");

    matMainHeading("Texture Maps");
    textureSlot(app, m, "Normal map", TexNormal, false, "Tangent-space normal map (the purple-blue one).");
    if (m.tex[TexNormal] >= 0) {
        lSliderFloat("Normal strength", &m.normalStrength, 0.0f, 2.0f);
        leftLabel("Flip");
        bool fx = m.normalFlip & 1, fz = (m.normalFlip & 2) != 0;
        if (ImGui::Checkbox("X##nfx", &fx)) m.normalFlip = (uint8_t)((m.normalFlip & ~1) | (fx ? 1 : 0));
        ImGui::SameLine(); ImGui::Checkbox("Y (DirectX)##nfy", &m.normalFlipY);
        ImGui::SameLine(); if (ImGui::Checkbox("Z##nfz", &fz)) m.normalFlip = (uint8_t)((m.normalFlip & ~2) | (fz ? 2 : 0));
        g_labelPending = false;
        helpMarker("Flip a channel of the normal map: Y for DirectX-style maps (Unreal, some Substance exports), X / Z for maps baked with other axes.");
    }
    textureSlot(app, m, "Packed ORM", TexORM, false, "AO in red, roughness in green, metallic in blue (Unreal / glTF style).");
    textureSlot(app, m, "Roughness map", TexRoughness, false, "Greyscale roughness (white = rough).");
    { auto done = notFor(m.shading != 0, ""); textureSlot(app, m, "Metallic map", TexMetallic, false, "Greyscale metal mask (white = metal)."); if (m.shading != 0) ImGui::EndDisabled(); (void)done; }
    textureSlot(app, m, "AO map", TexAO, false, "Ambient occlusion (dark in creases).");
    if (m.tex[TexAO] >= 0 || m.tex[TexORM] >= 0) lSliderFloat("AO strength", &m.aoStrength, 0.0f, 1.0f);

    if (hairModel && matSection("Hair strands", true)) {
        const char* dirs[] = { "Along U", "Along V" };
        lCombo("Strand direction", &m.hairDirection, dirs, 2);
        helpMarker("Which way the hair runs on the card's UVs (V for most hair cards: root at the top, tips at the bottom).");
        lSliderFloat("Anisotropy direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f deg");
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
        helpMarker("Turns the stretched highlight on the surface: 0 runs along the strands, +-90 runs across them. Right-click: reset.");
        lSliderFloat("Highlight shift", &m.hairShift, -0.5f, 0.5f);
        helpMarker("Moves the white highlight up or down the strand.");
        lSliderFloat("Second highlight", &m.hairSecondary, 0.0f, 2.0f);
        lSliderFloat("Second shift", &m.hairShift2, -0.5f, 0.5f);
        helpMarker("The wider, coloured highlight from light passing through the hair.");
        matSectionEnd();
    }
    if (stylized) {
        if (matSection("Clumps", true)) {
            const char* dirs[] = { "Along U", "Along V" };
            lCombo("Strand direction", &m.hairDirection, dirs, 2);
            lSliderFloat("Anisotropy direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f deg");
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
            lSliderFloat("Clumps", &m.shStrands, 1.0f, 24.0f, "%.0f");
            helpMarker("How many clumps across each card. Each one gets its own rounded shape, shade and tip.");
            lSliderFloat("Roundness", &m.shGroove, 0.0f, 1.5f);
            lSliderFloat("Colour variation", &m.shColorVariation, 0.0f, 0.4f);
            matSectionEnd();
        }
        if (matSection("Shine band")) {
            lColor3("Shine colour", m.shShineColor);
            lSliderFloat("Shine strength", &m.shShine, 0.0f, 3.0f);
            lSliderFloat("Shine crispness", &m.shShineSharp, 0.0f, 1.0f);
            helpMarker("0 = soft glossy highlight, 1 = crisp toon band.");
            lSliderFloat("Shine position", &m.hairShift, -0.5f, 0.5f);
            matSectionEnd();
        }
        if (matSection("Tips")) {
            lSliderFloat("Cut length", &m.shCut, 0.0f, 1.0f);
            helpMarker("How far up the card the tips are cut into points (hair cards). Leave at 0 on a sculpted hair mesh.");
            lSliderFloat("Cut variation", &m.shCutVariation, 0.0f, 1.0f);
            lSliderFloat("Pointiness", &m.shCutPointy, 0.1f, 4.0f);
            lCheckbox("Flip (tips at the other end)", &m.shFlipV);
            lCheckbox("Show strand map", &m.shDebug);
            matSectionEnd();
        }
        if (matSection("Colour gradient")) {
            lCheckbox("Gradient", &m.shGradient);
            if (m.shGradient) {
                lColor3("Root colour", m.shRootColor);
                lColor3("Tip colour", m.shTipColor);
                lSliderFloat("Position", &m.shGradientPos, 0.0f, 1.0f);
                lSliderFloat("Blend", &m.shGradientSoft, 0.0f, 1.0f);
            }
            matSectionEnd();
        }
    }
    if (matSection("Coat")) {
        auto done = notFor(m.shading != 0, "(Standard model only)");
        lSliderFloat("Coat", &m.coat, 0.0f, 1.0f);
        if (m.coat > 0) lSliderFloat("Coat roughness", &m.coatRoughness, 0.02f, 1.0f);
        done();
        matSectionEnd();
    }
    if (matSection("Subsurface scattering", m.subsurface > 0)) {
        auto done = notFor(stylized, "(not used by stylized hair)");
        lSliderFloat("Scatter", &m.subsurface, 0.0f, 1.0f);
        helpMarker("Light spreading under the surface: skin, wax, marble, hair. Softens the light-to-shadow edge\nand tints it with the scatter colour, for every light.");
        lColor3("Scatter colour", m.subsurfaceColor);
        lSliderFloat("Scatter depth", &m.subsurfaceRadius, 0.0f, 1.0f);
        helpMarker("How far the light spreads: small = a crisp edge with a hint of colour, large = waxy and soft.");
        textureSlot(app, m, "Scatter map", TexSubsurface, true, "Where and in what colour light scatters (multiplies the scatter colour; black = none).");
        done();
        matSectionEnd();
    }
    if (matSection("Translucency", m.translucency > 0)) {
        auto done = notFor(stylized, "(not used by stylized hair)");
        lSliderFloat("Translucency", &m.translucency, 0.0f, 1.0f);
        helpMarker("Light passing right through thin parts: ears, fingers, leaves, cloth, back-lit hair.");
        lColor3("Translucency colour", m.translucencyColor);
        float cm = m.translucencyDepth * 100.0f;
        if (lSliderFloat("Translucency depth", &cm, 0.2f, 30.0f, "%.1f cm", ImGuiSliderFlags_Logarithmic)) m.translucencyDepth = cm / 100.0f;
        helpMarker("How thick a part can be and still glow through. Ears ~1-2 cm, a hand ~3 cm, a leaf 0.3 cm.");
        textureSlot(app, m, "Translucency map", TexTranslucency, false, "Where light passes through (white) - a thickness / transmission mask.");
        done();
        matSectionEnd();
    }
    if (matSection("Fuzz", m.sheen > 0)) {
        lSliderFloat("Fuzz", &m.sheen, 0.0f, 1.0f);
        helpMarker("Soft glow at grazing angles from tiny fibres: velvet, cotton, wool, peach fuzz, hair.");
        lColor3("Fuzz colour", m.sheenColor);
        lSliderFloat("Fuzz roughness", &m.sheenRoughness, 0.05f, 1.0f);
        textureSlot(app, m, "Fuzz map", TexSheen, false, "Where the fuzz is (white = fuzzy).");
        matSectionEnd();
    }
    if (matSection("Iridescence (thin film)", m.thinFilm > 0)) {
        auto done = notFor(m.shading != 0, "(Standard model only)");
        lSliderFloat("Iridescence", &m.thinFilm, 0.0f, 1.0f);
        helpMarker("Rainbow colours that shift with the angle: soap bubbles, oil slicks, beetle shells, anodised metal.");
        lSliderFloat("Film thickness", &m.thinFilmThickness, 100.0f, 1200.0f, "%.0f nm");
        lSliderFloat("Film IOR", &m.thinFilmIOR, 1.05f, 2.5f);
        done();
        matSectionEnd();
    }
    if (matSection("Fresnel", m.fresnel > 0)) {
        lSliderFloat("Fresnel", &m.fresnel, 0.0f, 2.0f);
        helpMarker("A glow on the edges that turn away from the camera: stylized shine, velvet, a soft rim on hair.");
        lColor3("Fresnel colour", m.fresnelColor);
        lSliderFloat("Fresnel falloff", &m.fresnelPower, 0.5f, 8.0f);
        matSectionEnd();
    }
    if (matSection("Emission", m.emissiveStrength > 0)) {
        textureSlot(app, m, "Emissive map", TexEmissive, true, "Glowing parts (screens, lights, eyes).");
        lSliderFloat("Emission", &m.emissiveStrength, 0.0f, 10.0f);
        lColor3("Emission colour", m.emissive);
        lCheckbox("Lights nearby objects", &m.emitLight);
        helpMarker("In real time the glow becomes a light at the object's centre. Ray traced lights from the whole surface.");
        matSectionEnd();
    }
    if (matSection("Refraction (glass)", m.transmission > 0)) {
        lSliderFloat("Transmission", &m.transmission, 0.0f, 1.0f);
        helpMarker("Light goes through and bends, like glass, water, gems or a visor. 0 = solid.\nRay traced: real refraction, reflection and caustic-like light. Real time: what's behind is bent and tinted.");
        lSliderFloat("IOR", &m.ior, 1.0f, 2.6f, "%.2f");
        helpMarker("How much it bends light: water 1.33, glass 1.5, plastic 1.45, crystal 2.0, diamond 2.42.");
        lSliderFloat("Dispersion", &m.dispersion, 0.0f, 1.0f);
        helpMarker("Splits light into rainbow colours at the edges (prisms, diamonds). 0 = none.");
        lColor3("Tint", m.glassTint);
        helpMarker("The colour light picks up passing through (white = clear). Roughness frosts the glass.");
        matSectionEnd();
    }
    if (matSection("Transparency", m.opacity < 0.999f || m.alphaCutout || m.doubleSided)) {
        lSliderFloat("Opacity", &m.opacity, 0.0f, 1.0f);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.opacity = 1.0f;
        helpMarker("See-through without a map: glass, visors, ghosts. 1 = solid. Right-click: solid.");
        lCheckbox("Alpha cutout", &m.alphaCutout);
        helpMarker("For hair cards, lashes, leaves: see-through where the alpha / opacity map is dark.");
        if (m.alphaCutout || m.opacity < 0.999f || stylized) textureSlot(app, m, "Opacity map", TexOpacity, false, "Alpha map (white = solid). Without one, cut-outs use the base colour map's alpha.");
        if (m.alphaCutout || stylized) {
            lSliderFloat("Threshold", &m.alphaThreshold, 0.05f, 0.95f);
            lCheckbox("Soft edges (alpha to coverage)", &m.alphaToCoverage);
            helpMarker("Uses anti-aliasing to soften cut edges - much nicer hair. Needs Anti-aliasing 2x or more.");
        }
        lCheckbox("Double sided", &m.doubleSided);
        matSectionEnd();
    }

    // Ink lines of the objects wearing this material (the same per-object settings as the Scene panel's Properties)
    if (matSection("Outline (ink lines)")) {
        Scene& sc = app.scene;
        const int mi = (int)(&m - sc.materials.data());
        std::vector<int> users;
        for (size_t i = 0; i < sc.meshes.size(); i++) {
            if (sc.meshes[i].deleted) continue;
            for (const MeshPart& p : sc.meshes[i].parts) if (p.material == mi) { users.push_back((int)i); break; }
        }
        RenderSettings& rs = app.settings;
        const bool linesOn = rs.outline && (rs.mode == 1 || rs.outlineEverywhere);
        if (users.empty()) ImGui::TextDisabled("No object uses this material.");
        else {
            Mesh& first = sc.meshes[users[0]];
            std::string who = first.name;
            for (size_t k = 1; k < users.size() && k < 4; k++) who += ", " + sc.meshes[users[k]].name;
            if (users.size() > 4) who += ", ...";
            ImGui::TextDisabled("On: %s", who.c_str());
            int mode = first.outlineMode;
            float col[3] = { first.outlineColor[0], first.outlineColor[1], first.outlineColor[2] };
            float width = first.outlineWidth;
            const char* om[] = { "Like the rest", "None", "Its own" };
            bool changed = lCombo("Outline", &mode, om, 3);
            helpMarker("Ink line around the objects wearing this material: the scene's line (Stage > Viewport > Outlines), none,\nor their own colour and width. Also in the Scene panel's Properties, per object.");
            if (mode == 2) {
                changed |= lColor3("Line colour", col);
                changed |= lSliderFloat("Line width", &width, 0.0f, 4.0f, "%.2fx");
            }
            if (changed)
                for (int u : users) {
                    Mesh& me = sc.meshes[u];
                    me.outlineMode = mode; me.outlineWidth = width;
                    for (int c = 0; c < 3; c++) me.outlineColor[c] = col[c];
                }
            if (!linesOn) {
                ImGui::TextDisabled("Outlines are off for this renderer.");
                ImGui::SameLine();
                if (ImGui::SmallButton("Turn on")) { rs.outline = true; rs.outlineEverywhere = true; }
            }
        }
        matSectionEnd();
    }
}

// Removes a material; every part that used it moves to a neighbouring one.
static void deleteMaterial(App& app, int mi) {
    Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.materials.size() || sc.materials.size() < 2) return;
    const int replacement = mi == 0 ? 0 : mi - 1;
    sc.materials.erase(sc.materials.begin() + mi);
    for (Mesh& m : sc.meshes) {
        for (MeshPart& p : m.parts) { if (p.material == mi) p.material = replacement; else if (p.material > mi) p.material--; }
        for (MeshPart& p : m.baseParts) { if (p.material == mi) p.material = replacement; else if (p.material > mi) p.material--; }
    }
    if (mi < (int)app.thumbs.size()) { app.thumbs[mi].release(); app.thumbs.erase(app.thumbs.begin() + mi); app.thumbKeys.erase(app.thumbKeys.begin() + mi); }
    if (app.selMaterial == mi) app.selMaterial = -1; else if (app.selMaterial > mi) app.selMaterial--;
    app.undoStack.clear(); app.redoStack.clear(); app.undoValid = false;
    app.renderer.invalidateRayTracing();
}

void materialsWindow(App& app) {
    if (!app.showMaterials) return;
    if (!ImGui::Begin(IL(IC_COLOR, "Materials###materials"), &app.showMaterials)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (app.selMaterial >= (int)sc.materials.size()) app.selMaterial = -1;

    // Material balls
    if (app.thumbs.size() < sc.materials.size()) { app.thumbs.resize(sc.materials.size()); app.thumbKeys.resize(sc.materials.size(), 0); }
    const float ball = 64.0f * dpi;
    const int px = (int)ball;
    int rendered = 0;
    float avail = ImGui::GetContentRegionAvail().x;
    int perRow = std::max(1, (int)(avail / (ball + 8 * dpi)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
    float rows = (float)((sc.materials.size() + perRow - 1) / perRow);
    float gridH = std::min(rows, 2.6f) * (ball + ImGui::GetTextLineHeightWithSpacing() + 10 * dpi) + 8 * dpi;
    ImGui::BeginChild("##balls", ImVec2(0, gridH), ImGuiChildFlags_ResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    for (size_t i = 0; i < sc.materials.size(); i++) {
        uint64_t key = materialKey(sc.materials[i], app.settings, sc.textures.size());
        if ((app.thumbKeys[i] != key || !app.thumbs[i].colorSRV) && rendered < 3) {
            app.renderer.ensureTarget(app.thumbs[i], px, px, 4);
            if (app.renderer.renderMaterialBall(app.thumbs[i], sc, (int)i, app.settings)) app.thumbKeys[i] = key;
            rendered++;
        }
        ImGui::PushID((int)i);
        ImGui::BeginGroup();
        bool sel = app.selMaterial == (int)i;
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball, ball));
        else ImGui::Dummy(ImVec2(ball, ball));
        if (ImGui::IsItemClicked()) app.selMaterial = (int)i;
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            int mi = (int)i;
            ImGui::SetDragDropPayload("STAGER_MAT", &mi, sizeof(mi));
            if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball * 0.6f, ball * 0.6f));
            ImGui::TextUnformatted(sc.materials[i].name.c_str());
            ImGui::TextDisabled("Drop on a mesh: the part under the mouse\n(Shift: the whole mesh)");
            ImGui::EndDragDropSource();
        }
        if (sel) ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + ball, p.y + ball), IM_COL32(255, 158, 28, 255), 4.0f, 0, 2.0f);
        {
            ImVec2 mp = ImGui::GetIO().MousePos;
            bool over = mp.x >= p.x && mp.y >= p.y && mp.x < p.x + ball && mp.y < p.y + ball;
            if (over && sc.materials.size() > 1) {
                const float r = 8.0f * dpi;
                ImVec2 c(p.x + ball - r - 2, p.y + r + 2);
                bool hot = (mp.x - c.x) * (mp.x - c.x) + (mp.y - c.y) * (mp.y - c.y) < r * r;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddCircleFilled(c, r, hot ? IM_COL32(220, 60, 50, 255) : IM_COL32(30, 30, 32, 220));
                float k = r * 0.4f;
                dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), IM_COL32(255, 255, 255, 255), 1.5f);
                dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), IM_COL32(255, 255, 255, 255), 1.5f);
                if (hot) ImGui::SetTooltip("Delete this material (meshes using it get the first other one)");
                if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_deleteMaterial = (int)i;
            }
        }
        std::string n = sc.materials[i].name.empty() ? "(unnamed)" : sc.materials[i].name;
        if (ImGui::CalcTextSize(n.c_str()).x > ball) { while (n.size() > 3 && ImGui::CalcTextSize((n + "..").c_str()).x > ball) n.pop_back(); n += ".."; }
        if (sel) ImGui::TextUnformatted(n.c_str()); else ImGui::TextDisabled("%s", n.c_str());
        ImGui::EndGroup();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sc.materials[i].name.c_str());
        ImGui::PopID();
        if ((i + 1) % perRow != 0 && i + 1 < sc.materials.size()) ImGui::SameLine(0, 8 * dpi);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (g_deleteMaterial >= 0) { deleteMaterial(app, g_deleteMaterial); g_deleteMaterial = -1; }

    // The selected object's slots
    if (app.selKind == App::SelMesh && app.selIndex >= 0) {
        Mesh& mesh = sc.meshes[app.selIndex];
        if (beginSection("Selected object")) {
            ImGui::TextDisabled("%s", mesh.name.c_str());
            for (size_t pi = 0; pi < mesh.parts.size(); pi++) {
                MeshPart& part = mesh.parts[pi];
                ImGui::PushID((int)pi);
                char label[32];
                snprintf(label, sizeof(label), "Slot %zu", pi + 1);
                leftLabel(label);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("New").x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
                if (ImGui::BeginCombo("##slot", sc.materials[part.material].name.c_str())) {
                    for (int mi = 0; mi < (int)sc.materials.size(); mi++) {
                        ImGui::PushID(mi);
                        if (ImGui::Selectable(sc.materials[mi].name.c_str(), part.material == mi)) { part.material = mi; app.selMaterial = mi; }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                g_labelPending = false;
                ImGui::SameLine();
                if (ImGui::Button("New")) {
                    Material copy = sc.materials[part.material];
                    copy.name = mesh.name + " material " + std::to_string(sc.materials.size() + 1);
                    sc.materials.push_back(copy);
                    part.material = (int)sc.materials.size() - 1;
                    app.selMaterial = part.material;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Give this slot its own copy of the material.");
                ImGui::PopID();
            }
            endSection();
        }
    }

    if (app.selMaterial < 0) {
        ImGui::TextDisabled("Click a material ball (or an object in the viewport) to edit it.");
    } else {
        Material& m = sc.materials[app.selMaterial];
        std::string title = "Edit: " + (m.name.empty() ? std::string("(unnamed)") : m.name) + "###editmat";
        if (beginSection(title.c_str())) {
            char buf[128];
            snprintf(buf, sizeof(buf), "%s", m.name.c_str());
            if (lInputText("Name", buf, sizeof(buf))) m.name = buf;
            materialEditor(app, m);
            endSection();
        }
    }
    ImGui::End();
}
