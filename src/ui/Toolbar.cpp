// Main toolbar.
#include "StagerApp.h"

// Top toolbar: the most-used actions as icons
// The main toolbar's buttons that matter for modeling: the shelf shows these (it replaces the toolbar there)
void toolbarModelExtras(App& app, float s) {
    RenderSettings& rs = app.settings;
    if (iconButton("##piv", Icon_pivot, app.pivotMode, "Edit pivot (D)|While on, the gizmo moves the pivot instead of the object - like holding D in Maya.", s)) app.pivotMode = !app.pivotMode;
    ImGui::SameLine();
    if (iconButton("##sng", Icon_snap_grid, app.snapGrid, "Snap to grid (X)|Moves jump in grid steps and rotations in 15-degree steps. Right-click: the step.", s)) app.snapGrid = !app.snapGrid;
    if (ImGui::BeginPopupContextItem("##snapstep2")) { ImGui::SetNextItemWidth(120 * ImGui::GetStyle().FontScaleDpi); ImGui::SliderFloat("Grid step", &app.snapStep, 0.01f, 1.0f, "%.2f m"); ImGui::EndPopup(); }
    ImGui::SameLine();
    if (iconButton("##snv", Icon_snap_vertex, app.snapVertex, "Snap to vertex (V)|While moving, the selection jumps to the vertex nearest the mouse.", s)) app.snapVertex = !app.snapVertex;
    toolbarSeparator();
    if (iconButton("##wire", Icon_wireframe, rs.wireframe > 0, "Wireframe|Click to cycle: off, wire on shaded, wire only.", s)) rs.wireframe = (rs.wireframe + 1) % 3;
    ImGui::SameLine();
    {
        const bool meshSel = app.selKind == App::SelMesh;
        int level = 0;
        for (const Mesh& m : app.scene.meshes) level = std::max(level, m.subdivLevel);
        if (meshSel) level = app.scene.meshes[app.selIndex].subdivLevel;
        if (iconButton("##subd", Icon_subdivide, level > 0, "Smooth preview (3)|Click: one level smoother (the selected mesh, or all). Right-click: one level back.", s)) {
            if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = (m.subdivLevel + 1) % 3; }
            else { int l = (level + 1) % 3; for (Mesh& m : app.scene.meshes) m.subdivLevel = l; }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = std::max(0, m.subdivLevel - 1); }
            else for (Mesh& m : app.scene.meshes) m.subdivLevel = std::max(0, level - 1);
        }
    }
    ImGui::SameLine();
    if (iconButton("##grd", Icon_grid, rs.grid, "Helper grid (G)", s)) rs.grid = !rs.grid;
    ImGui::SameLine();
    if (iconButton("##rt", Icon_raytrace, rs.rayTraced, "Ray traced|Path-traced lighting. (The UV checker shows in real-time only.)", s)) setRayTraced(app, !rs.rayTraced);
    toolbarSeparator();
    if (iconButton("##undo", Icon_undo, false, "Undo (Ctrl+Z)", s)) undo(app);
    ImGui::SameLine();
    if (iconButton("##redo", Icon_redo, false, "Redo (Ctrl+Y)", s)) redo(app);
}

void mainToolbar(App& app) {
    if (g_workspace == 1 || g_workspace == 3) return;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = 34.0f * dpi;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * dpi, 2 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2 * dpi, 2 * dpi));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.17f, 0.17f, 0.17f, 1));
    if (ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, h, flags)) {
        const float s = 22.0f * dpi;
        RenderSettings& rs = app.settings;
        if (iconButton("##sel", Icon_select, app.gizmoOp == 3, "Select (Q)|Click objects in the viewport to select them, without showing a move / rotate / scale gizmo.", s)) app.gizmoOp = 3;
        ImGui::SameLine();
        if (iconButton("##mov", Icon_move, app.gizmoOp == 0, "Move (W)|Drag the arrows to move along one axis, the squares for two axes, or the centre to move freely. Hold X to snap to the grid, V to snap to a vertex, D to move the pivot.", s)) app.gizmoOp = 0;
        ImGui::SameLine();
        if (iconButton("##rot", Icon_rotate, app.gizmoOp == 1, "Rotate (E)|Drag a ring to spin the selection around that axis. Lights point where the blue (Z) axis points. Hold X for 15-degree steps.", s)) app.gizmoOp = 1;
        ImGui::SameLine();
        if (iconButton("##scl", Icon_scale, app.gizmoOp == 2, "Scale (R)|Drag a handle to scale along one axis, or the centre to scale evenly.", s)) app.gizmoOp = 2;
        ImGui::SameLine();
        // gizmo axes: the world's or the object's own (Maya's World / Object axis orientation)
        if (ImGui::Button(app.gizmoLocal ? "Object##gax" : "World##gax", ImVec2(ImGui::CalcTextSize("Object").x + 14 * dpi, s))) app.gizmoLocal = !app.gizmoLocal;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Gizmo axes: %s. Click to switch.\nWorld: move / rotate along the world's X, Y, Z. Object: along the selection's own axes.\n"
                              "Rotate: the outer ring turns around the view; drag inside the rings to rotate freely (trackball).", app.gizmoLocal ? "Object" : "World");
        toolbarSeparator();
        if (iconButton("##piv", Icon_pivot, app.pivotMode, "Edit pivot (D)|While on, the gizmo moves the pivot instead of the object - like holding D in Maya. Toggle here or hold D.", s)) app.pivotMode = !app.pivotMode;
        ImGui::SameLine();
        if (iconButton("##sng", Icon_snap_grid, app.snapGrid, "Snap to grid (X)|Moves jump in grid steps and rotations in 15-degree steps. Toggle here or hold X. The step size is in Edit > Preferences (or right-click this button).", s)) app.snapGrid = !app.snapGrid;
        if (ImGui::BeginPopupContextItem("##snapstep")) { ImGui::SetNextItemWidth(120 * dpi); ImGui::SliderFloat("Grid step", &app.snapStep, 0.01f, 1.0f, "%.2f m"); ImGui::EndPopup(); }
        ImGui::SameLine();
        if (iconButton("##snv", Icon_snap_vertex, app.snapVertex, "Snap to vertex (V)|While moving, the selection jumps to the mesh vertex nearest the mouse - like holding V in Maya.", s)) app.snapVertex = !app.snapVertex;
        toolbarSeparator();
        if (iconButton("##impc", Icon_import_character, false, "Import|Bring in an FBX or OBJ: the model, skeleton, materials, textures and any animation in it. If the scene already has something, you choose: add it as another object, or replace the character.", s)) importDialog(app);
        ImGui::SameLine();
        if (iconButton("##impa", Icon_import_animation, false, "Import animation|Add animation from another FBX onto the current skeleton (matched by joint names, Mixamo prefixes handled). Each file becomes a clip in the Timeline.", s)) importAnimationDialog(app);
        toolbarSeparator();
        if (iconButton("##addl", Icon_light, false, "Add light|Point, spot, sun or area light, or an HDRI sky image. Up to 8 lights; move and aim them with the gizmo.", s)) ImGui::OpenPopup("##tbLight");
        if (ImGui::BeginPopup("##tbLight")) {
            if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
            if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
            if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
            if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
            ImGui::Separator();
            if (ImGui::MenuItem("Sky (HDRI image)...")) hdriDialog(app);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (iconButton("##addc", Icon_camera, false, "Add camera|Saves the current view as a camera you can look through again later (Outliner > Cameras).", s)) addCameraFromView(app);
        ImGui::SameLine();
        if (iconButton("##addco", Icon_collider, false, "Add collider|A sphere or capsule that cloth and hair bump into. Move it with the gizmo; the simulation reacts live.", s)) ImGui::OpenPopup("##tbCol");
        if (ImGui::BeginPopup("##tbCol")) {
            if (ImGui::MenuItem("Sphere")) addCollider(app, 0);
            if (ImGui::MenuItem("Capsule")) addCollider(app, 1);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (iconButton("##snap", Icon_snapshot, false, "Snapshot pose (Shift+S)|Freezes a copy of the character in its current pose (cloth included) so you can line poses up side by side.", s)) takeSnapshot(app);
        toolbarSeparator();
        if (iconButton("##wire", Icon_wireframe, rs.wireframe > 0, "Wireframe|Click to cycle: off, wire on top of the shaded model, wire only. Colour, opacity and whether it shows in renders are in View > Visuals > Wireframe.", s)) rs.wireframe = (rs.wireframe + 1) % 3;
        ImGui::SameLine();
        {
            bool meshSel = app.selKind == App::SelMesh;
            int level = 0;
            for (const Mesh& m : app.scene.meshes) level = std::max(level, m.subdivLevel);
            if (meshSel) level = app.scene.meshes[app.selIndex].subdivLevel;
            if (iconButton("##subd", Icon_subdivide, level > 0, meshSel ? "Subdivide selected mesh|Smooths the selected mesh (smooth preview: off, smooth, smoother). Click: one level smoother. Right-click: one level back." :
                                                                         "Subdivide all meshes|Smooths every mesh (smooth preview: off, smooth, smoother). Click: one level smoother. Right-click: one level back. Select a mesh to do just that one.", s)) {
                if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = (m.subdivLevel + 1) % 3; }
                else { int l = (level + 1) % 3; for (Mesh& m : app.scene.meshes) m.subdivLevel = l; }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = std::max(0, m.subdivLevel - 1); }
                else for (Mesh& m : app.scene.meshes) m.subdivLevel = std::max(0, level - 1);
            }
        }
        ImGui::SameLine();
        if (iconButton("##jnt", Icon_joints, rs.showJoints, "Joints (J)|Show the skeleton's joints and bones over the model.", s)) rs.showJoints = !rs.showJoints;
        ImGui::SameLine();
        if (iconButton("##grd", Icon_grid, rs.grid, "Helper grid (G)|The floor grid in the viewport (never rendered). Opacity and how far it reaches are in Edit > Preferences.", s)) rs.grid = !rs.grid;
        ImGui::SameLine();
        if (iconButton("##frm", Icon_frame, false, "Frame (F)|Moves the camera so the whole model fills the view.", s)) frameCamera(app);
        toolbarSeparator();
        if (iconButton("##rt", Icon_raytrace, rs.rayTraced, "Ray traced|Path-traced lighting with real shadows, bounce light and reflections. The image refines while nothing moves; heavy on integrated GPUs.", s)) setRayTraced(app, !rs.rayTraced);
        toolbarSeparator();
        if (iconButton("##rmp4", Icon_render_video, false, app.outputFormat == 1 ? "Render frames|Renders the animation as numbered PNG frames, using the Render panel settings." : "Render MP4|Renders the animation (or a turntable) to an MP4 video, using the Render panel settings.", s) && !app.job.active) startExport(app, false);
        ImGui::SameLine();
        if (iconButton("##shot", Icon_screenshot, false, "Render still|Renders the current view as a PNG at the size and quality set in the Render panel.", s)) startExport(app, true);
        toolbarSeparator();
        if (iconButton("##undo", Icon_undo, false, "Undo (Ctrl+Z)|Steps back through your changes to settings, transforms and materials.", s)) undo(app);
        ImGui::SameLine();
        if (iconButton("##redo", Icon_redo, false, "Redo (Ctrl+Y)|Re-applies a change you undid (also Ctrl+Shift+Z).", s)) redo(app);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}
