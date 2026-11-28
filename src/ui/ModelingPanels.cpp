// Modeling shelf and toolkit panels, UV checker and brush settings.
#include "StagerApp.h"

static TextureData g_checkerTex[3];

static void setCheckerMode(App& app, int mode) {
    g_checker = std::clamp(mode, 0, 2);
    if (g_checker && !g_checkerSRV[g_checker]) {
        TextureData t; t.srgb = true;
        if (g_checker == 1) {
            int w = 0, h = 0, n = 0;
            unsigned char* px = stbi_load((exeDirectory() + "samples\\uv_grid.png").c_str(), &w, &h, &n, 4);
            if (px) { t.width = w; t.height = h; t.rgba.assign(px, px + (size_t)w * h * 4); stbi_image_free(px); }
        }
        if (t.width == 0) {
            t.width = t.height = 1024;
            t.rgba.resize((size_t)1024 * 1024 * 4);
            for (int y = 0; y < 1024; y++) for (int x = 0; x < 1024; x++) {
                const bool on = ((x >> 7) + (y >> 7)) & 1;
                const bool line = (x & 127) < 2 || (y & 127) < 2 || ((x & 31) == 0 || (y & 31) == 0);
                uint8_t c = on ? 235 : 30;
                if (line) c = on ? 170 : 90;
                if (x < 128 && y < 128) c = on ? c : 30;
                uint8_t* q = &t.rgba[((size_t)y * 1024 + x) * 4];
                q[0] = q[1] = q[2] = c; q[3] = 255;
            }
            // a red arrow up the left (V) and a green one along the top (U) of the first square: shows flips
            for (int k = 8; k < 120; k++) for (int d = -3; d <= 3; d++) {
                uint8_t* a = &t.rgba[((size_t)(127 - k) * 1024 + 12 + d) * 4]; a[0] = 230; a[1] = 60; a[2] = 50;
                uint8_t* b = &t.rgba[((size_t)(115 + d) * 1024 + k) * 4]; b[0] = 70; b[1] = 210; b[2] = 90;
            }
        }
        g_checkerSRV[g_checker] = app.renderer.createColorTexture(t);
        g_checkerTex[g_checker] = std::move(t);
    }
    app.renderer.setChecker(g_checker ? g_checkerSRV[g_checker] : nullptr, g_checker ? &g_checkerTex[g_checker] : nullptr);
}

bool checkerCombo(App& app, float w) {
    const char* names[] = { "Checker off", "UV grid (colour)", "Checker (B&W)" };
    int c = g_checker;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("##checker", &c, names, 3)) { setCheckerMode(app, c); return true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Shows a checker on every mesh instead of its colour: stretched or flipped UVs stand out.\nReal-time, stylized and ray traced (and renders, while it's on).");
    return false;
}

// projection stencil
static void loadStencil(App& app) {
    std::string p = openImageDialog(app.hwnd);
    if (p.empty()) return;
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(p.c_str(), &w, &h, &n, 4);
    if (!px) { showToast(app, "Couldn't open that image"); return; }
    g_tp.stencil.assign(px, px + (size_t)w * h * 4); g_tp.stW = w; g_tp.stH = h;
    stbi_image_free(px);
    if (g_tp.stencilSRV) { g_tp.stencilSRV->Release(); g_tp.stencilSRV = nullptr; }
    TextureData t; t.width = w; t.height = h; t.rgba = g_tp.stencil; t.srgb = true;
    g_tp.stencilSRV = app.renderer.createColorTexture(t);
    g_tp.stencilName = std::filesystem::u8path(p).filename().u8string();
    g_tp.brush = 3;
}

// The brush tiles and their settings (Modeling Toolkit, UV Editor, the shelf's Paint tab share it)
void brushPanel(App& app, bool inUV) {
    TileRow row;
    for (int b = 0; b < 4; b++) {
        row.next(tileWidth(kBrushNames[b]));
        static const char* tips[] = { "Paint the colour (Ctrl: erase while held)", "Erase: back to the texture as it was before you painted",
                                      "Blur: soften what's under the brush", "Projection: paints an image laid over the view onto the surface (load one below)" };
        if (iconTile(kBrushNames[b], kBrushIcons[b], kBrushNames[b], tips[b], g_tp.brush == b)) g_tp.brush = b;
    }
    if (g_tp.brush == 0 || (inUV && g_tp.brush == 3)) lColor3("Colour", g_tp.color);
    if (inUV) lSliderFloat("Radius", &g_tp.radius, 0.002f, 1.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
    else lSliderFloat("Radius", &g_tp.radius, 0.002f, 1.0f, "%.3f m", ImGuiSliderFlags_Logarithmic);
    helpMarker("[ and ] change it while painting.");
    lSliderFloat("Strength", &g_tp.strength, 0.02f, 1.0f, "%.2f");
    lSliderFloat("Hardness", &g_tp.hardness, 0.0f, 0.95f, "%.2f");
    if (g_tp.brush == 3) {
        if (inUV) ImGui::TextDisabled("Projection works in the 3D viewport\n(here it paints the colour).");
        if (ImGui::Button(g_tp.stencil.empty() ? "Load image..." : "Change image...")) loadStencil(app);
        if (!g_tp.stencil.empty()) {
            ImGui::SameLine(); ImGui::TextDisabled("%s", g_tp.stencilName.c_str());
            lSliderFloat("Image opacity", &g_tp.stencilOpacity, 0.0f, 1.0f, "%.2f");
            lSliderFloat("Image size", &g_tp.stencilScale, 0.05f, 4.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
            lSliderFloat("Image X", &g_tp.stencilX, -0.5f, 1.5f, "%.2f");
            lSliderFloat("Image Y", &g_tp.stencilY, -0.5f, 1.5f, "%.2f");
            if (ImGui::SmallButton("Centre it")) { g_tp.stencilX = g_tp.stencilY = 0.5f; g_tp.stencilScale = 0.8f; }
        }
    }
    const char* sizes[] = { "512", "1024", "2048", "4096" };
    int si = g_tp.size == 512 ? 0 : g_tp.size == 2048 ? 2 : g_tp.size == 4096 ? 3 : 1;
    if (lCombo("New texture size", &si, sizes, 4)) g_tp.size = 512 << si;
    if (app.settings.clay) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1), "Clay is on, so paint won't show.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Turn clay off")) app.settings.clay = false;
    }
}

static void startPaintTool(App& app) {
    if (g_ms.tool == 3) { g_ms.tool = 0; paintStrokeEnd(app); return; }
    if (g_ms.tool == 2) { g_ms.live = -1; g_ms.dots.clear(); }
    g_ms.tool = 3; g_ms.mode = 0;
    if (app.selKind != App::SelMesh) showToast(app, "Select the mesh to paint");
}

static void startQuadDraw(App& app) {
    const int selMesh = app.selKind == App::SelMesh ? app.selIndex : -1;
    if (g_ms.tool == 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); return; }
    if (selMesh >= 0 || g_ms.mesh >= 0) { int live = msOn() ? g_ms.mesh : selMesh; msEnd(); g_ms.tool = 2; g_ms.live = live; }
    else showToast(app, "Select the mesh to draw on first");
}

void runShelf(App& app, int cmd) {
    switch (cmd) {
    case SC_Object: case SC_Vertex: case SC_Edge: case SC_Face:
        if (g_ms.tool >= 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }
        setModelMode(app, cmd - SC_Object); break;
    case SC_Select: app.gizmoOp = 3; break;
    case SC_Move: app.gizmoOp = 0; break;
    case SC_Rotate: app.gizmoOp = 1; break;
    case SC_Scale: app.gizmoOp = 2; break;
    case SC_Extrude: msExtrude(app); break;
    case SC_Bridge: msBridge(app); break;
    case SC_Loop: g_ms.tool = g_ms.tool == 1 ? 0 : 1; break;
    case SC_Merge: msMerge(app, false); break;
    case SC_MergeC: msMerge(app, true); break;
    case SC_Fill: msOp(app, "Fill hole", [&] { return mdl::fillHoles(g_ms.em, msSelPoints()) > 0; }); break;
    case SC_Delete: msDelete(app); break;
    case SC_Flip: msOp(app, "Flip", [&] { mdl::flipFaces(g_ms.em, msSelFacesOrAll()); return true; }); break;
    case SC_Relax: msOp(app, "Relax", [&] { mdl::relax(g_ms.em, msSelPoints(), g_ms.relaxIterations); return true; }); break;
    case SC_Soft: g_ms.soft = !g_ms.soft; break;
    case SC_Quad: startQuadDraw(app); break;
    case SC_Grow: msGrow(true); break;
    case SC_Shrink: msGrow(false); break;
    case SC_All: msSelectAll(); break;
    case SC_Paint: startPaintTool(app); break;
    case SC_UV: app.showUV = !app.showUV; if (app.showUV && app.selKind == App::SelMesh) msBegin(app, app.selIndex, g_ms.mode); break;
    case SC_Frame: frameSelected(app); break;
    default: break;
    }
}

static const ShelfItem kModeItems[] = {
    { SC_Object, TI_Object, "Object", "Object mode (F8)" }, { SC_Vertex, TI_Vertex, "Vertex", "Vertex mode (F9)" },
    { SC_Edge, TI_Edge, "Edge", "Edge mode (F10)" }, { SC_Face, TI_Face, "Face", "Face mode (F11)" },
};

static const ShelfItem kXformItems[] = {
    { SC_Select, TI_Select, "Select", "Select (Q)" }, { SC_Move, TI_Move, "Move", "Move (W)" },
    { SC_Rotate, TI_Rotate, "Rotate", "Rotate (E)" }, { SC_Scale, TI_Scale, "Scale", "Scale (R)" },
    { SC_Soft, TI_Soft, "Soft", "Soft select (B; B + middle-drag: radius)" },
};

static const ShelfItem kPolyItems[] = {
    { SC_Extrude, TI_Extrude, "Extrude", "Extrude the selected faces / edges (Ctrl+E)" },
    { SC_Bridge, TI_Bridge, "Bridge", "Bridge two border edge loops (or two faces)" },
    { SC_Loop, TI_Loop, "Edge Loop", "Insert Edge Loop: click an edge (Esc to stop)" },
    { SC_Merge, TI_Merge, "Merge", "Merge selected points closer than the merge distance" },
    { SC_MergeC, TI_MergeCenter, "To Center", "Merge the selection to its centre" },
    { SC_Fill, TI_Fill, "Fill Hole", "Fill the holes the selected border touches" },
    { SC_Delete, TI_Delete, "Delete", "Delete the selected components (Del)" },
    { SC_Flip, TI_Flip, "Flip", "Reverse the face normals" },
    { SC_Relax, TI_Relax, "Relax", "Smooth the selected points" },
    { SC_Quad, TI_QuadDraw, "Quad Draw", "Retopology: draw quads on the selected mesh" },
};

static const ShelfItem kSelItems[] = {
    { SC_All, TI_SelectAll, "All", "Select all components" }, { SC_Grow, TI_Grow, "Grow", "Grow the selection (Shift+.)" },
    { SC_Shrink, TI_Shrink, "Shrink", "Shrink the selection (Shift+,)" }, { SC_Frame, TI_Frame, "Frame", "Frame the selection (F)" },
};

bool shelfActive(int cmd, App& app) {
    switch (cmd) {
    case SC_Object: case SC_Vertex: case SC_Edge: case SC_Face: return g_ms.tool < 2 && g_ms.mode == cmd - SC_Object;
    case SC_Select: return app.gizmoOp == 3;
    case SC_Move: return app.gizmoOp == 0;
    case SC_Rotate: return app.gizmoOp == 1;
    case SC_Scale: return app.gizmoOp == 2;
    case SC_Soft: return g_ms.soft;
    case SC_Loop: return g_ms.tool == 1;
    case SC_Quad: return g_ms.tool == 2;
    case SC_Paint: return g_ms.tool == 3;
    case SC_UV: return app.showUV;
    default: return false;
    }
}

bool shelfEnabled(int cmd) {
    switch (cmd) {
    case SC_Extrude: case SC_Bridge: case SC_Loop: case SC_Merge: case SC_MergeC: case SC_Fill: case SC_Delete: case SC_Flip: case SC_Relax:
    case SC_All: case SC_Grow: case SC_Shrink: return msOn() && g_ms.mode > 0;
    default: return true;
    }
}

// Maya-style shelf: a strip of icon buttons under the toolbar (Modeling / Texturing workspaces)
static int g_shelfTab = 0;

void modelShelf(App& app) {
    if (g_workspace != 1 && g_workspace != 3) return;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float ts = 28.0f * dpi;
    const float h = ts + ImGui::GetFrameHeight() + 8 * dpi;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_HorizontalScrollbar;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * dpi, 2 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3 * dpi, 2 * dpi));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.15f, 0.155f, 0.17f, 1));
    if (ImGui::BeginViewportSideBar("##shelf", ImGui::GetMainViewport(), ImGuiDir_Up, h, flags)) {
        // tabs (like Maya's shelf tabs)
        const char* tabs[] = { "Poly", "Create", "UV", "Paint" };
        if (g_workspace == 3 && g_shelfTab == 0) g_shelfTab = 2;
        for (int t = 0; t < 4; t++) {
            if (t) ImGui::SameLine();
            const bool on = g_shelfTab == t;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.43f, 0.74f, 1));
            if (ImGui::SmallButton(tabs[t])) g_shelfTab = t;
            if (on) ImGui::PopStyleColor();
        }
        ImGui::SameLine(0, 18 * dpi);
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        checkerCombo(app, 150 * dpi);
        ImGui::BeginChild("##shelfrow", ImVec2(0, ts + 4 * dpi), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        auto sep = [&] { ImGui::SameLine(0, 6 * dpi); ImVec2 p = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 3 * dpi), ImVec2(p.x, p.y + ts - 3 * dpi), IM_COL32(90, 92, 100, 255)); ImGui::Dummy(ImVec2(2 * dpi, ts)); ImGui::SameLine(0, 6 * dpi); };
        auto row = [&](const ShelfItem* items, int n) {
            for (int i = 0; i < n; i++) {
                if (i) ImGui::SameLine();
                if (iconTile(items[i].label, items[i].icon, nullptr, items[i].tip, shelfActive(items[i].cmd, app), ts, shelfEnabled(items[i].cmd))) runShelf(app, items[i].cmd);
            }
        };
        if (g_shelfTab == 0) {
            row(kModeItems, 4); sep(); row(kXformItems, 5); sep(); row(kPolyItems, 10); sep(); row(kSelItems, 4);
        } else if (g_shelfTab == 1) {
            static const int icons[] = { TI_Cube, TI_Sphere, TI_Cylinder, TI_Cone, TI_Torus, TI_Plane };
            static const char* ids[] = { "cube", "sphere", "cylinder", "cone", "torus", "plane" };
            static const char* tips[] = { "Cube", "Sphere", "Cylinder", "Cone", "Torus", "Plane" };
            for (int i = 0; i < 6; i++) { if (i) ImGui::SameLine(); if (iconTile(ids[i], icons[i], nullptr, tips[i], false, ts)) addBuiltin(app, ids[i]); }
            sep();
            if (iconTile("qd", TI_QuadDraw, nullptr, "Quad Draw: retopology on the selected mesh", g_ms.tool == 2, ts)) startQuadDraw(app);
        } else if (g_shelfTab == 2) {
            static const struct { int op, icon; const char* tip; } uv[] = {
                { 1, TI_PlanarX, "Planar map X" }, { 2, TI_PlanarY, "Planar map Y" }, { 3, TI_PlanarZ, "Planar map Z" }, { 4, TI_CylMap, "Cylindrical map" },
                { 5, TI_SphMap, "Spherical map" }, { 6, TI_AutoMap, "Automatic map (box, then laid out)" }, { 0, -1, nullptr },
                { 7, TI_Unfold, "Unfold (relax inside the borders)" }, { 8, TI_Layout, "Layout: pack the shells into the tile" }, { 9, TI_Normalize, "Normalize into 0-1" },
                { 10, TI_Rot90, "Rotate 90" }, { 11, TI_FlipU, "Flip U" }, { 12, TI_FlipV, "Flip V" }, { 0, -1, nullptr },
                { 13, TI_Loop, "Cut UV edges (selected edges)" }, { 14, TI_Sew, "Move and sew (selected edges)" }, { 15, TI_Texel, "Set texel density (UV Editor value)" },
            };
            bool first = true;
            for (auto& u : uv) {
                if (u.icon < 0) { sep(); first = true; continue; }
                if (!first) ImGui::SameLine();
                first = false;
                char id[16]; snprintf(id, sizeof(id), "uv%d", u.op);
                if (iconTile(id, u.icon, nullptr, u.tip, false, ts, msOn() || app.selKind == App::SelMesh)) uvShelfOp(app, u.op);
            }
            sep();
            if (iconTile("uved", TI_UVEditor, nullptr, "UV Editor", app.showUV, ts)) runShelf(app, SC_UV);
        } else {
            if (iconTile("paint3d", TI_Paint3D, nullptr, "Paint on the mesh in the viewport (Esc: stop)", g_ms.tool == 3, ts)) startPaintTool(app);
            sep();
            for (int b = 0; b < 4; b++) {
                if (b) ImGui::SameLine();
                if (iconTile(kBrushNames[b], kBrushIcons[b], nullptr, kBrushNames[b], g_tp.brush == b, ts)) { g_tp.brush = b; if (g_ms.tool != 3) startPaintTool(app); }
            }
            sep();
            ImGui::SetNextItemWidth(26 * dpi);
            ImGui::ColorEdit3("##shc", g_tp.color, ImGuiColorEditFlags_NoInputs);
            ImGui::SameLine(); ImGui::SetNextItemWidth(120 * dpi); ImGui::SliderFloat("##shr", &g_tp.radius, 0.002f, 1.0f, "radius %.3f", ImGuiSliderFlags_Logarithmic);
            ImGui::SameLine(); ImGui::SetNextItemWidth(110 * dpi); ImGui::SliderFloat("##shs", &g_tp.strength, 0.02f, 1.0f, "strength %.2f");
            if (g_tp.brush == 3) { ImGui::SameLine(); if (ImGui::Button("Image...")) loadStencil(app); }
            sep();
            if (iconTile("uved2", TI_UVEditor, nullptr, "UV Editor", app.showUV, ts)) runShelf(app, SC_UV);
        }
        // and the general buttons (snaps, wireframe, smooth preview, grid, ray traced, undo / redo): one bar, not two
        sep();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3 * dpi);
        toolbarModelExtras(app, 22.0f * dpi);
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

template <size_t N> static void tileGrid(App& app, const ShelfItem (&items)[N], bool labels, float size = 0) {
    TileRow row;
    for (size_t i = 0; i < N; i++) {
        const ShelfItem& it = items[i];
        row.next(tileWidth(labels ? it.label : nullptr, size));
        if (iconTile(it.label, it.icon, labels ? it.label : nullptr, it.tip, shelfActive(it.cmd, app), size, shelfEnabled(it.cmd))) runShelf(app, it.cmd);
    }
}

// Modeling Toolkit panel (like Maya's, laid out as icon boxes like Blender's)
void modelingWindow(App& app) {
    if (!app.showModeling) return;
    if (!ImGui::Begin(IL(IC_EDIT, "Modeling Toolkit###modeling"), &app.showModeling)) { ImGui::End(); return; }
    const float fs = ImGui::GetFontSize();
    const int selMesh = app.selKind == App::SelMesh ? app.selIndex : -1;
    const int mi = msOn() ? g_ms.mesh : selMesh;
    if (mi >= 0 && mi < (int)app.scene.meshes.size()) ImGui::Text("%s", app.scene.meshes[mi].name.c_str());
    else ImGui::TextDisabled("Select a mesh (or add one: Shift+A)");
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    // modes: four big tiles across
    {
        const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 0.5f * 3) / 4;
        for (int i = 0; i < 4; i++) {
            if (i) ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 0.5f);
            if (iconTile(kModeItems[i].label, kModeItems[i].icon, kModeItems[i].label, kModeItems[i].tip, shelfActive(kModeItems[i].cmd, app), std::min(w, 40.0f * dpi))) runShelf(app, kModeItems[i].cmd);
        }
    }
    if (msOn() && g_ms.mode > 0) {
        if (g_ms.mode == 1) ImGui::TextDisabled("%zu of %zu vertices", g_ms.selP.size(), g_ms.em.P.size());
        if (g_ms.mode == 2) ImGui::TextDisabled("%zu edges selected", g_ms.selE.size());
        if (g_ms.mode == 3) ImGui::TextDisabled("%zu of %zu faces", g_ms.selF.size(), g_ms.em.F.size());
    }
    if (beginSection("Selection")) {
        tileGrid(app, kSelItems, true);
        if (g_ms.mode == 2 && ImGui::Button("Select edge loop")) {
            std::set<uint64_t> add;
            for (uint64_t e : g_ms.selE) for (uint64_t k : mdl::edgeLoop(g_ms.em, mdl::ekA(e), mdl::ekB(e))) add.insert(k);
            g_ms.selE.insert(add.begin(), add.end());
        }
        if (g_ms.mode == 2) { ImGui::SameLine(); ImGui::TextDisabled("(or double-click an edge)"); }
        lCheckbox("Soft select (B)", &g_ms.soft);
        if (g_ms.soft) {
            lSliderFloat("Falloff radius", &g_ms.softRadius, 0.001f, 2.0f, "%.3f m", ImGuiSliderFlags_Logarithmic);
            helpMarker("B + middle-drag in the viewport changes it too (like Maya).");
            const char* fo[] = { "Smooth", "Linear", "Sharp" };
            lCombo("Falloff curve", &g_ms.falloff, fo, 3);
        }
        endSection();
    }
    if (beginSection("Transform")) {
        tileGrid(app, kXformItems, true);
        const char* ax[] = { "World", "Object", "Normal" };
        lCombo("Axis orientation", &g_ms.axis, ax, 3);
        helpMarker("World: the scene's X Y Z. Object: the mesh's own axes. Normal: Z along the selection's surface (push faces in / out).\nOr just drag a vertex / edge / face in the viewport.");
        lCheckbox("Step snap", &g_ms.stepSnap);
        if (g_ms.stepSnap) {
            lSliderFloat("Move step", &g_ms.stepMove, 0.001f, 10.0f, "%.3f m", ImGuiSliderFlags_Logarithmic);
            lSliderFloat("Rotate step", &g_ms.stepRotate, 1.0f, 90.0f, "%.0f deg");
            lSliderFloat("Scale step", &g_ms.stepScale, 0.01f, 2.0f, "%.2f");
        }
        endSection();
    }
    if (beginSection("Mesh Tools")) {
        tileGrid(app, kPolyItems, true);
        if (g_ms.tool == 2)
            ImGui::TextWrapped("Drawing on %s. Click to place dots on it; Shift+click between 4 dots (or points) makes a quad. Ctrl+click deletes, drag moves. Esc when done.",
                               g_ms.live >= 0 && g_ms.live < (int)app.scene.meshes.size() ? app.scene.meshes[g_ms.live].name.c_str() : "?");
        if (ImGui::TreeNodeEx("Tool options", ImGuiTreeNodeFlags_SpanAvailWidth)) {
            ImGui::SetNextItemWidth(fs * 7); ImGui::DragFloat("Extrude offset", &g_ms.extrudeOffset, 0.002f, -1.0f, 1.0f, "%.3f m");
            ImGui::Checkbox("Keep faces together", &g_ms.keepTogether);
            ImGui::SetNextItemWidth(fs * 7); ImGui::DragInt("Bridge divisions", &g_ms.bridgeDivisions, 0.1f, 0, 20);
            ImGui::SetNextItemWidth(fs * 7); ImGui::DragFloat("Merge distance", &g_ms.mergeDistance, 0.0005f, 0.0f, 1.0f, "%.4f m");
            ImGui::SetNextItemWidth(fs * 7); ImGui::DragInt("Relax passes", &g_ms.relaxIterations, 0.1f, 1, 50);
            ImGui::TreePop();
        }
        endSection();
    }
    if (beginSection("Create", false)) {
        static const int icons[] = { TI_Cube, TI_Sphere, TI_Cylinder, TI_Cone, TI_Torus, TI_Plane };
        static const char* ids[] = { "cube", "sphere", "cylinder", "cone", "torus", "plane" };
        static const char* labels[] = { "Cube", "Sphere", "Cylinder", "Cone", "Torus", "Plane" };
        TileRow row;
        for (int i = 0; i < 6; i++) { row.next(tileWidth(labels[i])); if (iconTile(ids[i], icons[i], labels[i], labels[i])) addBuiltin(app, ids[i]); }
        endSection();
    }
    if (beginSection("Texture Paint")) {
        TileRow row;
        row.next(tileWidth("Paint 3D"));
        if (iconTile("p3d", TI_Paint3D, g_ms.tool == 3 ? "Painting" : "Paint 3D", "Paint on the mesh in the viewport (Esc: stop)", g_ms.tool == 3)) startPaintTool(app);
        row.next(tileWidth("UV Editor"));
        if (iconTile("uve", TI_UVEditor, "UV Editor", "Open the UV Editor", app.showUV)) runShelf(app, SC_UV);
        ImGui::Spacing();
        brushPanel(app, false);
        ImGui::TextDisabled("Paints the base colour of the material under the brush.\nA material without a texture gets one\n(saved as a PNG in Stager's paint folder).");
        endSection();
    }
    if (beginSection("Display", false)) {
        if (msOn()) {
            if (lSliderFloat("Hard edge angle", &g_ms.em.hardAngle, 0.0f, 180.0f, "%.0f deg")) msApply(app, false);
            helpMarker("Faces meeting sharper than this get a hard edge (Maya: Set Normal Angle). 180 = all smooth.");
        }
        { bool x = app.settings.wireframe != 0; if (lCheckbox("X-ray (pick through)", &x)) app.settings.wireframe = x ? 1 : 0; }
        leftLabel("UV checker"); checkerCombo(app, -1);
        endSection();
    }
    ImGui::TextDisabled("Hold right-click on the mesh for modes and tools.");
    ImGui::End();
}
