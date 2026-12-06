// Height / Vector displacement on the CPU (see Displace.h).
#include "Displace.h"
#include "Scene.h"
#include "stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

bool dispOn(const Material& m, const Scene& sc) {
    auto has = [&](int t, int bit) { return t >= 0 && t < (int)sc.textures.size() && sc.textures[t].width > 0 && !(m.texOff & (1u << bit)); };
    if (m.displacement == 2) return has(m.texHeight, TexExtraHeight) && m.dispScale != 0.0f;
    if (m.displacement == 3) return has(m.texVector, TexExtraVector) && m.dispScale != 0.0f;
    return false;
}

// 16-bit copies of height / vector maps (8-bit heights step visibly once they are real geometry).
struct Hi16 { int w = 0, h = 0; std::vector<uint16_t> px; };
std::mutex g_hiLock;
std::map<std::string, std::shared_ptr<Hi16>> g_hiCache;
std::shared_ptr<Hi16> hiRes(const TextureData& t) {
    if (t.path.empty() || t.udimCols > 0 || t.path.rfind("mem:", 0) == 0 || t.path.rfind("builtin:", 0) == 0) return nullptr;
    std::lock_guard<std::mutex> lk(g_hiLock);
    auto it = g_hiCache.find(t.path);
    if (it != g_hiCache.end()) return it->second;
    std::shared_ptr<Hi16> r;
    if (stbi_is_16_bit(t.path.c_str())) {
        int w = 0, h = 0, n = 0;
        stbi_us* px = stbi_load_16(t.path.c_str(), &w, &h, &n, 4);
        if (px && w == t.width && h == t.height) {
            r = std::make_shared<Hi16>();
            r->w = w; r->h = h; r->px.assign(px, px + (size_t)w * h * 4);
        }
        if (px) stbi_image_free(px);
    }
    g_hiCache[t.path] = r;
    return r;
}

// One texture as a bilinear, wrapping sampler with values 0..1
struct Sampler {
    const TextureData* t = nullptr;
    std::shared_ptr<Hi16> hi;
    float at(int x, int y, int c) const {
        const int W = t->width, H = t->height;
        x = ((x % W) + W) % W; y = ((y % H) + H) % H;
        const size_t i = ((size_t)y * W + x) * 4 + c;
        return hi ? hi->px[i] * (1.0f / 65535.0f) : t->rgba[i] * (1.0f / 255.0f);
    }
    void sample(float u, float v, float* out) const {
        // UDIM atlas: the tile from the UV, then its place in the atlas
        if (t->udimCols > 0) {
            const float vm = 1.0f - v;
            const int tx = std::clamp((int)std::floor(u), 0, t->udimCols - 1), ty = std::clamp((int)std::floor(vm), 0, t->udimRows - 1);
            const float fu = std::clamp(u - tx, 0.001f, 0.999f), fv = std::clamp(vm - ty, 0.001f, 0.999f);
            u = (tx + fu) / t->udimCols; v = 1.0f - (ty + fv) / t->udimRows;
        }
        const float fx = u * t->width - 0.5f, fy = v * t->height - 0.5f;
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const float ax = fx - x0, ay = fy - y0;
        for (int c = 0; c < 4; c++)
            out[c] = (at(x0, y0, c) * (1 - ax) + at(x0 + 1, y0, c) * ax) * (1 - ay) + (at(x0, y0 + 1, c) * (1 - ax) + at(x0 + 1, y0 + 1, c) * ax) * ay;
    }
};

struct V3 { float x, y, z; };
inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline V3 norm(V3 a) { float l = std::sqrt(dot(a, a)); return l > 1e-20f ? a * (1.0f / l) : V3{ 0, 1, 0 }; }
inline V3 P(const Vertex& v) { return { v.pos[0], v.pos[1], v.pos[2] }; }
inline V3 N(const Vertex& v) { return { v.nrm[0], v.nrm[1], v.nrm[2] }; }

// The material's UV transform (tiling, rotation, offset), as in the shaders
void matUV(const Material& m, float u, float v, float& ou, float& ov) {
    const float pu = u * m.uvScale[0], pv = v * m.uvScale[1];
    const float a = m.uvRotation * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
    ou = pu * c - pv * s + m.uvOffset[0];
    ov = pu * s + pv * c + m.uvOffset[1];
}

// Blend of three projections (Triplanar texture mode), in the mesh's own space
void triplanar(const Sampler& sm, const Material& m, V3 p, V3 n, float* out) {
    const float k = std::max(m.triplanarScale, 1e-4f), e = std::max(m.triplanarSharpness, 1.0f);
    float w[3] = { std::pow(std::fabs(n.x), e), std::pow(std::fabs(n.y), e), std::pow(std::fabs(n.z), e) };
    const float ws = w[0] + w[1] + w[2] + 1e-8f;
    float a[4], b[4], c[4];
    sm.sample(p.z * k, -p.y * k, a); sm.sample(p.x * k, -p.z * k, b); sm.sample(p.x * k, -p.y * k, c);
    for (int i = 0; i < 4; i++) out[i] = (a[i] * w[0] + b[i] * w[1] + c[i] * w[2]) / ws;
}

uint64_t mix(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

} // namespace

uint64_t displacementKey(const Scene& sc, int mi) {
    if (mi < 0 || mi >= (int)sc.meshes.size()) return 0;
    const Mesh& mesh = sc.meshes[mi];
    uint64_t h = 1469598103934665603ull;
    bool any = false;
    for (const MeshPart& part : mesh.parts) {
        if (part.material < 0 || part.material >= (int)sc.materials.size()) continue;
        const Material& m = sc.materials[part.material];
        if (!dispOn(m, sc)) continue;
        any = true;
        const int t = m.displacement == 2 ? m.texHeight : m.texVector;
        const void* tp = sc.textures[t].rgba.data();
        int ints[9] = { part.material, m.displacement, t, m.dispSubdiv, m.dispSmooth, m.dispRecalcNormals, m.vectorSpace, m.heightChannel, m.texMode };
        float fl[10] = { m.dispScale, m.dispMid, m.uvScale[0], m.uvScale[1], m.uvOffset[0], m.uvOffset[1], m.uvRotation, m.triplanarScale, m.triplanarSharpness, (float)((m.texInvert >> TexExtraHeight) & 1) };
        h = mix(h, ints, sizeof(ints)); h = mix(h, fl, sizeof(fl)); h = mix(h, &tp, sizeof(tp));
    }
    if (!any) return 0;
    size_t sizes[2] = { mesh.vertices.size(), mesh.indices.size() };
    h = mix(h, sizes, sizeof(sizes));
    const void* vp = mesh.vertices.data();
    h = mix(h, &vp, sizeof(vp));
    return h | 1;
}

bool buildDisplacedMesh(const Scene& sc, int mi, DisplacedMesh& out) {
    if (mi < 0 || mi >= (int)sc.meshes.size()) return false;
    const Mesh& mesh = sc.meshes[mi];
    const std::vector<Vertex>& V = mesh.vertices;
    const std::vector<uint32_t>& I = mesh.indices;
    const size_t triCount = I.size() / 3;
    if (V.empty() || triCount == 0) return false;

    // Subdivision per triangle: displaced parts use their material's level, the rest stay as they are
    std::vector<int> triN(triCount, 1), triMat(triCount, -1);
    bool any = false;
    size_t outTris = 0;
    for (const MeshPart& part : mesh.parts) {
        const bool on = part.material >= 0 && part.material < (int)sc.materials.size() && dispOn(sc.materials[part.material], sc);
        const int n = on ? std::clamp(sc.materials[part.material].dispSubdiv, 1, 32) : 1;
        for (uint32_t t = part.indexStart / 3; t < (part.indexStart + part.indexCount) / 3 && t < triCount; t++) {
            triN[t] = n; triMat[t] = on ? part.material : -1;
        }
        any |= on;
    }
    if (!any) return false;
    for (size_t t = 0; t < triCount; t++) outTris += (size_t)triN[t] * triN[t];
    // too many triangles: lower every level in step until it fits
    while (outTris > kMaxDisplacedTriangles) {
        bool lowered = false;
        outTris = 0;
        for (size_t t = 0; t < triCount; t++) {
            if (triN[t] > 1) { triN[t] = std::max(1, (int)std::floor(triN[t] * 0.8f)); lowered = true; }
            outTris += (size_t)triN[t] * triN[t];
        }
        if (!lowered) break;
    }

    // Where vertices are (split vertices at UV seams and material borders share one place id)
    auto q = [](float x) { return (uint64_t)(int64_t)std::llround(x * 1e5f) & 0x1FFFFF; };
    auto posKey = [&](const float* p) { return (q(p[0]) << 42) | (q(p[1]) << 21) | q(p[2]); };
    std::vector<uint32_t> pid(V.size());
    {
        std::unordered_map<uint64_t, uint32_t> ids;
        ids.reserve(V.size());
        for (size_t v = 0; v < V.size(); v++) pid[v] = ids.emplace(posKey(V[v].pos), (uint32_t)ids.size()).first->second;
    }
    // Edges between triangles of different levels (also across a material border) stay straight and
    // undisplaced, so there are no cracks where a fine side meets a coarse one
    auto ekey = [](uint32_t a, uint32_t b) { if (a > b) std::swap(a, b); return ((uint64_t)a << 32) | b; };
    std::unordered_map<uint64_t, int> edgeN;   // level of the edge, or -1 if two levels meet there
    edgeN.reserve(triCount * 2);
    for (size_t t = 0; t < triCount; t++)
        for (int e = 0; e < 3; e++) {
            const uint64_t k = ekey(pid[I[t * 3 + e]], pid[I[t * 3 + (e + 1) % 3]]);
            auto it = edgeN.find(k);
            if (it == edgeN.end()) edgeN[k] = triN[t];
            else if (it->second != triN[t]) it->second = -1;
        }
    std::vector<char> lockedP(V.size(), 0);   // by place id
    for (size_t t = 0; t < triCount; t++)
        for (int e = 0; e < 3; e++) {
            const uint32_t a = pid[I[t * 3 + e]], b = pid[I[t * 3 + (e + 1) % 3]];
            if (edgeN[ekey(a, b)] < 0) lockedP[a] = lockedP[b] = 1;
        }
    std::vector<char> lockedV(V.size(), 0);
    for (size_t v = 0; v < V.size(); v++) lockedV[v] = lockedP[pid[v]];

    out.vertices.clear(); out.indices.clear();
    out.vertices.reserve(V.size() + outTris);
    out.indices.reserve(outTris * 3);
    std::vector<char> locked;                 // per new vertex: stays where it is
    std::vector<int> owner;                   // per new vertex: material that displaces it (-1: none)
    std::vector<int32_t> cornerNew(V.size(), -1);
    struct EdgeRun { uint64_t e; int n; bool operator==(const EdgeRun& o) const { return e == o.e && n == o.n; } };
    struct EdgeRunHash { size_t operator()(const EdgeRun& k) const { return (size_t)(k.e * 0x9E3779B97F4A7C15ull) ^ (size_t)k.n; } };
    std::unordered_map<EdgeRun, uint32_t, EdgeRunHash> edgePts;   // first new vertex of the run along an edge
    edgePts.reserve(outTris);

    auto blendBones = [](const Vertex* src[3], const float* w, Vertex& o) {
        float acc[12]; uint16_t bone[12]; int n = 0;
        for (int i = 0; i < 3; i++) {
            if (w[i] <= 0) continue;
            for (int k = 0; k < 4; k++) {
                const float bw = src[i]->weights[k] * w[i];
                if (bw <= 0) continue;
                int j = 0;
                while (j < n && bone[j] != src[i]->bones[k]) j++;
                if (j == n) { bone[n] = src[i]->bones[k]; acc[n] = 0; n++; }
                acc[j] += bw;
            }
        }
        for (int k = 0; k < 4; k++) { o.bones[k] = 0; o.weights[k] = 0; }
        float sum = 0;
        for (int k = 0; k < 4 && n > 0; k++) {
            int best = 0;
            for (int j = 1; j < n; j++) if (acc[j] > acc[best]) best = j;
            if (acc[best] <= 0) break;
            o.bones[k] = bone[best]; o.weights[k] = acc[best]; sum += acc[best];
            acc[best] = -1;
        }
        if (sum > 0) for (int k = 0; k < 4; k++) o.weights[k] /= sum;
        else { o.bones[0] = src[0]->bones[0]; o.weights[0] = 1; }
    };
    // a point of triangle (a, b, c) at barycentric weights w (Phong tessellation when the material asks for it)
    auto makePoint = [&](const Vertex& a, const Vertex& b, const Vertex& c, const float* w, bool smooth) {
        const Vertex* src[3] = { &a, &b, &c };
        Vertex o;
        std::memset(&o, 0, sizeof(o));
        V3 p = P(a) * w[0] + P(b) * w[1] + P(c) * w[2];
        if (smooth) {
            V3 q = { 0, 0, 0 };
            for (int i = 0; i < 3; i++) {
                const V3 pi = P(*src[i]), ni = N(*src[i]);
                q = q + (p - ni * dot(p - pi, ni)) * w[i];
            }
            p = p * 0.25f + q * 0.75f;
        }
        o.pos[0] = p.x; o.pos[1] = p.y; o.pos[2] = p.z;
        V3 n = norm(N(a) * w[0] + N(b) * w[1] + N(c) * w[2]);
        o.nrm[0] = n.x; o.nrm[1] = n.y; o.nrm[2] = n.z;
        for (int k = 0; k < 2; k++) o.uv[k] = a.uv[k] * w[0] + b.uv[k] * w[1] + c.uv[k] * w[2];
        V3 t = { a.tan[0] * w[0] + b.tan[0] * w[1] + c.tan[0] * w[2], a.tan[1] * w[0] + b.tan[1] * w[1] + c.tan[1] * w[2], a.tan[2] * w[0] + b.tan[2] * w[1] + c.tan[2] * w[2] };
        t = norm(t);
        o.tan[0] = t.x; o.tan[1] = t.y; o.tan[2] = t.z; o.tan[3] = a.tan[3] != 0 ? a.tan[3] : 1.0f;
        blendBones(src, w, o);
        return o;
    };

    out.partStart.assign(mesh.parts.size(), 0);
    out.partCount.assign(mesh.parts.size(), 0);
    std::vector<uint32_t> grid;
    for (size_t pi = 0; pi < mesh.parts.size(); pi++) {
        const MeshPart& part = mesh.parts[pi];
        out.partStart[pi] = (uint32_t)out.indices.size();
        const Material* mat = (part.material >= 0 && part.material < (int)sc.materials.size()) ? &sc.materials[part.material] : nullptr;
        for (uint32_t t = part.indexStart / 3; t < (part.indexStart + part.indexCount) / 3 && t < triCount; t++) {
            const uint32_t ia = I[t * 3], ib = I[t * 3 + 1], ic = I[t * 3 + 2];
            if (ia >= V.size() || ib >= V.size() || ic >= V.size()) continue;
            const int n = triN[t];
            const bool smooth = triMat[t] >= 0 && mat && mat->dispSmooth;
            const uint32_t cid[3] = { ia, ib, ic };
            // grid points p(i, j), i + j <= n: weights (n - i - j, i, j) / n of a, b, c
            grid.assign((size_t)(n + 1) * (n + 2) / 2, 0);
            auto gi = [n](int i, int j) { return (size_t)i * (n + 1) - (size_t)i * (i - 1) / 2 + j; };
            for (int i = 0; i <= n; i++)
                for (int j = 0; j <= n - i; j++) {
                    const int k0 = n - i - j;
                    uint32_t idx;
                    // corners: shared with the neighbours
                    int corner = (i == 0 && j == 0) ? 0 : (i == n) ? 1 : (j == n) ? 2 : -1;
                    if (corner >= 0) {
                        const uint32_t ov = cid[corner];
                        if (cornerNew[ov] < 0) {
                            cornerNew[ov] = (int32_t)out.vertices.size();
                            out.vertices.push_back(V[ov]);
                            locked.push_back(lockedV[ov]); owner.push_back(triMat[t]);
                        } else if (triMat[t] >= 0 && owner[cornerNew[ov]] < 0) owner[cornerNew[ov]] = triMat[t];
                        idx = (uint32_t)cornerNew[ov];
                    } else {
                        // on an edge: shared with the triangle on the other side (same vertices, same level)
                        int ea = -1, eb = -1, step = 0;
                        if (k0 == 0) { ea = 1; eb = 2; step = j; }       // b..c
                        else if (i == 0) { ea = 0; eb = 2; step = j; }   // a..c
                        else if (j == 0) { ea = 0; eb = 1; step = i; }   // a..b
                        if (ea >= 0) {
                            uint32_t va = cid[ea], vb = cid[eb];
                            int s = step;
                            if (va > vb) { std::swap(va, vb); s = n - step; }
                            const EdgeRun key{ ekey(va, vb), n };
                            auto it = edgePts.find(key);
                            if (it == edgePts.end()) {
                                // the whole run of points along this edge, from va to vb
                                const bool lockedEdge = edgeN[ekey(pid[va], pid[vb])] < 0;
                                const uint32_t base = (uint32_t)out.vertices.size();
                                for (int k = 1; k < n; k++) {
                                    const float w[3] = { 1.0f - (float)k / n, (float)k / n, 0.0f };
                                    out.vertices.push_back(makePoint(V[va], V[vb], V[va], w, smooth && !lockedEdge));
                                    locked.push_back(lockedEdge); owner.push_back(triMat[t]);
                                }
                                it = edgePts.emplace(key, base).first;
                            }
                            idx = it->second + (uint32_t)(s - 1);
                        } else {
                            const float w[3] = { (float)k0 / n, (float)i / n, (float)j / n };
                            idx = (uint32_t)out.vertices.size();
                            out.vertices.push_back(makePoint(V[ia], V[ib], V[ic], w, smooth));
                            locked.push_back(0); owner.push_back(triMat[t]);
                        }
                    }
                    grid[gi(i, j)] = idx;
                }
            for (int i = 0; i < n; i++)
                for (int j = 0; j < n - i; j++) {
                    out.indices.push_back(grid[gi(i, j)]); out.indices.push_back(grid[gi(i + 1, j)]); out.indices.push_back(grid[gi(i, j + 1)]);
                    if (j + 1 < n - i) { out.indices.push_back(grid[gi(i + 1, j)]); out.indices.push_back(grid[gi(i + 1, j + 1)]); out.indices.push_back(grid[gi(i, j + 1)]); }
                }
        }
        out.partCount[pi] = (uint32_t)out.indices.size() - out.partStart[pi];
    }

    // Displace: each vertex by its material's map
    std::vector<V3> offset(out.vertices.size(), V3{ 0, 0, 0 });
    std::map<int, Sampler> samplers;
    for (size_t v = 0; v < out.vertices.size(); v++) {
        if (owner[v] < 0 || locked[v]) continue;
        const Material& m = sc.materials[owner[v]];
        const int tex = m.displacement == 2 ? m.texHeight : m.texVector;
        auto sit = samplers.find(tex);
        if (sit == samplers.end()) { Sampler s; s.t = &sc.textures[tex]; s.hi = hiRes(sc.textures[tex]); sit = samplers.emplace(tex, s).first; }
        const Vertex& vx = out.vertices[v];
        float px[4];
        if (m.texMode == 2) triplanar(sit->second, m, P(vx), N(vx), px);
        else { float u, w; matUV(m, vx.uv[0], vx.uv[1], u, w); sit->second.sample(u, w, px); }
        const float scale = m.dispScale * 0.01f;   // cm -> meters (imported geometry is in meters)
        const V3 n = N(vx);
        if (m.displacement == 2) {
            float h = px[std::clamp((int)m.heightChannel, 0, 3)];
            if ((m.texInvert >> TexExtraHeight) & 1) h = 1.0f - h;
            offset[v] = n * ((h - m.dispMid) * scale);
        } else {
            const V3 d = { px[0] * 2 - 1, px[1] * 2 - 1, px[2] * 2 - 1 };
            if (m.vectorSpace == 1) offset[v] = d * scale;
            else {
                const V3 t = norm(V3{ vx.tan[0], vx.tan[1], vx.tan[2] });
                const V3 b = cross(n, t) * (vx.tan[3] < 0 ? -1.0f : 1.0f);
                offset[v] = (t * d.x + b * d.y + n * d.z) * scale;
            }
        }
    }
    // Vertices split at UV seams / hard edges sit at the same place: give them the same (averaged) offset
    {
        std::unordered_map<uint64_t, std::vector<uint32_t>> at;
        at.reserve(out.vertices.size());
        for (uint32_t v = 0; v < out.vertices.size(); v++) at[posKey(out.vertices[v].pos)].push_back(v);
        for (auto& kv : at) {
            if (kv.second.size() < 2) continue;
            V3 sum = { 0, 0, 0 };
            bool anyLocked = false;
            for (uint32_t v : kv.second) { sum = sum + offset[v]; anyLocked |= locked[v] != 0; }
            const V3 avg = anyLocked ? V3{ 0, 0, 0 } : sum * (1.0f / kv.second.size());
            for (uint32_t v : kv.second) offset[v] = avg;
        }
    }
    for (size_t v = 0; v < out.vertices.size(); v++) {
        Vertex& vx = out.vertices[v];
        vx.pos[0] += offset[v].x; vx.pos[1] += offset[v].y; vx.pos[2] += offset[v].z;
    }

    // Shade with the displaced shape (optional, per material): new smooth normals, welded across seams
    bool recalc = false;
    for (const MeshPart& part : mesh.parts)
        if (part.material >= 0 && part.material < (int)sc.materials.size() && dispOn(sc.materials[part.material], sc) && sc.materials[part.material].dispRecalcNormals) recalc = true;
    if (recalc) {
        std::vector<char> redo(out.vertices.size(), 0);
        for (size_t v = 0; v < out.vertices.size(); v++)
            if (owner[v] >= 0 && sc.materials[owner[v]].dispRecalcNormals) redo[v] = 1;
        std::vector<V3> acc(out.vertices.size(), V3{ 0, 0, 0 });
        for (size_t t = 0; t + 2 < out.indices.size(); t += 3) {
            const uint32_t a = out.indices[t], b = out.indices[t + 1], c = out.indices[t + 2];
            const V3 fn = cross(P(out.vertices[b]) - P(out.vertices[a]), P(out.vertices[c]) - P(out.vertices[a]));
            acc[a] = acc[a] + fn; acc[b] = acc[b] + fn; acc[c] = acc[c] + fn;
        }
        // weld: vertices at one place with similar original normals share the new one (UV seams stay smooth, hard edges stay hard)
        std::unordered_map<uint64_t, std::vector<uint32_t>> at;
        for (uint32_t v = 0; v < out.vertices.size(); v++) at[posKey(out.vertices[v].pos)].push_back(v);
        std::vector<V3> welded = acc;
        for (auto& kv : at) {
            if (kv.second.size() < 2) continue;
            for (uint32_t v : kv.second) {
                V3 s = { 0, 0, 0 };
                for (uint32_t u : kv.second) if (dot(N(out.vertices[u]), N(out.vertices[v])) > 0.7f) s = s + acc[u];
                welded[v] = s;
            }
        }
        for (size_t v = 0; v < out.vertices.size(); v++) {
            if (!redo[v]) continue;
            const V3 n = norm(welded[v]);
            Vertex& vx = out.vertices[v];
            vx.nrm[0] = n.x; vx.nrm[1] = n.y; vx.nrm[2] = n.z;
            // keep the tangent at right angles to the new normal
            V3 t = { vx.tan[0], vx.tan[1], vx.tan[2] };
            t = norm(t - n * dot(t, n));
            vx.tan[0] = t.x; vx.tan[1] = t.y; vx.tan[2] = t.z;
        }
    }
    return true;
}
