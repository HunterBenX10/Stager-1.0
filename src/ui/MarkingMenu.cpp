// Marking menu, cloth weight and skin weight painting.
#include "StagerApp.h"

static MarkingMenu g_mm;

void markingMenuPress(App& app, ImVec2 at) {
    if (app.selKind != App::SelMesh || app.selIndex < 0 || app.selIndex >= (int)app.scene.meshes.size()) {
        ImGui::OpenPopup("##vpctx");
        return;
    }
    g_mm.open = true; g_mm.at = at; g_mm.t0 = ImGui::GetTime();
}

void markingMenu(App& app) {
    if (!g_mm.open) return;
    ImGuiIO& io = ImGui::GetIO();
    const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Right);
    const int mi = app.selKind == App::SelMesh ? app.selIndex : -1;
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) { g_mm.open = false; return; }
    Mesh& m = app.scene.meshes[mi];
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const ImVec2 c = g_mm.at;
    const float dx = io.MousePos.x - c.x, dy = io.MousePos.y - c.y, dist = std::sqrt(dx * dx + dy * dy);
    // quick click without moving: the full menu
    if (released && ImGui::GetTime() - g_mm.t0 < 0.25 && dist < 6 * dpi) { g_mm.open = false; ImGui::OpenPopup("##vpctx"); return; }

    struct Item { std::string label; std::function<void()> run; bool on = false; int dir = -1; ImVec2 a, b; };
    std::vector<Item> items;
    const int mode = msOn() ? g_ms.mode : 0;
    // compass: 0 N, 1 NE, 2 E, 3 SE, 4 S, 5 SW, 6 W, 7 NW (Maya's component layout)
    items.push_back({ "Edge", [&] { setModelMode(app, 2); }, mode == 2, 0 });
    items.push_back({ "Object Mode", [&] { setModelMode(app, 0); }, mode == 0 && g_ms.tool < 2, 1 });
    items.push_back({ "Face", [&] { setModelMode(app, 3); }, mode == 3, 2 });
    items.push_back({ "UV Editor", [&] { app.showUV = true; msBegin(app, mi, g_ms.mode); }, false, 3 });
    items.push_back({ "Frame Selection", [&] { frameSelected(app); }, false, 4 });
    items.push_back({ "Texture Paint", [&] { g_ms.tool = g_ms.tool == 3 ? 0 : 3; if (g_ms.tool == 3) { g_ms.mode = 0; app.showModeling = true; } }, g_ms.tool == 3, 5 });
    items.push_back({ "Vertex", [&] { setModelMode(app, 1); }, mode == 1, 6 });
    items.push_back({ "Quad Draw", [&] {
        if (g_ms.tool == 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }
        else { if (msOn()) g_ms.mode = 0; g_ms.mesh = -1; g_ms.em = mdl::EditMesh(); g_ms.tool = 2; g_ms.live = mi; g_ms.dots.clear(); app.showModeling = true; }
    }, g_ms.tool == 2, 7 });
    // list under the south item: what you can do in this mode
    if (mode > 0 && msOn()) {
        items.push_back({ "Extrude   Ctrl+E", [&] { msExtrude(app); } });
        items.push_back({ "Bridge", [&] { msBridge(app); } });
        items.push_back({ "Insert Edge Loop", [&] { g_ms.tool = g_ms.tool == 1 ? 0 : 1; }, g_ms.tool == 1 });
        items.push_back({ "Merge", [&] { msMerge(app, false); } });
        items.push_back({ "Merge to Center", [&] { msMerge(app, true); } });
        items.push_back({ "Fill Hole", [&] { msOp(app, "Fill hole", [&] { return mdl::fillHoles(g_ms.em, msSelPoints()) > 0; }); } });
        if (mode == 3) items.push_back({ "Flip", [&] { msOp(app, "Flip", [&] { mdl::flipFaces(g_ms.em, g_ms.selF); return true; }); } });
        items.push_back({ "Average (relax)", [&] { msOp(app, "Relax", [&] { mdl::relax(g_ms.em, msSelPoints(), g_ms.relaxIterations); return true; }); } });
        items.push_back({ "Delete   Del", [&] { msDelete(app); } });
        items.push_back({ "Select All", [&] { msSelectAll(); } });
        items.push_back({ "Grow Selection   >", [&] { msGrow(true); } });
        items.push_back({ "Shrink Selection   <", [&] { msGrow(false); } });
        items.push_back({ "Soft Select   B", [&] { g_ms.soft = !g_ms.soft; }, g_ms.soft });
    } else {
        items.push_back({ "Smooth preview: Off   1", [&] { setSmoothPreview(app, 0); }, m.subdivLevel == 0 });
        items.push_back({ "Smooth preview: Smooth   2", [&] { setSmoothPreview(app, 1); }, m.subdivLevel == 1 });
        items.push_back({ "Smooth preview: Smoother   3", [&] { setSmoothPreview(app, 2); }, m.subdivLevel >= 2 });
        items.push_back({ "Edit its material", [&] { if (!m.parts.empty()) { app.showMaterials = true; app.selMaterial = m.parts[0].material; } } });
        items.push_back({ "Hide", [&] { m.visible = false; } });
        items.push_back({ m.locked ? "Unlock" : "Lock (can't be clicked)", [&] { m.locked = !m.locked; } });
        items.push_back({ "Delete   Del", [&] { deleteSelected(app); } });
    }
    items.push_back({ "More...", [&] { ImGui::OpenPopup("##vpctx"); } });

    // layout
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float R = 105 * dpi, padX = 9 * dpi, padY = 4 * dpi, fs = ImGui::GetFontSize();
    float listY = 0, listW = 0;
    for (Item& it : items) if (it.dir < 0) listW = std::max(listW, ImGui::CalcTextSize(it.label.c_str()).x);
    for (Item& it : items) {
        const ImVec2 ts = ImGui::CalcTextSize(it.label.c_str());
        const float w = (it.dir < 0 ? listW : ts.x) + padX * 2, h = fs + padY * 2;
        ImVec2 mid;
        if (it.dir >= 0) {
            const float ang = it.dir * 3.14159265f / 4.0f;
            mid = ImVec2(c.x + std::sin(ang) * R * (it.dir % 2 ? 1.15f : 1.0f), c.y - std::cos(ang) * R * (it.dir % 4 == 0 ? 0.8f : 0.75f));
        } else {
            if (listY == 0) listY = c.y + R * 0.8f + h * 1.1f;
            mid = ImVec2(c.x, listY + h * 0.5f);
            listY += h + 1 * dpi;
        }
        it.a = ImVec2(mid.x - w * 0.5f, mid.y - h * 0.5f); it.b = ImVec2(mid.x + w * 0.5f, mid.y + h * 0.5f);
    }
    // which one: under the mouse, else a flick in that direction
    int hot = -1;
    for (int i = 0; i < (int)items.size(); i++) if (io.MousePos.x >= items[i].a.x && io.MousePos.x <= items[i].b.x && io.MousePos.y >= items[i].a.y && io.MousePos.y <= items[i].b.y) hot = i;
    if (hot < 0 && dist > 40 * dpi && io.MousePos.y < c.y + R * 0.8f + fs) {
        float ang = std::atan2(dx, -dy);
        int dir = ((int)std::lround(ang / (3.14159265f / 4.0f)) + 8) % 8;
        for (int i = 0; i < (int)items.size(); i++) if (items[i].dir == dir) hot = i;
    }
    if (released) {
        g_mm.open = false;
        if (hot >= 0) items[hot].run();
        return;
    }
    dl->AddCircleFilled(c, 4 * dpi, IM_COL32(255, 255, 255, 200));
    dl->AddLine(c, io.MousePos, IM_COL32(255, 255, 255, 110), 1.5f);
    for (int i = 0; i < (int)items.size(); i++) {
        const Item& it = items[i];
        const bool h = i == hot;
        dl->AddRectFilled(it.a, it.b, h ? IM_COL32(70, 120, 200, 245) : IM_COL32(48, 50, 56, 235), 3 * dpi);
        dl->AddRect(it.a, it.b, it.on ? IM_COL32(120, 180, 255, 255) : IM_COL32(20, 20, 24, 255), 3 * dpi, 0, it.on ? 1.5f : 1.0f);
        dl->AddText(ImVec2(it.a.x + padX, it.a.y + padY), it.on ? IM_COL32(150, 200, 255, 255) : IM_COL32(230, 230, 235, 255), it.label.c_str());
    }
    dl->AddText(ImVec2(c.x - ImGui::CalcTextSize(m.name.c_str()).x * 0.5f, c.y - R * 0.8f - fs * 2.4f), IM_COL32(200, 200, 205, 200), m.name.c_str());
}

// The colour set the smear mask lives in (-1: none yet)
int smearSet(const Mesh& m) {
    for (size_t k = 0; k < m.colorSetNames.size(); k++) if (m.colorSetNames[k] == "smear (painted)") return (int)k;
    return -1;
}

// The colour value the painted weight lives in
static float* paintSlot(App& app, int mi, size_t v) {
    Mesh& m = app.scene.meshes[mi];
    size_t sets = m.colorSetNames.size();
    if (app.paint.target == 1) return &m.colors[(v * sets + std::max(0, smearSet(m))) * 4];
    const ClothMeshSettings& cs = app.physics.clothMeshes[mi];
    return &m.colors[(v * sets + cs.colorSet) * 4 + std::clamp(cs.channel, 0, 3)];
}

static bool paintInvert(App& app, int mi) { return app.paint.target == 0 && app.physics.clothMeshes[mi].invert; }

static float skinWeight(const Vertex& vx, int b) { float w = 0; for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] == b) w += vx.weights[k]; return w; }

// Sets bone b's weight at a vertex; the others share what's left (in proportion), keeping the 4 biggest
static void setSkinWeight(Vertex& vx, int b, float w, int fallback = -1) {
    w = std::clamp(w, 0.0f, 1.0f);
    float others = 0;
    for (int k = 0; k < 4; k++) if (vx.bones[k] != b) others += vx.weights[k];
    std::vector<std::pair<float, int>> inf;
    for (int k = 0; k < 4; k++) if (vx.bones[k] != b && vx.weights[k] > 0) inf.push_back({ others > 1e-6f ? vx.weights[k] / others * (1 - w) : 0.0f, vx.bones[k] });
    if (others <= 1e-6f && w < 1.0f) {
        if (fallback >= 0 && fallback != b) inf.push_back({ 1.0f - w, fallback });
        else w = 1.0f;
    }
    inf.push_back({ w, b });
    std::sort(inf.begin(), inf.end(), [](auto& x, auto& y) { return x.first > y.first; });
    float sum = 0;
    for (int k = 0; k < 4; k++) { if (k < (int)inf.size()) { vx.bones[k] = (uint16_t)inf[k].second; vx.weights[k] = inf[k].first; sum += inf[k].first; } else { vx.bones[k] = 0; vx.weights[k] = 0; } }
    if (sum > 1e-6f) for (int k = 0; k < 4; k++) vx.weights[k] /= sum;
}

float paintWeight(App& app, int mi, size_t v) {
    if (app.paint.target == 2) return skinWeight(app.scene.meshes[mi].vertices[v], app.paint.joint);
    float w = *paintSlot(app, mi, v);
    return paintInvert(app, mi) ? 1.0f - w : w;
}

void setPaintWeight(App& app, int mi, size_t v, float w) {
    w = std::clamp(w, 0.0f, 1.0f);
    if (app.paint.target == 2) {
        const Mesh& sm = app.scene.meshes[mi];
        int fb = -1;
        if (app.paint.joint < (int)sm.boneNodes.size()) {
            int node = sm.boneNodes[app.paint.joint];
            for (int up = node >= 0 && node < (int)app.scene.nodeParents.size() ? app.scene.nodeParents[node] : -1; up >= 0 && fb < 0; up = app.scene.nodeParents[up])
                for (size_t k = 0; k < sm.boneNodes.size(); k++) if (sm.boneNodes[k] == up) { fb = (int)k; break; }
        }
        setSkinWeight(app.scene.meshes[mi].vertices[v], app.paint.joint, w, fb);
        app.paint.skinDirty = true;
        return;
    }
    *paintSlot(app, mi, v) = paintInvert(app, mi) ? 1.0f - w : w;
    if (app.paint.target == 1) app.paint.smearDirty = true;
}

// Adds a colour set to a mesh, every point set to `fill` (alpha 1). Returns its index, or -1 if the mesh has 4 already.
static int addColorSet(Mesh& m, const char* name, float fill) {
    const int sets = (int)m.colorSetNames.size();
    if (sets >= 4) return -1;
    std::vector<float> colors((size_t)m.vertices.size() * (sets + 1) * 4, 0.0f);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        for (int k = 0; k < sets * 4 && (v * sets * 4 + k) < m.colors.size(); k++) colors[v * (sets + 1) * 4 + k] = m.colors[v * sets * 4 + k];
        float* c = &colors[v * (sets + 1) * 4 + sets * 4];
        c[0] = c[1] = c[2] = fill; c[3] = 1.0f;
    }
    m.colors.swap(colors);
    m.colorSetNames.push_back(name);
    return sets;
}

void startPaint(App& app, int mi, int target) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    Mesh& m = app.scene.meshes[mi];
    if (m.subdivLevel > 0 || !m.baseVertices.empty()) {
        m.subdivLevel = 0;
        app.scene.applySubdivision(mi);
        app.renderer.uploadMesh(app.scene, mi);
        m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
    }
    if (app.physics.clothMeshes.size() < app.scene.meshes.size()) app.physics.clothMeshes.resize(app.scene.meshes.size());
    app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    const int sets = (int)m.colorSetNames.size();
    if (target == 2) {
        if (!m.skinned || m.boneNodes.empty()) { app.message = "Paint Skin Weights needs a skinned mesh.\nBind it first: Rigging Toolkit > Bind Skin."; return; }
        app.paint.target = 2;
        app.paint.active = true;
        app.paint.mesh = mi;
        app.paint.joint = std::clamp(app.paint.joint, 0, (int)m.boneNodes.size() - 1);
        app.paint.physicsWas = app.physics.settings.enabled;
        app.physics.settings.enabled = false;
        app.playing = false;
        app.gizmoOp = 3;
        app.showRigging = true;
        selectItem(app, App::SelMesh, mi);
        return;
    }
    if (target == 1) {
        if (smearSet(m) < 0 || m.colors.size() < m.vertices.size() * sets * 4) {
            if (m.colors.size() < m.vertices.size() * sets * 4) { m.colors.clear(); m.colorSetNames.clear(); }
            if (addColorSet(m, "smear (painted)", 1.0f) < 0) { app.message = "This mesh already has 4 colour sets, the most it can hold.\nRemove one in Maya to paint a smear mask."; return; }
            app.renderer.uploadSmearMask(app.scene, mi);
        }
        app.paint.target = 1;
        app.paint.active = true;
        app.paint.mesh = mi;
        app.paint.value = 0.0f;
        app.playing = false;
        app.gizmoOp = 3;
        app.settings.smear = true;
        selectItem(app, App::SelMesh, mi);
        return;
    }
    ClothMeshSettings& cs = app.physics.clothMeshes[mi];
    bool haveSet = cs.enabled && sets > 0 && cs.colorSet < sets && m.colors.size() >= m.vertices.size() * sets * 4;
    if (!haveSet) {
        if (m.colors.size() < m.vertices.size() * sets * 4) { m.colors.clear(); m.colorSetNames.clear(); }
        int k = addColorSet(m, "cloth (painted)", 0.0f);
        if (k < 0) { app.message = "This mesh already has 4 colour sets, the most it can hold.\nPick one of them as the cloth weights in Physics."; return; }
        cs.enabled = true;
        {   // hair and loose bits wiggle (secondary motion) rather than hang like cloth
            std::string low = m.name; for (char& ch : low) ch = (char)std::tolower((unsigned char)ch);
            if (app.physics.wiggleMeshes.size() < app.scene.meshes.size()) app.physics.wiggleMeshes.resize(app.scene.meshes.size());
            if (low.find("hair") != std::string::npos || low.find("ponytail") != std::string::npos || low.find("braid") != std::string::npos || low.find("bang") != std::string::npos) app.physics.wiggleMeshes[mi].on = 1;
        }
        cs.colorSet = k;
        cs.channel = 0;
        cs.invert = false;
        if (cs.maxDistance <= 0.0f) cs.maxDistance = 0.5f;
    }
    app.paint.target = 0;
    app.paint.active = true;
    app.paint.mesh = mi;
    app.paint.physicsWas = app.physics.settings.enabled;
    app.physics.settings.enabled = false;
    app.playing = false;
    app.gizmoOp = 3;
    selectItem(app, App::SelMesh, mi);
}

void endPaint(App& app) {
    if (!app.paint.active) return;
    app.paint.active = false;
    if (app.paint.target == 1) { app.renderer.uploadSmearMask(app.scene, app.paint.mesh); app.paint.smearDirty = false; return; }
    if (app.paint.target == 2) {
        app.physics.settings.enabled = app.paint.physicsWas; app.physics.markDirty();
        app.scene.meshes[app.paint.mesh].edited = true;
        return;
    }
    app.physics.settings.enabled = true;
    (void)app.paint.physicsWas;
    app.physics.markDirty();
    clearSimCache(app);
    app.timeJumped = true;
}

// Draws the weights on the mesh and paints where the left mouse button drags. Returns true when
// it used the mouse (so the viewport doesn't also select / box select).
bool paintViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (!app.paint.active) return false;
    const int mi = app.paint.mesh;
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) { app.paint.active = false; return false; }
    const Mesh& m = app.scene.meshes[mi];
    ImGuiIO& io = ImGui::GetIO();
    std::vector<Vec3> pos;
    restPositions(app, mi, pos);
    Mat4 vp = cam.proj * cam.view;
    std::vector<ImVec2> sp(pos.size());
    std::vector<float> sw(pos.size());
    for (size_t v = 0; v < pos.size(); v++) {
        const Vec3& p = pos[v];
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        sw[v] = w;
        if (w > 1e-6f) sp[v] = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    }
    // Weight map: black (stays on the skin) -> white (fully simulated), over the shaded mesh
    auto col = [&](size_t v) {
        float w = paintWeight(app, mi, v);
        int c = (int)(w * 255.0f);
        return IM_COL32(c, (int)(c * 0.85f + 30 * (1 - w)), (int)(c * 0.7f + 90 * (1 - w)), 190);
    };
    const size_t triCount = m.indices.size() / 3;
    size_t drawn = 0;
    std::vector<uint32_t> front;
    front.reserve(triCount);
    for (size_t t = 0; t < triCount; t++) {
        uint32_t a = m.indices[t * 3], b = m.indices[t * 3 + 1], c = m.indices[t * 3 + 2];
        if (sw[a] <= 1e-6f || sw[b] <= 1e-6f || sw[c] <= 1e-6f) continue;
        float cr = (sp[b].x - sp[a].x) * (sp[c].y - sp[a].y) - (sp[b].y - sp[a].y) * (sp[c].x - sp[a].x);
        if (cr >= 0) continue;
        front.push_back((uint32_t)t);
    }
    {
        ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        for (size_t start = 0; start < front.size(); start += 20000) {
            size_t n = std::min<size_t>(20000, front.size() - start);
            dl->PrimReserve((int)n * 3, (int)n * 3);
            for (size_t k2 = start; k2 < start + n; k2++)
                for (int k = 0; k < 3; k++) { uint32_t v = m.indices[front[k2] * 3 + k]; dl->PrimVtx(sp[v], uv, col(v)); drawn++; }
        }
    }
    // Brush: the hit point under the mouse
    const ImVec2 bmp = brushCursorPos();
    float nx = (bmp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (bmp.y - origin.y) / app.viewportH * 2.0f;
    Vec3 ro, rd;
    mouseRay(cam, nx, ny, ro, rd);
    float best = 1e30f;
    for (size_t t = 0; t < triCount; t++) {
        float d;
        if (rayTriangle(ro, rd, pos[m.indices[t * 3]], pos[m.indices[t * 3 + 1]], pos[m.indices[t * 3 + 2]], d) && d < best) best = d;
    }
    const float radius = app.paint.radius * sceneRadius(app);
    bool used = false;
    if (best < 1e29f && hovered) {
        Vec3 hit = ro + rd * best;
        // circle on screen: project a point one radius to the side
        Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]);
        auto proj = [&](const Vec3& p) {
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = std::max(1e-6f, vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3]);
            return ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        };
        ImVec2 c = proj(hit), e = proj(hit + right * radius);
        float r = std::sqrt((e.x - c.x) * (e.x - c.x) + (e.y - c.y) * (e.y - c.y));
        ImU32 ring = io.KeyCtrl ? IM_COL32(90, 160, 255, 230) : io.KeyShift ? IM_COL32(120, 230, 140, 230) : IM_COL32(255, 170, 60, 230);
        dl->AddCircle(c, r, ring, 48, 2.0f);
        dl->AddCircle(c, r * 0.5f, (ring & 0x00FFFFFF) | 0x60000000, 32, 1.0f);
        if (brushResizeDrag(app.paint.radius, 0.005f, 1.0f)) used = true;
        else if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !io.KeyAlt && (app.paint.stroke || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            if (!app.paint.stroke) pushGeoUndo(app, mi, app.paint.target == 2 ? "skin weights" : app.paint.target == 1 ? "smear paint" : "cloth paint");
            app.paint.stroke = true;
            used = true;
            // Ctrl erases (paints black), Shift smooths, else paints the chosen value
            float target = io.KeyCtrl ? 0.0f : app.paint.value;
            float k = std::clamp(app.paint.strength, 0.01f, 1.0f) * std::min(1.0f, io.DeltaTime * 12.0f);
            std::vector<size_t> in;
            float avg = 0, wsum = 0;
            for (size_t v = 0; v < pos.size(); v++) {
                float d = length(pos[v] - hit);
                if (d >= radius) continue;
                in.push_back(v);
                avg += paintWeight(app, mi, v); wsum += 1;
            }
            avg = wsum > 0 ? avg / wsum : 0;
            for (size_t v : in) {
                float d = length(pos[v] - hit) / radius;
                float fall = 1.0f - d * d * (3 - 2 * d);
                float w = paintWeight(app, mi, v);
                float to = io.KeyShift ? avg : target;
                if (app.paint.target == 2 && !io.KeyShift && !io.KeyCtrl) {
                    if (app.paint.op == 1) to = w + app.paint.value;
                    else if (app.paint.op == 2) to = w * app.paint.value;
                    else if (app.paint.op == 3) to = avg;
                }
                setPaintWeight(app, mi, v, w + (to - w) * k * fall);
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) app.paint.stroke = false;
    if (app.paint.stroke) used = true;
    if (app.paint.smearDirty) { app.renderer.uploadSmearMask(app.scene, mi); app.paint.smearDirty = false; }
    if (app.paint.skinDirty) { app.renderer.uploadMesh(app.scene, mi); app.paint.skinDirty = false; }
    // [ and ] change the brush size (like Photoshop / Substance)
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) app.paint.radius = std::max(0.005f, app.paint.radius / 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) app.paint.radius = std::min(1.0f, app.paint.radius * 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter)) endPaint(app);
    }
    (void)drawn;
    return used || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt);
}

// Component display (Maya's vertex / edge / face modes) on the selected mesh: points, edges
// and face centres facing the camera.
void componentOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam) {
    if (!(app.showVerts || app.showEdges || app.showFaces) || app.selKind != App::SelMesh) return;
    const int mi = app.selIndex;
    if (mi < 0 || mi >= (int)app.scene.meshes.size() || app.scene.meshes[mi].deleted || !app.scene.meshes[mi].visible) return;
    const Mesh& m = app.scene.meshes[mi];
    std::vector<Vec3> pos;
    restPositions(app, mi, pos);
    const size_t nv = pos.size();
    Mat4 vp = cam.proj * cam.view;
    std::vector<ImVec2> sp(nv);
    std::vector<char> ok(nv, 0), front(nv, 0);
    for (size_t v = 0; v < nv; v++) {
        const Vec3& p = pos[v];
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) continue;
        ok[v] = 1;
        sp[v] = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    }
    // facing: normals from the posed triangles
    std::vector<Vec3> n(nv, Vec3(0, 0, 0));
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
        Vec3 fn = cross(pos[b] - pos[a], pos[c] - pos[a]);
        n[a] += fn; n[b] += fn; n[c] += fn;
    }
    Vec3 viewDir(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]);
    auto facing = [&](const Vec3& p, const Vec3& nn) {
        Vec3 toCam = cam.ortho ? viewDir * -1.0f : cam.position - p;
        return dot(nn, toCam) > 0;
    };
    for (size_t v = 0; v < nv; v++) front[v] = ok[v] && facing(pos[v], n[v]);
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (app.showEdges) {
        const ImU32 ec = IM_COL32(80, 170, 255, 230);
        if (!m.wireIndices.empty()) {
            for (size_t e = 0; e + 1 < m.wireIndices.size(); e += 2) {
                uint32_t a = m.wireIndices[e], b = m.wireIndices[e + 1];
                if (front[a] && front[b]) dl->AddLine(sp[a], sp[b], ec, 1.0f);
            }
        } else {
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                for (int k = 0; k < 3; k++) {
                    uint32_t a = m.indices[t + k], b = m.indices[t + (k + 1) % 3];
                    if (a < b && front[a] && front[b]) dl->AddLine(sp[a], sp[b], ec, 1.0f);
                }
        }
    }
    if (app.showFaces) {
        const ImU32 fc = IM_COL32(120, 220, 255, 230);
        const float r = 2.2f * dpi;
        auto dot3 = [&](const Vec3& c, const Vec3& fn) {
            if (!facing(c, fn)) return;
            float x = vp.m[0][0] * c.x + vp.m[0][1] * c.y + vp.m[0][2] * c.z + vp.m[0][3];
            float y = vp.m[1][0] * c.x + vp.m[1][1] * c.y + vp.m[1][2] * c.z + vp.m[1][3];
            float w = vp.m[3][0] * c.x + vp.m[3][1] * c.y + vp.m[3][2] * c.z + vp.m[3][3];
            if (w <= 1e-6f) return;
            ImVec2 q(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
            dl->AddRectFilled(ImVec2(q.x - r, q.y - r), ImVec2(q.x + r, q.y + r), fc);
        };
        if (m.subdivApplied == 0 && !m.faceSizes.empty()) {
            size_t s0 = 0;
            for (size_t f = 0; f < m.faceSizes.size(); f++) {
                Vec3 c(0, 0, 0);
                for (uint32_t k = 0; k < m.faceSizes[f]; k++) c += pos[m.faceVerts[s0 + k]];
                c = c * (1.0f / m.faceSizes[f]);
                const uint32_t a = m.faceVerts[s0], b = m.faceVerts[s0 + 1], d = m.faceVerts[s0 + 2];
                dot3(c, cross(pos[b] - pos[a], pos[d] - pos[a]));
                s0 += m.faceSizes[f];
            }
        } else {
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
                dot3((pos[a] + pos[b] + pos[c]) * (1.0f / 3.0f), cross(pos[b] - pos[a], pos[c] - pos[a]));
            }
        }
    }
    if (app.showVerts) {
        const ImU32 vc = IM_COL32(230, 90, 255, 255);
        const float r = 2.0f * dpi;
        std::vector<char> drawn(nv, 0);
        std::unordered_set<uint64_t> seen;
        for (size_t v = 0; v < nv; v++) {
            if (!front[v]) continue;
            uint64_t k = ((uint64_t)(int64_t)std::lround(sp[v].x) << 32) ^ (uint32_t)std::lround(sp[v].y);
            if (!seen.insert(k).second) continue;
            dl->AddRectFilled(ImVec2(sp[v].x - r, sp[v].y - r), ImVec2(sp[v].x + r, sp[v].y + r), vc);
        }
    }
}

// The floating paint panel (top left of the viewport)
void paintPanel(App& app, ImVec2 origin) {
    if (!app.paint.active) return;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowPos(ImVec2(origin.x + 12 * dpi, origin.y + 48 * dpi), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.9f);
    ImGui::Begin("##paintpanel", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    const int mi = app.paint.mesh;
    if (app.paint.target == 2) {
        const Mesh& pm = app.scene.meshes[mi];
        int node = app.paint.joint < (int)pm.boneNodes.size() ? pm.boneNodes[app.paint.joint] : -1;
        ImGui::Text("Skin weights: %s  -  joint %s", pm.name.c_str(), node >= 0 && node < (int)app.scene.nodeNames.size() ? app.scene.nodeNames[node].c_str() : "?");
        const char* ops[] = { "Replace", "Add", "Scale", "Smooth" };
        for (int i = 0; i < 4; i++) { if (i) ImGui::SameLine(); if (ImGui::RadioButton(ops[i], app.paint.op == i)) app.paint.op = i; }
    } else if (app.paint.target == 1) {
        ImGui::Text("Paint the smear mask: %s", app.scene.meshes[mi].name.c_str());
    } else {
        ImGui::Text("Paint cloth weights: %s", app.scene.meshes[mi].name.c_str());
    }
    if (app.paint.target == 0) {
        if (ImGui::RadioButton("Pin (black)", app.paint.value < 0.5f)) app.paint.value = 0.0f;
        ImGui::SameLine();
        if (ImGui::RadioButton("Loose (white)", app.paint.value >= 0.5f)) app.paint.value = 1.0f;
        ImGui::SameLine();
        if (ImGui::SmallButton("Pin top")) pinClothTop(app, mi, 0.06f);
    }
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Value", &app.paint.value, 0.0f, 1.0f, "%.2f");
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Radius", &app.paint.radius, 0.005f, 0.5f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Strength", &app.paint.strength, 0.05f, 1.0f, "%.2f");
    if (ImGui::Button("Fill")) { pushGeoUndo(app, mi, "paint fill"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, app.paint.value); }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) { pushGeoUndo(app, mi, "paint clear"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, 0.0f); }
    ImGui::SameLine();
    if (ImGui::Button("Invert")) { pushGeoUndo(app, mi, "paint invert"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, 1.0f - paintWeight(app, mi, v)); }
    ImGui::SameLine();
    if (ImGui::Button("Smooth")) {
        pushGeoUndo(app, mi, "paint smooth");
        const Mesh& m = app.scene.meshes[mi];
        std::vector<float> sum(m.vertices.size(), 0.0f), cnt(m.vertices.size(), 0.0f);
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
            for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) { sum[m.indices[t + a]] += paintWeight(app, mi, m.indices[t + b]); cnt[m.indices[t + a]] += 1; }
        for (size_t v = 0; v < m.vertices.size(); v++) if (cnt[v] > 0) setPaintWeight(app, mi, v, sum[v] / cnt[v]);
    }
    ImGui::TextDisabled("Drag: paint   Ctrl: erase   Shift: smooth   [ ]: size\nAlt + drag / middle mouse: orbit");
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    if (ImGui::Button("Done (Enter)", ImVec2(-1, 0))) endPaint(app);
    ImGui::PopStyleColor();
    ImGui::End();
}

// Closest vertex to the mouse on screen (within ~30 px). excludeInst: -2 none; with excludeMesh -1 the whole instance.
bool nearestVertex(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mouse, int excludeInst, int excludeMesh, Vec3& out) {
    Mat4 vp = cam.proj * cam.view;
    float best = 30.0f * 30.0f * ImGui::GetStyle().FontScaleDpi * ImGui::GetStyle().FontScaleDpi;
    bool found = false;
    forEachPosedMesh(app, [&](int ii, int mi, const std::vector<Vec3>& pos) {
        if (ii == excludeInst && (excludeMesh < 0 || excludeMesh == mi)) return;
        for (const Vec3& p : pos) {
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
            if (w <= 1e-5f) continue;
            float sx = origin.x + (x / w * 0.5f + 0.5f) * app.viewportW;
            float sy = origin.y + (0.5f - y / w * 0.5f) * app.viewportH;
            float d2 = (sx - mouse.x) * (sx - mouse.x) + (sy - mouse.y) * (sy - mouse.y);
            if (d2 < best) { best = d2; out = p; found = true; }
        }
    });
    return found;
}
