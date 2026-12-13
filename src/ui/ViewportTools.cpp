// Ray tracing toggle, smooth preview, vertex snapping.
#include "StagerApp.h"

// Ray tracing switch (with the warning the first time)
static bool g_askRayTracing = false;

static bool integratedGpu(const App& app) {
    std::string n = app.renderer.gpuName;
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n.find("intel") != std::string::npos || n.find("iris") != std::string::npos || n.find("uhd") != std::string::npos ||
           n.find("radeon(tm) graphics") != std::string::npos || n.find("microsoft basic") != std::string::npos;
}

void setRayTraced(App& app, bool on) {
    if (!on) { app.settings.rayTraced = false; return; }
    if (!app.rtWarned) { g_askRayTracing = true; return; }
    app.settings.mode = 0;
    app.settings.rayTraced = true;
}

void rayTracingPopup(App& app) {
    if (g_askRayTracing) { ImGui::OpenPopup("Ray traced mode"); g_askRayTracing = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Ray traced mode", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34);
        ImGui::TextUnformatted("Ray tracing follows real light paths: soft shadows from the size of each light, real reflections "
                               "and light bouncing between surfaces. Before you switch it on:");
        ImGui::Spacing();
        const char* notes[] = {
            "The picture starts grainy and cleans up while nothing moves. Moving the camera, playing, or changing a setting starts it again.",
            "It is much heavier than the real-time view. Big scenes and high subdivision levels take longer to prepare.",
            "On integrated graphics (Intel Iris / UHD) it can be very slow; Stager lowers the resolution scale to 50% there.",
            "If the screen freezes or flickers, Windows may reset the graphics driver. Lower Resolution scale or Bounces, or switch ray tracing off.",
            "While paused, physics holds still so the image can settle (Ctrl+drag still pulls cloth).",
            "Stylized (toon) shading and outlines are real-time only. Joints draw on top; the helper grid and selection outline are hidden.",
            "Renders use the Render samples setting (the Render tab): expect seconds per frame instead of milliseconds."
        };
        for (const char* n : notes) ImGui::BulletText("%s", n);
        if (integratedGpu(app))
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.3f, 1), "This app is running on %s, an integrated GPU. Expect it to be slow.", app.renderer.gpuName.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button("Turn on ray tracing", ImVec2(ImGui::GetFontSize() * 11, 0))) {
            app.rtWarned = true;
            if (integratedGpu(app)) { app.settings.rtScale = 0.5f; app.settings.rtBounces = 2; }
            setRayTraced(app, true);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(ImGui::GetFontSize() * 6, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// Subdivision and vertex snapping
void syncSubdivision(App& app) {
    bool changed = false;
    for (int i = 0; i < (int)app.scene.meshes.size(); i++) {
        Mesh& m = app.scene.meshes[i];
        if (m.normalAngle != m.normalAngleApplied) {
            app.scene.applyNormals(i);
            if (m.subdivApplied >= 0) { app.renderer.uploadMesh(app.scene, i); changed = true; }
        }
        if (m.subdivLevel == m.subdivApplied && (m.subdivLevel == 0 || m.subdivMode == m.subdivModeApplied)) continue;
        app.scene.applySubdivision(i);
        app.renderer.uploadMesh(app.scene, i);
        changed = true;
    }
    if (changed) { app.physics.markDirty(); app.timeJumped = true; }
}

// Posed world positions of every visible mesh of every visible instance.
void forEachPosedMesh(App& app, const std::function<void(int inst, int mesh, const std::vector<Vec3>& pos)>& fn) {
    std::vector<DrawInstance> inst = buildInstances(app);
    std::vector<Vec3> pos;
    std::vector<Mat4> pal;
    for (size_t ii = 0; ii < inst.size(); ii++) {
        if (!inst[ii].nodeWorld) continue;
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            const Mesh& m = app.scene.meshes[mi];
            if (!m.visible) continue;
            Mat4 top = inst[ii].root * m.userXform;
            const std::vector<Vertex>* cloth = mi < inst[ii].cloth.size() ? inst[ii].cloth[mi] : nullptr;
            if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;
            const std::vector<Mat4>& W = *inst[ii].nodeWorld;
            std::vector<Mat4> rigid;
            if (cloth) rigid.push_back(top);
            else if (m.skinned) { pal.clear(); for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(top * W[m.boneNodes[b]] * m.geometryToBone[b]); }
            else for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(top * instanceWorld(W, m, k));
            size_t passes = m.skinned && !cloth ? 1 : rigid.size();
            pos.resize(m.vertices.size());
            for (size_t pass = 0; pass < passes; pass++) {
                for (size_t v = 0; v < m.vertices.size(); v++) {
                    const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
                    Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
                    if (m.skinned && !cloth) {
                        Vec3 r(0, 0, 0);
                        for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                        pos[v] = r;
                    } else pos[v] = rigid[pass].transformPoint(p);
                }
                fn((int)ii, (int)mi, pos);
            }
        }
    }
}

// Cloth weight painting, in the viewport: white = simulated, black = stays on the skin
// The mesh where the skin / its node puts it this frame (no simulation)
void restPositions(App& app, int mi, std::vector<Vec3>& pos) {
    const Mesh& m = app.scene.meshes[mi];
    const std::vector<Mat4>& W = app.nodeWorld;
    pos.resize(m.vertices.size());
    Mat4 top = m.userXform;
    if (m.skinned) {
        std::vector<Mat4> pal(m.boneNodes.size());
        for (size_t b = 0; b < m.boneNodes.size(); b++) pal[b] = top * W[m.boneNodes[b]] * m.geometryToBone[b];
        for (size_t v = 0; v < m.vertices.size(); v++) {
            const Vertex& vx = m.vertices[v];
            Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]), r(0, 0, 0);
            for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
            pos[v] = r;
        }
    } else {
        Mat4 g = m.instanceNodes.empty() ? top : top * instanceWorld(W, m, 0);
        for (size_t v = 0; v < m.vertices.size(); v++) pos[v] = g.transformPoint(Vec3(m.vertices[v].pos[0], m.vertices[v].pos[1], m.vertices[v].pos[2]));
    }
}
