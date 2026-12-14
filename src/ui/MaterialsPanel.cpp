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
    m.modesSet = false;   // the editor reads the modes from the new values
    switch (p) {
    // Skin, set up as in Marmoset: Subsurface Scattering (1 mm, orange-red), Specular reflectivity 0.04 with a
    // faint cool tint and full Fresnel, a touch of fuzz only on the rough parts, translucency for ears and nostrils
    case 1: case 17: case 18: case 19: {
        const float sc[4][3] = { { 0.85f, 0.30f, 0.20f }, { 1.0f, 0.45f, 0.35f }, { 0.75f, 0.25f, 0.15f }, { 0.90f, 0.25f, 0.25f } };
        const int k = p == 1 ? 0 : p - 16;
        m.roughness = p == 19 ? 0.32f : p == 17 ? 0.55f : 0.45f;
        m.reflectivityMode = 2; m.specIntensity = p == 19 ? 0.05f : 0.04f;
        m.specColor[0] = 0.80f; m.specColor[1] = 0.886f; m.specColor[2] = 1.0f;   // Marmoset's skin tip: a cool specular
        m.specFresnel = 1.0f;
        m.subsurface = 1.0f; m.subsurfaceRadius = (p == 17 ? 6.0f : p == 19 ? 2.0f : 3.0f) * 0.35f;   // real skin: red light travels ~3 mm (stylized 6, lips 2)
        for (int c = 0; c < 3; c++) m.subsurfaceColor[c] = sc[k][c];
        m.sheen = p == 17 ? 0.0f : 0.06f; m.sheenRoughness = 0.8f; m.fuzzMaskGloss = true;
        m.translucency = 0.5f; m.translucencyDepth = 0.02f;
        m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.35f; m.translucencyColor[2] = 0.22f;
        break;
    }
    case 2: m.roughness = 0.22f; m.specular = 1.0f; break;
    case 3: m.metallic = 1.0f; m.roughness = 0.3f; break;
    case 4: m.roughness = 0.45f; m.coat = 1.0f; m.coatRoughness = 0.04f; break;
    case 5: m.roughness = 0.88f; m.specular = 0.3f; m.sheen = 0.12f; m.sheenRoughness = 0.85f; break;   // a hint of sheen at the edges, not a glow
    case 6: m.shading = 1; m.melanin = 0.6f; m.melaninRedness = 0.15f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f;
            m.roughness = 0.6f; m.specular = 0.6f; m.alphaCutout = true; m.alphaToCoverage = true; m.doubleSided = true;
            m.subsurface = 0.3f; m.subsurfaceRadius = 0.5f; m.subsurfaceColor[0] = 0.85f; m.subsurfaceColor[1] = 0.55f; m.subsurfaceColor[2] = 0.35f;
            m.translucency = 0.5f; m.translucencyDepth = 0.05f;
            m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.85f; m.translucencyColor[2] = 0.65f; break;
    case 7:
        m.shading = 2; m.roughness = 0.35f; m.doubleSided = true; m.fresnel = 0.12f; m.fresnelPower = 4.0f; m.shCut = 0.0f;
        m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f;
        break;
    case 8:
        // the tear film round the eye (a shell over the whole eyeball): clear, thin, water's IOR - it only adds the
        // wet reflections and catch-lights; the eyeball under it shows straight through
        m.transmission = 1.0f; m.ior = 1.333f; m.roughness = 0.0f; m.specular = 1.6f; m.dispersion = 0.0f; m.thinGlass = true; m.glassDepth = 0.001f;
        m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 20: case 21: {   // Jade / Wax: light travels well under the surface, glows through thin parts
        const bool jade = p == 20;
        m.baseColor[0] = jade ? 0.33f : 0.92f; m.baseColor[1] = jade ? 0.62f : 0.86f; m.baseColor[2] = jade ? 0.38f : 0.74f;
        m.roughness = jade ? 0.22f : 0.4f; m.specular = 1.0f;
        m.subsurface = 1.0f; m.subsurfaceRadius = (jade ? 8.0f : 12.0f) * 0.35f;
        m.subsurfaceColor[0] = jade ? 0.75f : 1.0f; m.subsurfaceColor[1] = jade ? 1.0f : 0.85f; m.subsurfaceColor[2] = jade ? 0.7f : 0.6f;
        m.translucency = 0.3f; m.translucencyDepth = jade ? 0.10f : 0.12f;
        for (int c = 0; c < 3; c++) m.translucencyColor[c] = m.baseColor[c];
        break;
    }
    case 16: m.roughness = 0.05f; m.coat = 1.0f; m.coatRoughness = 0.02f; m.specular = 1.2f; break;   // a glossy, wet-looking opaque eyeball
    case 9: m.roughness = 0.85f; m.specular = 0.2f; m.sheen = 1.0f; m.sheenRoughness = 0.3f; break;
    case 10: m.roughness = 0.08f; m.specular = 1.0f; m.thinFilm = 1.0f; m.thinFilmThickness = 450.0f; m.thinFilmIOR = 1.33f; break;
    case 11: m.metallic = 1.0f; m.roughness = 0.25f; m.thinFilm = 0.8f; m.thinFilmThickness = 300.0f; m.thinFilmIOR = 1.8f; break;
    case 12: m.transmission = 1.0f; m.ior = 1.5f; m.roughness = 0.04f; m.specular = 1.0f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 13: m.transmission = 1.0f; m.ior = 2.42f; m.dispersion = 0.6f; m.roughness = 0.03f; m.specular = 1.2f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 15:
        // the clear dome over the iris: thin glass at the cornea's IOR, glossy, so the iris shows and the
        // lights make crisp catch-lights
        m.transmission = 1.0f; m.ior = 1.376f; m.roughness = 0.0f; m.specular = 1.6f; m.dispersion = 0.0f; m.thinGlass = true; m.glassDepth = 0.003f;
        m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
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
    for (float g : { (float)m.texMode, (float)m.triplanarSpace, m.triplanarScale, m.triplanarSharpness, (float)m.reflectionLobe, m.anisotropy, m.anisoAngle,
                     (float)m.texAnisoDir, m.glintIntensity, m.glintDensity, m.glintScale, m.glintRoughness, (float)m.emissionMode, (float)m.diffusionMode,
                     m.emissive[0], m.emissive[1], m.emissive[2], m.emissiveStrength })
        { uint32_t u; std::memcpy(&u, &g, 4); h = (h ^ u) * 1099511628211ull; }
    const uint8_t* p = (const uint8_t*)&s.key;
    for (size_t i = 0; i < sizeof(LightSettings) * 3; i++) h = (h ^ p[i]) * 1099511628211ull;
    float more[6] = { s.exposure, s.ambient, (float)s.mode, s.textures ? 1.0f : 0.0f, s.hdri ? s.hdriRotation : -1.0f, s.clay ? 1.0f : 0.0f };
    p = (const uint8_t*)more;
    for (size_t i = 0; i < sizeof(more); i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ^ (textureCount * 0x9E3779B97F4A7C15ull);
}

// ---- Material editor: Marmoset-style modules. Each bar names the module; its picker on the right sets the mode.

// Reads the module modes from the values (older files, imports, presets).
static void deriveModes(Material& m) {
    m.diffusionMode = m.diffusionMode == 2 ? 2 : (m.sheen > 0 && m.subsurface <= 0 ? 1 : 0);
    m.transMode = m.transmission > 0 ? 3 : m.subsurface > 0 ? 1 : m.translucency > 0 ? 2 : 0;
    m.coatMode = m.coat > 0 ? 1 : m.thinFilm > 0 ? 2 : 0;
    m.emissionMode = m.emissiveStrength > 0 ? 1 : 0;
    m.transparencyMode = m.alphaCutout ? (m.alphaToCoverage ? 2 : 1) : m.opacity < 0.999f ? 3 : 0;
    m.modesSet = true;
    if (m.texMode == 0 && g_app)
        for (int k = 0; k < TexSlotCount; k++) {
            const int t = k == 0 ? m.texture : m.tex[k];
            if (t >= 0 && t < (int)g_app->scene.textures.size() && g_app->scene.textures[t].udimCols > 0) { m.texMode = 1; break; }
        }
}

// Black-body colour (sRGB 0..1) for a temperature in kelvin (Tanner Helland's fit)
static void heatColor(float k, float* out) {
    const float t = std::clamp(k, 800.0f, 20000.0f) / 100.0f;
    float r = t <= 66 ? 255.0f : 329.698727446f * std::pow(t - 60, -0.1332047592f);
    float g = t <= 66 ? 99.4708025861f * std::log(t) - 161.1195681661f : 288.1221695283f * std::pow(t - 60, -0.0755148492f);
    float b = t >= 66 ? 255.0f : t <= 19 ? 0.0f : 138.5177312231f * std::log(t - 10) - 305.0447927307f;
    out[0] = std::clamp(r, 0.0f, 255.0f) / 255.0f; out[1] = std::clamp(g, 0.0f, 255.0f) / 255.0f; out[2] = std::clamp(b, 0.0f, 255.0f) / 255.0f;
}

static void applyReflectiveIndex(Material& m) {
    const float n = std::max(1.0f, m.reflectiveIndex), f0 = (n - 1) / (n + 1);
    m.specular = std::clamp(f0 * f0 / 0.04f, 0.0f, 4.0f);
    m.metallic = 0.0f;
}

// The module bar. `modes` (n > 1): a picker on the right of the bar; *mode changes when you pick one.
// Mode 0 named "None" leaves the bar empty (nothing to open).
static bool matModule(const char* title, const char* const* modes, int n, int* mode, bool defaultOpen = false, bool body = true) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const bool none = !body || (mode && n > 1 && *mode == 0 && std::strcmp(modes[0], "None") == 0);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.25f, 0.26f, 0.29f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.30f, 0.31f, 0.35f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.33f, 0.34f, 0.38f, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6 * dpi, 3 * dpi));
    char id[96]; snprintf(id, sizeof(id), "%s##mod", title);
    ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_AllowOverlap | (defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    if (none) fl |= ImGuiTreeNodeFlags_Leaf;
    bool open = ImGui::CollapsingHeader(id, fl) && !none;
    const ImGuiID headerId = ImGui::GetItemID();
    ImGuiStorage* storage = ImGui::GetStateStorage();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    if (mode && n > 1) {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        float w = 0;
        for (int i = 0; i < n; i++) w = std::max(w, ImGui::CalcTextSize(modes[i]).x);
        w += 30 * dpi;
        const float h = b.y - a.y - 4 * dpi;
        ImGui::SetCursorScreenPos(ImVec2(b.x - w - 3 * dpi, a.y + 2 * dpi));
        ImGui::PushID(title);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.17f, 0.17f, 0.19f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.22f, 0.25f, 1));
        ImGui::PushStyleColor(ImGuiCol_Text, none ? ImVec4(0.55f, 0.55f, 0.55f, 1) : ImVec4(1.0f, 0.70f, 0.30f, 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6 * dpi, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        const int cur = std::clamp(*mode, 0, n - 1);
        if (ImGui::Button(modes[cur], ImVec2(w, h))) ImGui::OpenPopup("##modes");
        // a small down arrow at the right of the picker
        ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
        const float s = 3.5f * dpi, cx = r1.x - 9 * dpi, cy = (r0.y + r1.y) * 0.5f;
        ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s, cy - s * 0.5f), ImVec2(cx + s, cy - s * 0.5f), ImVec2(cx, cy + s * 0.6f), IM_COL32(170, 170, 170, 255));
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);
        if (ImGui::BeginPopup("##modes")) {
            for (int i = 0; i < n; i++) if (ImGui::Selectable(modes[i], i == cur)) { *mode = i; storage->SetInt(headerId, 1); }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::SetCursorScreenPos(after);
    }
    if (open) ImGui::Indent(4.0f * dpi);
    return open;
}
static void matModuleEnd() { ImGui::Unindent(4.0f * ImGui::GetStyle().FontScaleDpi); ImGui::Spacing(); }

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
        if (*lock) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
        if (ImGui::Button("\xEE\x9C\x9B##lk", ImVec2(ImGui::GetFrameHeight(), 0))) { *lock = !*lock; if (*lock) v[1] = v[0]; }   // link glyph
        if (*lock) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip(*lock ? "U and V linked" : "U and V apart");
    }
    ImGui::PopID();
    g_labelPending = false;
    return ch;
}

static void materialEditor(App& app, Material& m) {
    if (!m.modesSet) deriveModes(m);
    const bool stylized = m.shading == 2;

    // ---- Texture: UV (tiling) / UDIM (tile sets) / Triplanar (projected, no UVs)
    {
        static const char* modes[] = { "UV", "UDIM", "Triplanar", "Screen" };
        int tm = std::clamp(m.texMode, 0, 3);
        const bool o = matModule("Texture", modes, 4, &tm);
        m.texMode = tm;
        if (o) {
            if (tm == 0) {
                static bool lockScale = true;
                lPair("Tiling", m.uvScale, -1000.0f, 1000.0f, "%.3f", &lockScale);
                lPair("Offset", m.uvOffset, -100.0f, 100.0f, "%.3f", nullptr);
                lSliderFloat("Rotation", &m.uvRotation, -180.0f, 180.0f, "%.0f\xC2\xB0");
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.uvRotation = 0;
            } else if (tm == 1) {
                // the tile sets this material uses (any map named name.1001.png loads its whole set)
                int cols = 0, rows = 0, sets = 0;
                auto look = [&](int t) { if (t >= 0 && t < (int)app.scene.textures.size() && app.scene.textures[t].udimCols > 0) { cols = std::max(cols, app.scene.textures[t].udimCols); rows = std::max(rows, app.scene.textures[t].udimRows); sets++; } };
                look(m.texture); for (int k = 1; k < TexSlotCount; k++) look(m.tex[k]);
                leftLabel("Tiles");
                if (sets) ImGui::Text("%d x %d  (1001-%d)", cols, rows, 1000 + cols + 10 * (rows - 1));
                else ImGui::TextDisabled("-");
                g_labelPending = false;
                helpMarker("Load any tile (name.1001.png) into a map slot: the whole set loads with it.");
            } else if (tm == 3) {
                lSliderFloat("Repeats", &m.screenRepeats, 1.0f, 400.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
                helpMarker("How many times the maps repeat down the screen's height (halftone dots, hatching, comic print).");
                lCheckbox("Follow Model", &m.screenFollow);
                helpMarker("On: the pattern moves with the model. Off: it stays fixed to the screen while the model moves through it.");
            } else {
                static const char* sp[] = { "Object", "World" };
                lCombo("Space", &m.triplanarSpace, sp, 2);
                helpMarker("Object: the projection sticks to the model, also when it moves or is skinned. World: the model moves through it.");
                lSliderFloat("Scale", &m.triplanarScale, 0.01f, 100.0f, "%.2f / m", ImGuiSliderFlags_Logarithmic);
                lSliderFloat("Blend", &m.triplanarSharpness, 1.0f, 32.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
            }
            matModuleEnd();
        }
    }
    // ---- Displacement: Height / Vector (real geometry) or Parallax (a shading trick)
    {
        static const char* modes[] = { "None", "Height", "Vector", "Parallax" };
        static const int toMat[4] = { 0, 2, 3, 1 }, toUi[4] = { 0, 3, 1, 2 };
        int d = toUi[std::clamp(m.displacement, 0, 3)];
        const bool o = matModule("Displacement", modes, 4, &d);
        m.displacement = toMat[d];
        if (o) {
            if (m.displacement == 2 || m.displacement == 3) {
                if (m.displacement == 2) mapSlot(app, m, "Height Map", m.texHeight, TexExtraHeight, false, true, &m.heightChannel, "Greyscale height (white = out). 16-bit maps are read at full precision");
                else {
                    mapSlot(app, m, "Vector Map", m.texVector, TexExtraVector, false, false, nullptr, "RGB = an offset (XYZ), 0.5 grey = none");
                    static const char* vs[] = { "Tangent", "Object" };
                    lCombo("Space", &m.vectorSpace, vs, 2);
                }
                lSliderFloat("Scale", &m.dispScale, -10.0f, 10.0f, "%.3f cm");
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.dispScale = 0.5f;
                if (m.displacement == 2) lSliderFloat("Mid Level", &m.dispMid, 0.0f, 1.0f, "%.2f");
                lSliderInt("Subdivision", &m.dispSubdiv, 1, 16);
                {
                    // the result's size, from the meshes wearing this material
                    const int mi = (int)(&m - app.scene.materials.data());
                    size_t tris = 0;
                    for (size_t k = 0; k < app.scene.meshes.size(); k++)
                        for (const MeshPart& p : app.scene.meshes[k].parts) if (p.material == mi) { tris += app.renderer.displacedTriangles((int)k); break; }
                    if (tris) {
                        ImGui::SameLine();
                        if (tris >= 1000000) ImGui::TextDisabled("%.1fM", tris / 1e6); else ImGui::TextDisabled("%zuk", tris / 1000);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Triangles after subdivision");
                    }
                }
                lCheckbox("Smooth", &m.dispSmooth);
                helpMarker("Rounds the new triangles (Phong tessellation) before displacing, so low-poly curves don't stay faceted.");
                lCheckbox("Recalculate Normals", &m.dispRecalcNormals);
                helpMarker("Shade with the displaced shape's own normals (for maps without a matching normal map).");
            } else {
                mapSlot(app, m, "Height Map", m.texHeight, TexExtraHeight, false, true, &m.heightChannel, "Greyscale height (white = high)");
                lSliderFloat("Depth", &m.pomDepth, 0.0f, 0.3f, "%.3f");
                lSliderFloat("Depth Center", &m.pomDepthCenter, 0.0f, 1.0f, "%.2f");
                lSliderFloat("Contrast", &m.pomContrast, 0.0f, 4.0f, "%.2f");
                lSliderFloat("Contrast Center", &m.pomContrastCenter, 0.0f, 1.0f, "%.2f");
                lSliderFloat("Offset", &m.pomOffset, -1.0f, 1.0f, "%.2f");
                static const char* q[] = { "Low", "Medium", "High", "Very High" };
                lCombo("Quality", &m.pomQuality, q, 4);
            }
            matModuleEnd();
        }
    }
    // ---- Surface: Normals / Detail Normals
    {
        static const char* modes[] = { "Normals", "Detail Normals" };
        int sm = m.detailOn ? 1 : 0;
        const bool o = matModule("Surface", modes, 2, &sm, true);
        m.detailOn = sm == 1;
        if (o) {
            textureSlot(app, m, "Normal Map", TexNormal, false, "Tangent-space normal map");
            if (m.tex[TexNormal] >= 0) {
                static const char* conv[] = { "OpenGL (Y+)", "DirectX (Y-)", "Custom" };
                int c = (m.normalConvention == 2 || (m.normalFlip & 3)) ? 2 : (m.normalFlipY ? 1 : 0);
                leftLabel("Convention");
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
                if (ImGui::Combo("##conv", &c, conv, 3)) { m.normalConvention = c; if (c < 2) { m.normalFlipY = c == 1; m.normalFlip = 0; } }
                g_labelPending = false;
                ImGui::SameLine();
                if (ImGui::Button("\xEE\x9C\xA1##detect", ImVec2(ImGui::GetFrameHeight(), 0))) {   // search glyph: read it from the map
                    const int dd = detectNormalMap(app, m, m.tex[TexNormal], false);
                    showToast(app, dd == 1 ? "DirectX (Y-) normal map" : dd == 0 ? "OpenGL (Y+) normal map" : "Couldn't tell - pick it by eye");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Read the convention from the map");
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
            if (m.detailOn) {
                ImGui::Spacing();
                mapSlot(app, m, "Detail Normal Map", m.texDetail, TexExtraDetail, false, false, nullptr, "A tiling normal map: pores, weave, scratches", true);
                static bool lockD = true;
                lPair("Detail Tiling", m.detailScale, 0.01f, 1000.0f, "%.2f", &lockD);
                lCheckbox("Flip Y", &m.detailFlipY);
                mapSlot(app, m, "Detail Weight Map", m.texDetailMask, TexExtraDetailMask, false, true, &m.detailMaskChannel, "Where the detail shows (white)");
                lSliderFloat("Detail Weight", &m.detailStrength, 0.0f, 2.0f);
            }
            matModuleEnd();
        }
    }
    // ---- Albedo
    if (matModule("Albedo", nullptr, 0, nullptr, true)) {
        textureSlot(app, m, "Albedo Map", TexBase, true, "Base colour (sRGB)");
        lColor3("Color", m.baseColor);
        matModuleEnd();
    }
    // ---- Microsurface
    {
        static const char* modes[] = { "Roughness", "Gloss" };
        int g = m.glossMap ? 1 : 0;
        const bool o = matModule("Microsurface", modes, 2, &g);
        m.glossMap = g == 1;
        if (o) {
            textureSlot(app, m, m.glossMap ? "Gloss Map" : "Roughness Map", TexRoughness, false, "Greyscale microsurface");
            if (m.glossMap) { float gl = 1.0f - m.roughness; if (lSliderFloat("Gloss", &gl, 0.0f, 0.96f)) m.roughness = 1.0f - gl; }
            else lSliderFloat("Roughness", &m.roughness, 0.04f, 1.0f);
            matModuleEnd();
        }
    }
    // ---- Reflectivity
    {
        static const char* modes[] = { "Metalness", "Reflective Index", "Specular" };
        int r = std::clamp(m.reflectivityMode, 0, 2), was = r;
        const bool o = matModule("Reflectivity", modes, 3, &r);
        if (r != was) { m.reflectivityMode = r; if (r == 1) applyReflectiveIndex(m); }
        if (o) {
            if (r == 0) {
                textureSlot(app, m, "Metalness Map", TexMetallic, false, "Greyscale metal mask (white = metal)");
                lSliderFloat("Metalness", &m.metallic, 0.0f, 1.0f);
                lSliderFloat("Specular", &m.specular, 0.0f, 2.0f);
                if (m.transmission > 0.001f) helpMarker("On glass (Transmission): how strongly it reflects. 1 = what its IOR gives; 1.5-2 for a wet, glossy cornea.");
            } else if (r == 2) {
                // Marmoset's Specular: reflectance set straight - head-on (Intensity) and at grazing angles (Fresnel)
                lSliderFloat("Intensity", &m.specIntensity, 0.0f, 1.0f, "%.3f");
                helpMarker("Reflectance looking straight at it (F0). Skin, plastic, most non-metals: 0.04. Water 0.02, gems 0.1+, metals 0.5-1 (use a coloured Intensity).");
                lColor3("Intensity Color", m.specColor);
                lSliderFloat("Fresnel", &m.specFresnel, 0.0f, 1.0f, "%.2f");
                helpMarker("Reflectance at grazing angles (the rim). 1 = physical; lower it to tame edge shine (e.g. dusty or matte skin).");
                lColor3("Fresnel Color", m.specFresnelColor);
            } else {
                if (lSliderFloat("Index", &m.reflectiveIndex, 1.0f, 3.0f, "%.3f")) applyReflectiveIndex(m);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Water 1.33  Skin 1.4  Glass 1.5  Diamond 2.42");
            }
            matModuleEnd();
        }
    }
    // ---- Diffusion
    {
        static const char* modes[] = { "Lambertian", "Microfiber", "Unlit" };
        int d = std::clamp(m.diffusionMode, 0, 2), was = d;
        const bool o = matModule("Diffusion", modes, 3, &d, false, d == 1);
        if (d != was) {
            m.diffusionMode = d;
            if (d == 1 && m.sheen <= 0) m.sheen = 0.5f;
            if (was == 1 && m.transMode != 1) m.sheen = 0.0f;
        }
        if (o) {
            if (d == 1) {
                textureSlot(app, m, "Sheen Map", TexSheen, false, "Where the sheen is (white)");
                lSliderFloat("Sheen", &m.sheen, 0.0f, 1.0f);
                lColor3("Sheen Color", m.sheenColor);
                lSliderFloat("Sheen Roughness", &m.sheenRoughness, 0.05f, 1.0f);
            }
            matModuleEnd();
        }
    }
    // ---- Transmission
    {
        static const char* modes[] = { "None", "Subsurface Scattering", "Thin Surface", "Refraction" };
        int t = std::clamp(m.transMode, 0, 3), was = t;
        const bool o = matModule("Transmission", modes, 4, &t);
        if (t != was) {
            m.transMode = t;
            if (t != 1) m.subsurface = 0;
            if (t != 1 && t != 2) m.translucency = 0;
            if (t != 3) m.transmission = 0;
            if (t == 1 && m.subsurface <= 0) { m.subsurface = 0.6f; if (m.subsurfaceRadius <= 0) m.subsurfaceRadius = 0.35f; }   // 1 mm
            if (t == 2 && m.translucency <= 0) m.translucency = 0.5f;
            if (t == 3 && m.transmission <= 0) { m.transmission = 1.0f; m.doubleSided = true; }
            if (was == 1 && m.diffusionMode != 1) m.sheen = 0.0f;
        }
        if (o) {
            if (t == 1) {
                // laid out like Marmoset's Subsurface Scattering
                textureSlot(app, m, "Scatter Map", TexSubsurface, true, "Where and in what colour light scatters");
                lSliderFloat("Scatter", &m.subsurface, 0.0f, 1.0f);
                {
                    float mm = m.subsurfaceRadius / 0.35f;
                    if (lSliderFloat("Scatter Depth (mm)", &mm, 0.05f, 50.0f, "%.2f mm", ImGuiSliderFlags_Logarithmic)) m.subsurfaceRadius = mm * 0.35f;
                    helpMarker("How far light travels under the surface, in real millimetres (models in metres). Skin: 2-4 mm. Jade, wax, soap: 5-15 mm. Scatter Color sets it per colour: red at 1.0 travels the full depth, blue at 0.25 a quarter of it.");
                }
                lColor3("Scatter Color", m.subsurfaceColor);
                textureSlot(app, m, "Fuzz Map", TexSheen, false, "Where the fuzz (peach fuzz, velvet) shows");
                lSliderFloat("Fuzz", &m.sheen, 0.0f, 1.0f);
                lColor3("Fuzz Color", m.sheenColor);
                lCheckbox("Mask Fuzz with Gloss", &m.fuzzMaskGloss);
                helpMarker("Fuzz only where the surface is rough - not on glossy lips, wet eyes, oily spots.");
                bool tr = m.translucency > 0;
                if (lCheckbox("Use Translucency", &tr)) m.translucency = tr ? 0.5f : 0.0f;
                lSliderFloat("Mask", &m.sssMask, 0.0f, 1.0f);
                helpMarker("How much of the scatter shows (Marmoset's Mask). Use Albedo Alpha: the base colour map's alpha masks it.");
                lCheckbox("Use Albedo Alpha", &m.sssMaskAlbedoAlpha);
                if (m.sssMaskAlbedoAlpha) lCheckbox("Invert", &m.sssMaskInvert);
            }
            if (t == 2 || (t == 1 && m.translucency > 0)) {
                textureSlot(app, m, "Translucency Map", TexTranslucency, false, "Where light passes through (white)");
                lSliderFloat("Translucency", &m.translucency, 0.0f, 1.0f);
                lColor3("Translucency Color", m.translucencyColor);
                float cm = m.translucencyDepth * 100.0f;
                if (lSliderFloat("Thickness", &cm, 0.2f, 30.0f, "%.1f cm", ImGuiSliderFlags_Logarithmic)) m.translucencyDepth = cm / 100.0f;
            }
            if (t == 3) {
                lSliderFloat("Transmission", &m.transmission, 0.0f, 1.0f);
                lSliderFloat("IOR", &m.ior, 1.0f, 2.6f, "%.3f");
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Water 1.33  Cornea 1.376  Glass 1.5  Diamond 2.42");
                lSliderFloat("Dispersion", &m.dispersion, 0.0f, 1.0f);
                lColor3("Tint", m.glassTint);
                lCheckbox("Thin (a shell)", &m.thinGlass);
                if (!m.thinGlass) {
                    float mm = m.glassDepth * 1000.0f;
                    if (lSliderFloat("Depth behind", &mm, 0.5f, 200.0f, "%.1f mm", ImGuiSliderFlags_Logarithmic)) m.glassDepth = mm / 1000.0f;
                    helpMarker("Real-time: how far behind the glass what you see through it lies - it sets how much the glass bends it.\nA cornea over the iris: ~3 mm. A glass of water: ~30 mm. (Ray tracing bends by the real shape.)");
                }
                helpMarker("For a cornea, a bubble or a window pane: it reflects like glass but doesn't bend the light,\nso what's inside (the iris) shows clearly instead of a milky blur. Arnold's Thin walled.");
            }
            matModuleEnd();
        }
    }
    // ---- Reflection: GGX / Hair / Stylized hair
    {
        static const char* modes[] = { "GGX", "Anisotropic", "Glint", "Hair", "Stylized Hair" };
        const int sh = std::clamp(m.shading, 0, 2);
        int ui = sh == 1 ? 3 : sh == 2 ? 4 : std::clamp(m.reflectionLobe, 0, 2);
        const bool o = matModule("Reflection", modes, 5, &ui, false, ui != 0);
        m.shading = ui == 3 ? 1 : ui == 4 ? 2 : 0;
        if (ui <= 2) m.reflectionLobe = ui;
        const int sm = m.shading;
        if (o && sm == 0 && ui == 1) {
            mapSlot(app, m, "Direction Map", m.texAnisoDir, TexExtraAniso, false, false, nullptr, "RG = the direction of the brushing / grooves (tangent space)");
            if (m.texAnisoDir >= 0) lCheckbox("Swap X/Y", &m.anisoSwapXY);
            lSliderFloat("Anisotropy", &m.anisotropy, -1.0f, 1.0f, "%.2f");
            lSliderFloat("Direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f\xC2\xB0");
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
            matModuleEnd();
        } else if (o && sm == 0 && ui == 2) {
            lSliderFloat("Glint Intensity", &m.glintIntensity, 0.0f, 4.0f, "%.2f");
            lSliderFloat("Glint Density", &m.glintDensity, 0.0f, 1.0f, "%.2f");
            lSliderFloat("Glint Scale", &m.glintScale, 4.0f, 2000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
            lSliderFloat("Glint Roughness", &m.glintRoughness, 0.0f, 0.5f, "%.3f");
            matModuleEnd();
        } else if (o) {
            {
                static const char* dirs[] = { "Along U", "Along V" };
                lCombo("Strand Direction", &m.hairDirection, dirs, 2);
                lSliderFloat("Direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f\xC2\xB0");
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
            }
            if (sm == 1) {
                bool mel = m.melanin >= 0;
                if (lCheckbox("Melanin", &mel)) m.melanin = mel ? 0.6f : -1.0f;
                helpMarker("Natural hair colour, like Maya's aiStandardHair: Melanin sets how dark (0 white / blonde, 0.5 brown, 1 black), Redness how ginger / auburn. The Albedo colour then only tints it (leave it white). Off: the Albedo colour as picked.");
                if (m.melanin >= 0) {
                    lSliderFloat("Melanin Amount", &m.melanin, 0.0f, 1.0f, "%.2f");
                    lSliderFloat("Melanin Redness", &m.melaninRedness, 0.0f, 1.0f, "%.2f");
                }
                lSliderFloat("Shift", &m.hairShift, -0.5f, 0.5f);
                lSliderFloat("Second Highlight", &m.hairSecondary, 0.0f, 2.0f);
                lSliderFloat("Second Shift", &m.hairShift2, -0.5f, 0.5f);
            }
            if (sm == 2) {
                subHeading("Clumps");
                lSliderFloat("Clumps", &m.shStrands, 1.0f, 24.0f, "%.0f");
                lSliderFloat("Roundness", &m.shGroove, 0.0f, 1.5f);
                lSliderFloat("Variation", &m.shColorVariation, 0.0f, 0.4f);
                subHeading("Shine");
                lColor3("Color", m.shShineColor);
                lSliderFloat("Strength", &m.shShine, 0.0f, 3.0f);
                lSliderFloat("Crispness", &m.shShineSharp, 0.0f, 1.0f);
                lSliderFloat("Position", &m.hairShift, -0.5f, 0.5f);
                subHeading("Tips");
                lSliderFloat("Cut Length", &m.shCut, 0.0f, 1.0f);
                lSliderFloat("Cut Variation", &m.shCutVariation, 0.0f, 1.0f);
                lSliderFloat("Pointiness", &m.shCutPointy, 0.1f, 4.0f);
                lCheckbox("Flip", &m.shFlipV);
                lCheckbox("Show Strands", &m.shDebug);
                subHeading("Gradient");
                lCheckbox("Root to Tip", &m.shGradient);
                if (m.shGradient) {
                    lColor3("Root", m.shRootColor);
                    lColor3("Tip", m.shTipColor);
                    lSliderFloat("Position##g", &m.shGradientPos, 0.0f, 1.0f);
                    lSliderFloat("Blend", &m.shGradientSoft, 0.0f, 1.0f);
                }
            }
            matModuleEnd();
        }
    }
    // ---- Clearcoat: GGX / thin film (Newton's rings)
    {
        static const char* modes[] = { "None", "GGX", "Thin Film" };
        int c = std::clamp(m.coatMode, 0, 2), was = c;
        const bool o = matModule("Clearcoat", modes, 3, &c);
        if (c != was) {
            m.coatMode = c;
            if (c != 1) m.coat = 0;
            if (c != 2) m.thinFilm = 0;
            if (c == 1 && m.coat <= 0) m.coat = 1.0f;
            if (c == 2 && m.thinFilm <= 0) m.thinFilm = 1.0f;
        }
        if (o) {
            if (c == 1) {
                lSliderFloat("Strength", &m.coat, 0.0f, 1.0f);
                lSliderFloat("Roughness", &m.coatRoughness, 0.02f, 1.0f);
            } else if (c == 2) {
                lSliderFloat("Strength", &m.thinFilm, 0.0f, 1.0f);
                lSliderFloat("Thickness", &m.thinFilmThickness, 100.0f, 1200.0f, "%.0f nm");
                lSliderFloat("IOR", &m.thinFilmIOR, 1.05f, 2.5f);
            }
            matModuleEnd();
        }
    }
    // ---- Occlusion
    if (matModule("Occlusion", nullptr, 0, nullptr)) {
        textureSlot(app, m, "Occlusion Map", TexAO, false, "Ambient occlusion");
        lSliderFloat("Occlusion", &m.aoStrength, 0.0f, 1.0f);
        textureSlot(app, m, "Packed ORM", TexORM, false, "Occlusion R, roughness G, metalness B");
        matModuleEnd();
    }
    // ---- Emission
    {
        static const char* modes[] = { "None", "Emissive", "Heat", "Fluorescent" };
        int e = std::clamp(m.emissionMode, 0, 3), was = e;
        const bool o = matModule("Emission", modes, 4, &e);
        if (e != was) {
            m.emissionMode = e;
            if (e == 0) m.emissiveStrength = 0;
            else if (m.emissiveStrength <= 0) m.emissiveStrength = 1.0f;
            if (e == 2) heatColor(m.heatKelvin, m.emissive);
        }
        if (o) {
            if (e == 1 || e == 3) {
                textureSlot(app, m, e == 3 ? "Fluorescent Map" : "Emissive Map", TexEmissive, true, e == 3 ? "Where it fluoresces, and in what colour" : "Glowing parts");
                lColor3("Color", m.emissive);
            } else {
                if (lSliderFloat("Temperature", &m.heatKelvin, 800.0f, 12000.0f, "%.0f K", ImGuiSliderFlags_Logarithmic)) heatColor(m.heatKelvin, m.emissive);
                textureSlot(app, m, "Heat Map", TexEmissive, true, "Where it glows");
            }
            lSliderFloat("Intensity", &m.emissiveStrength, 0.0f, 10.0f);
            if (e != 3) lCheckbox("Lights the Scene", &m.emitLight);
            matModuleEnd();
        }
    }
    // ---- Transparency
    {
        static const char* modes[] = { "None", "Cutout", "Dither", "Fade" };
        int t = std::clamp(m.transparencyMode, 0, 3), was = t;
        const bool o = matModule("Transparency", modes, 4, &t);
        if (t != was) {
            m.transparencyMode = t;
            m.alphaCutout = t == 1 || t == 2;
            m.alphaToCoverage = t == 2;
            if (t == 3) { if (m.opacity >= 0.999f) m.opacity = 0.5f; } else m.opacity = 1.0f;
        }
        if (o) {
            textureSlot(app, m, "Alpha Map", TexOpacity, false, "White = solid. None: the albedo's alpha");
            if (t == 3) lSliderFloat("Opacity", &m.opacity, 0.0f, 1.0f);
            else lSliderFloat("Threshold", &m.alphaThreshold, 0.05f, 0.95f);
            matModuleEnd();
        }
    }
    // ---- Extra: two sides, rim glow and ink lines
    if (matModule("Extra", nullptr, 0, nullptr)) {
        lCheckbox("Double Sided", &m.doubleSided);
        lSliderFloat("Fresnel Glow", &m.fresnel, 0.0f, 2.0f);
        if (m.fresnel > 0) { lColor3("Glow Color", m.fresnelColor); lSliderFloat("Glow Falloff", &m.fresnelPower, 0.5f, 8.0f); }
        Scene& sc = app.scene;
        const int mi = (int)(&m - sc.materials.data());
        std::vector<int> users;
        for (size_t i = 0; i < sc.meshes.size(); i++) {
            if (sc.meshes[i].deleted) continue;
            for (const MeshPart& p : sc.meshes[i].parts) if (p.material == mi) { users.push_back((int)i); break; }
        }
        if (!users.empty()) {
            Mesh& first = sc.meshes[users[0]];
            int mode = first.outlineMode;
            float col[3] = { first.outlineColor[0], first.outlineColor[1], first.outlineColor[2] };
            float width = first.outlineWidth;
            static const char* om[] = { "Scene", "None", "Custom" };
            bool changed = lCombo("Outline", &mode, om, 3);
            if (mode == 2) {
                changed |= lColor3("Line Color", col);
                changed |= lSliderFloat("Line Width", &width, 0.0f, 4.0f, "%.2fx");
            }
            if (changed)
                for (int u : users) {
                    Mesh& me = sc.meshes[u];
                    me.outlineMode = mode; me.outlineWidth = width;
                    for (int k = 0; k < 3; k++) me.outlineColor[k] = col[k];
                }
        }
        (void)stylized;
        matModuleEnd();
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
    if (g_focusTab && std::strcmp(g_focusTab, "###materials") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_COLOR, "Materials###materials"), &app.showMaterials)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (app.selMaterial >= (int)sc.materials.size()) app.selMaterial = -1;

    // Toolbar: new / duplicate / delete
    {
        auto icon = [&](const char* glyph, const char* tip, bool enabled) {
            if (!enabled) ImGui::BeginDisabled();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            bool hit = ImGui::Button(glyph, ImVec2(ImGui::GetFrameHeight(), 0));
            ImGui::PopStyleColor();
            if (!enabled) ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
            ImGui::SameLine(0, 2 * dpi);
            return hit;
        };
        if (icon(IC_ADD "##newmat", "New material", true)) {
            Material nm; nm.name = "Material " + std::to_string(sc.materials.size() + 1);
            sc.materials.push_back(nm); app.selMaterial = (int)sc.materials.size() - 1;
        }
        const bool has = app.selMaterial >= 0;
        if (icon("\xEE\xA3\x88##dupmat", "Duplicate", has)) {
            Material copy = sc.materials[app.selMaterial]; copy.name += " copy";
            sc.materials.push_back(copy); app.selMaterial = (int)sc.materials.size() - 1;
        }
        if (icon(IC_DELETE "##delmat", "Delete (its meshes take a neighbouring material)", has && sc.materials.size() > 1)) g_deleteMaterial = app.selMaterial;
        ImGui::NewLine();
    }

    // Material balls: a grid that fills the panel's width
    if (app.thumbs.size() < sc.materials.size()) { app.thumbs.resize(sc.materials.size()); app.thumbKeys.resize(sc.materials.size(), 0); }
    const float gap = 4 * dpi;
    const float avail = ImGui::GetContentRegionAvail().x - 8 * dpi;
    const int perRow = std::max(2, (int)((avail + gap) / (96 * dpi + gap)));
    const float ball = std::floor((avail - gap * (perRow - 1)) / perRow);
    const int px = std::clamp((int)(ball + 0.5f), 64, 192);
    int rendered = 0;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4 * dpi, 4 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    const float cell = ball + ImGui::GetTextLineHeight() + gap * 2;
    const float rows = (float)((sc.materials.size() + perRow - 1) / perRow);
    const float gridH = std::max(1.0f, std::min(rows, 2.0f)) * cell + 8 * dpi;
    ImGui::BeginChild("##balls", ImVec2(0, gridH), ImGuiChildFlags_ResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    for (size_t i = 0; i < sc.materials.size(); i++) {
        uint64_t key = materialKey(sc.materials[i], app.settings, sc.textures.size()) ^ ((uint64_t)px << 40) ^ ((uint64_t)sc.materials[i].diffusionMode << 56);
        if ((app.thumbKeys[i] != key || !app.thumbs[i].colorSRV) && rendered < 3) {
            app.renderer.ensureTarget(app.thumbs[i], px, px, 4);
            if (app.renderer.renderMaterialBall(app.thumbs[i], sc, (int)i, app.settings)) app.thumbKeys[i] = key;
            rendered++;
        }
        ImGui::PushID((int)i);
        ImGui::BeginGroup();
        const bool sel = app.selMaterial == (int)i;
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball, ball));
        else ImGui::Dummy(ImVec2(ball, ball));
        if (ImGui::IsItemClicked()) app.selMaterial = (int)i;
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            int mi = (int)i;
            ImGui::SetDragDropPayload("STAGER_MAT", &mi, sizeof(mi));
            if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball * 0.6f, ball * 0.6f));
            ImGui::TextUnformatted(sc.materials[i].name.c_str());
            ImGui::EndDragDropSource();
        }
        if (sel) ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + ball, p.y + ball), IM_COL32(255, 158, 28, 255), 4.0f, 0, 2.0f);
        std::string n = sc.materials[i].name.empty() ? "(unnamed)" : sc.materials[i].name;
        if (ImGui::CalcTextSize(n.c_str()).x > ball) { while (n.size() > 3 && ImGui::CalcTextSize((n + "..").c_str()).x > ball) n.pop_back(); n += ".."; }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, 1 * dpi));
        if (sel) ImGui::TextUnformatted(n.c_str()); else ImGui::TextDisabled("%s", n.c_str());
        ImGui::PopStyleVar();
        ImGui::EndGroup();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", sc.materials[i].name.c_str());
        if (ImGui::BeginPopupContextItem("##ballmenu")) {
            if (ImGui::MenuItem("Duplicate")) { Material copy = sc.materials[i]; copy.name += " copy"; sc.materials.push_back(copy); app.selMaterial = (int)sc.materials.size() - 1; }
            if (ImGui::MenuItem("Delete", nullptr, false, sc.materials.size() > 1)) g_deleteMaterial = (int)i;
            ImGui::EndPopup();
        }
        ImGui::PopID();
        if ((i + 1) % perRow != 0 && i + 1 < sc.materials.size()) ImGui::SameLine();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (g_deleteMaterial >= 0) { deleteMaterial(app, g_deleteMaterial); g_deleteMaterial = -1; }

    if (app.selMaterial >= 0) {
        Material& m = sc.materials[app.selMaterial];
        ImGui::Spacing();
        char buf[128];
        snprintf(buf, sizeof(buf), "%s", m.name.c_str());
        const float presetW = ImGui::GetFrameHeight() * 1.4f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - presetW - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::InputText("##matname", buf, sizeof(buf))) m.name = buf;
        ImGui::SameLine();
        if (ImGui::Button("\xEE\x9C\x92##presets", ImVec2(presetW, 0))) ImGui::OpenPopup("##matpresets");   // "more" glyph
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Presets");
        if (ImGui::BeginPopup("##matpresets")) {
            for (int j = 0; j < IM_ARRAYSIZE(kMaterialPresetOrder); j++) {
                const int i = kMaterialPresetOrder[j];
                if (ImGui::Selectable(kMaterialPresets[i], m.preset == i)) applyMaterialPreset(m, i);
            }
            ImGui::EndPopup();
        }
        ImGui::Spacing();
        materialEditor(app, m);
    }
    ImGui::End();
}
