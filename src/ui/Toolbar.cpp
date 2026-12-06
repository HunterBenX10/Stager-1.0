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

// Gizmo axes as an icon, like the tools beside it: a globe (World) or a cube (Object)
static void axesToggle(App& app, float s) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float b = s + 6 * dpi;
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##gax", ImVec2(b, b))) app.gizmoLocal = !app.gizmoLocal;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered()) dl->AddRectFilled(p, ImVec2(p.x + b, p.y + b), IM_COL32(255, 255, 255, 26), 3.0f * dpi);
    const ImU32 col = IM_COL32(215, 215, 215, 255);
    const ImVec2 c(p.x + b * 0.5f, p.y + b * 0.5f);
    const float r = s * 0.38f, w = 1.5f * dpi;
    if (!app.gizmoLocal) {
        dl->AddCircle(c, r, col, 24, w);
        dl->AddEllipse(c, ImVec2(r * 0.42f, r), col, 0.0f, 20, w);
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, w);
    } else {
        const float k = r * 0.95f;
        ImVec2 top(c.x, c.y - k), tl(c.x - k * 0.87f, c.y - k * 0.5f), tr(c.x + k * 0.87f, c.y - k * 0.5f), mid(c.x, c.y);
        ImVec2 bl(c.x - k * 0.87f, c.y + k * 0.5f), br(c.x + k * 0.87f, c.y + k * 0.5f), bot(c.x, c.y + k);
        const ImVec2 outline[6] = { top, tr, br, bot, bl, tl };
        dl->AddPolyline(outline, 6, col, ImDrawFlags_Closed, w);
        dl->AddLine(tl, mid, col, w); dl->AddLine(tr, mid, col, w); dl->AddLine(mid, bot, col, w);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("%s axes (click: %s)", app.gizmoLocal ? "Object" : "World", app.gizmoLocal ? "World" : "Object");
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
        axesToggle(app, s);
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
