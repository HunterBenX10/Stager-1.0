// UV Editor and UV toolkit.
#include "StagerApp.h"

// UV Editor (Maya's UV Editor + UV Toolkit)
static float g_uvZoom = 1.0f;
static ImVec2 g_uvPan(0, 0);

static int g_uvDrag = 0;

static ImVec2 g_uvDragStart;

static std::vector<std::pair<std::pair<int, int>, std::pair<float, float>>> g_uvOrig;

static int g_uvComp = 0;

static int g_uvTool = 0;

static bool g_uvPaint = false;

static bool g_uvShowTex = true, g_uvUdim = false, g_uvToolkit = true, g_uvDim = false;

static std::set<std::pair<int, int>> g_uvEdgeSel;

static UVLayoutOpts g_uvLayout;

static float g_uvTexel = 512.0f;

 static int g_uvMapSize = 2048;

static int g_uvRelaxIters = 20;
static bool g_uvFixBorders = true;      // Optimize keeps shell borders where they are
static std::set<mdl::UVPin> g_uvPins;   // pinned UVs: Unfold and Optimize don't move them (Maya: Pin UVs)
static int g_uvPinMesh = -1;

// the faces a UV command works on: what's selected in the UV editor (or the whole mesh)
static std::set<int> uvOpFaces() {
    std::set<int> f;
    const auto& em = g_ms.em;
    if (g_uvComp == 2 || g_ms.mode == 3) f = g_ms.selF;
    if (f.empty()) for (auto& s : g_ms.uvSel) f.insert(s.first);
    if (f.empty()) for (auto& s : g_uvEdgeSel) f.insert(s.first);
    if (f.empty() && g_ms.mode == 1) for (int i = 0; i < (int)em.F.size(); i++) for (auto& c : em.F[i].c) if (g_ms.selP.count(c.p)) { f.insert(i); break; }
    std::set<int> ok;
    for (int i : f) if (i >= 0 && i < (int)em.F.size()) ok.insert(i);
    if (ok.empty()) for (int i = 0; i < (int)em.F.size(); i++) ok.insert(i);
    return ok;
}

// whole shells of those faces
static std::set<int> uvShellFaces(const std::set<int>& faces) {
    int n = 0; auto shell = mdl::uvShells(g_ms.em, n);
    std::set<int> ids, out;
    for (int f : faces) ids.insert(shell[f]);
    for (int f = 0; f < (int)g_ms.em.F.size(); f++) if (ids.count(shell[f])) out.insert(f);
    return out;
}

// the 3D edges the UV command works on (UV edges selected, or the edge mode selection)
static std::set<uint64_t> uvOpEdges() {
    std::set<uint64_t> e = g_ms.selE;
    const auto& em = g_ms.em;
    for (auto& s : g_uvEdgeSel) {
        if (s.first >= (int)em.F.size()) continue;
        const auto& c = em.F[s.first].c;
        if (s.second >= (int)c.size()) continue;
        e.insert(mdl::ekey(c[s.second].p, c[(s.second + 1) % c.size()].p));
    }
    return e;
}

// the corners that move with the selection
static std::set<std::pair<int, int>> uvDragCorners() {
    const auto& em = g_ms.em;
    std::set<std::pair<int, int>> out;
    auto addSame = [&](int f, int k) {
        const auto& c = em.F[f].c[k];
        for (int g = 0; g < (int)em.F.size(); g++) for (int j = 0; j < (int)em.F[g].c.size(); j++) {
            const auto& d = em.F[g].c[j];
            if (d.p == c.p && std::fabs(d.uv[0] - c.uv[0]) < 1e-5f && std::fabs(d.uv[1] - c.uv[1]) < 1e-5f) out.insert({ g, j });
        }
    };
    if (g_uvComp == 0 || g_uvComp == 3) for (auto& s : g_ms.uvSel) { if (s.first < (int)em.F.size() && s.second < (int)em.F[s.first].c.size()) out.insert(s); }
    else if (g_uvComp == 1) for (auto& s : g_uvEdgeSel) { if (s.first < (int)em.F.size() && s.second < (int)em.F[s.first].c.size()) { addSame(s.first, s.second); addSame(s.first, (s.second + 1) % (int)em.F[s.first].c.size()); } }
    else for (int f : g_ms.selF) if (f < (int)em.F.size()) for (int k = 0; k < (int)em.F[f].c.size(); k++) out.insert({ f, k });
    return out;
}

static void uvClearSel() { g_ms.uvSel.clear(); g_uvEdgeSel.clear(); if (g_uvComp == 2) g_ms.selF.clear(); }

static int uvMapSizeFor(App& app) {
    if (!msOn()) return g_uvMapSize;
    const Mesh& mesh = app.scene.meshes[g_ms.mesh];
    int mat = mesh.parts.empty() ? -1 : mesh.parts[0].material;
    if (mat >= 0 && mat < (int)app.scene.materials.size()) {
        const Material& m = app.scene.materials[mat];
        if (m.useTexture && m.texture >= 0 && m.texture < (int)app.scene.textures.size()) {
            const TextureData& t = app.scene.textures[m.texture];
            return t.udimCols > 0 ? t.width / t.udimCols : t.width;
        }
    }
    return g_uvMapSize;
}

// Every UV command (the shelf, the toolkit and the right-click menu call these)
void uvShelfOp(App& app, int op) {
    if (!msOn()) { if (app.selKind == App::SelMesh) msBegin(app, app.selIndex, g_ms.mode); else return; }
    if (!msOn()) return;
    mdl::EditMesh& em = g_ms.em;
    static const char* names[] = { "", "Planar X", "Planar Y", "Planar Z", "Cylindrical", "Spherical", "Automatic", "Unfold", "Layout", "Normalize",
                                   "Rotate 90", "Flip U", "Flip V", "Cut UVs", "Sew UVs", "Texel density", "Orient shells", "Relax UVs", "Rotate -90",
                                   "Align min U", "Align max U", "Align min V", "Align max V", "Straighten U", "Straighten V",
                                   "Pin UVs", "Unpin UVs", "Unpin all", "Invert pins" };
    if (op <= 0 || op >= (int)(sizeof(names) / sizeof(names[0]))) return;
    const std::set<int> faces = uvOpFaces();
    if (g_uvPinMesh != g_ms.mesh) { g_uvPins.clear(); g_uvPinMesh = g_ms.mesh; }
    if (op >= 25 && op <= 28) {
        // pins: the picked UVs (or every UV of the picked faces)
        std::set<std::pair<int, int>> sel = uvDragCorners();
        if (sel.empty()) for (int f : faces) for (int k = 0; k < (int)em.F[f].c.size(); k++) sel.insert({ f, k });
        auto keyOf = [&](const std::pair<int, int>& s) { const mdl::Corner& c = em.F[s.first].c[s.second]; return mdl::uvPinKey(c.p, c.uv); };
        if (op == 25) for (auto& q : sel) g_uvPins.insert(keyOf(q));
        else if (op == 26) for (auto& q : sel) g_uvPins.erase(keyOf(q));
        else if (op == 27) g_uvPins.clear();
        else {
            std::set<mdl::UVPin> all;
            for (int f : faces) for (const mdl::Corner& c : em.F[f].c) all.insert(mdl::uvPinKey(c.p, c.uv));
            std::set<mdl::UVPin> inv;
            for (const auto& k : all) if (!g_uvPins.count(k)) inv.insert(k);
            for (const auto& k : g_uvPins) if (!all.count(k)) inv.insert(k);
            g_uvPins.swap(inv);
        }
        char b[64]; snprintf(b, sizeof(b), "%s (%d pinned)", names[op], (int)g_uvPins.size());
        showToast(app, b);
        return;
    }
    pushGeoUndo(app, g_ms.mesh, names[op]);
    auto xform = [&](const std::function<void(float&, float&, float, float)>& fn) {
        std::set<std::pair<int, int>> sel = uvDragCorners();
        if (sel.empty()) for (int f : faces) for (int k = 0; k < (int)em.F[f].c.size(); k++) sel.insert({ f, k });
        float cx = 0, cy = 0;
        for (auto& s : sel) { cx += em.F[s.first].c[s.second].uv[0]; cy += em.F[s.first].c[s.second].uv[1]; }
        if (!sel.empty()) { cx /= sel.size(); cy /= sel.size(); }
        for (auto& s : sel) fn(em.F[s.first].c[s.second].uv[0], em.F[s.first].c[s.second].uv[1], cx, cy);
    };
    std::string msg = names[op];
    switch (op) {
    case 1: case 2: case 3: mdl::planarUV(em, faces, op - 1); break;
    case 4: mdl::cylindricalUV(em, faces); break;
    case 5: mdl::sphericalUV(em, faces); break;
    case 6: mdl::automaticUV(em, faces); mdl::layoutUVEx(em, faces, g_uvLayout.shellPad, g_uvLayout.tilePad, g_uvLayout.rotate, g_uvLayout.tileU, g_uvLayout.tileV, !g_uvLayout.equalDensity, g_uvLayout.arrange); break;
    case 7: mdl::relaxUV(em, uvShellFaces(faces), 120, &g_uvPins); break;
    case 8: mdl::layoutUVEx(em, uvShellFaces(faces), g_uvLayout.shellPad, g_uvLayout.tilePad, g_uvLayout.rotate, g_uvLayout.tileU, g_uvLayout.tileV, !g_uvLayout.equalDensity, g_uvLayout.arrange); g_uvPins.clear(); break;
    case 9: {
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (int i : faces) for (auto& c : em.F[i].c) { x0 = std::min(x0, c.uv[0]); y0 = std::min(y0, c.uv[1]); x1 = std::max(x1, c.uv[0]); y1 = std::max(y1, c.uv[1]); }
        float s = 1.0f / std::max(1e-6f, std::max(x1 - x0, y1 - y0));
        for (int i : faces) for (auto& c : em.F[i].c) { c.uv[0] = (c.uv[0] - x0) * s; c.uv[1] = (c.uv[1] - y0) * s; }
        break;
    }
    case 10: xform([](float& u, float& v, float cx, float cy) { float du = u - cx, dv = v - cy; u = cx - dv; v = cy + du; }); break;
    case 18: xform([](float& u, float& v, float cx, float cy) { float du = u - cx, dv = v - cy; u = cx + dv; v = cy - du; }); break;
    case 11: xform([](float& u, float&, float cx, float) { u = 2 * cx - u; }); break;
    case 12: xform([](float&, float& v, float, float cy) { v = 2 * cy - v; }); break;
    case 13: { int n = mdl::cutUVEdges(em, uvOpEdges()); msg = n ? "Cut UVs" : "Select edges to cut along"; break; }
    case 14: { int n = mdl::sewUVEdges(em, uvOpEdges()); msg = n ? "Sewn" : "Select border edges between two shells"; break; }
    case 15: mdl::setTexelDensity(em, uvShellFaces(faces), g_uvTexel, uvMapSizeFor(app)); break;
    case 16: mdl::orientShells(em, uvShellFaces(faces)); break;
    case 17: mdl::relaxUV(em, faces, g_uvRelaxIters, &g_uvPins, g_uvFixBorders); break;
    case 19: case 20: case 21: case 22: case 23: case 24: {
        std::set<std::pair<int, int>> sel = uvDragCorners();
        if (sel.empty()) { msg = "Select UVs to align"; break; }
        const int map[] = { 0, 1, 3, 2, 4, 5 };
        mdl::alignUV(em, sel, map[op - 19]);
        break;
    }
    default: break;
    }
    msApply(app);
    showToast(app, msg.c_str());
}

// Maya's right-click menu in the UV Editor
static void uvContextMenu(App& app) {
    if (!ImGui::BeginPopup("##uvctx")) return;
    ImGui::TextDisabled("Select");
    const char* comps[] = { "UV", "Edge", "Face", "UV Shell" };
    for (int i = 0; i < 4; i++) if (ImGui::MenuItem(comps[i], nullptr, g_uvComp == i)) { g_uvComp = i; uvClearSel(); if (i == 2) g_ms.mode = 3; }
    if (ImGui::MenuItem("Select shells of selection")) {
        std::set<int> sh = uvShellFaces(uvOpFaces());
        g_ms.uvSel.clear();
        for (int f : sh) for (int k = 0; k < (int)g_ms.em.F[f].c.size(); k++) g_ms.uvSel.insert({ f, k });
        g_uvComp = 3;
    }
    if (ImGui::MenuItem("Clear selection")) uvClearSel();
    ImGui::Separator();
    if (ImGui::MenuItem("Cut", "edges")) uvShelfOp(app, 13);
    if (ImGui::MenuItem("Move and Sew", "edges")) uvShelfOp(app, 14);
    ImGui::Separator();
    if (ImGui::MenuItem("Unfold")) uvShelfOp(app, 7);
    if (ImGui::MenuItem("Optimize (relax)")) uvShelfOp(app, 17);
    if (ImGui::MenuItem("Pin UVs")) uvShelfOp(app, 25);
    if (ImGui::MenuItem("Unpin UVs")) uvShelfOp(app, 26);
    if (ImGui::MenuItem("Layout")) uvShelfOp(app, 8);
    if (ImGui::MenuItem("Orient shells")) uvShelfOp(app, 16);
    if (ImGui::MenuItem("Normalize")) uvShelfOp(app, 9);
    if (ImGui::BeginMenu("Rotate / Flip")) {
        if (ImGui::MenuItem("Rotate 90 (counter-clockwise)")) uvShelfOp(app, 10);
        if (ImGui::MenuItem("Rotate -90 (clockwise)")) uvShelfOp(app, 18);
        if (ImGui::MenuItem("Flip U")) uvShelfOp(app, 11);
        if (ImGui::MenuItem("Flip V")) uvShelfOp(app, 12);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Align")) {
        if (ImGui::MenuItem("Min U")) uvShelfOp(app, 19);
        if (ImGui::MenuItem("Max U")) uvShelfOp(app, 20);
        if (ImGui::MenuItem("Min V")) uvShelfOp(app, 21);
        if (ImGui::MenuItem("Max V")) uvShelfOp(app, 22);
        if (ImGui::MenuItem("Straighten (average U)")) uvShelfOp(app, 23);
        if (ImGui::MenuItem("Straighten (average V)")) uvShelfOp(app, 24);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Project")) {
        if (ImGui::MenuItem("Planar X")) uvShelfOp(app, 1);
        if (ImGui::MenuItem("Planar Y")) uvShelfOp(app, 2);
        if (ImGui::MenuItem("Planar Z")) uvShelfOp(app, 3);
        if (ImGui::MenuItem("Cylindrical")) uvShelfOp(app, 4);
        if (ImGui::MenuItem("Spherical")) uvShelfOp(app, 5);
        if (ImGui::MenuItem("Automatic")) uvShelfOp(app, 6);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Paint mode", nullptr, g_uvPaint)) g_uvPaint = !g_uvPaint;
    if (ImGui::MenuItem("Frame all", "F")) { g_uvZoom = 1; g_uvPan = ImVec2(0, 0); }
    ImGui::EndPopup();
}

// The UV Toolkit column (Maya's, as icon boxes)
static void uvToolkit(App& app) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float ts = 30.0f * dpi;
    auto tile = [&](TileRow& row, int op, int icon, const char* label, const char* tip) {
        row.next(tileWidth(label, ts));
        char id[16]; snprintf(id, sizeof(id), "uvt%d", op);
        if (iconTile(id, icon, label, tip, false, ts)) uvShelfOp(app, op);
    };
    if (g_uvPaint) {
        if (beginSection("Paint brush")) { brushPanel(app, true); endSection(); }
    }
    if (beginSection("Create")) {
        TileRow r;
        tile(r, 1, TI_PlanarX, "Planar X", "Planar map from the side (X)"); tile(r, 2, TI_PlanarY, "Planar Y", "Planar map from the top (Y)");
        tile(r, 3, TI_PlanarZ, "Planar Z", "Planar map from the front (Z)"); tile(r, 4, TI_CylMap, "Cylinder", "Cylindrical map");
        tile(r, 5, TI_SphMap, "Sphere", "Spherical map"); tile(r, 6, TI_AutoMap, "Auto", "Automatic: each face from its main side, then laid out");
        endSection();
    }
    if (beginSection("Cut and sew")) {
        TileRow r;
        tile(r, 13, TI_Loop, "Cut", "Cut the UVs along the selected edges (Edge mode)"); tile(r, 14, TI_Sew, "Sew", "Move and sew the selected border edges together");
        r.next(tileWidth("Shell", ts));
        if (iconTile("selsh", TI_Shell, "Shell", "Select the whole shells of the selection", g_uvComp == 3, ts)) {
            std::set<int> sh = uvShellFaces(uvOpFaces());
            g_ms.uvSel.clear();
            for (int f : sh) for (int k = 0; k < (int)g_ms.em.F[f].c.size(); k++) g_ms.uvSel.insert({ f, k });
            g_uvComp = 3;
        }
        endSection();
    }
    if (beginSection("Unfold")) {
        TileRow r;
        tile(r, 7, TI_Unfold, "Unfold", "Unfold the shells (relax inside their borders)"); tile(r, 17, TI_Relax, "Optimize", "Relax the selection a little");
        ImGui::SetNextItemWidth(-1); ImGui::SliderInt("##relaxit", &g_uvRelaxIters, 1, 200, "optimize: %d passes");
        ImGui::Checkbox("Optimize keeps borders", &g_uvFixBorders);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: shell borders stay put, the inside evens out. Off: the borders relax too (the shell can shrink).");
        // pins (Maya: Pin / Unpin UVs): Unfold and Optimize leave them where they are
        const float w4 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3) / 4;
        if (ImGui::Button("Pin", ImVec2(w4, 0))) uvShelfOp(app, 25);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pin the picked UVs (or the picked faces' UVs): Unfold and Optimize won't move them. Shown blue.");
        ImGui::SameLine(); if (ImGui::Button("Unpin", ImVec2(w4, 0))) uvShelfOp(app, 26);
        ImGui::SameLine(); if (ImGui::Button("Unpin all", ImVec2(w4, 0))) uvShelfOp(app, 27);
        ImGui::SameLine(); if (ImGui::Button("Invert", ImVec2(w4, 0))) uvShelfOp(app, 28);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pinned <-> unpinned, over the picked faces");
        endSection();
    }
    if (beginSection("Align and rotate")) {
        TileRow r;
        tile(r, 10, TI_Rot90, "Rot 90", "Rotate 90 counter-clockwise"); tile(r, 18, TI_Rot90, "Rot -90", "Rotate 90 clockwise");
        tile(r, 11, TI_FlipU, "Flip U", "Flip in U"); tile(r, 12, TI_FlipV, "Flip V", "Flip in V");
        ImGui::TextDisabled("Align");
        const char* al[] = { "Min U", "Max U", "Min V", "Max V", "Avg U", "Avg V" };
        for (int i = 0; i < 6; i++) { if (i % 3) ImGui::SameLine(); if (ImGui::Button(al[i], ImVec2((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (2 - i % 3)) / (3 - i % 3), 0))) uvShelfOp(app, 19 + i); }
        endSection();
    }
    if (beginSection("Arrange and layout")) {
        TileRow r;
        tile(r, 8, TI_Layout, "Layout", "Pack the shells into the tile with the settings below"); tile(r, 16, TI_Shell, "Orient", "Rotate each shell to its smallest box");
        tile(r, 9, TI_Normalize, "Normalize", "Scale the selection to fill 0-1");
        lSliderFloat("Shell padding", &g_uvLayout.shellPad, 0.0f, 0.1f, "%.3f");
        lSliderFloat("Tile padding", &g_uvLayout.tilePad, 0.0f, 0.1f, "%.3f");
        {
            leftLabel("Arrange");
            const char* ar[3] = { "Pack", "Along U", "Along V" };
            const float w3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
            for (int b = 0; b < 3; b++) {
                if (b) ImGui::SameLine();
                const bool on = g_uvLayout.arrange == b;
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                if (ImGui::Button(ar[b], ImVec2(w3, 0))) g_uvLayout.arrange = b;
                if (on) ImGui::PopStyleColor();
            }
            g_labelPending = false;
            helpMarker("Pack: shells fill the tile both ways. Along U: one row, side by side. Along V: one column, stacked.");
        }
        lCheckbox("Rotate shells", &g_uvLayout.rotate);
        lCheckbox("Equal texel density", &g_uvLayout.equalDensity);
        helpMarker("On: shells are sized by their real (3D) size first, so every part gets the same detail. Off: they keep the size they have.");
        int t[2] = { g_uvLayout.tileU, g_uvLayout.tileV };
        if (lInputInt2("Into tile (U, V)", t)) { g_uvLayout.tileU = std::clamp(t[0], 0, 9); g_uvLayout.tileV = std::clamp(t[1], 0, 9); }
        ImGui::TextDisabled("= UDIM %d", 1001 + g_uvLayout.tileU + 10 * g_uvLayout.tileV);
        endSection();
    }
    if (beginSection("Texel density")) {
        const std::set<int> f = uvOpFaces();
        const int ms = uvMapSizeFor(app);
        const float cur = mdl::texelDensity(g_ms.em, f, ms);
        ImGui::Text("%.1f px/m", cur); ImGui::SameLine(); ImGui::TextDisabled("(%.2f px/cm, %d map)", cur / 100.0f, ms);
        lSliderFloat("Target", &g_uvTexel, 16.0f, 8192.0f, "%.0f px/m", ImGuiSliderFlags_Logarithmic);
        const char* sizes[] = { "512", "1024", "2048", "4096", "8192" };
        int si = 0; while (si < 4 && (512 << si) < g_uvMapSize) si++;
        if (lCombo("Map size", &si, sizes, 5)) g_uvMapSize = 512 << si;
        helpMarker("Used when the material has no texture yet (otherwise its texture's size).");
        if (ImGui::Button("Get")) g_uvTexel = cur;
        ImGui::SameLine(); if (ImGui::Button("Set")) uvShelfOp(app, 15);
        endSection();
    }
}

void uvEditorWindow(App& app) {
    if (!app.showUV) return;
    ImGui::SetNextWindowSize(ImVec2(760, 620), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(IL(IC_PICTURE, "UV Editor###uveditor"), &app.showUV)) { ImGui::End(); return; }
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGuiIO& io = ImGui::GetIO();
    const int selMesh = app.selKind == App::SelMesh ? app.selIndex : -1;
    if (selMesh >= 0 && g_ms.mesh != selMesh && g_ms.tool != 2) msBegin(app, selMesh, 0);
    // painting in the viewport switches this to paint too (once)
    static int lastTool = -1;
    if (g_ms.tool != lastTool) { if (g_ms.tool == 3) g_uvPaint = true; lastTool = g_ms.tool; }
    // toolbar
    const float ts = 26.0f * dpi;
    {
        if (iconTile("uvselm", TI_Select, nullptr, "Select / move UVs", !g_uvPaint, ts)) g_uvPaint = false;
        ImGui::SameLine(); if (iconTile("uvpaintm", TI_Brush, nullptr, "Paint into the texture (brush in the toolkit)", g_uvPaint, ts)) g_uvPaint = true;
        ImGui::SameLine(0, 10 * dpi);
        static const int compIcons[] = { TI_Vertex, TI_Edge, TI_Face, TI_Shell };
        static const char* compTips[] = { "UV (point) selection", "Edge selection (for cut and sew)", "Face selection", "UV shell selection" };
        for (int i = 0; i < 4; i++) {
            ImGui::SameLine();
            char id[12]; snprintf(id, sizeof(id), "uvc%d", i);
            if (iconTile(id, compIcons[i], nullptr, compTips[i], !g_uvPaint && g_uvComp == i, ts)) { g_uvComp = i; g_uvPaint = false; uvClearSel(); if (i == 2 && msOn()) g_ms.mode = 3; }
        }
        ImGui::SameLine(0, 10 * dpi);
        static const int xfIcons[] = { TI_Move, TI_Rotate, TI_Scale };
        static const char* xfTips[] = { "Move (W): drag the selection", "Rotate (E): drag left / right", "Scale (R): drag left / right" };
        for (int i = 0; i < 3; i++) {
            ImGui::SameLine();
            char id[12]; snprintf(id, sizeof(id), "uvx%d", i);
            if (iconTile(id, xfIcons[i], nullptr, xfTips[i], !g_uvPaint && g_uvTool == i, ts)) { g_uvTool = i; g_uvPaint = false; }
        }
        ImGui::SameLine(0, 10 * dpi);
        if (iconTile("uvtex", TI_Checker, nullptr, "Show the texture", g_uvShowTex, ts)) g_uvShowTex = !g_uvShowTex;
        ImGui::SameLine(); if (iconTile("uvudim", TI_Udim, nullptr, "UDIM tiles: show the grid of tiles 1001-1030", g_uvUdim, ts)) g_uvUdim = !g_uvUdim;
        ImGui::SameLine(); if (iconTile("uvdim", TI_Texel, nullptr, "Dim the texture (see the UVs better)", g_uvDim, ts)) g_uvDim = !g_uvDim;
        ImGui::SameLine(); if (iconTile("uvframe", TI_Frame, nullptr, "Frame (F)", false, ts)) { g_uvZoom = 1; g_uvPan = ImVec2(0, 0); }
        ImGui::SameLine(0, 10 * dpi);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ts - ImGui::GetFrameHeight()) * 0.5f);
        checkerCombo(app, 140 * dpi);
        ImGui::SameLine(); if (ImGui::SmallButton(g_uvToolkit ? "Toolkit >>" : "<< Toolkit")) g_uvToolkit = !g_uvToolkit;
    }
    if (!msOn()) { ImGui::TextDisabled("Select a mesh to see its UVs."); ImGui::End(); return; }
    mdl::EditMesh& em = g_ms.em;
    Mesh& mesh = app.scene.meshes[g_ms.mesh];
    // texture in the background: the material of the first selected face (or the mesh's first)
    int mat = mesh.parts.empty() ? -1 : mesh.parts[0].material;
    if (g_ms.mode == 3 && !g_ms.selF.empty() && *g_ms.selF.begin() < (int)em.F.size()) mat = em.F[*g_ms.selF.begin()].mat;
    int tex = -1;
    if (mat >= 0 && mat < (int)app.scene.materials.size() && app.scene.materials[mat].useTexture) tex = app.scene.materials[mat].texture;
    // body: the canvas, the toolkit on the right
    const float tkW = g_uvToolkit ? std::min(250.0f * dpi, ImGui::GetContentRegionAvail().x * 0.45f) : 0.0f;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::GetContentRegionAvail();
    sz.x = std::max(sz.x - tkW - (tkW > 0 ? ImGui::GetStyle().ItemSpacing.x : 0), 100.0f); sz.y = std::max(sz.y - ImGui::GetTextLineHeightWithSpacing(), 100.0f);
    ImGui::InvisibleButton("##uvcanvas", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float side = std::min(sz.x, sz.y) * 0.9f * g_uvZoom;
    const ImVec2 c0(p0.x + sz.x * 0.5f - side * 0.5f + g_uvPan.x, p0.y + sz.y * 0.5f - side * 0.5f + g_uvPan.y);
    auto toS = [&](float u, float v) { return ImVec2(c0.x + u * side, c0.y + v * side); };
    auto toUV = [&](ImVec2 s, float& u, float& v) { u = (s.x - c0.x) / side; v = (s.y - c0.y) / side; };
    dl->PushClipRect(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), IM_COL32(40, 40, 44, 255));
    // grid lines every 0.1 (Maya's UV grid)
    for (int i = -20; i <= 30; i++) {
        const float t = i * 0.1f;
        const ImU32 gc = (i % 10 == 0) ? IM_COL32(110, 110, 118, 255) : IM_COL32(52, 52, 58, 255);
        dl->AddLine(toS(t, -2), toS(t, 3), gc); dl->AddLine(toS(-2, t), toS(3, t), gc);
    }
    ID3D11ShaderResourceView* srv = (g_uvShowTex && tex >= 0) ? app.renderer.textureSRV(tex) : nullptr;
    const bool checkerBg = !srv && g_checker && g_checkerSRV[g_checker];
    if (checkerBg) srv = g_checkerSRV[g_checker];
    const ImU32 tint = g_uvDim ? IM_COL32(120, 120, 120, 255) : IM_COL32(255, 255, 255, 255);
    const TextureData* T = tex >= 0 && tex < (int)app.scene.textures.size() ? &app.scene.textures[tex] : nullptr;
    const int tilesU = g_uvUdim ? 10 : 1, tilesV = g_uvUdim ? 3 : 1;
    for (int tv = 0; tv < tilesV; tv++) for (int tu = 0; tu < tilesU; tu++) {
        const ImVec2 a = toS((float)tu, (float)-tv), b = toS(tu + 1.0f, 1.0f - tv);
        if (srv) {
            if (!checkerBg && T && T->udimCols > 0) {
                if (tu < T->udimCols && tv < T->udimRows)
                    dl->AddImage((ImTextureID)(intptr_t)srv, a, b, ImVec2((float)tu / T->udimCols, 1.0f - (tv + 1.0f) / T->udimRows), ImVec2((tu + 1.0f) / T->udimCols, 1.0f - (float)tv / T->udimRows), tint);
            } else if ((tu == 0 && tv == 0) || checkerBg) dl->AddImage((ImTextureID)(intptr_t)srv, a, b, ImVec2(0, 0), ImVec2(1, 1), tint);
        } else if (tu == 0 && tv == 0) {
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
                dl->AddRectFilled(toS(x / 8.0f, y / 8.0f), toS((x + 1) / 8.0f, (y + 1) / 8.0f), ((x + y) & 1) ? IM_COL32(70, 70, 78, 255) : IM_COL32(95, 95, 104, 255));
        }
        dl->AddRect(a, b, IM_COL32(255, 255, 255, tu == 0 && tv == 0 ? 140 : 70));
        if (g_uvUdim) { char lb[8]; snprintf(lb, sizeof(lb), "%d", 1001 + tu + 10 * tv); dl->AddText(ImVec2(a.x + 4, b.y - ImGui::GetFontSize() - 2), IM_COL32(255, 255, 255, 120), lb); }
    }
    // edges and the selection
    const int nF = (int)em.F.size();
    int nShell = 0;
    std::vector<int> shellOf = mdl::uvShells(em, nShell);
    // faces facing the other way in UV space (flipped) are tinted red, like Maya's shading
    for (int f = 0; f < nF; f++) {
        const auto& cs = em.F[f].c;
        if (cs.size() < 3) continue;
        std::vector<ImVec2> poly;
        for (const auto& c : cs) poly.push_back(toS(c.uv[0], c.uv[1]));
        float ar = 0;
        for (size_t k = 0; k < poly.size(); k++) { const ImVec2& a = poly[k]; const ImVec2& b = poly[(k + 1) % poly.size()]; ar += a.x * b.y - b.x * a.y; }
        const bool fsel = (g_uvComp == 2 || g_ms.mode == 3) && g_ms.selF.count(f);
        ImU32 fill = fsel ? IM_COL32(255, 150, 30, 70) : (ar > 0 ? IM_COL32(70, 120, 255, 26) : IM_COL32(255, 60, 60, 40));
        for (size_t k = 1; k + 1 < poly.size(); k++) dl->AddTriangleFilled(poly[0], poly[k], poly[k + 1], fill);
        dl->AddPolyline(poly.data(), (int)poly.size(), IM_COL32(120, 200, 255, 200), ImDrawFlags_Closed, 1.0f);
    }
    // shell borders thicker (where a UV edge has no twin with the same UVs)
    {
        std::map<std::tuple<int, int, long, long, long, long>, int> seg;
        auto key = [](int a, int b, const float* ua, const float* ub) {
            long x0 = std::lround(ua[0] * 1e5f), y0 = std::lround(ua[1] * 1e5f), x1 = std::lround(ub[0] * 1e5f), y1 = std::lround(ub[1] * 1e5f);
            if (a > b) { std::swap(a, b); std::swap(x0, x1); std::swap(y0, y1); }
            return std::make_tuple(a, b, x0, y0, x1, y1);
        };
        for (int f = 0; f < nF; f++) { const auto& c = em.F[f].c; for (size_t k = 0; k < c.size(); k++) seg[key(c[k].p, c[(k + 1) % c.size()].p, c[k].uv, c[(k + 1) % c.size()].uv)]++; }
        for (int f = 0; f < nF; f++) {
            const auto& c = em.F[f].c;
            for (size_t k = 0; k < c.size(); k++) {
                const auto& n = c[(k + 1) % c.size()];
                if (seg[key(c[k].p, n.p, c[k].uv, n.uv)] == 1) dl->AddLine(toS(c[k].uv[0], c[k].uv[1]), toS(n.uv[0], n.uv[1]), IM_COL32(200, 235, 255, 255), 2.0f);
            }
        }
    }
    for (auto& s : g_uvEdgeSel) {
        if (s.first >= nF || s.second >= (int)em.F[s.first].c.size()) continue;
        const auto& c = em.F[s.first].c;
        const auto& a = c[s.second]; const auto& b = c[(s.second + 1) % c.size()];
        dl->AddLine(toS(a.uv[0], a.uv[1]), toS(b.uv[0], b.uv[1]), IM_COL32(255, 150, 30, 255), 3.0f);
    }
    for (auto& s : g_ms.uvSel) {
        if (s.first >= nF || s.second >= (int)em.F[s.first].c.size()) continue;
        ImVec2 q = toS(em.F[s.first].c[s.second].uv[0], em.F[s.first].c[s.second].uv[1]);
        dl->AddRectFilled(ImVec2(q.x - 3, q.y - 3), ImVec2(q.x + 3, q.y + 3), IM_COL32(255, 150, 30, 255));
    }
    // pinned UVs: blue
    if (!g_uvPins.empty() && g_uvPinMesh == g_ms.mesh)
        for (int f = 0; f < nF; f++) for (const auto& c : em.F[f].c)
            if (g_uvPins.count(mdl::uvPinKey(c.p, c.uv))) { ImVec2 q = toS(c.uv[0], c.uv[1]); dl->AddCircleFilled(q, 3.5f, IM_COL32(70, 150, 255, 255)); }
    const ImVec2 mp = io.MousePos;
    // keys
    if (hovered && !io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) { g_uvZoom = 1; g_uvPan = ImVec2(0, 0); }
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) { g_uvTool = 0; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) { g_uvTool = 1; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) { g_uvTool = 2; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_P, false)) g_uvPaint = !g_uvPaint;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) g_tp.radius = std::max(0.002f, g_tp.radius / 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) g_tp.radius = std::min(2.0f, g_tp.radius * 1.2f);
    }
    // view
    if (hovered && io.MouseWheel != 0) {
        float u, v; toUV(mp, u, v);
        float nz = std::clamp(g_uvZoom * std::pow(1.15f, io.MouseWheel), 0.05f, 40.0f);
        float nside = std::min(sz.x, sz.y) * 0.9f * nz;
        ImVec2 nc0(mp.x - u * nside, mp.y - v * nside);
        g_uvPan.x += nc0.x - (p0.x + sz.x * 0.5f - nside * 0.5f + g_uvPan.x);
        g_uvPan.y += nc0.y - (p0.y + sz.y * 0.5f - nside * 0.5f + g_uvPan.y);
        g_uvZoom = nz;
    }
    // picking
    auto cornerAt = [&](ImVec2 m, int& fo, int& ko) {
        float bd = 8.0f * dpi; fo = -1;
        for (int f = 0; f < nF; f++) for (int k = 0; k < (int)em.F[f].c.size(); k++) { ImVec2 q = toS(em.F[f].c[k].uv[0], em.F[f].c[k].uv[1]); float d = std::hypot(q.x - m.x, q.y - m.y); if (d < bd) { bd = d; fo = f; ko = k; } }
        return fo >= 0;
    };
    auto edgeAt = [&](ImVec2 m, int& fo, int& ko) {
        float bd = 7.0f * dpi; fo = -1;
        for (int f = 0; f < nF; f++) {
            const auto& c = em.F[f].c;
            for (int k = 0; k < (int)c.size(); k++) {
                ImVec2 a = toS(c[k].uv[0], c[k].uv[1]), b = toS(c[(k + 1) % c.size()].uv[0], c[(k + 1) % c.size()].uv[1]);
                float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                float t = l2 > 0 ? std::clamp(((m.x - a.x) * dx + (m.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0;
                float d = std::hypot(a.x + dx * t - m.x, a.y + dy * t - m.y);
                if (d < bd) { bd = d; fo = f; ko = k; }
            }
        }
        return fo >= 0;
    };
    auto faceAt = [&](ImVec2 m) {
        for (int f = nF - 1; f >= 0; f--) {
            const auto& c = em.F[f].c;
            bool in = false;
            for (size_t i = 0, j = c.size() - 1; i < c.size(); j = i++) {
                ImVec2 a = toS(c[i].uv[0], c[i].uv[1]), b = toS(c[j].uv[0], c[j].uv[1]);
                if (((a.y > m.y) != (b.y > m.y)) && (m.x < (b.x - a.x) * (m.y - a.y) / (b.y - a.y) + a.x)) in = !in;
            }
            if (in) return f;
        }
        return -1;
    };
    auto sameUV = [&](int f, int k, std::set<std::pair<int, int>>& out) {
        const auto& c = em.F[f].c[k];
        for (int g = 0; g < nF; g++) for (int j = 0; j < (int)em.F[g].c.size(); j++) { const auto& d = em.F[g].c[j]; if (d.p == c.p && std::fabs(d.uv[0] - c.uv[0]) < 1e-5f && std::fabs(d.uv[1] - c.uv[1]) < 1e-5f) out.insert({ g, j }); }
    };
    auto edgeTwins = [&](int f, int k, std::set<std::pair<int, int>>& out) {
        out.insert({ f, k });
        const auto& c = em.F[f].c;
        const auto& a = c[k]; const auto& b = c[(k + 1) % c.size()];
        for (int g = 0; g < nF; g++) {
            if (g == f) continue;
            const auto& d = em.F[g].c;
            for (int j = 0; j < (int)d.size(); j++) {
                const auto& x = d[j]; const auto& y = d[(j + 1) % d.size()];
                auto same = [](const mdl::Corner& p, const mdl::Corner& q) { return p.p == q.p && std::fabs(p.uv[0] - q.uv[0]) < 1e-5f && std::fabs(p.uv[1] - q.uv[1]) < 1e-5f; };
                if ((same(x, b) && same(y, a)) || (same(x, a) && same(y, b))) out.insert({ g, j });
            }
        }
    };
    auto selectShellOfFace = [&](int f, bool add, bool remove) {
        if (!add && !remove) g_ms.uvSel.clear();
        for (int g = 0; g < nF; g++) if (shellOf[g] == shellOf[f]) for (int k = 0; k < (int)em.F[g].c.size(); k++) { if (remove) g_ms.uvSel.erase({ g, k }); else g_ms.uvSel.insert({ g, k }); }
    };
    auto beginMove = [&] {
        pushGeoUndo(app, g_ms.mesh, "Move UVs");
        g_uvOrig.clear();
        for (auto& s : uvDragCorners()) g_uvOrig.push_back({ s, { em.F[s.first].c[s.second].uv[0], em.F[s.first].c[s.second].uv[1] } });
    };
    // mouse
    static ImVec2 rmbDown; static bool rmbArmed = false;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { rmbDown = mp; rmbArmed = true; }
    if (rmbArmed && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) { rmbArmed = false; if (std::hypot(mp.x - rmbDown.x, mp.y - rmbDown.y) < 6 * dpi) ImGui::OpenPopup("##uvctx"); }
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) { g_uvDrag = 5; g_uvDragStart = mp; }
    else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_uvDragStart = mp;
        if (g_uvPaint) {
            if (tex < 0 || app.scene.textures[tex].name.rfind("painted", 0) != 0) tex = paintTextureFor(app, mat);
            if (tex >= 0) { pushTexUndo(app, tex); g_tp.texture = tex; g_tp.stroke = true; g_uvDrag = 6; }
        } else {
            const bool add = io.KeyShift, remove = io.KeyCtrl;
            int f = -1, k = -1;
            bool hit = false, onSel = false;
            if (g_uvComp == 0) {
                hit = cornerAt(mp, f, k);
                if (hit) {
                    onSel = g_ms.uvSel.count({ f, k }) > 0;
                    if (!onSel || remove) {
                        std::set<std::pair<int, int>> hs; sameUV(f, k, hs);
                        if (!add && !remove) g_ms.uvSel.clear();
                        for (auto& h : hs) { if (remove) g_ms.uvSel.erase(h); else g_ms.uvSel.insert(h); }
                    }
                }
            } else if (g_uvComp == 1) {
                hit = edgeAt(mp, f, k);
                if (hit) {
                    onSel = g_uvEdgeSel.count({ f, k }) > 0;
                    if (!onSel || remove) {
                        std::set<std::pair<int, int>> hs; edgeTwins(f, k, hs);
                        if (!add && !remove) g_uvEdgeSel.clear();
                        for (auto& h : hs) { if (remove) g_uvEdgeSel.erase(h); else g_uvEdgeSel.insert(h); }
                    }
                }
            } else {
                f = faceAt(mp);
                hit = f >= 0;
                if (hit && g_uvComp == 2) {
                    onSel = g_ms.selF.count(f) > 0;
                    if (!onSel || remove) { if (!add && !remove) g_ms.selF.clear(); if (remove) g_ms.selF.erase(f); else g_ms.selF.insert(f); }
                    g_ms.mode = 3;
                } else if (hit) {
                    onSel = g_ms.uvSel.count({ f, 0 }) > 0;
                    if (!onSel || remove) selectShellOfFace(f, add, remove);
                }
            }
            if (hit && !remove) { g_uvDrag = g_uvTool == 1 ? 3 : g_uvTool == 2 ? 2 : 1; if (io.KeyShift && onSel) g_uvDrag = 2; if (io.KeyCtrl && onSel) g_uvDrag = 3; beginMove(); }
            else if (!hit) { g_uvDrag = 4; if (!add && !remove) uvClearSel(); }
        }
    }
    if (g_uvDrag && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))) {
        float du = (mp.x - g_uvDragStart.x) / side, dv = (mp.y - g_uvDragStart.y) / side;
        if (g_uvDrag == 5) { g_uvPan.x += io.MouseDelta.x; g_uvPan.y += io.MouseDelta.y; }
        else if (g_uvDrag == 6 && tex >= 0) {
            float u, v; toUV(mp, u, v);
            // UDIM: the tile under the brush paints its part of the atlas
            const TextureData& PT = app.scene.textures[tex];
            float pu = u - std::floor(u), pv = v - std::floor(v);
            if (PT.udimCols > 0) {
                const int tx = std::clamp((int)std::floor(u), 0, PT.udimCols - 1), ty = std::clamp((int)std::floor(1.0f - v), 0, PT.udimRows - 1);
                const float fu = std::clamp(u - tx, 0.0f, 1.0f), fv = std::clamp(1.0f - v - ty, 0.0f, 1.0f);
                pu = (tx + fu) / PT.udimCols; pv = 1.0f - (ty + fv) / PT.udimRows;
            }
            paintDabUV(app, tex, pu, pv, std::max(0.002f, g_tp.radius * 0.25f) / std::max(1, PT.udimCols));
            app.renderer.refreshTexture(app.scene, tex);
        } else if (g_uvDrag >= 1 && g_uvDrag <= 3 && !g_uvOrig.empty()) {
            float cx = 0, cy = 0;
            for (auto& o : g_uvOrig) { cx += o.second.first; cy += o.second.second; }
            cx /= g_uvOrig.size(); cy /= g_uvOrig.size();
            const bool snap = ImGui::IsKeyDown(ImGuiKey_X);
            for (auto& o : g_uvOrig) {
                float u = o.second.first, v = o.second.second;
                if (g_uvDrag == 1) {
                    float ddu = du, ddv = dv;
                    if (snap) { ddu = std::round((cx + du) * 10) / 10 - cx; ddv = std::round((cy + dv) * 10) / 10 - cy; }
                    u += ddu; v += ddv;
                }
                else if (g_uvDrag == 2) { float s = std::exp(du * 3.0f); u = cx + (u - cx) * s; v = cy + (v - cy) * s; }
                else { float a = du * 6.0f; if (snap) a = std::round(a / 0.2618f) * 0.2618f; float ca = std::cos(a), sa = std::sin(a), x = u - cx, y = v - cy; u = cx + x * ca - y * sa; v = cy + x * sa + y * ca; }
                if (o.first.first < nF && o.first.second < (int)em.F[o.first.first].c.size()) { em.F[o.first.first].c[o.first.second].uv[0] = u; em.F[o.first.first].c[o.first.second].uv[1] = v; }
            }
            msApply(app, false);
        } else if (g_uvDrag == 4) {
            ImVec2 a(std::min(g_uvDragStart.x, mp.x), std::min(g_uvDragStart.y, mp.y)), b(std::max(g_uvDragStart.x, mp.x), std::max(g_uvDragStart.y, mp.y));
            dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 25)); dl->AddRect(a, b, IM_COL32(255, 255, 255, 140));
        }
    }
    if (g_uvDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (g_uvDrag == 4) {
            ImVec2 a(std::min(g_uvDragStart.x, mp.x), std::min(g_uvDragStart.y, mp.y)), b(std::max(g_uvDragStart.x, mp.x), std::max(g_uvDragStart.y, mp.y));
            auto inside = [&](ImVec2 q) { return q.x >= a.x && q.x <= b.x && q.y >= a.y && q.y <= b.y; };
            const bool rem = io.KeyCtrl;
            std::set<int> shells;
            for (int f = 0; f < nF; f++) {
                const auto& c = em.F[f].c;
                if (g_uvComp == 0) { for (int k = 0; k < (int)c.size(); k++) if (inside(toS(c[k].uv[0], c[k].uv[1]))) { if (rem) g_ms.uvSel.erase({ f, k }); else g_ms.uvSel.insert({ f, k }); } }
                else if (g_uvComp == 1) {
                    for (int k = 0; k < (int)c.size(); k++) {
                        const auto& n = c[(k + 1) % c.size()];
                        if (inside(toS(c[k].uv[0], c[k].uv[1])) && inside(toS(n.uv[0], n.uv[1]))) { if (rem) g_uvEdgeSel.erase({ f, k }); else g_uvEdgeSel.insert({ f, k }); }
                    }
                } else {
                    float cx = 0, cy = 0;
                    for (auto& q : c) { cx += q.uv[0]; cy += q.uv[1]; }
                    cx /= std::max<size_t>(1, c.size()); cy /= std::max<size_t>(1, c.size());
                    if (!inside(toS(cx, cy))) continue;
                    if (g_uvComp == 2) { if (rem) g_ms.selF.erase(f); else g_ms.selF.insert(f); g_ms.mode = 3; }
                    else shells.insert(f);
                }
            }
            for (int f : shells) selectShellOfFace(f, true, rem);
        }
        if (g_uvDrag >= 1 && g_uvDrag <= 3) msApply(app);
        if (g_uvDrag == 6) paintStrokeEnd(app);
        g_uvDrag = 0; g_uvOrig.clear();
    }
    if (g_uvPaint && hovered) dl->AddCircle(mp, std::max(0.002f, g_tp.radius * 0.25f) * side, IM_COL32(255, 255, 255, 200), 32, 1.5f);
    // texture missing / mode hint (bottom-left)
    {
        char hint[160];
        float u, v; toUV(mp, u, v);
        static const char* compN[] = { "UV", "Edge", "Face", "Shell" };
        snprintf(hint, sizeof(hint), "%s   %d shells   U %.3f  V %.3f%s", g_uvPaint ? "Paint" : compN[g_uvComp], nShell, u, 1.0f - v,
                 tex < 0 && g_uvPaint ? "   (a texture is made on the first stroke)" : "");
        dl->AddText(ImVec2(p0.x + 6, p0.y + sz.y - ImGui::GetFontSize() - 4), IM_COL32(220, 220, 230, 200), hint);
    }
    dl->PopClipRect();
    uvContextMenu(app);
    if (g_uvToolkit) {
        ImGui::SameLine();
        ImGui::BeginChild("##uvtoolkit", ImVec2(tkW, sz.y), ImGuiChildFlags_Borders);
        uvToolkit(app);
        ImGui::EndChild();
    }
    static const char* toolN[] = { "move", "rotate", "scale" };
    ImGui::TextDisabled("Drag: %s   Shift / Ctrl: add / remove   X: snap   Alt or middle: pan   wheel: zoom   F: frame   right-click: menu   P: paint", toolN[g_uvTool]);
    ImGui::End();
}
