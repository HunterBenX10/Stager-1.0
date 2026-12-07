// Polygon modeling session: component selection, tools and texture painting.
#include "StagerApp.h"

bool msOn() { return g_ms.mesh >= 0; }

float modelHardAngle(int mi) { return g_ms.mesh == mi ? g_ms.em.hardAngle : 60.0f; }

bool modelingActive() { return (g_ms.mesh >= 0 && g_ms.mode > 0) || g_ms.tool >= 2; }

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

void msWorld(App& app, std::vector<Vec3>& P, std::vector<Mat4>* outS) {
    std::vector<Mat4> S;
    msPointMatrices(app, S);
    P.resize(g_ms.em.P.size());
    for (size_t p = 0; p < P.size(); p++) P[p] = S[p].transformPoint(g_ms.em.P[p]);
    if (outS) outS->swap(S);
}

static void msClearSel() { g_ms.selP.clear(); g_ms.selE.clear(); g_ms.selF.clear(); g_ms.uvSel.clear(); }

void msApply(App& app, bool full) {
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
bool msBegin(App& app, int mi, int mode) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return false;
    Mesh& m = app.scene.meshes[mi];
    if (m.deleted) return false;
    if (g_ms.mesh != mi) {
        if (m.subdivLevel > 0 || !m.baseVertices.empty()) {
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
    if (mode != g_ms.mode) {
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

void msEnd() { g_ms.mode = 0; g_ms.tool = 0; g_ms.mesh = -1; g_ms.em = mdl::EditMesh(); msClearSel(); g_ms.dragging = false; g_ms.dots.clear(); g_ms.live = -1; }

void setModelMode(App& app, int mode) {
    if (mode == 0) { g_ms.mode = 0; if (g_ms.tool == 1) g_ms.tool = 0; return; }
    // the mesh you have selected (an older session on another mesh doesn't win)
    int mi = (app.selKind == App::SelMesh && app.selIndex >= 0) ? app.selIndex : g_ms.mesh;
    if (mi < 0) { showToast(app, "Select a mesh first"); return; }
    if (g_ms.tool >= 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }
    msBegin(app, mi, mode);
    showToast(app, std::string(mode == 1 ? "Vertex" : mode == 2 ? "Edge" : "Face") + " mode: click / drag on them to move (or W / E / R gizmo); Shift adds");
}

// Undo of a geometry step came back: the session reads the mesh again
void geometryRestored(App& app, int mi) {
    app.renderer.uploadMesh(app.scene, mi);
    app.renderer.uploadSmearMask(app.scene, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    app.timeJumped = true;
    if (g_ms.mesh == mi) { g_ms.em = mdl::fromMesh(app.scene.meshes[mi]); msClearSel(); }
}

// Every point the current selection moves (vertex / edge / face)
std::set<int> msSelPoints() {
    if (g_ms.mode == 1) return g_ms.selP;
    if (g_ms.mode == 2) return mdl::pointsOfEdges(g_ms.selE);
    if (g_ms.mode == 3) return mdl::pointsOfFaces(g_ms.em, g_ms.selF);
    return {};
}

std::set<int> msSelFacesOrAll() {
    std::set<int> f = g_ms.mode == 3 ? g_ms.selF : std::set<int>();
    if (f.empty() && g_ms.mode == 1 && !g_ms.selP.empty())
        for (int i = 0; i < (int)g_ms.em.F.size(); i++) { bool all = true; for (const mdl::Corner& c : g_ms.em.F[i].c) all &= g_ms.selP.count(c.p) > 0; if (all) f.insert(i); }
    if (f.empty()) for (int i = 0; i < (int)g_ms.em.F.size(); i++) f.insert(i);
    return f;
}

static float msFalloff(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    switch (g_ms.falloff) { case 1: return x; case 2: return x * x * x; default: return x * x * (3 - 2 * x); }
}

// operations (each one undoable)
void msOp(App& app, const char* label, const std::function<bool()>& fn) {
    if (!msOn()) return;
    pushGeoUndo(app, g_ms.mesh, label);
    if (fn()) { msApply(app); showToast(app, label); }
    else { app.undoStack.pop_back(); }
}

void msExtrude(App& app) {
    if (g_ms.mode == 3 && !g_ms.selF.empty()) {
        msOp(app, "Extrude", [&] { auto caps = mdl::extrudeFaces(g_ms.em, g_ms.selF, g_ms.extrudeOffset, g_ms.keepTogether); g_ms.selF = std::set<int>(caps.begin(), caps.end()); return true; });
        app.gizmoOp = 0;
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

void msBridge(App& app) {
    if (g_ms.mode == 3 && g_ms.selF.size() == 2) { msOp(app, "Bridge", [&] { int n = mdl::bridgeFaces(g_ms.em, g_ms.selF, g_ms.bridgeDivisions); g_ms.selF.clear(); return n > 0; }); return; }
    if (g_ms.mode == 2 && !g_ms.selE.empty()) {
        bool ok = false;
        msOp(app, "Bridge", [&] { ok = mdl::bridge(g_ms.em, g_ms.selE, g_ms.bridgeDivisions) > 0; if (ok) g_ms.selE.clear(); return ok; });
        if (!ok) showToast(app, "Bridge needs two open border edge runs with the same number of edges");
        return;
    }
    showToast(app, "Bridge: select two border edge loops, or two faces");
}

void msDelete(App& app) {
    if (g_ms.mode == 1 && !g_ms.selP.empty()) msOp(app, "Delete vertices", [&] { mdl::deletePoints(g_ms.em, g_ms.selP); msClearSel(); return true; });
    else if (g_ms.mode == 2 && !g_ms.selE.empty()) msOp(app, "Delete edges", [&] { mdl::dissolveEdges(g_ms.em, g_ms.selE); msClearSel(); return true; });
    else if (g_ms.mode == 3 && !g_ms.selF.empty()) msOp(app, "Delete faces", [&] { mdl::deleteFaces(g_ms.em, g_ms.selF); msClearSel(); return true; });
}

void msMerge(App& app, bool center) {
    std::set<int> pts = msSelPoints();
    if (pts.size() < 2) { showToast(app, "Merge: select 2 or more vertices"); return; }
    if (center) msOp(app, "Merge to center", [&] { mdl::mergePoints(g_ms.em, pts); msClearSel(); return true; });
    else {
        int n = 0;
        msOp(app, "Merge", [&] { n = mdl::mergeByDistance(g_ms.em, pts, g_ms.mergeDistance); msClearSel(); return n > 0; });
        if (!n) showToast(app, "Nothing closer than the merge distance");
    }
}

void msSelectAll() {
    msClearSel();
    if (g_ms.mode == 1) for (int p = 0; p < (int)g_ms.em.P.size(); p++) g_ms.selP.insert(p);
    if (g_ms.mode == 2) for (uint64_t e : mdl::allEdges(g_ms.em)) g_ms.selE.insert(e);
    if (g_ms.mode == 3) for (int f = 0; f < (int)g_ms.em.F.size(); f++) g_ms.selF.insert(f);
}

void msGrow(bool grow) {
    std::set<int> pts = msSelPoints();
    if (grow) pts = mdl::growPoints(g_ms.em, pts);
    else {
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

// texture painting: the texture a material is painted into (made on first use)
int paintTextureFor(App& app, int mat) {
    Scene& sc = app.scene;
    if (mat < 0 || mat >= (int)sc.materials.size()) return -1;
    Material& m = sc.materials[mat];
    if (m.texture >= 0 && m.texture < (int)sc.textures.size() && sc.textures[m.texture].name.rfind("painted", 0) == 0 && m.useTexture) return m.texture;
    TextureData t;
    t.name = "painted " + m.name;
    t.srgb = true;
    const TextureData* src = (m.useTexture && m.texture >= 0 && m.texture < (int)sc.textures.size()) ? &sc.textures[m.texture] : nullptr;
    if (src && src->width > 0 && src->width <= 4096 && src->height <= 4096) { t.width = src->width; t.height = src->height; t.rgba = src->rgba; }
    else {
        t.width = t.height = g_tp.size;
        t.rgba.resize((size_t)t.width * t.height * 4);
        auto toS = [](float c) { return (uint8_t)std::lround(std::pow(std::clamp(c, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f); };
        for (size_t i = 0; i < t.rgba.size(); i += 4) { t.rgba[i] = toS(m.baseColor[0]); t.rgba[i + 1] = toS(m.baseColor[1]); t.rgba[i + 2] = toS(m.baseColor[2]); t.rgba[i + 3] = 255; }
        // the base colour now comes from the texture: white tint
    }
    // saved as a PNG next to Stager (rewritten after each stroke); the scene loads it by path
    std::string dir = userDataDirectory() + "paint";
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

void pushTexUndo(App& app, int tex) {
    app.geoDirty = true;
    if (!g_tp.base.count(tex)) g_tp.base[tex] = app.scene.textures[tex].rgba;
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
            const float sx = (x / w * 0.5f + 0.5f) * g_tp.vpW, sy = (0.5f - y / w * 0.5f) * g_tp.vpH;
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
            if (g_tp.brush == 3) {
                Vec3 n = cross(b - a, c - a);
                Vec3 toCam = g_tp.camOrtho ? g_tp.camFwd * -1.0f : g_tp.camPos - a;
                if (dot(n, toCam) <= 0) continue;
            }
            const float d = (ub[0] - ua[0]) * (uc[1] - ua[1]) - (uc[0] - ua[0]) * (ub[1] - ua[1]);
            if (std::fabs(d) < 1e-12f) continue;
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    const float u = (x + 0.5f) / W, v = (y + 0.5f) / H;
                    float w1 = ((u - ua[0]) * (uc[1] - ua[1]) - (uc[0] - ua[0]) * (v - ua[1])) / d;
                    float w2 = ((ub[0] - ua[0]) * (v - ua[1]) - (u - ua[0]) * (ub[1] - ua[1])) / d;
                    float w0 = 1 - w1 - w2;
                    const float pad = -1.5f / std::max(1.0f, std::sqrt(std::fabs(d)) * W);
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
void paintDabUV(App& app, int tex, float u, float v, float radius) {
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
    if (g_tp.brush == 3) g_tp.brush = 0;
    applyDab(T, tex, cover, false);
    g_tp.brush = keep;
}

void paintStrokeEnd(App& app) {
    if (!g_tp.stroke) return;
    g_tp.stroke = false;
    if (g_tp.texture >= 0 && g_tp.texture < (int)app.scene.textures.size()) {
        const TextureData& T = app.scene.textures[g_tp.texture];
        if (!T.path.empty()) stbi_write_png(T.path.c_str(), T.width, T.height, 4, T.rgba.data(), T.width * 4);
        app.renderer.invalidateRayTracing();
    }
}

// Quad Draw: a ray onto the live surface (world)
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
    out = o + d * best + n * 0.002f;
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

// the viewport part: overlay, picking, gizmo, tools. Returns true if it used the mouse.
bool modelViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    // the session follows the selection (another mesh clicked in object mode)
    if (msOn() && (g_ms.mesh >= (int)app.scene.meshes.size() || app.scene.meshes[g_ms.mesh].deleted)) msEnd();
    if (msOn() && g_ms.mode > 0 && g_ms.tool < 2 && app.selKind == App::SelMesh && app.selIndex != g_ms.mesh) msBegin(app, app.selIndex, g_ms.mode);
    if (g_ms.tool == 3) {
        if (g_tp.brush == 3 && g_tp.stencilSRV) {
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
            if (brushResizeDrag(g_tp.radius, 0.002f, 2.0f)) used = true;
            else if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (g_tp.stroke || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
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
    if (g_ms.tool == 2) {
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
            if (io.KeyShift && cands.size() >= 3) {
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
            } else if (io.KeyCtrl) {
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
    const bool xray = app.settings.wireframe != 0;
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
    // draw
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
            if (!softW.empty() && softW[i] > 0) {
                float w = softW[i];
                c = ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.25f + 0.65f * (1 - w), 0.1f * (1 - w), 1));
                s = 3.0f * dpi;
            } else if (g_ms.mode != 1) continue;
            if (g_ms.mode == 1 && g_ms.selP.count((int)i) && softW.empty()) c = selC;
            dl->AddRectFilled(ImVec2(sp[i].x - s, sp[i].y - s), ImVec2(sp[i].x + s, sp[i].y + s), c);
        }
    }
    if (g_ms.mode == 3)
        for (size_t f = 0; f < em.F.size(); f++) {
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
    // hover target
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
    // insert edge loop tool: hover an edge, click to add the loop there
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
    // gizmo on the selection
    bool gizmoUsed = false;
    if (!selPts.empty() && app.gizmoOp != 3 && g_ms.tool == 0) {
        Vec3 c(0, 0, 0);
        for (int p : selPts) c += wp[p];
        c = c * (1.0f / selPts.size());
        Mat4 frame = translation(c);
        if (g_ms.axis == 1) {
            Mat4 r = S.empty() ? Mat4::identity() : S[*selPts.begin()];
            for (int k = 0; k < 3; k++) { Vec3 col(r.m[0][k], r.m[1][k], r.m[2][k]); col = normalize(col); r.m[0][k] = col.x; r.m[1][k] = col.y; r.m[2][k] = col.z; }
            r.m[0][3] = c.x; r.m[1][3] = c.y; r.m[2][3] = c.z;
            frame = r;
        } else if (g_ms.axis == 2) {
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
        if (using_ && !g_ms.dragging) {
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
    // tweak: press on a vertex / edge / face and drag it straight away (Blender's tweak, Maya's drag)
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
            std::vector<float> sw;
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
                float wpp;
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
    // click / box select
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
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) for (uint64_t k : mdl::edgeLoop(g_ms.em, mdl::ekA(e), mdl::ekB(e))) g_ms.selE.insert(k);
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

// right-click: modes and tools (Maya's marking menu, as a list)
void modelingMenuItems(App& app) {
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

// hotkeys while the viewport has the mouse (called from the main key handling)
bool modelingKeys(App& app) {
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
