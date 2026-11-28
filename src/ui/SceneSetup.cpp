// Scene setup: object roles, imported lights and cameras.
#include "StagerApp.h"

static void presetChips(App& app);

void roleFlags(Mesh& m) {
    if (m.stage == 1 || m.stage == 2) return;
    m.prop = m.role == 1 || m.role == 2 || m.role == 4;
    m.stage = m.role == 2 ? 3 : m.role == 4 ? 4 : 0;
}

void setMeshRole(App& app, int mi, int role) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    Mesh& m = app.scene.meshes[mi];
    const int was = m.role;
    m.role = std::clamp(role, 0, 4);
    roleFlags(m);
    if (was == 3 && m.role != 3 && mi < (int)app.physics.clothMeshes.size()) { app.physics.clothMeshes[mi].enabled = false; app.physics.markDirty(); }
    if (m.role == 3 && !(mi < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[mi].enabled)) makeMeshCloth(app, mi);
    if (m.role == 4 && was != 4)
        for (MeshPart& part : m.parts) if (part.material >= 0 && part.material < (int)app.scene.materials.size()) {
            Material& mt = app.scene.materials[part.material];
            for (int k = 0; k < 3; k++) mt.emissive[k] = mt.baseColor[k];
            mt.emissiveStrength = std::max(mt.emissiveStrength, 2.0f);
            mt.doubleSided = true;
        }
    app.timeJumped = true;
}

static int guessRole(const App& app, int mi) {
    const Mesh& m = app.scene.meshes[mi];
    std::string n = m.name; for (char& c : n) c = (char)std::tolower((unsigned char)c);
    auto has = [&](std::initializer_list<const char*> ws) { for (const char* w : ws) if (n.find(w) != std::string::npos) return true; return false; };
    if (has({ "vfx", "fx_", "_fx", "trail", "slash", "spark", "glow", "beam", "smoke", "flame", "fire", "energy", "shockwave", "aura", "muzzle" })) return 4;
    if (m.skinned) return has({ "cape", "cloak", "skirt", "scarf", "flag", "banner", "curtain" }) ? 3 : 0;
    if (has({ "cape", "cloak", "skirt", "scarf", "flag", "banner", "curtain", "cloth", "sheet", "tarp" })) return 3;
    if (has({ "floor", "ground", "wall", "env", "terrain", "building", "room", "backdrop", "background", "sky", "street", "road", "level", "set_", "_set", "stage" })) return 2;
    // big static things are the set; small ones are props
    Vec3 e = m.localMax - m.localMin;
    const float big = std::max(e.x, std::max(e.y, e.z));
    float charH = 1.8f;
    for (const Mesh& o : app.scene.meshes) if (o.skinned) { charH = std::max(0.5f, app.boundsMax.y - app.boundsMin.y); break; }
    return big > charH * 2.5f ? 2 : 1;
}

static void sceneSetupGuess(App& app) {
    int statics = 0;
    for (int i = 0; i < (int)app.scene.meshes.size(); i++) {
        Mesh& m = app.scene.meshes[i];
        if (m.stage == 1 || m.stage == 2 || m.deleted) continue;
        if (!m.skinned) statics++;
        const int r = guessRole(app, i);
        if (r == 3) { m.role = 0; continue; }
        m.role = r;
        roleFlags(m);
    }
    if (statics >= 2 || !app.scene.lights.empty() || app.scene.cameras.size() > 0) app.showSceneSetup = true;
}

// Lights from the file -> Stager lights (up to 8), brightness relative to the file's brightest
static void importFileLights(App& app) {
    const Scene& sc = app.scene;
    RenderSettings& s = app.settings;
    if (sc.lights.empty()) return;
    std::vector<float> iv;
    for (const LightInfo& l : sc.lights) iv.push_back(std::max(1e-4f, l.intensity));
    std::sort(iv.begin(), iv.end());
    const float med = iv[iv.size() / 2];
    s.lightCount = 0;
    for (const LightInfo& l : sc.lights) {
        if (s.lightCount >= kMaxExtraLights) break;
        ExtraLight e;
        snprintf(e.name, sizeof(e.name), "%s", l.name.c_str());
        const Mat4 W = (l.node >= 0 && l.node < (int)app.nodeWorld.size()) ? app.nodeWorld[l.node] : Mat4::identity();
        Vec3 p = W.translation();
        e.pos[0] = p.x; e.pos[1] = p.y; e.pos[2] = p.z;
        Vec3 d = W.transformPoint(l.localDir) - p;
        if (length(d) < 1e-6f) d = Vec3(0, -1, 0);
        dirYawPitch(d, e.yaw, e.pitch);
        e.type = l.type == 1 ? LightDirectional : l.type == 2 ? LightSpot : l.type == 3 ? LightArea : LightOmni;
        for (int k = 0; k < 3; k++) e.color[k] = l.color[k];
        const float rel = l.intensity / med;
        e.intensity = std::clamp((e.type == LightDirectional ? 1.2f : 5.0f) * rel, 0.05f, 200.0f);
        e.spotAngle = std::clamp(l.outerAngle * (l.outerAngle < 90.0f ? 2.0f : 1.0f), 5.0f, 170.0f);
        e.range = std::max(10.0f, length(p - (app.boundsMin + app.boundsMax) * 0.5f) * 3.0f);
        s.lights[s.lightCount++] = e;
    }
    showToast(app, std::to_string(s.lightCount) + " lights from the file - your studio key / fill / rim are still on (Lighting panel)");
}

void sceneSetupWindow(App& app) {
    if (!app.showSceneSetup) return;
    ImGui::SetNextWindowSize(ImVec2(640 * ImGui::GetStyle().FontScaleDpi, 520 * ImGui::GetStyle().FontScaleDpi), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Scene setup###scenesetup", &app.showSceneSetup)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    ImGui::TextWrapped("What each object is. Stager uses it for framing (F), shadows, physics and the Outliner. "
                       "Drag a material ball or a preset onto an object in the viewport to dress it.");
    if (ImGui::Button("Guess again")) {
        for (int i = 0; i < (int)sc.meshes.size(); i++) { Mesh& m = sc.meshes[i]; if (m.stage == 1 || m.stage == 2 || m.deleted || m.role == 3) continue; int r = guessRole(app, i); if (r != 3) setMeshRole(app, i, r); }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("From the names (cape, floor, fx_trail...) and sizes. Cloth is only set when you pick it.");
    ImGui::Separator();
    const float rowH = ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("##roles", ImVec2(0, std::min(rowH * (float)(sc.meshes.size() + 1), ImGui::GetContentRegionAvail().y * 0.55f)), ImGuiChildFlags_Borders);
    if (ImGui::BeginTable("##rt", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.5f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < (int)sc.meshes.size(); i++) {
            Mesh& m = sc.meshes[i];
            if (m.deleted || m.stage == 1 || m.stage == 2) continue;
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            bool sel = app.selKind == App::SelMesh && app.selIndex == i;
            if (ImGui::Selectable((m.name + (m.skinned ? "  (skinned)" : "")).c_str(), sel)) { app.multi.clear(); selectItem(app, App::SelMesh, i); }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            int r = m.role;
            if (ImGui::Combo("##role", &r, kRoleNames, 5)) setMeshRole(app, i, r);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (!m.parts.empty() && m.parts[0].material >= 0 && m.parts[0].material < (int)sc.materials.size()) {
                int cur = m.parts[0].material;
                if (ImGui::BeginCombo("##mat", sc.materials[cur].name.c_str())) {
                    for (int k = 0; k < (int)sc.materials.size(); k++) {
                        ImGui::PushID(k);
                        if (ImGui::Selectable(sc.materials[k].name.c_str(), cur == k)) { for (MeshPart& part : m.parts) part.material = k; app.selMaterial = k; }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::TableNextColumn();
            ImGui::Checkbox("##vis", &m.visible);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("Character: framing + body colliders.  Prop: its own list, moves freely.  Set: walls / floors, left out of framing.\nCloth: simulated (paint where it's pinned in Physics).  VFX: glows in its colour, no shadow.");
    ImGui::Separator();
    presetChips(app);
    ImGui::Separator();
    if (!sc.lights.empty()) {
        ImGui::Text("%d light%s in the file", (int)sc.lights.size(), sc.lights.size() == 1 ? "" : "s");
        ImGui::SameLine();
        if (ImGui::Button("Use them")) importFileLights(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replaces the extra lights (Lighting panel) with the file's - placed and aimed like in Maya / Blender.\nBrightness is relative to the file's own (tweak to taste). Up to 8.");
    } else ImGui::TextDisabled("No lights in the file (Maya / Blender lights come across when the FBX export includes them).");
    if (!sc.cameras.empty()) {
        ImGui::Text("%d camera%s in the file:", (int)sc.cameras.size(), sc.cameras.size() == 1 ? "" : "s");
        for (int i = 0; i < (int)sc.cameras.size(); i++) {
            ImGui::PushID(5000 + i);
            ImGui::SameLine();
            if (ImGui::SmallButton(sc.cameras[i].name.c_str())) pickFileCamera(app, i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Look through it (Timeline > Camera cuts switches between cameras over the shot)");
            ImGui::PopID();
        }
    }
    ImGui::End();
}

// Material presets you drag onto an object in the viewport (it gets its own new material)
static void presetChips(App& app) {
    ImGui::TextDisabled("Material presets - drag onto an object:");
    const int n = 15;
    float x = 0;
    const float avail = ImGui::GetContentRegionAvail().x;
    for (int p = 0; p < n; p++) {
        const float w = ImGui::CalcTextSize(kMaterialPresets[p]).x + ImGui::GetStyle().FramePadding.x * 2;
        if (p > 0) { if (x + w + ImGui::GetStyle().ItemSpacing.x < avail) ImGui::SameLine(); else x = 0; }
        ImGui::PushID(7000 + p);
        ImGui::SmallButton(kMaterialPresets[p]);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("STAGER_PRESET", &p, sizeof(p));
            ImGui::Text("%s", kMaterialPresets[p]);
            ImGui::TextDisabled("Drop on an object: the part under the mouse\n(Shift: the whole object). Keeps its textures.");
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
        x += w + ImGui::GetStyle().ItemSpacing.x;
    }
}

void openAny(App& app, const std::string& p) {
    std::string low = p;
    for (char& c : low) c = (char)std::tolower((unsigned char)c);
    if (low.size() > 6 && low.substr(low.size() - 6) == ".stage") openStage(app, p);
    else if (low.size() > 7 && low.substr(low.size() - 7) == ".stager") openScene(app, p);
    else {
        loadFile(app, p); app.scenePath.clear(); addRecent(p);
        sceneSetupGuess(app);
    }
}

void openSceneDialog(App& app) {
    std::string p = openFileDialog(app.hwnd, L"Stages and 3D files (*.stage;*.stager;*.fbx;*.obj)\0*.stage;*.stager;*.fbx;*.obj\0Stager stage (*.stage)\0*.stage\0All files\0*.*\0");
    if (!p.empty()) openAny(app, p);
}
