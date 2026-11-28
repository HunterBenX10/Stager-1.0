// ============================================================================
// Modeling, Quad Draw, UV Editor and texture painting (included into main.cpp).
// One mesh is "in edit" at a time (g_ms): its polygons live in g_ms.em and the render mesh is
// rebuilt from them after each change. Component modes like Maya: F8 object, F9 vertex, F10 edge,
// F11 face; right-click for the modes and tools.
// ============================================================================
struct ModelSession {
    int mesh = -1;
    mdl::EditMesh em;
    int mode = 0;                       // 0 object, 1 vertex, 2 edge, 3 face
    std::set<int> selP, selF;
    std::set<uint64_t> selE;
    // soft select (B)
    bool soft = false; float softRadius = 0.25f; int falloff = 0;   // 0 smooth, 1 linear, 2 sharp
    // transform tool settings (Maya: tool settings of move / rotate / scale)
    int axis = 0;                       // 0 world, 1 object, 2 normal (component)
    bool stepSnap = false; float stepMove = 0.1f, stepRotate = 15.0f, stepScale = 0.1f;
    // tool options
    float extrudeOffset = 0.05f; bool keepTogether = true;
    int bridgeDivisions = 0; float mergeDistance = 0.001f; int relaxIterations = 3;
    int tool = 0;                       // 0 select / move, 1 insert edge loop, 2 quad draw, 3 texture paint
    // gizmo drag
    bool dragging = false; Mat4 g0; std::vector<int> dragPts; std::vector<Vec3> dragStart; std::vector<float> dragW;
    Mat4 gizmo = Mat4::identity();
    // box select
    bool box = false; ImVec2 boxStart;
    // quad draw: the surface to draw on, and loose dots (world)
    int live = -1; std::vector<Vec3> dots; int dragDot = -1, dragPoint = -1;
    // insert edge loop hover
    uint64_t hoverEdge = 0; float hoverT = 0.5f; bool hoverValid = false;
    // UV editor selection: corners (face, corner)
    std::set<std::pair<int, int>> uvSel;
};
static ModelSession g_ms;
static bool msOn() { return g_ms.mesh >= 0; }
static float modelHardAngle(int mi) { return g_ms.mesh == mi ? g_ms.em.hardAngle : 60.0f; }
static bool modelingActive() { return (g_ms.mesh >= 0 && g_ms.mode > 0) || g_ms.tool >= 2; }

// Texture painting
struct TexPaint {
    float color[3] = { 0.85f, 0.25f, 0.2f };
    float radius = 0.05f;              // world metres (viewport) / fraction of the texture (UV view)
    float strength = 0.8f, hardness = 0.5f;
    int size = 1024;                    // a new painted texture's size
    bool stroke = false; int texture = -1;   // the texture being painted this stroke
    int lastMat = -1;
    std::string msg;
    int brush = 0;                      // 0 paint, 1 erase (back to how it was), 2 blur, 3 projection (stencil image from the view)
    std::map<int, std::vector<uint8_t>> base;   // per texture: the pixels before any painting (what Erase brings back)
    // projection stencil: an image laid over the viewport; the brush paints its colours onto the surface under it
    std::vector<uint8_t> stencil; int stW = 0, stH = 0; ID3D11ShaderResourceView* stencilSRV = nullptr; std::string stencilName;
    float stencilOpacity = 0.45f, stencilScale = 0.8f, stencilX = 0.5f, stencilY = 0.5f;
    Mat4 vp = Mat4::identity(); float vpW = 1, vpH = 1; Vec3 camPos; bool camOrtho = false; Vec3 camFwd;   // the view, for projection
};
static TexPaint g_tp;
static const char* kBrushNames[] = { "Paint", "Erase", "Blur", "Projection" };
static const int kBrushIcons[] = { TI_Brush, TI_Eraser, TI_Smudge, TI_Projection };

// The point -> world matrix of the edit mesh (rigid: one; skinned: each point's skin blend)
static void msPointMatrices(App& app, std::vector<Mat4>& S) {
    const Mesh& m = app.scene.meshes[g_ms.mesh];
    const std::vector<Mat4>& W = app.nodeWorld;
    S.resize(g_ms.em.P.size());
    const Mat4 top = m.userXform;
    if (m.skinned) {
        std::vector<Mat4> pal(m.boneNodes.size());
        for (size_t b = 0; b < m.boneNodes.size(); b++) pal[b] = top * W[m.boneNodes[b]] * m.geometryToBone[b];
        for (size_t p = 0; p < S.size(); p++) {
            Mat4 r; std::memset(&r, 0, sizeof(r));
            float tw = 0;
            const Vertex& t = p < g_ms.em.tmpl.size() ? g_ms.em.tmpl[p] : Vertex{};
            for (int k = 0; k < 4; k++) if (t.weights[k] > 0 && t.bones[k] < pal.size()) { tw += t.weights[k]; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) r.m[i][j] += pal[t.bones[k]].m[i][j] * t.weights[k]; }
            S[p] = tw > 0 ? r : top;
        }
    } else {
        Mat4 g = m.instanceNodes.empty() ? top : top * instanceWorld(W, m, 0);
        for (Mat4& s : S) s = g;
    }
}
static void msWorld(App& app, std::vector<Vec3>& P, std::vector<Mat4>* outS = nullptr) {
    std::vector<Mat4> S;
    msPointMatrices(app, S);
    P.resize(g_ms.em.P.size());
    for (size_t p = 0; p < P.size(); p++) P[p] = S[p].transformPoint(g_ms.em.P[p]);
    if (outS) outS->swap(S);
}
static void msClearSel() { g_ms.selP.clear(); g_ms.selE.clear(); g_ms.selF.clear(); g_ms.uvSel.clear(); }
static void msApply(App& app, bool full = true) {
    if (!msOn()) return;
    Mesh& m = app.scene.meshes[g_ms.mesh];
    mdl::toMesh(g_ms.em, m);
    m.edited = true;
    app.renderer.uploadMesh(app.scene, g_ms.mesh);
    if (full) {
        app.renderer.invalidateRayTracing();
        if (g_ms.mesh < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[g_ms.mesh].enabled) app.physics.markDirty();
        updateBounds(app);
    }
    app.timeJumped = true;
}
// Start editing mesh mi (mode 0: just for the UV editor / painting)
static bool msBegin(App& app, int mi, int mode) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return false;
    Mesh& m = app.scene.meshes[mi];
    if (m.deleted) return false;
    if (g_ms.mesh != mi) {
        if (m.subdivLevel > 0 || !m.baseVertices.empty()) {   // edit the real polygons, not the smooth preview
            m.subdivLevel = 0;
            app.scene.applySubdivision(mi);
            app.renderer.uploadMesh(app.scene, mi);
            m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
        }
        g_ms.em = mdl::fromMesh(m);
        g_ms.mesh = mi;
        g_ms.dragging = false;
        msClearSel();
    }
    if (mode != g_ms.mode) {   // keep what's selected, converted (Maya does the same with Ctrl+F9...)
        std::set<int> pts = g_ms.mode == 1 ? g_ms.selP : g_ms.mode == 2 ? mdl::pointsOfEdges(g_ms.selE) : g_ms.mode == 3 ? mdl::pointsOfFaces(g_ms.em, g_ms.selF) : std::set<int>();
        g_ms.selP.clear(); g_ms.selE.clear(); g_ms.selF.clear();
        if (mode == 1) g_ms.selP = pts;
        if (mode == 2) for (const mdl::Face& f : g_ms.em.F) for (size_t i = 0; i < f.c.size(); i++) { int a = f.c[i].p, b = f.c[(i + 1) % f.c.size()].p; if (pts.count(a) && pts.count(b)) g_ms.selE.insert(mdl::ekey(a, b)); }
        if (mode == 3) for (int f = 0; f < (int)g_ms.em.F.size(); f++) { bool all = !g_ms.em.F[f].c.empty(); for (const mdl::Corner& c : g_ms.em.F[f].c) all &= pts.count(c.p) > 0; if (all) g_ms.selF.insert(f); }
    }
    g_ms.mode = mode;
    if (app.selKind != App::SelMesh || app.selIndex != mi) selectItem(app, App::SelMesh, mi);
    return true;
}
static void msEnd() { g_ms.mode = 0; g_ms.tool = 0; g_ms.mesh = -1; g_ms.em = mdl::EditMesh(); msClearSel(); g_ms.dragging = false; g_ms.dots.clear(); g_ms.live = -1; }
static void setModelMode(App& app, int mode) {
    if (mode == 0) { g_ms.mode = 0; if (g_ms.tool == 1) g_ms.tool = 0; return; }
    // the mesh you have selected (an older session on another mesh doesn't win)
    int mi = (app.selKind == App::SelMesh && app.selIndex >= 0) ? app.selIndex : g_ms.mesh;
    if (mi < 0) { showToast(app, "Select a mesh first"); return; }
    if (g_ms.tool >= 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }   // (out of Quad Draw / Texture Paint)
    msBegin(app, mi, mode);
    showToast(app, std::string(mode == 1 ? "Vertex" : mode == 2 ? "Edge" : "Face") + " mode: click / drag on them to move (or W / E / R gizmo); Shift adds");
}
// Undo of a geometry step came back: the session reads the mesh again
static void geometryRestored(App& app, int mi) {
    app.renderer.uploadMesh(app.scene, mi);
    app.renderer.uploadSmearMask(app.scene, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    app.timeJumped = true;
    if (g_ms.mesh == mi) { g_ms.em = mdl::fromMesh(app.scene.meshes[mi]); msClearSel(); }
}
// Every point the current selection moves (vertex / edge / face)
static std::set<int> msSelPoints() {
    if (g_ms.mode == 1) return g_ms.selP;
    if (g_ms.mode == 2) return mdl::pointsOfEdges(g_ms.selE);
    if (g_ms.mode == 3) return mdl::pointsOfFaces(g_ms.em, g_ms.selF);
    return {};
}
static std::set<int> msSelFacesOrAll() {
    std::set<int> f = g_ms.mode == 3 ? g_ms.selF : std::set<int>();
    if (f.empty() && g_ms.mode == 1 && !g_ms.selP.empty())
        for (int i = 0; i < (int)g_ms.em.F.size(); i++) { bool all = true; for (const mdl::Corner& c : g_ms.em.F[i].c) all &= g_ms.selP.count(c.p) > 0; if (all) f.insert(i); }
    if (f.empty()) for (int i = 0; i < (int)g_ms.em.F.size(); i++) f.insert(i);
    return f;
}
static float msFalloff(float x) {   // 0 at the edge of the radius, 1 at the selection
    x = std::clamp(x, 0.0f, 1.0f);
    switch (g_ms.falloff) { case 1: return x; case 2: return x * x * x; default: return x * x * (3 - 2 * x); }
}

// ---- operations (each one undoable)
static void msOp(App& app, const char* label, const std::function<bool()>& fn) {
    if (!msOn()) return;
    pushGeoUndo(app, g_ms.mesh, label);
    if (fn()) { msApply(app); showToast(app, label); }
    else { app.undoStack.pop_back(); }
}
static void msExtrude(App& app) {
    if (g_ms.mode == 3 && !g_ms.selF.empty()) {
        msOp(app, "Extrude", [&] { auto caps = mdl::extrudeFaces(g_ms.em, g_ms.selF, g_ms.extrudeOffset, g_ms.keepTogether); g_ms.selF = std::set<int>(caps.begin(), caps.end()); return true; });
        app.gizmoOp = 0;   // then move them (like Maya's extrude manipulator)
    } else if (g_ms.mode == 2 && !g_ms.selE.empty()) {
        // edges: pull a strip out of border edges (Maya: extrude edge)
        msOp(app, "Extrude edges", [&] {
            auto& m = g_ms.em;
            auto ef = mdl::edgeFaces(m);
            std::map<int, int> copy;
            std::set<uint64_t> newSel;
            int made = 0;
            for (uint64_t e : g_ms.selE) {
                auto it = ef.find(e);
                if (it == ef.end() || it->second.size() != 1) continue;
                const mdl::Face& f = m.F[it->second[0]];
                int a = -1, b = -1; mdl::Corner ca, cb;
                for (size_t i = 0; i < f.c.size(); i++) if (mdl::ekey(f.c[i].p, f.c[(i + 1) % f.c.size()].p) == e) { ca = f.c[i]; cb = f.c[(i + 1) % f.c.size()]; a = ca.p; b = cb.p; }
                if (a < 0) continue;
                Vec3 n = mdl::faceNormal(m, f);
                for (int p : { a, b }) if (!copy.count(p)) copy[p] = mdl::addPoint(m, m.P[p] + n * g_ms.extrudeOffset, p);
                mdl::Face s; s.mat = f.mat;
                mdl::Corner a2 = ca, b2 = cb; a2.p = copy[a]; b2.p = copy[b];
                s.c = { cb, ca, a2, b2 };
                m.F.push_back(s);
                newSel.insert(mdl::ekey(copy[a], copy[b]));
                made++;
            }
            if (made) g_ms.selE = newSel;
            return made > 0;
        });
        app.gizmoOp = 0;
    } else showToast(app, "Extrude: select faces (or border edges)");
}
static void msBridge(App& app) {
    if (g_ms.mode == 3 && g_ms.selF.size() == 2) { msOp(app, "Bridge", [&] { int n = mdl::bridgeFaces(g_ms.em, g_ms.selF, g_ms.bridgeDivisions); g_ms.selF.clear(); return n > 0; }); return; }
    if (g_ms.mode == 2 && !g_ms.selE.empty()) {
        bool ok = false;
        msOp(app, "Bridge", [&] { ok = mdl::bridge(g_ms.em, g_ms.selE, g_ms.bridgeDivisions) > 0; if (ok) g_ms.selE.clear(); return ok; });
        if (!ok) showToast(app, "Bridge needs two open border edge runs with the same number of edges");
        return;
    }
    showToast(app, "Bridge: select two border edge loops, or two faces");
}
static void msDelete(App& app) {
    if (g_ms.mode == 1 && !g_ms.selP.empty()) msOp(app, "Delete vertices", [&] { mdl::deletePoints(g_ms.em, g_ms.selP); msClearSel(); return true; });
    else if (g_ms.mode == 2 && !g_ms.selE.empty()) msOp(app, "Delete edges", [&] { mdl::dissolveEdges(g_ms.em, g_ms.selE); msClearSel(); return true; });
    else if (g_ms.mode == 3 && !g_ms.selF.empty()) msOp(app, "Delete faces", [&] { mdl::deleteFaces(g_ms.em, g_ms.selF); msClearSel(); return true; });
}
static void msMerge(App& app, bool center) {
    std::set<int> pts = msSelPoints();
    if (pts.size() < 2) { showToast(app, "Merge: select 2 or more vertices"); return; }
    if (center) msOp(app, "Merge to center", [&] { mdl::mergePoints(g_ms.em, pts); msClearSel(); return true; });
    else {
        int n = 0;
        msOp(app, "Merge", [&] { n = mdl::mergeByDistance(g_ms.em, pts, g_ms.mergeDistance); msClearSel(); return n > 0; });
        if (!n) showToast(app, "Nothing closer than the merge distance");
    }
}
static void msSelectAll() {
    msClearSel();
    if (g_ms.mode == 1) for (int p = 0; p < (int)g_ms.em.P.size(); p++) g_ms.selP.insert(p);
    if (g_ms.mode == 2) for (uint64_t e : mdl::allEdges(g_ms.em)) g_ms.selE.insert(e);
    if (g_ms.mode == 3) for (int f = 0; f < (int)g_ms.em.F.size(); f++) g_ms.selF.insert(f);
}
static void msGrow(bool grow) {
    std::set<int> pts = msSelPoints();
    if (grow) pts = mdl::growPoints(g_ms.em, pts);
    else {   // shrink: drop points touching anything unselected
        std::set<int> keep;
        std::map<int, std::set<int>> nb;
        for (const mdl::Face& f : g_ms.em.F) for (size_t i = 0; i < f.c.size(); i++) { int a = f.c[i].p, b = f.c[(i + 1) % f.c.size()].p; nb[a].insert(b); nb[b].insert(a); }
        for (int p : pts) { bool inner = true; for (int q : nb[p]) inner &= pts.count(q) > 0; if (inner) keep.insert(p); }
        pts = keep;
    }
    int mode = g_ms.mode;
    g_ms.selP = pts; g_ms.mode = 1;
    std::set<int> saveP = pts;
    // back to the same mode
    g_ms.selE.clear(); g_ms.selF.clear();
    if (mode == 2) { for (const mdl::Face& f : g_ms.em.F) for (size_t i = 0; i < f.c.size(); i++) { int a = f.c[i].p, b = f.c[(i + 1) % f.c.size()].p; if (pts.count(a) && pts.count(b)) g_ms.selE.insert(mdl::ekey(a, b)); } g_ms.selP.clear(); }
    if (mode == 3) { for (int f = 0; f < (int)g_ms.em.F.size(); f++) { bool all = true; for (const mdl::Corner& c : g_ms.em.F[f].c) all &= pts.count(c.p) > 0; if (all) g_ms.selF.insert(f); } g_ms.selP.clear(); }
    g_ms.mode = mode;
    (void)saveP;
}

// ---- texture painting: the texture a material is painted into (made on first use)
static int paintTextureFor(App& app, int mat) {
    Scene& sc = app.scene;
    if (mat < 0 || mat >= (int)sc.materials.size()) return -1;
    Material& m = sc.materials[mat];
    if (m.texture >= 0 && m.texture < (int)sc.textures.size() && sc.textures[m.texture].name.rfind("painted", 0) == 0 && m.useTexture) return m.texture;
    TextureData t;
    t.name = "painted " + m.name;
    t.srgb = true;
    const TextureData* src = (m.useTexture && m.texture >= 0 && m.texture < (int)sc.textures.size()) ? &sc.textures[m.texture] : nullptr;
    if (src && src->width > 0 && src->width <= 4096 && src->height <= 4096) { t.width = src->width; t.height = src->height; t.rgba = src->rgba; }
    else {   // the material's colour
        t.width = t.height = g_tp.size;
        t.rgba.resize((size_t)t.width * t.height * 4);
        auto toS = [](float c) { return (uint8_t)std::lround(std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f); };
        for (size_t i = 0; i < t.rgba.size(); i += 4) { t.rgba[i] = toS(m.baseColor[0]); t.rgba[i + 1] = toS(m.baseColor[1]); t.rgba[i + 2] = toS(m.baseColor[2]); t.rgba[i + 3] = 255; }
        // the base colour now comes from the texture: white tint
    }
    // saved as a PNG next to Stager (rewritten after each stroke); the scene loads it by path
    std::string dir = exeDirectory() + "paint";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
    char name[64];
    snprintf(name, sizeof(name), "\\painted_%lld_%d.png", (long long)std::time(nullptr), (int)sc.textures.size());
    t.path = dir + name;
    stbi_write_png(t.path.c_str(), t.width, t.height, 4, t.rgba.data(), t.width * 4);
    sc.textures.push_back(t);
    sc.ops.push_back({ 0, t.path, true });
    const int idx = (int)sc.textures.size() - 1;
    m.texture = idx;
    m.useTexture = true;
    if (!src) { m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; }
    app.renderer.uploadNewTextures(sc);
    app.renderer.invalidateRayTracing();
    return idx;
}
static void pushTexUndo(App& app, int tex) {
    app.geoDirty = true;
    if (!g_tp.base.count(tex)) g_tp.base[tex] = app.scene.textures[tex].rgba;   // what Erase goes back to
    App::UndoEntry e;
    e.geoMesh = -3; e.texIndex = tex;
    e.texPixels = std::make_shared<std::vector<uint8_t>>(app.scene.textures[tex].rgba);
    e.label = "texture paint";
    app.undoStack.push_back(std::move(e));
    app.redoStack.clear();
    int n = 0;
    for (int i = (int)app.undoStack.size() - 1; i >= 0; i--)
        if (app.undoStack[i].geoMesh == -3 && ++n > 16) { app.undoStack[i].texPixels.reset(); app.undoStack[i].geoMesh = -2; }
}
// Applies a dab's coverage with the current brush. pos (world) is only needed by Projection.
struct DabTexel { float f; Vec3 p; };
static void applyDab(TextureData& T, int tex, const std::unordered_map<size_t, DabTexel>& cover, bool eraseKey) {
    auto toS = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f; };
    const float col[3] = { toS(g_tp.color[0]), toS(g_tp.color[1]), toS(g_tp.color[2]) };
    const int W = T.width, H = T.height;
    const int brush = eraseKey ? 1 : g_tp.brush;
    const std::vector<uint8_t>* base = nullptr;
    auto bi = g_tp.base.find(tex);
    if (bi != g_tp.base.end() && bi->second.size() == T.rgba.size()) base = &bi->second;
    // targets first (blur reads neighbours: nothing is written until all are known)
    std::vector<std::pair<size_t, std::array<float, 4>>> out;
    out.reserve(cover.size());
    for (auto& kv : cover) {
        const size_t i = kv.first;
        std::array<float, 4> t = { col[0], col[1], col[2], kv.second.f };
        if (brush == 1) {
            if (base) for (int k = 0; k < 3; k++) t[k] = (*base)[i * 4 + k]; else t[0] = t[1] = t[2] = 255.0f;
        } else if (brush == 2) {
            const int x = (int)(i % W), y = (int)(i / W);
            float acc[3] = { 0, 0, 0 }; int n = 0;
            for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
                int xx = ((x + dx) % W + W) % W, yy = std::clamp(y + dy, 0, H - 1);
                const uint8_t* q = &T.rgba[((size_t)yy * W + xx) * 4];
                acc[0] += q[0]; acc[1] += q[1]; acc[2] += q[2]; n++;
            }
            for (int k = 0; k < 3; k++) t[k] = acc[k] / n;
        } else if (brush == 3) {
            if (g_tp.stencil.empty()) continue;
            const Vec3 p = kv.second.p;
            const Mat4& vp = g_tp.vp;
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
            if (w <= 1e-6f) continue;
            const float sx = (x / w * 0.5f + 0.5f) * g_tp.vpW, sy = (0.5f - y / w * 0.5f) * g_tp.vpH;   // viewport pixels
            const float sh = g_tp.stencilScale * g_tp.vpH, sw = sh * g_tp.stW / std::max(1, g_tp.stH);
            const float su = (sx - g_tp.stencilX * g_tp.vpW) / sw + 0.5f, sv = (sy - g_tp.stencilY * g_tp.vpH) / sh + 0.5f;
            if (su < 0 || su >= 1 || sv < 0 || sv >= 1) continue;
            const uint8_t* q = &g_tp.stencil[((size_t)(int)(sv * g_tp.stH) * g_tp.stW + (int)(su * g_tp.stW)) * 4];
            t[0] = q[0]; t[1] = q[1]; t[2] = q[2]; t[3] *= q[3] / 255.0f;
        }
        out.push_back({ i, t });
    }
    for (auto& o : out) {
        uint8_t* px = &T.rgba[o.first * 4];
        for (int k = 0; k < 3; k++) px[k] = (uint8_t)std::lround(px[k] + (o.second[k] - px[k]) * o.second[3]);
    }
}
// One dab: texels whose surface point is within the brush (world), on mesh mi's triangles
static void paintDab(App& app, int mi, const std::vector<Vec3>& wpos, const Vec3& hit, float radius, int onlyMat, int tex, bool erase) {
    const Mesh& m = app.scene.meshes[mi];
    TextureData& T = app.scene.textures[tex];
    const int W = T.width, H = T.height;
    auto toS = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f; };
    const float col[3] = { toS(g_tp.color[0]), toS(g_tp.color[1]), toS(g_tp.color[2]) };
    const float r2 = radius * radius;
    std::unordered_map<size_t, DabTexel> cover;
    (void)col;
    for (const MeshPart& part : m.parts) {
        if (onlyMat >= 0 && part.material != onlyMat) continue;
        for (uint32_t t = part.indexStart; t + 2 < part.indexStart + part.indexCount; t += 3) {
            const uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
            const Vec3 &a = wpos[i0], &b = wpos[i1], &c = wpos[i2];
            // quick reject: the triangle's box against the brush
            Vec3 lo(std::min({ a.x, b.x, c.x }), std::min({ a.y, b.y, c.y }), std::min({ a.z, b.z, c.z }));
            Vec3 hi(std::max({ a.x, b.x, c.x }), std::max({ a.y, b.y, c.y }), std::max({ a.z, b.z, c.z }));
            if (hit.x < lo.x - radius || hit.x > hi.x + radius || hit.y < lo.y - radius || hit.y > hi.y + radius || hit.z < lo.z - radius || hit.z > hi.z + radius) continue;
            const float* ua = m.vertices[i0].uv; const float* ub = m.vertices[i1].uv; const float* uc = m.vertices[i2].uv;
            // texel box of the triangle (UVs wrap)
            float u0 = std::min({ ua[0], ub[0], uc[0] }), u1 = std::max({ ua[0], ub[0], uc[0] });
            float v0 = std::min({ ua[1], ub[1], uc[1] }), v1 = std::max({ ua[1], ub[1], uc[1] });
            int x0 = (int)std::floor(u0 * W) - 1, x1 = (int)std::ceil(u1 * W) + 1, y0 = (int)std::floor(v0 * H) - 1, y1 = (int)std::ceil(v1 * H) + 1;
            if ((x1 - x0) * (y1 - y0) > 4000000) continue;
            if (g_tp.brush == 3) {   // projection paints what faces the camera only
                Vec3 n = cross(b - a, c - a);
                Vec3 toCam = g_tp.camOrtho ? g_tp.camFwd * -1.0f : g_tp.camPos - a;
                if (dot(n, toCam) <= 0) continue;
            }
            const float d = (ub[0] - ua[0]) * (uc[1] - ua[1]) - (uc[0] - ua[0]) * (ub[1] - ua[1]);
            if (std::fabs(d) < 1e-12f) continue;
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    const float u = (x + 0.5f) / W, v = (y + 0.5f) / H;   // (stored V points down, like the rows)
                    float w1 = ((u - ua[0]) * (uc[1] - ua[1]) - (uc[0] - ua[0]) * (v - ua[1])) / d;
                    float w2 = ((ub[0] - ua[0]) * (v - ua[1]) - (u - ua[0]) * (ub[1] - ua[1])) / d;
                    float w0 = 1 - w1 - w2;
                    const float pad = -1.5f / std::max(1.0f, std::sqrt(std::fabs(d)) * W);   // over the edge a little: no seams
                    if (w0 < pad || w1 < pad || w2 < pad) continue;
                    Vec3 p = a * w0 + b * w1 + c * w2;
                    Vec3 dd = p - hit;
                    float dist2 = dot(dd, dd);
                    if (dist2 > r2) continue;
                    float f = 1.0f - std::sqrt(dist2) / radius;
                    f = std::clamp(f / std::max(0.01f, 1.0f - g_tp.hardness), 0.0f, 1.0f);
                    f = f * f * (3 - 2 * f) * g_tp.strength;
                    int xx = ((x % W) + W) % W, yy = ((y % H) + H) % H;
                    // a texel two triangles share is painted once (the most it got), not twice: no triangle lines
                    auto it = cover.find((size_t)yy * W + xx);
                    if (it == cover.end()) cover[(size_t)yy * W + xx] = { f, p };
                    else if (f > it->second.f) it->second = { f, p };
                }
        }
    }
    applyDab(T, tex, cover, erase);
}
// UV-view dab: straight into the texture at (u, v), radius in texture fractions
static void paintDabUV(App& app, int tex, float u, float v, float radius) {
    TextureData& T = app.scene.textures[tex];
    auto toS = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f; };
    const float col[3] = { toS(g_tp.color[0]), toS(g_tp.color[1]), toS(g_tp.color[2]) };
    const int W = T.width, H = T.height;
    std::unordered_map<size_t, DabTexel> cover;
    (void)col;
    int cx = (int)(u * W), cy = (int)(v * H), rr = (int)std::ceil(radius * W) + 1;
    for (int y = cy - rr; y <= cy + rr; y++)
        for (int x = cx - rr; x <= cx + rr; x++) {
            float du = ((x + 0.5f) / W - u), dv = ((y + 0.5f) / H - v);
            float dist = std::sqrt(du * du + dv * dv);
            if (dist > radius) continue;
            float f = std::clamp((1.0f - dist / radius) / std::max(0.01f, 1.0f - g_tp.hardness), 0.0f, 1.0f);
            f = f * f * (3 - 2 * f) * g_tp.strength;
            int xx = ((x % W) + W) % W, yy = ((y % H) + H) % H;
            cover[(size_t)yy * W + xx] = { f, Vec3() };
        }
    const int keep = g_tp.brush;
    if (g_tp.brush == 3) g_tp.brush = 0;   // (no view in the UV editor: projection paints the colour)
    applyDab(T, tex, cover, false);
    g_tp.brush = keep;
}
static void paintStrokeEnd(App& app) {
    if (!g_tp.stroke) return;
    g_tp.stroke = false;
    if (g_tp.texture >= 0 && g_tp.texture < (int)app.scene.textures.size()) {
        const TextureData& T = app.scene.textures[g_tp.texture];
        if (!T.path.empty()) stbi_write_png(T.path.c_str(), T.width, T.height, 4, T.rgba.data(), T.width * 4);
        app.renderer.invalidateRayTracing();
    }
}

// ---- Quad Draw: a ray onto the live surface (world)
static bool qdHit(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mp, Vec3& out, Vec3* nrm = nullptr) {
    if (g_ms.live < 0 || g_ms.live >= (int)app.scene.meshes.size()) return false;
    float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
    Vec3 o, d;
    mouseRay(cam, nx, ny, o, d);
    std::vector<Vec3> pos;
    restPositions(app, g_ms.live, pos);
    const Mesh& m = app.scene.meshes[g_ms.live];
    float best = 1e30f; int bt = -1;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        float h;
        if (rayTriangle(o, d, pos[m.indices[t]], pos[m.indices[t + 1]], pos[m.indices[t + 2]], h) && h < best) { best = h; bt = (int)t; }
    }
    if (bt < 0) return false;
    Vec3 n = normalize(cross(pos[m.indices[bt + 1]] - pos[m.indices[bt]], pos[m.indices[bt + 2]] - pos[m.indices[bt]]));
    if (dot(n, d) > 0) n = n * -1.0f;
    out = o + d * best + n * 0.002f;   // a hair above the surface
    if (nrm) *nrm = n;
    return true;
}
// Makes a new mesh to draw into (first quad): an OBJ in memory, added like a prop
static int qdCreateMesh(App& app, const std::vector<Vec3>& quad) {
    static int counter = 0;
    std::string key = "mem:quaddraw" + std::to_string(++counter) + "_" + std::to_string((long long)std::time(nullptr));
    std::string obj = "o QuadDraw\n";
    for (const Vec3& p : quad) { char b[96]; snprintf(b, sizeof(b), "v %g %g %g\n", p.x, p.y, p.z); obj += b; }
    obj += "f";
    for (size_t i = 0; i < quad.size(); i++) obj += " " + std::to_string(i + 1);
    obj += "\n";
    Scene::memFiles()[key] = obj;
    std::string err;
    const int before = (int)app.scene.meshes.size();
    if (app.scene.appendProps(key, err) <= 0) { app.message = "Quad Draw: " + err; return -1; }
    app.scene.meshes[before].name = "QuadDraw";
    meshesChanged(app);
    return before;
}

// ---- the viewport part: overlay, picking, gizmo, tools. Returns true if it used the mouse.
static bool modelViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    // the session follows the selection (another mesh clicked in object mode)
    if (msOn() && (g_ms.mesh >= (int)app.scene.meshes.size() || app.scene.meshes[g_ms.mesh].deleted)) msEnd();
    if (msOn() && g_ms.mode > 0 && g_ms.tool < 2 && app.selKind == App::SelMesh && app.selIndex != g_ms.mesh) msBegin(app, app.selIndex, g_ms.mode);
    if (g_ms.tool == 3) {   // ---------------- texture paint
        if (g_tp.brush == 3 && g_tp.stencilSRV) {   // the projection image over the view
            const float sh = g_tp.stencilScale * app.viewportH, sw = sh * g_tp.stW / std::max(1, g_tp.stH);
            const ImVec2 c(origin.x + g_tp.stencilX * app.viewportW, origin.y + g_tp.stencilY * app.viewportH);
            dl->AddImage((ImTextureID)(intptr_t)g_tp.stencilSRV, ImVec2(c.x - sw * 0.5f, c.y - sh * 0.5f), ImVec2(c.x + sw * 0.5f, c.y + sh * 0.5f),
                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(g_tp.stencilOpacity * 255)));
            dl->AddRect(ImVec2(c.x - sw * 0.5f, c.y - sh * 0.5f), ImVec2(c.x + sw * 0.5f, c.y + sh * 0.5f), IM_COL32(250, 210, 60, 160));
        }
        int mi = app.selKind == App::SelMesh ? app.selIndex : -1;
        if (mi < 0 || mi >= (int)app.scene.meshes.size()) {
            dl->AddText(ImVec2(origin.x + 12, origin.y + app.viewportH - 60 * dpi), IM_COL32(255, 200, 120, 255), "Texture paint: select a mesh with UVs");
            return false;
        }
        float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
        int inst = -1, mesh = -1;
        bool over = hovered && !io.KeyAlt;
        if (over) pick(app, cam, nx, ny, inst, mesh);
        bool used = false;
        if (over && inst == 0 && mesh == mi) {
            Vec3 o, d; mouseRay(cam, nx, ny, o, d);
            Vec3 hit = o + d * g_pickDistance;
            // brush circle
            Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]);
            auto proj = [&](const Vec3& p) {
                Mat4 vp = cam.proj * cam.view;
                float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
                float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
                float w = std::max(1e-6f, vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3]);
                return ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
            };
            ImVec2 c = proj(hit), e = proj(hit + right * g_tp.radius);
            float r = std::hypot(e.x - c.x, e.y - c.y);
            ImU32 colU = ImGui::ColorConvertFloat4ToU32(ImVec4(g_tp.color[0], g_tp.color[1], g_tp.color[2], 1));
            dl->AddCircle(c, r, IM_COL32(255, 255, 255, 220), 48, 2.0f);
            dl->AddCircle(c, r * (0.2f + 0.8f * g_tp.hardness), colU, 32, 1.5f);
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (g_tp.stroke || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
                const Mesh& m = app.scene.meshes[mi];
                int part = -1;
                for (size_t k = 0; k < m.parts.size(); k++) if (g_pickIndex >= m.parts[k].indexStart && g_pickIndex < m.parts[k].indexStart + m.parts[k].indexCount) part = (int)k;
                int mat = part >= 0 ? m.parts[part].material : (m.parts.empty() ? -1 : m.parts[0].material);
                if (!g_tp.stroke) {
                    g_tp.texture = paintTextureFor(app, mat);
                    g_tp.lastMat = mat;
                    if (g_tp.texture >= 0) pushTexUndo(app, g_tp.texture);
                    g_tp.stroke = g_tp.texture >= 0;
                }
                if (g_tp.stroke && mat == g_tp.lastMat) {
                    std::vector<Vec3> pos;
                    restPositions(app, mi, pos);
                    g_tp.vp = cam.proj * cam.view; g_tp.vpW = (float)app.viewportW; g_tp.vpH = (float)app.viewportH;
                    g_tp.camPos = cam.position; g_tp.camOrtho = cam.ortho;
                    g_tp.camFwd = Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]);
                    paintDab(app, mi, pos, hit, g_tp.radius, mat, g_tp.texture, io.KeyCtrl);
                    app.renderer.refreshTexture(app.scene, g_tp.texture);
                }
                used = true;
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) paintStrokeEnd(app);
        if (hovered && ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) g_tp.radius = std::max(0.002f, g_tp.radius / 1.2f);
        if (hovered && ImGui::IsKeyPressed(ImGuiKey_RightBracket)) g_tp.radius = std::min(2.0f, g_tp.radius * 1.2f);
        return used || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt);
    }
    if (g_ms.tool == 2) {   // ---------------- quad draw
        if (g_ms.live < 0) return false;
        const float pickR = 14.0f * dpi;
        Mat4 vp = cam.proj * cam.view;
        auto proj = [&](const Vec3& p, ImVec2& out) {
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
            if (w <= 1e-6f) return false;
            out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
            return true;
        };
        // the drawn mesh's points (world)
        std::vector<Vec3> wp;
        std::vector<Mat4> S;
        const bool haveMesh = msOn() && g_ms.mesh != g_ms.live;
        if (haveMesh) msWorld(app, wp, &S);
        std::vector<ImVec2> sp(wp.size()), dsp(g_ms.dots.size());
        std::vector<char> ok(wp.size()), dok(g_ms.dots.size());
        for (size_t i = 0; i < wp.size(); i++) ok[i] = proj(wp[i], sp[i]);
        for (size_t i = 0; i < g_ms.dots.size(); i++) dok[i] = proj(g_ms.dots[i], dsp[i]);
        // draw: faces (tinted), edges, points, dots
        if (haveMesh) {
            for (const mdl::Face& f : g_ms.em.F) {
                std::vector<ImVec2> poly;
                bool all = true;
                for (const mdl::Corner& c : f.c) { all &= ok[c.p] != 0; poly.push_back(sp[c.p]); }
                if (!all) continue;
                dl->AddConvexPolyFilled(poly.data(), (int)poly.size(), IM_COL32(80, 160, 255, 50));
                dl->AddPolyline(poly.data(), (int)poly.size(), IM_COL32(90, 180, 255, 230), ImDrawFlags_Closed, 1.5f);
            }
            for (size_t i = 0; i < wp.size(); i++) if (ok[i]) dl->AddCircleFilled(sp[i], 3.5f * dpi, IM_COL32(120, 200, 255, 255));
        }
        for (size_t i = 0; i < g_ms.dots.size(); i++) if (dok[i]) dl->AddCircleFilled(dsp[i], 4.0f * dpi, IM_COL32(90, 230, 120, 255));
        const ImVec2 mp = io.MousePos;
        auto nearestDot = [&]() { int b = -1; float bd = pickR; for (size_t i = 0; i < dsp.size(); i++) if (dok[i]) { float d = std::hypot(dsp[i].x - mp.x, dsp[i].y - mp.y); if (d < bd) { bd = d; b = (int)i; } } return b; };
        auto nearestPoint = [&]() { int b = -1; float bd = pickR; for (size_t i = 0; i < sp.size(); i++) if (ok[i]) { float d = std::hypot(sp[i].x - mp.x, sp[i].y - mp.y); if (d < bd) { bd = d; b = (int)i; } } return b; };
        // Shift: preview the quad from the nearest four (dots and points)
        struct Cand { bool dot; int i; ImVec2 s; float d; };
        std::vector<Cand> cands;
        if (io.KeyShift && hovered) {
            for (size_t i = 0; i < dsp.size(); i++) if (dok[i]) cands.push_back({ true, (int)i, dsp[i], std::hypot(dsp[i].x - mp.x, dsp[i].y - mp.y) });
            for (size_t i = 0; i < sp.size(); i++) if (ok[i]) cands.push_back({ false, (int)i, sp[i], std::hypot(sp[i].x - mp.x, sp[i].y - mp.y) });
            std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
            if (cands.size() > 4) cands.resize(4);
            while (!cands.empty() && cands.back().d > 250.0f * dpi) cands.pop_back();
            if (cands.size() >= 3) {
                ImVec2 c(0, 0);
                for (auto& k : cands) { c.x += k.s.x; c.y += k.s.y; }
                c.x /= cands.size(); c.y /= cands.size();
                std::sort(cands.begin(), cands.end(), [&](const Cand& a, const Cand& b) { return std::atan2(a.s.y - c.y, a.s.x - c.x) < std::atan2(b.s.y - c.y, b.s.x - c.x); });
                std::vector<ImVec2> poly; for (auto& k : cands) poly.push_back(k.s);
                dl->AddConvexPolyFilled(poly.data(), (int)poly.size(), IM_COL32(90, 230, 120, 70));
                dl->AddPolyline(poly.data(), (int)poly.size(), IM_COL32(90, 230, 120, 255), ImDrawFlags_Closed, 2.0f);
            }
        }
        bool used = false;
        if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            used = true;
            if (io.KeyShift && cands.size() >= 3) {   // make the face
                std::vector<Vec3> quadW;
                for (auto& k : cands) quadW.push_back(k.dot ? g_ms.dots[k.i] : wp[k.i]);
                // the screen order runs clockwise on screen (y down): flip it so the face looks at the camera
                std::reverse(cands.begin(), cands.end()); std::reverse(quadW.begin(), quadW.end());
                std::vector<int> useDots;
                for (auto& k : cands) if (k.dot) useDots.push_back(k.i);
                if (!haveMesh) {
                    int mi = qdCreateMesh(app, quadW);
                    if (mi >= 0) {
                        int live = g_ms.live; std::vector<Vec3> dots = g_ms.dots;
                        msBegin(app, mi, 0);
                        g_ms.tool = 2; g_ms.live = live; g_ms.dots = dots;
                    }
                } else {
                    pushGeoUndo(app, g_ms.mesh, "Quad Draw");
                    mdl::Face f;
                    for (size_t q = 0; q < cands.size(); q++) {
                        mdl::Corner c;
                        if (cands[q].dot) c.p = mdl::addPoint(g_ms.em, inverse(S.empty() ? Mat4::identity() : S[0]).transformPoint(quadW[q]), -1);
                        else c.p = cands[q].i;
                        f.c.push_back(c);
                    }
                    if (!g_ms.em.F.empty()) f.mat = g_ms.em.F[0].mat;
                    g_ms.em.F.push_back(f);
                    msApply(app);
                }
                std::sort(useDots.rbegin(), useDots.rend());
                for (int d : useDots) g_ms.dots.erase(g_ms.dots.begin() + d);
            } else if (io.KeyCtrl) {   // delete a dot, else the face under the mouse
                int d = nearestDot();
                if (d >= 0) g_ms.dots.erase(g_ms.dots.begin() + d);
                else if (haveMesh) {
                    for (int fi = (int)g_ms.em.F.size() - 1; fi >= 0; fi--) {
                        const mdl::Face& f = g_ms.em.F[fi];
                        bool inside = false;
                        for (size_t i = 0, j = f.c.size() - 1; i < f.c.size(); j = i++) {
                            ImVec2 a = sp[f.c[i].p], b = sp[f.c[j].p];
                            if (((a.y > mp.y) != (b.y > mp.y)) && (mp.x < (b.x - a.x) * (mp.y - a.y) / (b.y - a.y + 1e-9f) + a.x)) inside = !inside;
                        }
                        if (inside) { pushGeoUndo(app, g_ms.mesh, "Quad Draw delete"); g_ms.em.F.erase(g_ms.em.F.begin() + fi); mdl::compact(g_ms.em); msApply(app); break; }
                    }
                }
            } else {
                int d = nearestDot(), p = haveMesh ? nearestPoint() : -1;
                if (d >= 0) g_ms.dragDot = d;
                else if (p >= 0) { g_ms.dragPoint = p; pushGeoUndo(app, g_ms.mesh, "Quad Draw move"); }
                else { Vec3 h; if (qdHit(app, cam, origin, mp, h)) g_ms.dots.push_back(h); }
            }
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (g_ms.dragDot >= 0 || g_ms.dragPoint >= 0)) {
            used = true;
            Vec3 h;
            if (qdHit(app, cam, origin, mp, h)) {
                if (g_ms.dragDot >= 0 && g_ms.dragDot < (int)g_ms.dots.size()) g_ms.dots[g_ms.dragDot] = h;
                if (g_ms.dragPoint >= 0 && g_ms.dragPoint < (int)g_ms.em.P.size()) { g_ms.em.P[g_ms.dragPoint] = inverse(S[g_ms.dragPoint]).transformPoint(h); msApply(app, false); }
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { if (g_ms.dragPoint >= 0) msApply(app); g_ms.dragDot = g_ms.dragPoint = -1; }
        return used || (hovered && !io.KeyAlt && ImGui::IsMouseDown(ImGuiMouseButton_Left));
    }
    if (!msOn() || g_ms.mode == 0) return false;
    // ---------------- component modes
    const mdl::EditMesh& em = g_ms.em;
    std::vector<Vec3> wp;
    std::vector<Mat4> S;
    msWorld(app, wp, &S);
    Mat4 vp = cam.proj * cam.view;
    const size_t np = wp.size();
    std::vector<ImVec2> sp(np);
    std::vector<char> ok(np, 0);
    for (size_t i = 0; i < np; i++) {
        const Vec3& p = wp[i];
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) continue;
        ok[i] = 1;
        sp[i] = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    }
    // what faces the camera (front faces; points / edges on them)
    Vec3 viewDir(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]);
    std::vector<char> ffront(em.F.size(), 0), pfront(np, 0);
    std::vector<Vec3> fc(em.F.size());
    for (size_t f = 0; f < em.F.size(); f++) {
        Vec3 n(0, 0, 0), c(0, 0, 0);
        const auto& cs = em.F[f].c;
        for (size_t i = 0; i < cs.size(); i++) {
            const Vec3& a = wp[cs[i].p]; const Vec3& b = wp[cs[(i + 1) % cs.size()].p];
            n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y);
            c += a;
        }
        c = c * (1.0f / std::max<size_t>(1, cs.size()));
        fc[f] = c;
        Vec3 toCam = cam.ortho ? viewDir * -1.0f : cam.position - c;
        ffront[f] = dot(n, toCam) > 0;
        if (ffront[f]) for (const mdl::Corner& k : cs) pfront[k.p] = 1;
    }
    const bool xray = app.settings.wireframe != 0;   // wireframe: everything is pickable
    auto vis = [&](int p) { return ok[p] && (xray || pfront[p]); };
    // soft select weights
    std::vector<float> softW;
    std::set<int> selPts = msSelPoints();
    if (g_ms.soft && !selPts.empty()) {
        softW.assign(np, 0.0f);
        for (int p : selPts) softW[p] = 1.0f;
        const float r = std::max(1e-4f, g_ms.softRadius);
        for (size_t i = 0; i < np; i++) {
            if (softW[i] >= 1.0f) continue;
            float best = r;
            for (int p : selPts) { float d = length(wp[i] - wp[p]); if (d < best) best = d; }
            if (best < r) softW[i] = msFalloff(1.0f - best / r);
        }
    }
    // ---- draw
    const ImU32 edgeC = IM_COL32(80, 170, 255, 200), selC = IM_COL32(255, 150, 30, 255);
    std::set<uint64_t> drawn;
    for (size_t f = 0; f < em.F.size(); f++) {
        if (!(xray || ffront[f])) continue;
        const auto& cs = em.F[f].c;
        for (size_t i = 0; i < cs.size(); i++) {
            int a = cs[i].p, b = cs[(i + 1) % cs.size()].p;
            uint64_t k = mdl::ekey(a, b);
            if (!drawn.insert(k).second || !ok[a] || !ok[b]) continue;
            bool sel = g_ms.mode == 2 && g_ms.selE.count(k);
            dl->AddLine(sp[a], sp[b], sel ? selC : edgeC, sel ? 2.5f : 1.0f);
        }
    }
    if (g_ms.mode == 3)
        for (int f : g_ms.selF) {
            if (f >= (int)em.F.size()) continue;
            std::vector<ImVec2> poly; bool all = true;
            for (const mdl::Corner& c : em.F[f].c) { all &= ok[c.p] != 0; poly.push_back(sp[c.p]); }
            if (all && poly.size() >= 3) {
                for (size_t k = 1; k + 1 < poly.size(); k++) dl->AddTriangleFilled(poly[0], poly[k], poly[k + 1], IM_COL32(255, 150, 30, 70));
                dl->AddPolyline(poly.data(), (int)poly.size(), selC, ImDrawFlags_Closed, 2.0f);
            }
        }
    if (g_ms.mode == 1 || (g_ms.soft && !softW.empty())) {
        for (size_t i = 0; i < np; i++) {
            if (!vis((int)i)) continue;
            float s = 2.6f * dpi;
            ImU32 c = IM_COL32(110, 80, 200, 255);
            if (!softW.empty() && softW[i] > 0) {   // soft select: yellow -> orange -> red like Maya's colour ramp
                float w = softW[i];
                c = ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.25f + 0.65f * (1 - w), 0.1f * (1 - w), 1));
                s = 3.0f * dpi;
            } else if (g_ms.mode != 1) continue;
            if (g_ms.mode == 1 && g_ms.selP.count((int)i) && softW.empty()) c = selC;
            dl->AddRectFilled(ImVec2(sp[i].x - s, sp[i].y - s), ImVec2(sp[i].x + s, sp[i].y + s), c);
        }
    }
    if (g_ms.mode == 3)
        for (size_t f = 0; f < em.F.size(); f++) {   // face centres (Maya's face-dot)
            if (!(xray || ffront[f])) continue;
            ImVec2 c;
            Vec3 p = fc[f];
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
            if (w <= 1e-6f) continue;
            c = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
            dl->AddRectFilled(ImVec2(c.x - 2 * dpi, c.y - 2 * dpi), ImVec2(c.x + 2 * dpi, c.y + 2 * dpi), g_ms.selF.count((int)f) ? selC : IM_COL32(120, 220, 255, 230));
        }
    const ImVec2 mp = io.MousePos;
    // ---- hover target
    auto hoverPoint = [&]() { int b = -1; float bd = 10.0f * dpi; for (size_t i = 0; i < np; i++) if (vis((int)i)) { float d = std::hypot(sp[i].x - mp.x, sp[i].y - mp.y); if (d < bd) { bd = d; b = (int)i; } } return b; };
    auto hoverEdge = [&](float* tOut) {
        uint64_t b = 0; float bd = 8.0f * dpi;
        for (uint64_t k : drawn) {
            int a = mdl::ekA(k), c = mdl::ekB(k);
            ImVec2 A = sp[a], B = sp[c];
            float vx = B.x - A.x, vy = B.y - A.y, l2 = vx * vx + vy * vy;
            if (l2 < 1e-6f) continue;
            float t = std::clamp(((mp.x - A.x) * vx + (mp.y - A.y) * vy) / l2, 0.0f, 1.0f);
            float d = std::hypot(A.x + vx * t - mp.x, A.y + vy * t - mp.y);
            if (d < bd) { bd = d; b = k; if (tOut) *tOut = t; }
        }
        return b;
    };
    auto hoverFace = [&]() {
        int best = -1; float bestZ = 1e30f;
        for (size_t f = 0; f < em.F.size(); f++) {
            if (!(xray || ffront[f])) continue;
            const auto& cs = em.F[f].c;
            bool inside = false, all = true;
            for (size_t i = 0, j = cs.size() - 1; i < cs.size(); j = i++) {
                all &= ok[cs[i].p] != 0;
                ImVec2 a = sp[cs[i].p], b = sp[cs[j].p];
                if (((a.y > mp.y) != (b.y > mp.y)) && (mp.x < (b.x - a.x) * (mp.y - a.y) / (b.y - a.y + 1e-9f) + a.x)) inside = !inside;
            }
            if (!all || !inside) continue;
            float z = length(fc[f] - cam.position);
            if (z < bestZ) { bestZ = z; best = (int)f; }
        }
        return best;
    };
    // ---- insert edge loop tool: hover an edge, click to add the loop there
    if (g_ms.tool == 1) {
        float t = 0.5f;
        uint64_t e = hovered ? hoverEdge(&t) : 0;
        if (e) {
            int a = mdl::ekA(e), b = mdl::ekB(e);
            ImVec2 A = sp[a], B = sp[b];
            dl->AddLine(A, B, IM_COL32(255, 230, 60, 255), 3.0f);
            dl->AddCircleFilled(ImVec2(A.x + (B.x - A.x) * t, A.y + (B.y - A.y) * t), 4 * dpi, IM_COL32(255, 230, 60, 255));
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
                msOp(app, "Insert edge loop", [&] {
                    auto loop = mdl::insertEdgeLoop(g_ms.em, a, b, t);
                    // select the new loop
                    g_ms.selE.clear();
                    std::set<int> lp(loop.begin(), loop.end());
                    for (const mdl::Face& f : g_ms.em.F) for (size_t i = 0; i < f.c.size(); i++) { int p = f.c[i].p, q = f.c[(i + 1) % f.c.size()].p; if (lp.count(p) && lp.count(q)) g_ms.selE.insert(mdl::ekey(p, q)); }
                    g_ms.mode = 2;
                    return !loop.empty();
                });
                return true;
            }
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) return true;
    }
    // ---- gizmo on the selection
    bool gizmoUsed = false;
    if (!selPts.empty() && app.gizmoOp != 3 && g_ms.tool == 0) {
        Vec3 c(0, 0, 0);
        for (int p : selPts) c += wp[p];
        c = c * (1.0f / selPts.size());
        Mat4 frame = translation(c);
        if (g_ms.axis == 1) {   // object: the mesh's rotation
            Mat4 r = S.empty() ? Mat4::identity() : S[*selPts.begin()];
            for (int k = 0; k < 3; k++) { Vec3 col(r.m[0][k], r.m[1][k], r.m[2][k]); col = normalize(col); r.m[0][k] = col.x; r.m[1][k] = col.y; r.m[2][k] = col.z; }
            r.m[0][3] = c.x; r.m[1][3] = c.y; r.m[2][3] = c.z;
            frame = r;
        } else if (g_ms.axis == 2) {   // normal: Z along the selection's average normal
            Vec3 n(0, 0, 0);
            for (size_t f = 0; f < em.F.size(); f++) {
                bool use = g_ms.mode == 3 ? g_ms.selF.count((int)f) > 0 : false;
                if (!use) for (const mdl::Corner& k : em.F[f].c) if (selPts.count(k.p)) { use = true; break; }
                if (!use) continue;
                const auto& cs = em.F[f].c;
                for (size_t i = 0; i < cs.size(); i++) { const Vec3& a = wp[cs[i].p]; const Vec3& b = wp[cs[(i + 1) % cs.size()].p]; n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y); }
            }
            Vec3 z = normalize(n);
            Vec3 x = std::fabs(z.y) < 0.99f ? normalize(cross(Vec3(0, 1, 0), z)) : normalize(cross(Vec3(1, 0, 0), z));
            Vec3 y = cross(z, x);
            frame = Mat4::identity();
            frame.m[0][0] = x.x; frame.m[1][0] = x.y; frame.m[2][0] = x.z;
            frame.m[0][1] = y.x; frame.m[1][1] = y.y; frame.m[2][1] = y.z;
            frame.m[0][2] = z.x; frame.m[1][2] = z.y; frame.m[2][2] = z.z;
            frame.m[0][3] = c.x; frame.m[1][3] = c.y; frame.m[2][3] = c.z;
        }
        if (!g_ms.dragging) g_ms.gizmo = frame;
        float view[16], projm[16], m16[16];
        toGL(cam.view, view); toGL(cam.proj, projm); toGL(g_ms.gizmo, m16);
        ImGuizmo::OPERATION op = app.gizmoOp == 0 ? ImGuizmo::TRANSLATE : app.gizmoOp == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        ImGuizmo::MODE mode = (g_ms.axis == 0 && app.gizmoOp != 2) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        float snap[3] = { g_ms.stepMove, g_ms.stepMove, g_ms.stepMove };
        if (app.gizmoOp == 1) snap[0] = snap[1] = snap[2] = g_ms.stepRotate;
        if (app.gizmoOp == 2) snap[0] = snap[1] = snap[2] = g_ms.stepScale;
        ImGuizmo::PushID(777);
        bool moved = ImGuizmo::Manipulate(view, projm, op, mode, m16, nullptr, g_ms.stepSnap ? snap : nullptr);
        const bool using_ = ImGuizmo::IsUsing();
        gizmoUsed = using_ || ImGuizmo::IsOver();
        ImGuizmo::PopID();
        if (using_ && !g_ms.dragging) {   // start: remember the points it moves (and how much: soft select)
            pushGeoUndo(app, g_ms.mesh, app.gizmoOp == 0 ? "Move" : app.gizmoOp == 1 ? "Rotate" : "Scale");
            g_ms.dragging = true;
            g_ms.g0 = g_ms.gizmo;
            g_ms.dragPts.clear(); g_ms.dragStart.clear(); g_ms.dragW.clear();
            for (size_t i = 0; i < np; i++) {
                float w = selPts.count((int)i) ? 1.0f : (!softW.empty() ? softW[i] : 0.0f);
                if (w <= 0) continue;
                g_ms.dragPts.push_back((int)i); g_ms.dragStart.push_back(wp[i]); g_ms.dragW.push_back(w);
            }
        }
        if (g_ms.dragging && moved) {
            g_ms.gizmo = fromGL(m16);
            Mat4 D = g_ms.gizmo * inverse(g_ms.g0);
            for (size_t k = 0; k < g_ms.dragPts.size(); k++) {
                int p = g_ms.dragPts[k];
                Vec3 to = D.transformPoint(g_ms.dragStart[k]);
                Vec3 nw = g_ms.dragStart[k] + (to - g_ms.dragStart[k]) * g_ms.dragW[k];
                g_ms.em.P[p] = inverse(S[p]).transformPoint(nw);
            }
            msApply(app, false);
        }
        if (!using_ && g_ms.dragging) { g_ms.dragging = false; msApply(app); }
    }
    if (gizmoUsed) return true;
    // ---- tweak: press on a vertex / edge / face and drag it straight away (Blender's tweak, Maya's drag)
    bool used = false;
    static bool tweaking = false, tweakMoved = false;
    static ImVec2 tweakStart;
    static std::vector<int> tweakPts; static std::vector<Vec3> tweakFrom; static std::vector<float> tweakW;
    if (hovered && !io.KeyAlt && !io.KeyCtrl && g_ms.tool == 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        std::set<int> under;
        if (g_ms.mode == 1) { int p = hoverPoint(); if (p >= 0) { under.insert(p); if (!g_ms.selP.count(p)) { if (!io.KeyShift) g_ms.selP.clear(); g_ms.selP.insert(p); } } }
        else if (g_ms.mode == 2) { uint64_t e = hoverEdge(nullptr); if (e) { under.insert(mdl::ekA(e)); if (!g_ms.selE.count(e)) { if (!io.KeyShift) g_ms.selE.clear(); g_ms.selE.insert(e); } } }
        else if (g_ms.mode == 3) { int f = hoverFace(); if (f >= 0) { under.insert(f); if (!g_ms.selF.count(f)) { if (!io.KeyShift) g_ms.selF.clear(); g_ms.selF.insert(f); } } }
        if (!under.empty() && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            tweaking = true; tweakMoved = false; tweakStart = mp;
            std::set<int> pts = msSelPoints();
            tweakPts.clear(); tweakFrom.clear(); tweakW.clear();
            std::vector<float> sw;   // soft select around the (new) selection
            if (g_ms.soft) {
                sw.assign(np, 0.0f);
                const float r = std::max(1e-4f, g_ms.softRadius);
                for (size_t i = 0; i < np; i++) {
                    if (pts.count((int)i)) { sw[i] = 1; continue; }
                    float best = r;
                    for (int p : pts) best = std::min(best, length(wp[i] - wp[p]));
                    if (best < r) sw[i] = msFalloff(1.0f - best / r);
                }
            }
            for (size_t i = 0; i < np; i++) {
                float w = pts.count((int)i) ? 1.0f : (!sw.empty() ? sw[i] : 0.0f);
                if (w > 0) { tweakPts.push_back((int)i); tweakFrom.push_back(wp[i]); tweakW.push_back(w); }
            }
            return true;
        }
    }
    if (tweaking) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const float ddx = mp.x - tweakStart.x, ddy = mp.y - tweakStart.y;
            if (!tweakMoved && ddx * ddx + ddy * ddy > 9.0f) { tweakMoved = true; pushGeoUndo(app, g_ms.mesh, "Move"); }
            if (tweakMoved && !tweakFrom.empty()) {
                // screen motion -> world motion in the plane facing the camera, at the selection's depth
                Vec3 c(0, 0, 0); for (const Vec3& p : tweakFrom) c += p; c = c * (1.0f / tweakFrom.size());
                Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]), up(cam.view.m[1][0], cam.view.m[1][1], cam.view.m[1][2]);
                float wpp;   // world units per pixel at that depth
                if (cam.ortho) wpp = cam.orthoHeight / std::max(1, app.viewportH);
                else { float dz = std::max(1e-4f, length(c - cam.position)); wpp = 2.0f * dz / (cam.proj.m[1][1] * app.viewportH); }
                Vec3 mv = right * (ddx * wpp) - up * (ddy * wpp);
                for (size_t k = 0; k < tweakPts.size(); k++) {
                    int p = tweakPts[k];
                    if (p < (int)g_ms.em.P.size() && p < (int)S.size()) g_ms.em.P[p] = inverse(S[p]).transformPoint(tweakFrom[k] + mv * tweakW[k]);
                }
                msApply(app, false);
            }
            return true;
        }
        tweaking = false;
        if (tweakMoved) msApply(app);
        return true;
    }
    // ---- click / box select
    if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { g_ms.box = true; g_ms.boxStart = mp; used = true; }
    if (g_ms.box) {
        used = true;
        ImVec2 a(std::min(g_ms.boxStart.x, mp.x), std::min(g_ms.boxStart.y, mp.y)), b(std::max(g_ms.boxStart.x, mp.x), std::max(g_ms.boxStart.y, mp.y));
        const bool dragged = (b.x - a.x) + (b.y - a.y) > 6;
        if (dragged && ImGui::IsMouseDown(ImGuiMouseButton_Left)) { dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 25)); dl->AddRect(a, b, IM_COL32(255, 255, 255, 140)); }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            g_ms.box = false;
            // Maya: Shift toggles, Ctrl removes, Ctrl+Shift adds; plain click replaces
            const int how = io.KeyCtrl && io.KeyShift ? 1 : io.KeyCtrl ? 2 : io.KeyShift ? 3 : 0;
            if (how == 0) { g_ms.selP.clear(); g_ms.selE.clear(); g_ms.selF.clear(); }
            auto apply = [&](auto& set, auto v) { if (how == 2) set.erase(v); else if (how == 3 && !dragged) { if (!set.erase(v)) set.insert(v); } else set.insert(v); };
            auto inBox = [&](ImVec2 p) { return p.x >= a.x && p.x <= b.x && p.y >= a.y && p.y <= b.y; };
            if (g_ms.mode == 1) {
                if (dragged) { for (size_t i = 0; i < np; i++) if (vis((int)i) && inBox(sp[i])) apply(g_ms.selP, (int)i); }
                else { int p = hoverPoint(); if (p >= 0) apply(g_ms.selP, p); }
            } else if (g_ms.mode == 2) {
                if (dragged) { for (uint64_t k : drawn) if (inBox(sp[mdl::ekA(k)]) && inBox(sp[mdl::ekB(k)])) apply(g_ms.selE, k); }
                else {
                    uint64_t e = hoverEdge(nullptr);
                    if (e) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) for (uint64_t k : mdl::edgeLoop(g_ms.em, mdl::ekA(e), mdl::ekB(e))) g_ms.selE.insert(k);   // double-click: the loop
                        else apply(g_ms.selE, e);
                    }
                }
            } else if (g_ms.mode == 3) {
                if (dragged) {
                    for (size_t f = 0; f < em.F.size(); f++) {
                        if (!(xray || ffront[f])) continue;
                        ImVec2 c; Vec3 p = fc[f];
                        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
                        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
                        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
                        if (w <= 1e-6f) continue;
                        c = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
                        if (inBox(c)) apply(g_ms.selF, (int)f);
                    }
                } else { int f = hoverFace(); if (f >= 0) apply(g_ms.selF, f); }
            }
        }
    }
    // hover highlight
    if (hovered && !g_ms.box && g_ms.tool == 0) {
        if (g_ms.mode == 1) { int p = hoverPoint(); if (p >= 0) dl->AddRect(ImVec2(sp[p].x - 5 * dpi, sp[p].y - 5 * dpi), ImVec2(sp[p].x + 5 * dpi, sp[p].y + 5 * dpi), IM_COL32(255, 255, 120, 255), 0, 0, 1.5f); }
        if (g_ms.mode == 2) { uint64_t e = hoverEdge(nullptr); if (e) dl->AddLine(sp[mdl::ekA(e)], sp[mdl::ekB(e)], IM_COL32(255, 255, 120, 255), 2.0f); }
        if (g_ms.mode == 3) { int f = hoverFace(); if (f >= 0) { std::vector<ImVec2> poly; for (const mdl::Corner& c : em.F[f].c) poly.push_back(sp[c.p]); dl->AddPolyline(poly.data(), (int)poly.size(), IM_COL32(255, 255, 120, 200), ImDrawFlags_Closed, 1.5f); } }
    }
    // B + middle-drag: soft select radius (Maya); also the key alone toggles it
    if (g_ms.soft && ImGui::IsKeyDown(ImGuiKey_B) && ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        g_ms.softRadius = std::max(0.001f, g_ms.softRadius * std::exp(io.MouseDelta.x * 0.01f));
        used = true;
    }
    return used;
}

// ---- right-click: modes and tools (Maya's marking menu, as a list)
static void modelingMenuItems(App& app) {
    const int mi = app.selKind == App::SelMesh ? app.selIndex : g_ms.mesh;
    if (mi < 0) return;
    if (ImGui::MenuItem("Object Mode", "F8", g_ms.mode == 0)) setModelMode(app, 0);
    if (ImGui::MenuItem("Vertex", "F9", g_ms.mode == 1)) setModelMode(app, 1);
    if (ImGui::MenuItem("Edge", "F10", g_ms.mode == 2)) setModelMode(app, 2);
    if (ImGui::MenuItem("Face", "F11", g_ms.mode == 3)) setModelMode(app, 3);
    if (g_ms.mode > 0 && msOn()) {
        ImGui::Separator();
        if (ImGui::MenuItem("Extrude", "Ctrl+E")) msExtrude(app);
        if (ImGui::MenuItem("Bridge")) msBridge(app);
        if (ImGui::MenuItem("Insert Edge Loop", nullptr, g_ms.tool == 1)) g_ms.tool = g_ms.tool == 1 ? 0 : 1;
        if (ImGui::MenuItem("Merge (by distance)")) msMerge(app, false);
        if (ImGui::MenuItem("Merge to Center")) msMerge(app, true);
        if (ImGui::MenuItem("Fill Hole")) msOp(app, "Fill hole", [&] { return mdl::fillHoles(g_ms.em, msSelPoints()) > 0; });
        if (ImGui::MenuItem("Delete", "Del")) msDelete(app);
        if (g_ms.mode == 3 && ImGui::MenuItem("Flip")) msOp(app, "Flip", [&] { mdl::flipFaces(g_ms.em, g_ms.selF); return true; });
        if (ImGui::MenuItem("Average (relax)")) msOp(app, "Relax", [&] { mdl::relax(g_ms.em, msSelPoints(), g_ms.relaxIterations); return true; });
        ImGui::Separator();
        if (ImGui::MenuItem("Select All")) msSelectAll();
        if (ImGui::MenuItem("Grow Selection", ">")) msGrow(true);
        if (ImGui::MenuItem("Shrink Selection", "<")) msGrow(false);
        if (ImGui::MenuItem("Soft Select", "B", g_ms.soft)) g_ms.soft = !g_ms.soft;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Quad Draw (on this mesh)", nullptr, g_ms.tool == 2)) {
        if (g_ms.tool == 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }
        else { if (msOn()) { g_ms.mode = 0; } g_ms.mesh = -1; g_ms.em = mdl::EditMesh(); g_ms.tool = 2; g_ms.live = mi; g_ms.dots.clear(); app.showModeling = true; }
    }
    if (ImGui::MenuItem("Texture Paint", nullptr, g_ms.tool == 3)) { g_ms.tool = g_ms.tool == 3 ? 0 : 3; if (g_ms.tool == 3) { g_ms.mode = 0; app.showModeling = true; } }
    if (ImGui::MenuItem("UV Editor")) { app.showUV = true; msBegin(app, mi, g_ms.mode); }
}

// ---- hotkeys while the viewport has the mouse (called from the main key handling)
static bool modelingKeys(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) { setModelMode(app, 0); return true; }
    if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) { setModelMode(app, 1); return true; }
    if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) { setModelMode(app, 2); return true; }
    if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) { setModelMode(app, 3); return true; }
    if (g_ms.tool == 2 || g_ms.tool == 3) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) { if (g_ms.tool == 2) { g_ms.live = -1; g_ms.dots.clear(); } g_ms.tool = 0; return true; }
        return false;
    }
    if (!msOn() || g_ms.mode == 0) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_B, false) && !io.KeyCtrl && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) { g_ms.soft = !g_ms.soft; showToast(app, g_ms.soft ? "Soft select on" : "Soft select off"); return true; }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_E, false)) { msExtrude(app); return true; }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) { msDelete(app); return true; }
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Period, false)) { msGrow(true); return true; }
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Comma, false)) { msGrow(false); return true; }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { if (g_ms.tool == 1) g_ms.tool = 0; else msClearSel(); return true; }
    return false;
}

// ---- UV checker preview on the meshes (Maya's UV checker): the colour grid (A1..H8) or black and white
static int g_checker = 0;   // 0 off, 1 colour grid, 2 black and white
static ID3D11ShaderResourceView* g_checkerSRV[3] = { nullptr, nullptr, nullptr };
static TextureData g_checkerTex[3];   // (kept for the ray tracer)
static void setCheckerMode(App& app, int mode) {
    g_checker = std::clamp(mode, 0, 2);
    if (g_checker && !g_checkerSRV[g_checker]) {
        TextureData t; t.srgb = true;
        if (g_checker == 1) {
            int w = 0, h = 0, n = 0;
            unsigned char* px = stbi_load((exeDirectory() + "samples\\uv_grid.png").c_str(), &w, &h, &n, 4);
            if (px) { t.width = w; t.height = h; t.rgba.assign(px, px + (size_t)w * h * 4); stbi_image_free(px); }
        }
        if (t.width == 0) {   // black and white (also the fallback when the grid image is missing)
            t.width = t.height = 1024;
            t.rgba.resize((size_t)1024 * 1024 * 4);
            for (int y = 0; y < 1024; y++) for (int x = 0; x < 1024; x++) {
                const bool on = ((x >> 7) + (y >> 7)) & 1;
                const bool line = (x & 127) < 2 || (y & 127) < 2 || ((x & 31) == 0 || (y & 31) == 0);
                uint8_t c = on ? 235 : 30;
                if (line) c = on ? 170 : 90;
                if (x < 128 && y < 128) c = on ? c : 30;   // (the top-left square stays dark: shows the corner)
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
static bool checkerCombo(App& app, float w) {
    const char* names[] = { "Checker off", "UV grid (colour)", "Checker (B&W)" };
    int c = g_checker;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("##checker", &c, names, 3)) { setCheckerMode(app, c); return true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Shows a checker on every mesh instead of its colour: stretched or flipped UVs stand out.\nReal-time, stylized and ray traced (and renders, while it's on).");
    return false;
}
// ---- projection stencil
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
static void brushPanel(App& app, bool inUV) {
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

// ---- The tool tiles shared by the shelf and the toolkit
enum ShelfCmd { SC_None, SC_Object, SC_Vertex, SC_Edge, SC_Face, SC_Select, SC_Move, SC_Rotate, SC_Scale, SC_Extrude, SC_Bridge, SC_Loop, SC_Merge, SC_MergeC,
                SC_Fill, SC_Delete, SC_Flip, SC_Relax, SC_Soft, SC_Quad, SC_Grow, SC_Shrink, SC_All, SC_Paint, SC_UV, SC_Frame };
static void runShelf(App& app, int cmd) {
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
struct ShelfItem { int cmd, icon; const char* label; const char* tip; };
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
static bool shelfActive(int cmd, App& app) {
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
static bool shelfEnabled(int cmd) {
    switch (cmd) {
    case SC_Extrude: case SC_Bridge: case SC_Loop: case SC_Merge: case SC_MergeC: case SC_Fill: case SC_Delete: case SC_Flip: case SC_Relax:
    case SC_All: case SC_Grow: case SC_Shrink: return msOn() && g_ms.mode > 0;
    default: return true;
    }
}
template <size_t N> static void tileGrid(App& app, const ShelfItem (&items)[N], bool labels, float size = 0) {
    TileRow row;
    for (size_t i = 0; i < N; i++) {
        const ShelfItem& it = items[i];
        row.next(tileWidth(labels ? it.label : nullptr, size));
        if (iconTile(it.label, it.icon, labels ? it.label : nullptr, it.tip, shelfActive(it.cmd, app), size, shelfEnabled(it.cmd))) runShelf(app, it.cmd);
    }
}

// ---- Maya-style shelf: a strip of icon buttons under the toolbar (Modeling / Texturing workspaces)
static int g_shelfTab = 0;   // 0 Poly, 1 Create, 2 UV, 3 Paint
static void uvShelfOp(App& app, int op);   // (UV editor below)
static void modelShelf(App& app) {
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

// ---- Modeling Toolkit panel (like Maya's, laid out as icon boxes like Blender's)
static void modelingWindow(App& app) {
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

// ============================================================================
// UV Editor (Maya's UV Editor + UV Toolkit)
// ============================================================================
static float g_uvZoom = 1.0f; static ImVec2 g_uvPan(0, 0);
static int g_uvDrag = 0;   // 1 move, 2 scale, 3 rotate, 4 box, 5 pan, 6 paint
static ImVec2 g_uvDragStart;
static std::vector<std::pair<std::pair<int, int>, std::pair<float, float>>> g_uvOrig;
static int g_uvComp = 0;          // 0 UV, 1 edge, 2 face, 3 shell
static int g_uvTool = 0;          // 0 move, 1 rotate, 2 scale (W E R)
static bool g_uvPaint = false;    // paint mode (else select / move UVs)
static bool g_uvShowTex = true, g_uvUdim = false, g_uvToolkit = true, g_uvDim = false;
static std::set<std::pair<int, int>> g_uvEdgeSel;   // UV edges: (face, corner) = the segment corner -> next corner
struct UVLayoutOpts { float shellPad = 0.01f, tilePad = 0.005f; bool rotate = true, equalDensity = true; int tileU = 0, tileV = 0; };
static UVLayoutOpts g_uvLayout;
static float g_uvTexel = 512.0f; static int g_uvMapSize = 2048;
static int g_uvRelaxIters = 20;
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
    auto addSame = [&](int f, int k) {   // and the other corners sharing that UV point in the same shell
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
static void uvShelfOp(App& app, int op) {
    if (!msOn()) { if (app.selKind == App::SelMesh) msBegin(app, app.selIndex, g_ms.mode); else return; }
    if (!msOn()) return;
    mdl::EditMesh& em = g_ms.em;
    static const char* names[] = { "", "Planar X", "Planar Y", "Planar Z", "Cylindrical", "Spherical", "Automatic", "Unfold", "Layout", "Normalize",
                                   "Rotate 90", "Flip U", "Flip V", "Cut UVs", "Sew UVs", "Texel density", "Orient shells", "Relax UVs", "Rotate -90",
                                   "Align min U", "Align max U", "Align min V", "Align max V", "Straighten U", "Straighten V" };
    if (op <= 0 || op >= (int)(sizeof(names) / sizeof(names[0]))) return;
    const std::set<int> faces = uvOpFaces();
    pushGeoUndo(app, g_ms.mesh, names[op]);
    auto xform = [&](const std::function<void(float&, float&, float, float)>& fn) {   // about the selection's centre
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
    case 6: mdl::automaticUV(em, faces); mdl::layoutUVEx(em, faces, g_uvLayout.shellPad, g_uvLayout.tilePad, g_uvLayout.rotate, g_uvLayout.tileU, g_uvLayout.tileV, !g_uvLayout.equalDensity); break;
    case 7: mdl::relaxUV(em, uvShellFaces(faces), 120); break;
    case 8: mdl::layoutUVEx(em, uvShellFaces(faces), g_uvLayout.shellPad, g_uvLayout.tilePad, g_uvLayout.rotate, g_uvLayout.tileU, g_uvLayout.tileV, !g_uvLayout.equalDensity); break;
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
    case 17: mdl::relaxUV(em, faces, g_uvRelaxIters); break;
    case 19: case 20: case 21: case 22: case 23: case 24: {
        std::set<std::pair<int, int>> sel = uvDragCorners();
        if (sel.empty()) { msg = "Select UVs to align"; break; }
        // (stored V points down: Maya's min V is our max)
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
        if (beginSection("Paint Brush")) { brushPanel(app, true); endSection(); }
    }
    if (beginSection("Create")) {
        TileRow r;
        tile(r, 1, TI_PlanarX, "Planar X", "Planar map from the side (X)"); tile(r, 2, TI_PlanarY, "Planar Y", "Planar map from the top (Y)");
        tile(r, 3, TI_PlanarZ, "Planar Z", "Planar map from the front (Z)"); tile(r, 4, TI_CylMap, "Cylinder", "Cylindrical map");
        tile(r, 5, TI_SphMap, "Sphere", "Spherical map"); tile(r, 6, TI_AutoMap, "Auto", "Automatic: each face from its main side, then laid out");
        endSection();
    }
    if (beginSection("Cut and Sew")) {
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
        endSection();
    }
    if (beginSection("Align and Rotate")) {
        TileRow r;
        tile(r, 10, TI_Rot90, "Rot 90", "Rotate 90 counter-clockwise"); tile(r, 18, TI_Rot90, "Rot -90", "Rotate 90 clockwise");
        tile(r, 11, TI_FlipU, "Flip U", "Flip in U"); tile(r, 12, TI_FlipV, "Flip V", "Flip in V");
        ImGui::TextDisabled("Align");
        const char* al[] = { "Min U", "Max U", "Min V", "Max V", "Avg U", "Avg V" };
        for (int i = 0; i < 6; i++) { if (i % 3) ImGui::SameLine(); if (ImGui::Button(al[i], ImVec2((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (2 - i % 3)) / (3 - i % 3), 0))) uvShelfOp(app, 19 + i); }
        endSection();
    }
    if (beginSection("Arrange and Layout")) {
        TileRow r;
        tile(r, 8, TI_Layout, "Layout", "Pack the shells into the tile with the settings below"); tile(r, 16, TI_Shell, "Orient", "Rotate each shell to its smallest box");
        tile(r, 9, TI_Normalize, "Normalize", "Scale the selection to fill 0-1");
        lSliderFloat("Shell padding", &g_uvLayout.shellPad, 0.0f, 0.1f, "%.3f");
        lSliderFloat("Tile padding", &g_uvLayout.tilePad, 0.0f, 0.1f, "%.3f");
        lCheckbox("Rotate shells", &g_uvLayout.rotate);
        lCheckbox("Equal texel density", &g_uvLayout.equalDensity);
        helpMarker("On: shells are sized by their real (3D) size first, so every part gets the same detail. Off: they keep the size they have.");
        int t[2] = { g_uvLayout.tileU, g_uvLayout.tileV };
        if (lInputInt2("Into tile (U, V)", t)) { g_uvLayout.tileU = std::clamp(t[0], 0, 9); g_uvLayout.tileV = std::clamp(t[1], 0, 9); }
        ImGui::TextDisabled("= UDIM %d", 1001 + g_uvLayout.tileU + 10 * g_uvLayout.tileV);
        endSection();
    }
    if (beginSection("Texel Density")) {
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
        ImGui::SameLine(); ImGui::TextDisabled("(on the selected shells)");
        endSection();
    }
}
static void uvEditorWindow(App& app) {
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
    // ---- toolbar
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
    // ---- body: the canvas, the toolkit on the right
    const float tkW = g_uvToolkit ? std::min(250.0f * dpi, ImGui::GetContentRegionAvail().x * 0.45f) : 0.0f;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::GetContentRegionAvail();
    sz.x = std::max(sz.x - tkW - (tkW > 0 ? ImGui::GetStyle().ItemSpacing.x : 0), 100.0f); sz.y = std::max(sz.y - ImGui::GetTextLineHeightWithSpacing(), 100.0f);
    ImGui::InvisibleButton("##uvcanvas", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float side = std::min(sz.x, sz.y) * 0.9f * g_uvZoom;
    const ImVec2 c0(p0.x + sz.x * 0.5f - side * 0.5f + g_uvPan.x, p0.y + sz.y * 0.5f - side * 0.5f + g_uvPan.y);
    // (UVs are stored with V pointing down, like the texture's rows: the square's top is the texture's top)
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
        // (tile 1001 + tu + 10 tv: stored u in [tu, tu+1], stored v in [-tv, 1-tv])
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
    const ImVec2 mp = io.MousePos;
    // ---- keys
    if (hovered && !io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) { g_uvZoom = 1; g_uvPan = ImVec2(0, 0); }
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) { g_uvTool = 0; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) { g_uvTool = 1; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) { g_uvTool = 2; g_uvPaint = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_P, false)) g_uvPaint = !g_uvPaint;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) g_tp.radius = std::max(0.002f, g_tp.radius / 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) g_tp.radius = std::min(2.0f, g_tp.radius * 1.2f);
    }
    // ---- view
    if (hovered && io.MouseWheel != 0) {
        float u, v; toUV(mp, u, v);
        float nz = std::clamp(g_uvZoom * std::pow(1.15f, io.MouseWheel), 0.05f, 40.0f);
        float nside = std::min(sz.x, sz.y) * 0.9f * nz;
        ImVec2 nc0(mp.x - u * nside, mp.y - v * nside);   // keep the point under the mouse still
        g_uvPan.x += nc0.x - (p0.x + sz.x * 0.5f - nside * 0.5f + g_uvPan.x);
        g_uvPan.y += nc0.y - (p0.y + sz.y * 0.5f - nside * 0.5f + g_uvPan.y);
        g_uvZoom = nz;
    }
    // ---- picking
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
    auto sameUV = [&](int f, int k, std::set<std::pair<int, int>>& out) {   // every corner of that UV point (same point, same UV)
        const auto& c = em.F[f].c[k];
        for (int g = 0; g < nF; g++) for (int j = 0; j < (int)em.F[g].c.size(); j++) { const auto& d = em.F[g].c[j]; if (d.p == c.p && std::fabs(d.uv[0] - c.uv[0]) < 1e-5f && std::fabs(d.uv[1] - c.uv[1]) < 1e-5f) out.insert({ g, j }); }
    };
    auto edgeTwins = [&](int f, int k, std::set<std::pair<int, int>>& out) {   // the UV edge and its twin on the other face of the same shell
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
    // ---- mouse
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
        float du = (mp.x - g_uvDragStart.x) / side, dv = (mp.y - g_uvDragStart.y) / side;   // (V down, like the screen)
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
            const bool snap = ImGui::IsKeyDown(ImGuiKey_X);   // X: snap to the 0.1 grid (moving)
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
