// Studio set dressing: backdrop and reference balls.
#include "StagerApp.h"

// Studio background: a seamless paper backdrop mesh (and a mirror ball) around the character.
// They're set dressing (Mesh::stage): left out of bounds / framing / the shadow fit; the backdrop is locked.
static int addStudioPiece(App& app, const char* id) {
    std::string err;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    const int before = (int)app.scene.meshes.size();
    if (app.scene.appendProps(std::string("builtin:") + id, err) == 0) return -1;
    const float h = std::max(0.2f, bmax.y - bmin.y);
    const float k = std::max(1.0f, h / 1.8f);
    const Vec3 c = (bmin + bmax) * 0.5f;
    const bool ball = std::string(id) != "backdrop";
    for (int i = before; i < (int)app.scene.meshes.size(); i++) {
        Mat4 sc = Mat4::identity();
        if (!ball) { sc.m[0][0] = sc.m[1][1] = sc.m[2][2] = k; }
        Vec3 at = ball ? Vec3(bmax.x + 0.35f * k, app.scene.groundHeight, c.z + 0.25f * k) : Vec3(c.x, app.scene.groundHeight, c.z);
        app.scene.meshes[i].userXform = translation(at) * sc;
        // the paper backdrop is matte: a faint, wide highlight only
        if (!ball)
            for (const MeshPart& p : app.scene.meshes[i].parts)
                if (p.material >= 0 && p.material < (int)app.scene.materials.size()) {
                    Material& m = app.scene.materials[p.material];
                    m.roughness = 0.95f; m.specular = 0.25f;
                }
    }
    return before;
}

static bool hasStage(const App& app, int kind, bool liveOnly) {
    for (const Mesh& m : app.scene.meshes) if (m.stage == kind && (!liveOnly || !m.deleted)) return true;
    return false;
}

void setMirrorBall(App& app, bool on) {
    bool any = false;
    for (Mesh& m : app.scene.meshes) if (m.stage == 2 && !m.deleted) { m.visible = on; any = true; }
    if (on && !any && addStudioPiece(app, "mirrorball") >= 0) meshesChanged(app);
}

bool mirrorBallShown(const App& app) {
    for (const Mesh& m : app.scene.meshes) if (m.stage == 2 && !m.deleted && m.visible) return true;
    return false;
}

// Every frame: Studio on = the backdrop is there (added the first time); leaving Studio hides the set.
void syncStudio(App& app) {
    static int last = -1;
    const int bg = app.settings.bgPreset;
    const bool want = bg == 5 && !(app.settings.hdri && app.settings.hdriBackground);
    const bool was = last == 5;
    if (want && !hasStage(app, 1, false)) {
        bool added = addStudioPiece(app, "backdrop") >= 0;
        if (!hasStage(app, 2, false)) added |= addStudioPiece(app, "mirrorball") >= 0;
        if (added) meshesChanged(app);
    } else if (want && !was && last != -1) {
        for (Mesh& m : app.scene.meshes) if (m.stage) { m.deleted = false; m.visible = true; }
        meshesChanged(app);
    } else if (!want && was) {
        for (Mesh& m : app.scene.meshes) if (m.stage && !m.deleted && m.visible) m.visible = false;
    }
    last = want ? 5 : bg;
}

// Import > Add as a character: another skinned, animated character beside the first one
void addCharacter(App& app, const std::string& p) {
    std::string err;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    bool hadSomething = false;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted && m.visible) hadSomething = true;
    if (!app.scene.appendCharacter(p, err)) { app.message = "Could not add that character:\n\n" + err; return; }
    const int k = (int)app.scene.extras.size() - 1;
    Scene::ExtraChar& e = app.scene.extras[k];
    // stand it next to what's there, on the same floor
    std::vector<Mat4> w;
    e.scene->evaluate(e.scene->timeBegin(), w);
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (const Mat4& m : w) { mn = vmin(mn, m.translation()); mx = vmax(mx, m.translation()); }
    if (hadSomething && !w.empty()) {
        float gap = std::max(0.3f, (bmax.x - bmin.x) * 0.25f);
        e.xform = translation(Vec3(bmax.x + gap - mn.x, 0, 0));
    }
    meshesChanged(app);
    app.timeJumped = true;
    if (e.scene->currentClip >= 0) app.playing = true;
    app.playStart = app.playEnd = -1;
    selectItem(app, App::SelExtra, k);
    addRecent(p);
}

void importAnimationForDialog(App& app, int k) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err; int m = 0, t = 0;
    if (app.scene.importAnimationFor(k, p, err, m, t) == 0) { app.message = "Could not import that animation:\n\n" + err; return; }
    app.timeJumped = true;
    app.message = "Added the animation to " + app.scene.extras[k].name + "  (" + std::to_string(m) + " of " + std::to_string(t) + " joints matched).";
}

void importFile(App& app, const std::string& p) {
    bool empty = true;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted) empty = false;
    if (empty) {
        // the first model on an empty stage gets the studio lights (unless you've added your own)
        RenderSettings& st = app.settings;
        bool lit = !st.key.removed || !st.fill.removed || !st.rim.removed || st.lightCount > 0;
        loadFile(app, p); app.scenePath.clear(); addRecent(p);
        if (!lit) applyPreset(app, 0);
        return;
    }
    g_importAsk = p;
}

void importDialog(App& app) { std::string p = openFileDialog(app.hwnd); if (!p.empty()) importFile(app, p); }

void importAskPopup(App& app) {
    if (!g_importAsk.empty() && !ImGui::IsPopupOpen("Import###importask")) ImGui::OpenPopup("Import###importask");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Import###importask", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", nameOf(g_importAsk).c_str());
        ImGui::TextDisabled("There's already something in the scene.");
        ImGui::Spacing();
        if (ImGui::Button("Add as a character", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); addCharacter(app, p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keeps everything and adds this file as another character: skeleton, skin and its animation,\nwith its own place in the Scene panel. Move it with the gizmo.");
        ImGui::SameLine();
        if (ImGui::Button("Add as an object", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); addToScene(app, p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keeps everything and adds this file's meshes as objects (props) you can move.\nA skinned file comes in frozen in its first pose.");
        ImGui::SameLine();
        if (ImGui::Button("Replace the character", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); loadFile(app, p); app.scenePath.clear(); addRecent(p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Loads this file as the character (skeleton, animation), replacing the current one.");
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { g_importAsk.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}
