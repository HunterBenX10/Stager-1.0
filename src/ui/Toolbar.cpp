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
        // the rest lives where you'd look for it: import / add in File and Scene, display in the viewport's header
        if (iconButton("##shot", Icon_screenshot, false, "Render still|The current view as a PNG (the Render tab sets the size and quality).", s)) startExport(app, true);
        ImGui::SameLine();
        if (iconButton("##rmp4", Icon_render_video, false, app.outputFormat == 1 ? "Render frames|The animation as numbered PNG frames (the Render tab)." : "Render video|The animation (or a turntable) as an MP4 (the Render tab).", s) && !app.job.active) startExport(app, false);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}
