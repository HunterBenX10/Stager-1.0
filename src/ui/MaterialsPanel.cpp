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

// A material module, Marmoset-style: a bar with its name on the left and what it's set to on the right
// ("Surface: Normals", "Displacement: Parallax"). Click the bar to fold it.
static bool matModule(const char* title, const char* mode, bool active, bool defaultOpen = false) {
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.27f, 0.28f, 0.31f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.33f, 0.34f, 0.38f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.36f, 0.37f, 0.41f, 1));
    char id[96]; snprintf(id, sizeof(id), "%s##mod", title);
    bool open = ImGui::CollapsingHeader(id, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopStyleColor(3);
    if (mode && *mode) {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImVec2 ts = ImGui::CalcTextSize(mode);
        ImGui::GetWindowDrawList()->AddText(ImVec2(b.x - ts.x - 10, a.y + (b.y - a.y - ts.y) * 0.5f),
                                            active ? IM_COL32(255, 175, 70, 255) : IM_COL32(150, 150, 150, 255), mode);
    }
    if (open) ImGui::Indent(4.0f);
    return open;
}

// Two linked values (U / V), with a lock that keeps them equal
static bool lPair(const char* label, float* v, float lo, float hi, const char* fmt, bool* lock) {
    leftLabel(label);
    ImGui::PushID(label);
    const float lockW = lock ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f;
    const float w = (ImGui::GetContentRegionAvail().x - lockW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    bool ch = false;
    ImGui::SetNextItemWidth(w);
    if (ImGui::DragFloat("##u", &v[0], 0.01f, lo, hi, fmt)) { ch = true; if (lock && *lock) v[1] = v[0]; }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(w);
    if (ImGui::DragFloat("##v", &v[1], 0.01f, lo, hi, fmt)) { ch = true; if (lock && *lock) v[0] = v[1]; }
    if (lock) {
        ImGui::SameLine();
        if (ImGui::Button(*lock ? "=##lk" : "~##lk", ImVec2(ImGui::GetFrameHeight(), 0))) { *lock = !*lock; if (*lock) v[1] = v[0]; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip(*lock ? "U and V together (click to set them apart)" : "U and V apart (click to link)");
    }
    ImGui::PopID();
    g_labelPending = false;
    return ch;
}

static void materialEditor(App& app, Material& m) {
    {
        leftLabel("Preset");
        if (ImGui::BeginCombo("##preset", m.preset >= 0 && m.preset < IM_ARRAYSIZE(kMaterialPresets) ? kMaterialPresets[m.preset] : "Apply a preset...")) {
            for (int i = 0; i < IM_ARRAYSIZE(kMaterialPresets); i++)
                if (ImGui::Selectable(kMaterialPresets[i], m.preset == i)) applyMaterialPreset(m, i);
            ImGui::EndCombo();
        }
        g_labelPending = false;
    }
    const bool hairModel = m.shading == 1, stylized = m.shading == 2;
    auto notFor = [&](bool off, const char* why) {
        if (off) { ImGui::BeginDisabled(); }
        return [off, why]() { if (off) { ImGui::EndDisabled(); ImGui::TextDisabled("%s", why); } };
    };
    auto onOff = [](float v) { return v > 0.0f ? "On" : "Off"; };

    // ---- Texture: tiling for every map
    {
        const bool tiled = m.uvScale[0] != 1 || m.uvScale[1] != 1 || m.uvOffset[0] != 0 || m.uvOffset[1] != 0 || m.uvRotation != 0;
        char mode[48]; snprintf(mode, sizeof(mode), tiled ? "%.3gx%.3g" : "1x1", m.uvScale[0], m.uvScale[1]);
        if (matModule("Texture", mode, tiled)) {
            static bool lockScale = true;
            lPair("Tiling", m.uvScale, -1000.0f, 1000.0f, "%.3f", &lockScale);
            helpMarker("How many times the maps repeat across the UVs (U, V). Every map of this material uses it; detail normals tile on top.");
            lPair("Offset", m.uvOffset, -100.0f, 100.0f, "%.3f", nullptr);
            lSliderFloat("Rotation", &m.uvRotation, -180.0f, 180.0f, "%.0f deg");
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton("Reset##uv")) { m.uvScale[0] = m.uvScale[1] = 1; m.uvOffset[0] = m.uvOffset[1] = 0; m.uvRotation = 0; }
            matSectionEnd();
        }
    }
    // ---- Surface: normals (+ detail normals)
    {
        const bool hasN = m.tex[TexNormal] >= 0;
        if (matModule("Surface", m.detailOn ? "Normals + Detail" : "Normals", hasN || m.detailOn, true)) {
            textureSlot(app, m, "Normal map", TexNormal, false, "Tangent-space normal map. Its convention (OpenGL / DirectX) is read from the map when you load it.");
            if (hasN) {
                const char* conv[] = { "OpenGL (Y+)", "DirectX (Y-)", "Custom flips" };
                int c = (m.normalConvention == 2 || (m.normalFlip & 3)) ? 2 : (m.normalFlipY ? 1 : 0);
                if (lCombo("Convention", &c, conv, 3)) {
                    m.normalConvention = c;
                    if (c < 2) { m.normalFlipY = c == 1; m.normalFlip = 0; }
                }
                helpMarker("OpenGL (Maya, Blender, Marmoset, Substance's OpenGL preset) or DirectX (Unreal, 3ds Max).\nRead from the map when it's loaded; Detect reads it again.");
                ImGui::SameLine();
                if (ImGui::SmallButton("Detect")) {
                    const int d = detectNormalMap(app, m, m.tex[TexNormal], false);
                    showToast(app, d == 1 ? "DirectX (Y-) normal map" : d == 0 ? "OpenGL (Y+) normal map" : "Couldn't tell from this map - pick the convention by eye");
                }
                if (m.normalConvention == 2) {
                    leftLabel("Flip");
                    bool fx = m.normalFlip & 1, fz = (m.normalFlip & 2) != 0;
                    if (ImGui::Checkbox("X##nfx", &fx)) m.normalFlip = (uint8_t)((m.normalFlip & ~1) | (fx ? 1 : 0));
                    ImGui::SameLine(); ImGui::Checkbox("Y##nfy", &m.normalFlipY);
                    ImGui::SameLine(); if (ImGui::Checkbox("Z##nfz", &fz)) m.normalFlip = (uint8_t)((m.normalFlip & ~2) | (fz ? 2 : 0));
                    g_labelPending = false;
                }
                lSliderFloat("Strength", &m.normalStrength, 0.0f, 2.0f);
            }
            ImGui::Spacing();
            ImGui::Checkbox("Detail normals", &m.detailOn);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("A small tiling normal map on top: skin pores, fabric weave, scratches.");
            if (m.detailOn) {
                mapSlot(app, m, "Detail map", m.texDetail, TexExtraDetail, false, false, nullptr, "A tiling normal map (pores, weave, scratches).", true);
                static bool lockD = true;
                lPair("Detail tiling", m.detailScale, 0.01f, 1000.0f, "%.2f", &lockD);
                lSliderFloat("Detail weight", &m.detailStrength, 0.0f, 2.0f);
                lCheckbox("Detail flip Y (DirectX)", &m.detailFlipY);
                mapSlot(app, m, "Detail mask", m.texDetailMask, TexExtraDetailMask, false, true, &m.detailMaskChannel, "Where the detail shows (white). None: everywhere.");
            }
            matSectionEnd();
        }
    }
    // ---- Displacement: parallax
    {
        const char* modes[] = { "None", "Parallax" };
        const int dm = std::clamp(m.displacement, 0, 1);
        if (matModule("Displacement", modes[dm], dm > 0 && m.texHeight >= 0)) {
            int d = dm;
            if (lCombo("Mode", &d, modes, 2)) m.displacement = d;
            helpMarker("Parallax: the height map shifts the texture per pixel so bumps look deep without more polygons\n(stones, bricks, the iris of an eye). It doesn't change the silhouette.");
            if (m.displacement == 1) {
                mapSlot(app, m, "Height map", m.texHeight, TexExtraHeight, false, true, &m.heightChannel, "Greyscale height (white = high).");
                lSliderFloat("Depth", &m.pomDepth, 0.0f, 0.3f, "%.3f");
                helpMarker("How deep the bumps go, in UV units (0.05 = 5% of the texture).");
                lSliderFloat("Depth Center", &m.pomDepthCenter, 0.0f, 1.0f, "%.2f");
                helpMarker("The height that stays at the surface: 0 = everything sinks in, 1 = everything stands out.");
                lSliderFloat("Contrast", &m.pomContrast, 0.0f, 4.0f, "%.2f");
                lSliderFloat("Contrast Center", &m.pomContrastCenter, 0.0f, 1.0f, "%.2f");
                lSliderFloat("Offset", &m.pomOffset, -1.0f, 1.0f, "%.2f");
                const char* q[] = { "Low", "Medium", "High", "Very high" };
                lCombo("Quality", &m.pomQuality, q, 4);
                helpMarker("Steps through the height map: higher is smoother at grazing angles and slower.");
            }
            matSectionEnd();
        }
    }
    // ---- Microsurface: roughness / gloss
    if (matModule("Microsurface", m.glossMap ? "Gloss" : "Roughness", m.tex[TexRoughness] >= 0)) {
        int g = m.glossMap ? 1 : 0;
        const char* gm[] = { "Roughness", "Gloss" };
        if (lCombo("Mode", &g, gm, 2)) m.glossMap = g == 1;
        helpMarker("Roughness: white = rough. Gloss: white = shiny (the map is read inverted).");
        lSliderFloat("Roughness", &m.roughness, 0.04f, 1.0f);
        textureSlot(app, m, m.glossMap ? "Gloss map" : "Roughness map", TexRoughness, false, "Greyscale microsurface map.");
        matSectionEnd();
    }
    // ---- Albedo
    if (matModule("Albedo", m.texture >= 0 ? "Map" : "Colour", true, true)) {
        lColor3("Colour", m.baseColor);
        textureSlot(app, m, "Albedo map", TexBase, true, "Base colour / diffuse (sRGB).");
        matSectionEnd();
    }
    // ---- Diffusion: subsurface, translucency
    if (matModule("Diffusion", m.subsurface > 0 ? "Subsurface" : m.translucency > 0 ? "Translucency" : "Lambertian", m.subsurface > 0 || m.translucency > 0)) {
        auto done = notFor(stylized, "(not used by stylized hair)");
        subHeading("Subsurface scattering");
        lSliderFloat("Scatter", &m.subsurface, 0.0f, 1.0f);
        helpMarker("Light spreading under the surface: skin, wax, marble. Softens and tints the light-to-shadow edge.");
        lColor3("Scatter colour", m.subsurfaceColor);
        lSliderFloat("Scatter depth", &m.subsurfaceRadius, 0.0f, 1.0f);
        textureSlot(app, m, "Scatter map", TexSubsurface, true, "Where and in what colour light scatters (black = none).");
        subHeading("Translucency");
        lSliderFloat("Translucency", &m.translucency, 0.0f, 1.0f);
        helpMarker("Light passing through thin parts: ears, fingers, leaves, cloth, back-lit hair.");
        lColor3("Translucency colour", m.translucencyColor);
        float cm = m.translucencyDepth * 100.0f;
        if (lSliderFloat("Translucency depth", &cm, 0.2f, 30.0f, "%.1f cm", ImGuiSliderFlags_Logarithmic)) m.translucencyDepth = cm / 100.0f;
        textureSlot(app, m, "Translucency map", TexTranslucency, false, "Where light passes through (white).");
        done();
        matSectionEnd();
    }
    // ---- Reflectivity: metalness
    if (matModule("Reflectivity", "Metalness", m.metallic > 0 || m.tex[TexMetallic] >= 0)) {
        auto done = notFor(m.shading != 0, "(Standard reflection only)");
        lSliderFloat("Metalness", &m.metallic, 0.0f, 1.0f);
        textureSlot(app, m, "Metalness map", TexMetallic, false, "Greyscale metal mask (white = metal).");
        done();
        lSliderFloat("Specular", &m.specular, 0.0f, 2.0f);
        helpMarker("How strong the highlight and reflections are (hair: the shine).");
        matSectionEnd();
    }
    // ---- Reflection: the shading model (standard GGX, or the hair models with their settings right here)
    {
        const char* models[] = { "GGX", "Hair", "Stylized hair" };
        const int sm0 = std::clamp(m.shading, 0, 2);
        if (matModule("Reflection", models[sm0], sm0 > 0, sm0 > 0)) {
            int sm = sm0;
            if (lCombo("Model", &sm, models, 3)) m.shading = sm;
            helpMarker("GGX: the standard model. Hair: stretched highlights along the strands (realistic hair cards).\nStylized hair: procedural clumps, a banded shine and cut tips.");
            if (hairModel || stylized) {
                const char* dirs[] = { "Along U", "Along V" };
                lCombo("Strand direction", &m.hairDirection, dirs, 2);
                lSliderFloat("Anisotropy direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f deg");
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
            }
            if (hairModel) {
                lSliderFloat("Highlight shift", &m.hairShift, -0.5f, 0.5f);
                lSliderFloat("Second highlight", &m.hairSecondary, 0.0f, 2.0f);
                lSliderFloat("Second shift", &m.hairShift2, -0.5f, 0.5f);
                helpMarker("The wider, coloured highlight from light passing through the hair.");
            }
            if (stylized) {
                subHeading("Clumps");
                lSliderFloat("Clumps", &m.shStrands, 1.0f, 24.0f, "%.0f");
                lSliderFloat("Roundness", &m.shGroove, 0.0f, 1.5f);
                lSliderFloat("Colour variation", &m.shColorVariation, 0.0f, 0.4f);
                subHeading("Shine band");
                lColor3("Shine colour", m.shShineColor);
                lSliderFloat("Shine strength", &m.shShine, 0.0f, 3.0f);
                lSliderFloat("Shine crispness", &m.shShineSharp, 0.0f, 1.0f);
                lSliderFloat("Shine position", &m.hairShift, -0.5f, 0.5f);
                subHeading("Tips");
                lSliderFloat("Cut length", &m.shCut, 0.0f, 1.0f);
                lSliderFloat("Cut variation", &m.shCutVariation, 0.0f, 1.0f);
                lSliderFloat("Pointiness", &m.shCutPointy, 0.1f, 4.0f);
                lCheckbox("Flip (tips at the other end)", &m.shFlipV);
                lCheckbox("Show strand map", &m.shDebug);
                subHeading("Colour gradient");
                lCheckbox("Gradient", &m.shGradient);
                if (m.shGradient) {
                    lColor3("Root colour", m.shRootColor);
                    lColor3("Tip colour", m.shTipColor);
                    lSliderFloat("Position", &m.shGradientPos, 0.0f, 1.0f);
                    lSliderFloat("Blend", &m.shGradientSoft, 0.0f, 1.0f);
                }
            }
            matSectionEnd();
        }
    }
    // ---- Occlusion
    if (matModule("Occlusion", (m.tex[TexAO] >= 0 || m.tex[TexORM] >= 0) ? "Map" : "Off", m.tex[TexAO] >= 0 || m.tex[TexORM] >= 0)) {
        textureSlot(app, m, "Occlusion map", TexAO, false, "Ambient occlusion (dark in creases).");
        lSliderFloat("Occlusion", &m.aoStrength, 0.0f, 1.0f);
        textureSlot(app, m, "Packed ORM", TexORM, false, "Occlusion (R), roughness (G), metalness (B) in one map - Unreal / glTF style.");
        matSectionEnd();
    }
    // ---- Clearcoat
    if (matModule("Clearcoat", onOff(m.coat), m.coat > 0)) {
        auto done = notFor(m.shading != 0, "(GGX reflection only)");
        lSliderFloat("Clearcoat", &m.coat, 0.0f, 1.0f);
        lSliderFloat("Clearcoat roughness", &m.coatRoughness, 0.02f, 1.0f);
        done();
        matSectionEnd();
    }
    // ---- Sheen (fuzz)
    if (matModule("Sheen", onOff(m.sheen), m.sheen > 0)) {
        lSliderFloat("Sheen", &m.sheen, 0.0f, 1.0f);
        helpMarker("Soft glow at grazing angles from tiny fibres: velvet, cotton, peach fuzz on skin.");
        lColor3("Sheen colour", m.sheenColor);
        lSliderFloat("Sheen roughness", &m.sheenRoughness, 0.05f, 1.0f);
        textureSlot(app, m, "Sheen map", TexSheen, false, "Where the sheen is (white).");
        matSectionEnd();
    }
    // ---- Thin film (iridescence)
    if (matModule("Thin film", onOff(m.thinFilm), m.thinFilm > 0)) {
        auto done = notFor(m.shading != 0, "(GGX reflection only)");
        lSliderFloat("Thin film", &m.thinFilm, 0.0f, 1.0f);
        helpMarker("Rainbow colours that shift with the angle: soap bubbles, oil, beetle shells, anodised metal, a wet eye.");
        lSliderFloat("Thickness", &m.thinFilmThickness, 100.0f, 1200.0f, "%.0f nm");
        lSliderFloat("Film IOR", &m.thinFilmIOR, 1.05f, 2.5f);
        done();
        matSectionEnd();
    }
    // ---- Emission
    if (matModule("Emission", onOff(m.emissiveStrength), m.emissiveStrength > 0)) {
        lSliderFloat("Emission", &m.emissiveStrength, 0.0f, 10.0f);
        lColor3("Emission colour", m.emissive);
        textureSlot(app, m, "Emissive map", TexEmissive, true, "Glowing parts (screens, lights, eyes).");
        lCheckbox("Lights nearby objects", &m.emitLight);
        matSectionEnd();
    }
    // ---- Transmission (refraction: glass, the cornea of an eye)
    if (matModule("Transmission", m.transmission > 0 ? "Refraction" : "Off", m.transmission > 0)) {
        lSliderFloat("Transmission", &m.transmission, 0.0f, 1.0f);
        helpMarker("Light goes through and bends: glass, water, gems, an eye's cornea. Ray traced: real refraction.");
        lSliderFloat("IOR", &m.ior, 1.0f, 2.6f, "%.2f");
        helpMarker("Water 1.33, cornea 1.376, glass 1.5, diamond 2.42.");
        lSliderFloat("Dispersion", &m.dispersion, 0.0f, 1.0f);
        lColor3("Tint", m.glassTint);
        matSectionEnd();
    }
    // ---- Transparency
    {
        const char* tm = m.alphaCutout ? "Cutout" : m.opacity < 0.999f ? "Fade" : "Off";
        if (matModule("Transparency", tm, m.alphaCutout || m.opacity < 0.999f || m.doubleSided)) {
            lSliderFloat("Opacity", &m.opacity, 0.0f, 1.0f);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.opacity = 1.0f;
            lCheckbox("Cutout", &m.alphaCutout);
            helpMarker("For hair cards, lashes, leaves: see-through where the opacity map (or the albedo's alpha) is dark.");
            if (m.alphaCutout || m.opacity < 0.999f || stylized) textureSlot(app, m, "Opacity map", TexOpacity, false, "White = solid. Without one, cutouts use the albedo map's alpha.");
            if (m.alphaCutout || stylized) {
                lSliderFloat("Threshold", &m.alphaThreshold, 0.05f, 0.95f);
                lCheckbox("Soft edges", &m.alphaToCoverage);
                helpMarker("Alpha to coverage: anti-aliased cut edges (much nicer hair). Needs Anti-aliasing 2x or more.");
            }
            lCheckbox("Double sided", &m.doubleSided);
            matSectionEnd();
        }
    }
    // ---- Fresnel glow (stylized rim)
    if (matModule("Fresnel glow", onOff(m.fresnel), m.fresnel > 0)) {
        lSliderFloat("Glow", &m.fresnel, 0.0f, 2.0f);
        lColor3("Glow colour", m.fresnelColor);
        lSliderFloat("Falloff", &m.fresnelPower, 0.5f, 8.0f);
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
