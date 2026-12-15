// RayTrace.cpp - the "Ray traced" render style: a progressive GPU path tracer on DirectX 11.
// Each time the pose changes, the CPU skins every visible mesh (the same palette the raster
// pass uses), builds a BVH (bounding volume hierarchy, binned SAH) or just refits it while the
// triangle count stays the same, and uploads it. A compute shader then traces one sample per
// pixel per call and adds it to a float accumulation texture, so a still image keeps getting
// cleaner. Anything that changes the picture (camera, look, materials, pose) restarts it.
#include "Renderer.h"
#include "Denoise.h"
#include "ShaderCache.h"
#include <atomic>
#include <windows.h>
#include <dxgi.h>
#include <cstring>
#include "Shaders.h"
#include "Bvh.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <numeric>

#include "Displace.h"

template <typename T> static void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

namespace {
struct RtCB {
    Mat4 invViewProj;
    Vec4 camPos, rt, keyDir, keyCol, fillDir, fillCol, rimDir, rimCol, sky, groundCol, bgTop, bgBottom;
    Vec4 floor, floorColor, floorFog, floorCenter, opts, clay, env, env2;
    Vec4 lightPos[8], lightDir[8], lightCol[8], lightPar[8];
    Mat4 viewProj;   // screen-space maps (Texture: Screen)
    float lens[4];   // depth of field: aperture radius (m, 0 = pinhole), focus distance (m), blades, blade rotation (rad)
    float camRight[4], camUp[4], camFwd[4];
};
struct RtTri { float v0[3]; uint32_t mat; float e1[3]; uint32_t pad0; float e2[3]; float pad1; };
struct RtAttr { float n0[3], n1[3], n2[3]; float uv0[2], uv1[2], uv2[2]; float tan[4]; float pad; float rp0[3], rp1[3], rp2[3]; float pad2[3]; };   // rp: rest-pose corners (triplanar)
struct RtMat {
    float base[4]; float params[4]; float emissive[4]; float sss[4];
    int32_t texA[4]; int32_t texB[4]; float extra[4]; uint32_t flags[4]; float hair[4];
    float sh0[4], sh1[4], sh2[4], shineCol[4], rootCol[4], tipCol[4], fresCol[4];
    float sheen[4], film[4];
    float trans[4], trans2[4];
    float glass[4], glassCol[4];
    float tp[4];          // triplanar: on, repeats per meter, sharpness, space (0 object, 1 world)
    float udim[4];        // UDIM atlas columns, rows
    uint32_t flags2[4];   // x: UDIM maps (bit = slot), y: 1 anisotropic 2 glint 4 fluorescent 8 direction map 16 swap, z: direction map slice
    float aniso[4];       // anisotropy, direction (radians)
    float glint[4];       // intensity, density, cells per UV unit, facet tilt
    float specWF[4];      // Specular mode: F0 rgb, on
    float fres90[4];      // F90 rgb (Fresnel)
    int32_t det[4];       // detail normal: slice, mask slice, mask channel, flip Y
    float detP[4];        // detail tiling u, v, strength
};
static_assert(sizeof(RtNode) == 32 && sizeof(RtTri) == 48 && sizeof(RtAttr) == 128 && sizeof(RtMat) == 496, "GPU layouts");

uint64_t fnv(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    // hash 8 bytes at a time for speed, then the tail
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t v; std::memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; }
    for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

float srgbToLinear(float c) { return std::pow(std::max(c, 0.0f), 2.2f); }

}

// The path tracer is a big shader: compiling it took seconds and froze the app the first time ray tracing
// came on. It now compiles on a worker thread at startup (or loads from the shader cache).
namespace {
struct RtCompileJob {
    std::atomic<int> state{ 0 };   // 0 not started, 1 compiling, 2 done
    std::vector<char> bytes;
    std::string error;
};
RtCompileJob g_rtCompile;
DWORD WINAPI rtCompileWorker(LPVOID) {
    std::vector<char> bytes;
    std::string err;
    shadercache::compile(kPathTraceSource, "CSTrace", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL1, bytes, err);
    g_rtCompile.bytes.swap(bytes);
    g_rtCompile.error = err;
    g_rtCompile.state.store(2);
    return 0;
}
}

void Renderer::startRtCompile() {
    int expect = 0;
    if (!g_rtCompile.state.compare_exchange_strong(expect, 1)) return;
    HANDLE t = CreateThread(nullptr, 0, rtCompileWorker, nullptr, 0, nullptr);
    // low priority: it runs while you work (from launch), and mustn't take the CPU from the viewport
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_LOWEST); CloseHandle(t); }
    else rtCompileWorker(nullptr);
}

bool Renderer::rtPreparing() const { return !m_rtTried && g_rtCompile.state.load() != 2; }

void Renderer::rtWaitReady() {
    startRtCompile();
    while (g_rtCompile.state.load() != 2) Sleep(5);
}

bool Renderer::initRayTracing() {
    if (m_rtTried) return m_rtOk;
    startRtCompile();
    if (g_rtCompile.state.load() != 2) return false;   // still compiling: try again next frame
    m_rtTried = true;
    if (g_rtCompile.bytes.empty()) {
        m_rtError = "The ray tracer failed to compile:\n" + g_rtCompile.error;
        return false;
    }
    if (FAILED(m_device->CreateComputeShader(g_rtCompile.bytes.data(), g_rtCompile.bytes.size(), nullptr, &m_csTrace))) {
        m_rtError = "This GPU can't run the ray tracer (needs DirectX 11 compute shaders).";
        return false;
    }
    std::vector<char>().swap(g_rtCompile.bytes);
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = (UINT)((sizeof(RtCB) + 15) & ~15u);
    m_device->CreateBuffer(&bd, nullptr, &m_rtCB);
    m_rtOk = m_rtCB != nullptr;
    return m_rtOk;
}

void Renderer::ensureSBuf(SBuf& b, size_t count, size_t stride) {
    count = std::max<size_t>(count, 1);
    if (b.buf && b.capacity >= count) return;
    safeRelease(b.srv); safeRelease(b.buf);
    b.capacity = count + count / 2 + 16;
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = (UINT)stride;
    bd.ByteWidth = (UINT)(b.capacity * stride);
    if (FAILED(m_device->CreateBuffer(&bd, nullptr, &b.buf))) { b.capacity = 0; return; }
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = (UINT)b.capacity;
    m_device->CreateShaderResourceView(b.buf, &sd, &b.srv);
}

// Every texture is resampled into one slice of a texture array (compute shaders on DX11 can't
// pick a texture by index any other way). Colour maps and data maps get separate arrays.
void Renderer::buildRtTextures(const Scene& scene) {
    const bool checker = m_checker && m_checkerData && m_checkerData->width > 0;
    if (m_rtTexScene == &scene && m_rtTexKey == scene.textures.size() + (checker ? 1u << 20 : 0u) && m_rtBaseArr && m_rtDataArr) return;
    safeRelease(m_rtBaseArr); safeRelease(m_rtDataArr);
    m_rtTexScene = &scene;
    m_rtTexKey = scene.textures.size() + (checker ? 1u << 20 : 0u);
    m_rtSlice.assign(scene.textures.size(), -1);
    std::vector<int> baseList, dataList;
    for (size_t i = 0; i < scene.textures.size(); i++) {
        if (scene.textures[i].width <= 0) continue;
        if (scene.textures[i].srgb) { m_rtSlice[i] = (int)baseList.size(); baseList.push_back((int)i); }
        else { m_rtSlice[i] = (int)dataList.size(); dataList.push_back((int)i); }
    }
    m_rtCheckerSlice = -1;
    if (checker) { m_rtCheckerSlice = (int)baseList.size(); baseList.push_back(-1); }
    const size_t total = baseList.size() + dataList.size();
    // Slice size: the scene's biggest texture (up to 4K) so normal/detail maps keep their pores and
    // fine wrinkles. It only steps down if every slice at that size wouldn't fit in ~30% of the GPU's memory.
    int maxDim = 256;
    for (int i : baseList) if (i >= 0) maxDim = std::max(maxDim, std::max(scene.textures[i].width, scene.textures[i].height));
    for (int i : dataList) maxDim = std::max(maxDim, std::max(scene.textures[i].width, scene.textures[i].height));
    if (checker) maxDim = std::max(maxDim, 1024);
    int S = 256;
    while (S < maxDim && S < 8192) S *= 2;   // 8K maps stay 8K when the GPU has room
    double budget = 1024.0 * 1024 * 1024;
    {
        IDXGIDevice* dx = nullptr; IDXGIAdapter* ad = nullptr;
        if (SUCCEEDED(m_device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dx)) && dx && SUCCEEDED(dx->GetAdapter(&ad)) && ad) {
            DXGI_ADAPTER_DESC d; if (SUCCEEDED(ad->GetDesc(&d)) && d.DedicatedVideoMemory > 0)
                budget = std::clamp((double)d.DedicatedVideoMemory * 0.3, 384.0 * 1024 * 1024, 2048.0 * 1024 * 1024);
        }
        if (ad) ad->Release(); if (dx) dx->Release();
    }
    while (S > 256 && (double)total * S * S * 4.0 * 4.0 / 3.0 > budget) S /= 2;
    m_rtTexSize = S;
    auto build = [&](const std::vector<int>& list, bool srgb) -> ID3D11ShaderResourceView* {
        int size = list.empty() ? 4 : S;
        int slices = std::max<int>(1, (int)list.size());
        int mips = 1;
        while ((size >> mips) > 0) mips++;
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = td.Height = size;
        td.MipLevels = mips;
        td.ArraySize = slices;
        td.Format = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, &tex))) return nullptr;
        std::vector<uint8_t> px((size_t)size * size * 4, 255);
        for (int sl = 0; sl < slices; sl++) {
            if (!list.empty()) {
                const TextureData& t = list[sl] < 0 ? *m_checkerData : scene.textures[list[sl]];
                if (t.width == size && t.height == size && t.rgba.size() >= (size_t)size * size * 4) {
                    std::memcpy(px.data(), t.rgba.data(), (size_t)size * size * 4);   // same size: no resample, no blur
                } else {
                    // bilinear resample with wrap, rows split over every CPU core (a 4K slice is 16M pixels)
                    struct Job { const TextureData* t; uint8_t* px; int size, y0, y1; };
                    auto rows = [](const Job& jb) {
                        const TextureData& t = *jb.t; const int size = jb.size;
                        const float sx = (float)t.width / size, sy = (float)t.height / size;
                        for (int y = jb.y0; y < jb.y1; y++) {
                            float fy = (y + 0.5f) * sy - 0.5f;
                            int y0 = (int)std::floor(fy); float ay = fy - y0;
                            int ya = ((y0 % t.height) + t.height) % t.height, yb = (ya + 1) % t.height;
                            const uint8_t* ra = &t.rgba[(size_t)ya * t.width * 4];
                            const uint8_t* rb = &t.rgba[(size_t)yb * t.width * 4];
                            uint8_t* out = jb.px + (size_t)y * size * 4;
                            for (int x = 0; x < size; x++) {
                                float fx = (x + 0.5f) * sx - 0.5f;
                                int x0 = (int)std::floor(fx); float ax = fx - x0;
                                int xa = ((x0 % t.width) + t.width) % t.width, xb = (xa + 1) % t.width;
                                for (int c = 0; c < 4; c++) {
                                    float v = (ra[xa * 4 + c] * (1 - ax) + ra[xb * 4 + c] * ax) * (1 - ay) +
                                              (rb[xa * 4 + c] * (1 - ax) + rb[xb * 4 + c] * ax) * ay;
                                    out[x * 4 + c] = (uint8_t)std::min(255.0f, v + 0.5f);
                                }
                            }
                        }
                    };
                    SYSTEM_INFO si; GetSystemInfo(&si);
                    const int nt = std::clamp((int)si.dwNumberOfProcessors, 1, 32);
                    std::vector<Job> jobs(nt);
                    std::vector<HANDLE> hs;
                    for (int k = 0; k < nt; k++) jobs[k] = { &t, px.data(), size, size * k / nt, size * (k + 1) / nt };
                    struct Ctx { Job jb; void (*fn)(const Job&); };
                    std::vector<Ctx> ctx(nt);
                    for (int k = 1; k < nt; k++) {
                        ctx[k] = { jobs[k], +rows };
                        HANDLE h = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { Ctx* c = (Ctx*)p; c->fn(c->jb); return 0; }, &ctx[k], 0, nullptr);
                        if (h) hs.push_back(h); else rows(jobs[k]);
                    }
                    rows(jobs[0]);
                    if (!hs.empty()) WaitForMultipleObjects((DWORD)hs.size(), hs.data(), TRUE, INFINITE);
                    for (HANDLE h : hs) CloseHandle(h);
                }
            }
            m_ctx->UpdateSubresource(tex, D3D11CalcSubresource(0, sl, mips), nullptr, px.data(), size * 4, 0);
        }
        ID3D11ShaderResourceView* srv = nullptr;
        m_device->CreateShaderResourceView(tex, nullptr, &srv);
        if (srv) m_ctx->GenerateMips(srv);
        tex->Release();
        return srv;
    };
    m_rtBaseArr = build(baseList, true);
    m_rtDataArr = build(dataList, false);
}

void Renderer::renderRayTraced(RenderTarget& rt, const Scene& scene, const std::vector<DrawInstance>& instances,
                               const RenderSettings& s, const CameraView& cam, const Vec3& bmin, const Vec3& bmax,
                               const RenderExtras& extras, float groundY) {
    if (!initRayTracing()) return;
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    buildRtTextures(scene);

    // 1) Geometry (only when the pose or the meshes changed)
    uint64_t geo = 1469598103934665603ull;
    geo = fnv(geo, m_paletteData.data(), m_paletteData.size() * sizeof(Vec4));
    for (size_t ii = 0; ii < m_drawBases.size(); ii++)
        for (size_t mi = 0; mi < scene.meshes.size(); mi++) {
            const Mesh& m = scene.meshes[mi];
            uint64_t info[3] = { (uint64_t)(m.visible && !m.deleted), m.vertices.size(), m.indices.size() };
            geo = fnv(geo, info, sizeof(info));
            geo = fnv(geo, &m.userXform, sizeof(Mat4));
            if (ii < m_drawCloth.size() && m_drawCloth[ii][mi]) geo = fnv(geo, m_drawCloth[ii][mi]->data(), m_drawCloth[ii][mi]->size() * sizeof(Vertex));
            if (mi < m_meshes.size()) geo = fnv(geo, &m_meshes[mi].dispKey, sizeof(uint64_t));
        }
    bool geometryChanged = geo != m_rtGeoHash;
    if (geometryChanged) {
        std::vector<RtTri> tris;
        std::vector<RtAttr> attrs;
        std::vector<Vec3> P, N;
        std::vector<Vec4> T;
        auto row = [&](uint32_t mtx, int r) -> const Vec4& { return m_paletteData[(size_t)mtx * 3 + r]; };
        for (size_t ii = 0; ii < m_drawBases.size(); ii++) {
            for (size_t mi = 0; mi < scene.meshes.size() && mi < m_meshes.size(); mi++) {
                const Mesh& mesh = scene.meshes[mi];
                if (!mesh.visible || mesh.deleted) continue;   // deleted (or undone) meshes are gone, even if still flagged visible
                const std::vector<Vertex>* cloth = ii < m_drawCloth.size() ? m_drawCloth[ii][mi] : nullptr;
                // the displaced copy (Height / Vector displacement) unless cloth moves the mesh
                const GpuMesh& gm = m_meshes[mi];
                const bool disp = !cloth && gm.dvb && !gm.dverts.empty() && gm.partStart.size() == mesh.parts.size();
                const std::vector<Vertex>& verts = cloth ? *cloth : disp ? gm.dverts : mesh.vertices;
                const std::vector<uint32_t>& indices = disp ? gm.dindices : mesh.indices;
                const std::vector<Vertex>& rest = disp ? gm.dverts : mesh.vertices;
                if (!disp && verts.size() != mesh.vertices.size()) continue;
                // material of every triangle
                std::vector<uint32_t> triMat(indices.size() / 3, 0);
                for (size_t pi = 0; pi < mesh.parts.size(); pi++) {
                    const uint32_t st = disp ? gm.partStart[pi] : mesh.parts[pi].indexStart, ct = disp ? gm.partCount[pi] : mesh.parts[pi].indexCount;
                    for (uint32_t t = st / 3; t < (st + ct) / 3 && t < triMat.size(); t++) triMat[t] = (uint32_t)mesh.parts[pi].material;
                }
                for (uint32_t base : m_drawBases[ii][mi]) {
                    P.resize(verts.size()); N.resize(verts.size()); T.resize(verts.size());
                    for (size_t v = 0; v < verts.size(); v++) {
                        const Vertex& vx = verts[v];
                        float m[3][4] = {};
                        for (int k = 0; k < 4; k++) {
                            float w = vx.weights[k];
                            if (w <= 0) continue;
                            uint32_t mtx = cloth ? base : base + vx.bones[k];
                            if ((size_t)mtx * 3 + 2 >= m_paletteData.size()) continue;
                            for (int r = 0; r < 3; r++) {
                                const Vec4& rw = row(mtx, r);
                                m[r][0] += rw.x * w; m[r][1] += rw.y * w; m[r][2] += rw.z * w; m[r][3] += rw.w * w;
                            }
                            if (cloth) break;
                        }
                        if (cloth) {
                            for (int r = 0; r < 3; r++) { const Vec4& rw = row(base, r); m[r][0] = rw.x; m[r][1] = rw.y; m[r][2] = rw.z; m[r][3] = rw.w; }
                        }
                        auto xf = [&](const float* p, float wv) {
                            return Vec3(m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3] * wv,
                                        m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3] * wv,
                                        m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3] * wv);
                        };
                        P[v] = xf(vx.pos, 1.0f);
                        Vec3 n = xf(vx.nrm, 0.0f);
                        float nl = length(n);
                        N[v] = nl > 1e-12f ? n * (1.0f / nl) : Vec3(0, 1, 0);
                        Vec3 t = xf(vx.tan, 0.0f);
                        T[v] = { t.x, t.y, t.z, vx.tan[3] };
                    }
                    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
                        uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
                        RtTri tr = {};
                        Vec3 e1 = P[b] - P[a], e2 = P[c] - P[a];
                        tr.v0[0] = P[a].x; tr.v0[1] = P[a].y; tr.v0[2] = P[a].z;
                        tr.e1[0] = e1.x; tr.e1[1] = e1.y; tr.e1[2] = e1.z;
                        tr.e2[0] = e2.x; tr.e2[1] = e2.y; tr.e2[2] = e2.z;
                        tr.mat = triMat[t / 3];
                        tris.push_back(tr);
                        RtAttr at = {};
                        const Vec3* ns[3] = { &N[a], &N[b], &N[c] };
                        float* dst[3] = { at.n0, at.n1, at.n2 };
                        for (int k = 0; k < 3; k++) { dst[k][0] = ns[k]->x; dst[k][1] = ns[k]->y; dst[k][2] = ns[k]->z; }
                        at.uv0[0] = verts[a].uv[0]; at.uv0[1] = verts[a].uv[1];
                        at.uv1[0] = verts[b].uv[0]; at.uv1[1] = verts[b].uv[1];
                        at.uv2[0] = verts[c].uv[0]; at.uv2[1] = verts[c].uv[1];
                        for (int k = 0; k < 3; k++) { at.rp0[k] = rest[a].pos[k]; at.rp1[k] = rest[b].pos[k]; at.rp2[k] = rest[c].pos[k]; }
                        Vec4 ta = { T[a].x + T[b].x + T[c].x, T[a].y + T[b].y + T[c].y, T[a].z + T[b].z + T[c].z, T[a].w };
                        at.tan[0] = ta.x; at.tan[1] = ta.y; at.tan[2] = ta.z; at.tan[3] = ta.w;
                        attrs.push_back(at);
                    }
                }
            }
        }
        rtTriangles = (int)tris.size();
        const size_t NT = tris.size();
        // Bounds per triangle
        std::vector<Box> tb(NT);
        std::vector<Vec3> cent(NT);
        for (size_t i = 0; i < NT; i++) {
            Vec3 a(tris[i].v0[0], tris[i].v0[1], tris[i].v0[2]);
            Vec3 b = a + Vec3(tris[i].e1[0], tris[i].e1[1], tris[i].e1[2]);
            Vec3 c = a + Vec3(tris[i].e2[0], tris[i].e2[1], tris[i].e2[2]);
            tb[i].grow(a); tb[i].grow(b); tb[i].grow(c);
            cent[i] = (tb[i].mn + tb[i].mx) * 0.5f;
        }
        std::vector<RtNode> nodes;
        bool rebuild = NT != m_rtSourceTris || m_rtOrder.size() != NT || m_rtRefits >= 90 || m_rtNodeData.empty();
        if (!rebuild) {
            // Refit: same tree, new bounds (children always come after their parent)
            nodes.resize(m_rtNodeData.size() * sizeof(float) / sizeof(RtNode));
            std::memcpy(nodes.data(), m_rtNodeData.data(), nodes.size() * sizeof(RtNode));
            for (size_t n = nodes.size(); n-- > 0;) {
                Box b;
                if (nodes[n].count > 0) for (uint32_t k = 0; k < nodes[n].count; k++) b.grow(tb[m_rtOrder[nodes[n].left + k]]);
                else for (int c = 0; c < 2; c++) {
                    const RtNode& ch = nodes[nodes[n].left + c];
                    b.grow(Vec3(ch.bmin[0], ch.bmin[1], ch.bmin[2])); b.grow(Vec3(ch.bmax[0], ch.bmax[1], ch.bmax[2]));
                }
                nodes[n].bmin[0] = b.mn.x; nodes[n].bmin[1] = b.mn.y; nodes[n].bmin[2] = b.mn.z;
                nodes[n].bmax[0] = b.mx.x; nodes[n].bmax[1] = b.mx.y; nodes[n].bmax[2] = b.mx.z;
            }
            m_rtRefits++;
        } else {
            // Binned SAH build (Bvh.h)
            buildBvh(tb, cent, m_rtOrder, nodes);
            m_rtRefits = 0;
            m_rtSourceTris = NT;
        }
        if (NT == 0) {
            nodes.assign(1, RtNode{});
            nodes[0].bmin[0] = nodes[0].bmin[1] = nodes[0].bmin[2] = 1e30f;
            nodes[0].bmax[0] = nodes[0].bmax[1] = nodes[0].bmax[2] = -1e30f;
        }
        m_rtNodeData.resize(nodes.size() * sizeof(RtNode) / sizeof(float));
        std::memcpy(m_rtNodeData.data(), nodes.data(), nodes.size() * sizeof(RtNode));
        // Upload in leaf order
        std::vector<RtTri> sortedTris(std::max<size_t>(NT, 1));
        std::vector<RtAttr> sortedAttr(std::max<size_t>(NT, 1));
        for (size_t i = 0; i < NT; i++) { sortedTris[i] = tris[m_rtOrder[i]]; sortedAttr[i] = attrs[m_rtOrder[i]]; }
        ensureSBuf(m_rtNodes, nodes.size(), sizeof(RtNode));
        ensureSBuf(m_rtTris, sortedTris.size(), sizeof(RtTri));
        ensureSBuf(m_rtAttr, sortedAttr.size(), sizeof(RtAttr));
        D3D11_BOX box = { 0, 0, 0, 0, 1, 1 };
        if (m_rtNodes.buf) { box.right = (UINT)(nodes.size() * sizeof(RtNode)); m_ctx->UpdateSubresource(m_rtNodes.buf, 0, &box, nodes.data(), 0, 0); }
        if (m_rtTris.buf) { box.right = (UINT)(sortedTris.size() * sizeof(RtTri)); m_ctx->UpdateSubresource(m_rtTris.buf, 0, &box, sortedTris.data(), 0, 0); }
        if (m_rtAttr.buf) { box.right = (UINT)(sortedAttr.size() * sizeof(RtAttr)); m_ctx->UpdateSubresource(m_rtAttr.buf, 0, &box, sortedAttr.data(), 0, 0); }
        m_rtGeoHash = geo;
        rtLastBuildMs = std::chrono::duration<double, std::milli>(clock::now() - t0).count();
    }

    // 2) Materials
    std::vector<RtMat> mats(std::max<size_t>(scene.materials.size(), 1));
    auto slice = [&](int t) { return (t >= 0 && t < (int)m_rtSlice.size()) ? m_rtSlice[t] : -1; };
    std::vector<char> setMat(scene.materials.size(), 0);
    for (const Mesh& me : scene.meshes) if (me.stage == 1 || me.stage == 4) for (const MeshPart& part : me.parts) if (part.material >= 0 && part.material < (int)setMat.size()) setMat[part.material] = 1;
    std::vector<char> stageMat(scene.materials.size(), 0);
    for (const Mesh& me : scene.meshes) if (me.stage != 0) for (const MeshPart& part : me.parts) if (part.material >= 0 && part.material < (int)stageMat.size()) stageMat[part.material] = 1;
    for (size_t i = 0; i < scene.materials.size(); i++) {
        const Material& m = scene.materials[i];
        RtMat& g = mats[i];
        g = {};
        float shown[4];
        materialShownColor(m, shown);
        for (int c = 0; c < 3; c++) g.base[c] = srgbToLinear(shown[c]);
        g.base[3] = m.baseColor[3];
        g.params[0] = m.roughness; g.params[1] = m.metallic; g.params[2] = m.specular; g.params[3] = m.normalStrength;
        for (int c = 0; c < 3; c++) g.emissive[c] = srgbToLinear(m.emissive[c]) * m.emissiveStrength;
        g.emissive[3] = m.coat;
        for (int c = 0; c < 3; c++) g.sss[c] = srgbToLinear(m.subsurfaceColor[c]);
        g.sss[3] = m.subsurface;
        bool use = m.useTexture;
        // maps switched off in the material editor are left out
        auto on = [&](int t, int bit) { return (use && !(m.texOff & (1u << bit))) ? slice(t) : -1; };
        g.texA[0] = on(m.texture, TexBase);
        g.texA[1] = on(m.tex[TexNormal], TexNormal);
        g.texA[2] = on(m.tex[TexORM], TexORM);
        g.texA[3] = on(m.tex[TexRoughness], TexRoughness);
        g.texB[0] = on(m.tex[TexMetallic], TexMetallic);
        g.texB[1] = on(m.tex[TexAO], TexAO);
        g.texB[2] = on(m.tex[TexEmissive], TexEmissive);
        g.texB[3] = m.alphaCutout ? on(m.tex[TexOpacity], TexOpacity) : -1;
        // the base map must be a colour (sRGB) texture and data maps linear; otherwise skip them
        auto isSrgb = [&](int t) { return t >= 0 && t < (int)scene.textures.size() && scene.textures[t].srgb; };
        if (g.texA[0] >= 0 && !isSrgb(m.texture)) g.texA[0] = -1;
        if (g.texB[2] >= 0 && !isSrgb(m.tex[TexEmissive])) g.texB[2] = -1;
        for (int k = 1; k < 4; k++) if (g.texA[k] >= 0 && isSrgb(k == 1 ? m.tex[TexNormal] : k == 2 ? m.tex[TexORM] : m.tex[TexRoughness])) g.texA[k] = -1;
        if (g.texB[0] >= 0 && isSrgb(m.tex[TexMetallic])) g.texB[0] = -1;
        if (g.texB[1] >= 0 && isSrgb(m.tex[TexAO])) g.texB[1] = -1;
        if (g.texB[3] >= 0 && isSrgb(m.tex[TexOpacity])) g.texB[3] = -1;
        g.extra[0] = m.alphaThreshold; g.extra[1] = (float)m.shading; g.extra[2] = m.aoStrength; g.extra[3] = m.coatRoughness;
        g.flags[0] = (m.alphaCutout ? 1u : 0u) | (m.normalFlipY ? 2u : 0u) | ((m.normalFlip & 1) ? 16u : 0u) | ((m.normalFlip & 2) ? 32u : 0u) | (m.hairDirection == 1 ? 4u : 0u) | (m.doubleSided ? 8u : 0u);
        g.hair[0] = m.hairShift; g.hair[1] = m.hairShift2; g.hair[2] = m.hairSecondary;
        if (m.shading == 2) g.flags[0] |= 1u;
        if (setMat[i]) g.flags[0] |= 64u;
        if (m_rtCheckerSlice >= 0 && !setMat[i] && !stageMat[i]) {
            g.texA[0] = m_rtCheckerSlice;
            g.base[0] = g.base[1] = g.base[2] = 1.0f;
            g.texA[2] = g.texA[3] = g.texB[0] = g.texB[2] = -1;
            g.params[1] = 0.0f;
        }
        auto set4 = [](float* d, float a, float b, float c, float e) { d[0] = a; d[1] = b; d[2] = c; d[3] = e; };
        set4(g.sh0, m.shStrands, m.shGroove, m.shShine, m.shShineSharp);
        set4(g.sh1, m.shCut, m.shCutVariation, m.shCutPointy, m.shGradientPos);
        set4(g.sh2, m.shGradientSoft, m.shFlipV ? 1.0f : 0.0f, m.shColorVariation, m.shGradient ? 1.0f : 0.0f);
        set4(g.shineCol, srgbToLinear(m.shShineColor[0]), srgbToLinear(m.shShineColor[1]), srgbToLinear(m.shShineColor[2]), m.fresnel);
        set4(g.rootCol, srgbToLinear(m.shRootColor[0]), srgbToLinear(m.shRootColor[1]), srgbToLinear(m.shRootColor[2]), m.fresnelPower);
        set4(g.tipCol, srgbToLinear(m.shTipColor[0]), srgbToLinear(m.shTipColor[1]), srgbToLinear(m.shTipColor[2]), std::clamp(m.opacity, 0.0f, 1.0f));
        set4(g.fresCol, srgbToLinear(m.specFresnelColor[0]), srgbToLinear(m.specFresnelColor[1]), srgbToLinear(m.specFresnelColor[2]), m.anisoAngle * 3.14159265f / 180.0f);
        set4(g.sheen, srgbToLinear(m.sheenColor[0]) * m.sheen, srgbToLinear(m.sheenColor[1]) * m.sheen, srgbToLinear(m.sheenColor[2]) * m.sheen, m.sheenRoughness);
        set4(g.film, m.thinFilm, m.thinFilmThickness, m.thinFilmIOR, 0);
        set4(g.trans, srgbToLinear(m.translucencyColor[0]), srgbToLinear(m.translucencyColor[1]), srgbToLinear(m.translucencyColor[2]), m.translucency * (1.0f - m.metallic));
        // UV tiling: scale in trans2.yz, rotation in trans2.w, offset in film.w / glassCol.w
        set4(g.trans2, std::max(0.001f, m.translucencyDepth), m.uvScale[0], m.uvScale[1], m.uvRotation * 3.14159265f / 180.0f);
        // scatter mask and fuzz-with-gloss (aniso.zw were spare)
        {
            const bool sw = m.reflectivityMode == 2;
            const float f = sw ? m.specFresnel : 1.0f;
            set4(g.specWF, m.specIntensity * m.specColor[0], m.specIntensity * m.specColor[1], m.specIntensity * m.specColor[2], sw ? 1.0f : 0.0f);
            set4(g.fres90, f * (sw ? m.specFresnelColor[0] : 1.0f), f * (sw ? m.specFresnelColor[1] : 1.0f), f * (sw ? m.specFresnelColor[2] : 1.0f), m.subsurfaceRadius / 0.35f * 0.001f);
        }
        // detail normal (pores, weave, scratches), as in the real-time view
        g.det[0] = g.det[1] = -1;
        if (m.detailOn) {
            g.det[0] = on(m.texDetail, TexExtraDetail);
            if (g.det[0] >= 0 && isSrgb(m.texDetail)) g.det[0] = -1;
            if (g.det[0] >= 0) {
                g.det[1] = on(m.texDetailMask, TexExtraDetailMask);
                if (g.det[1] >= 0 && isSrgb(m.texDetailMask)) g.det[1] = -1;   // (a colour image lives in the other array)
                g.det[2] = m.detailMaskChannel & 3;
                g.det[3] = m.detailFlipY ? 1 : 0;
                set4(g.detP, m.detailScale[0], m.detailScale[1], m.detailStrength, 0);
            }
        }
        g.aniso[2] = m.sssMask;
        g.aniso[3] = (float)((m.fuzzMaskGloss ? 1 : 0) | (m.sssMaskAlbedoAlpha ? 2 : 0) | (m.sssMaskInvert ? 4 : 0));
        g.film[3] = m.uvOffset[0];
        set4(g.glass, std::clamp(m.transmission, 0.0f, 1.0f), std::clamp(m.ior, 1.0f, 3.0f), std::clamp(m.dispersion, 0.0f, 1.0f), m.thinGlass ? 1.0f : 0.0f);
        set4(g.glassCol, srgbToLinear(m.glassTint[0]), srgbToLinear(m.glassTint[1]), srgbToLinear(m.glassTint[2]), m.uvOffset[1]);
        // a gloss map (or a roughness map marked Invert) reads as 1 - value
        if (m.glossMap != ((m.texInvert >> TexRoughness) & 1u)) g.flags[0] |= 128u;
        if (m.diffusionMode == 2) g.flags[0] |= 256u;   // unlit
        // texture module (UDIM per map, triplanar) and reflection extras
        {
            uint32_t mask = 0; int cols = 0, rows = 0;
            auto udimOf = [&](int t, int bit) {
                if (t < 0 || t >= (int)scene.textures.size() || scene.textures[t].udimCols <= 0) return;
                mask |= 1u << bit; cols = std::max(cols, scene.textures[t].udimCols); rows = std::max(rows, scene.textures[t].udimRows);
            };
            udimOf(m.texture, TexBase);
            for (int k = 1; k < TexSlotCount; k++) udimOf(m.tex[k], k);
            udimOf(m.texAnisoDir, TexExtraAniso);
            g.flags2[0] = mask;
            g.udim[0] = (float)std::max(cols, 1); g.udim[1] = (float)std::max(rows, 1);
            g.tp[0] = m.texMode == 2 ? 1.0f : m.texMode == 3 ? 2.0f : 0.0f; g.tp[1] = m.texMode == 3 ? m.screenRepeats : m.triplanarScale; g.tp[2] = m.triplanarSharpness; g.tp[3] = m.texMode == 3 ? (m.screenFollow ? 1.0f : 0.0f) : m.triplanarSpace == 1 ? 1.0f : 0.0f;
            uint32_t lobe = 0;
            int dirSlice = -1;
            if (m.shading == 0 && m.reflectionLobe == 1) {
                lobe |= 1;
                dirSlice = on(m.texAnisoDir, TexExtraAniso);
                if (dirSlice >= 0 && isSrgb(m.texAnisoDir)) dirSlice = -1;
                if (dirSlice >= 0) { lobe |= 8; if (m.anisoSwapXY) lobe |= 16; }
            }
            if (m.shading == 0 && m.reflectionLobe == 2) lobe |= 2;
            if (m.emissionMode == 3) lobe |= 4;
            g.flags2[1] = lobe; g.flags2[2] = (uint32_t)dirSlice; g.flags2[3] = 0;
            g.aniso[0] = std::clamp(m.anisotropy, -1.0f, 1.0f); g.aniso[1] = m.anisoAngle * 3.14159265f / 180.0f;
            g.glint[0] = m.glintIntensity; g.glint[1] = std::clamp(m.glintDensity, 0.0f, 1.0f); g.glint[2] = std::max(1.0f, m.glintScale); g.glint[3] = m.glintRoughness;
        }
    }
    ensureSBuf(m_rtMats, mats.size(), sizeof(RtMat));
    if (m_rtMats.buf) {
        D3D11_BOX box = { 0, 0, 0, (UINT)(mats.size() * sizeof(RtMat)), 1, 1 };
        m_ctx->UpdateSubresource(m_rtMats.buf, 0, &box, mats.data(), 0, 0);
    }

    // 3) Accumulation target (may be smaller than the viewport: Resolution scale). While the camera moves
    // (orbiting, flying) the viewport traces at half resolution with fewer bounces so it keeps up; a few still
    // frames later it goes back to full quality and refines from there. Renders and exports never do this.
    {
        Mat4 vp = cam.proj * cam.view;
        uint64_t k = fnv(1469598103934665603ull, &vp, sizeof(vp));
        if (k != m_rtCamKey) { m_rtCamKey = k; m_rtStill = 0; } else if (m_rtStill < 1000) m_rtStill++;
    }
    const bool rtInteractive = rtFastPreview && !extras.rtDenoiseNow && m_rtStill < 6;
    float scale = std::clamp(s.rtScale, 0.25f, 1.0f) * (rtInteractive ? 0.5f : 1.0f);
    int W = std::max(8, (int)(rt.width * scale)), H = std::max(8, (int)(rt.height * scale));
    if (W != m_rtW || H != m_rtH || !m_rtAccum) {
        safeRelease(m_rtAccumUAV); safeRelease(m_rtAccumSRV); safeRelease(m_rtAccum);
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = 16;
        bd.ByteWidth = (UINT)W * (UINT)H * 16;
        m_device->CreateBuffer(&bd, nullptr, &m_rtAccum);
        if (m_rtAccum) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
            ud.Format = DXGI_FORMAT_UNKNOWN;
            ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            ud.Buffer.NumElements = (UINT)W * (UINT)H;
            m_device->CreateUnorderedAccessView(m_rtAccum, &ud, &m_rtAccumUAV);
            D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
            sd.Format = DXGI_FORMAT_UNKNOWN;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sd.Buffer.NumElements = (UINT)W * (UINT)H;
            m_device->CreateShaderResourceView(m_rtAccum, &sd, &m_rtAccumSRV);
        }
        m_rtW = W; m_rtH = H;
        m_rtSamples = 0;
        // the denoiser's guides and its result, the same size
        rtReleaseDenoise();
        D3D11_BUFFER_DESC ad = bd;
        ad.ByteWidth = (UINT)W * (UINT)H * 32;
        m_device->CreateBuffer(&ad, nullptr, &m_rtAux);
        if (m_rtAux) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
            ud.Format = DXGI_FORMAT_UNKNOWN;
            ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            ud.Buffer.NumElements = (UINT)W * (UINT)H * 2;
            m_device->CreateUnorderedAccessView(m_rtAux, &ud, &m_rtAuxUAV);
        }
        D3D11_BUFFER_DESC dd = bd;
        dd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        m_device->CreateBuffer(&dd, nullptr, &m_rtDen);
        if (m_rtDen) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
            sd.Format = DXGI_FORMAT_UNKNOWN;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sd.Buffer.NumElements = (UINT)W * (UINT)H;
            m_device->CreateShaderResourceView(m_rtDen, &sd, &m_rtDenSRV);
        }
        D3D11_BUFFER_DESC st = {};
        st.Usage = D3D11_USAGE_STAGING; st.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        st.ByteWidth = (UINT)W * (UINT)H * 16;
        m_device->CreateBuffer(&st, nullptr, &m_rtStageA);
        st.ByteWidth = (UINT)W * (UINT)H * 32;
        m_device->CreateBuffer(&st, nullptr, &m_rtStageB);
    }
    if (!m_rtAccumUAV) return;

    // 4) Constants; anything that changes the picture restarts the accumulation
    RtCB cb = {};
    Mat4 viewProj = cam.proj * cam.view;
    cb.invViewProj = inverse(viewProj);
    cb.viewProj = viewProj;
    float extraYaw = s.lightsFollowCamera ? cam.yawDegrees : s.lightsFollowModel ? s.modelYaw : 0.0f;
    auto dirOf = [&](const LightSettings& l) {
        float yaw = (l.yaw + extraYaw) * kPi / 180.0f, pitch = l.pitch * kPi / 180.0f;
        return normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
    };
    auto tanSoft = [](float deg) { return std::tan(std::clamp(deg, 0.05f, 45.0f) * 0.5f * kPi / 180.0f); };
    Vec3 kd = dirOf(s.key), fd = dirOf(s.fill), rd = dirOf(s.rim);
    cb.keyDir = { kd.x, kd.y, kd.z, (s.key.enabled && !s.key.removed) ? s.key.intensity : 0.0f };
    cb.keyCol = { s.key.color[0], s.key.color[1], s.key.color[2], tanSoft(s.key.softness) };
    cb.fillDir = { fd.x, fd.y, fd.z, (s.fill.enabled && !s.fill.removed) ? s.fill.intensity : 0.0f };
    cb.fillCol = { s.fill.color[0], s.fill.color[1], s.fill.color[2], tanSoft(s.fill.softness) };
    cb.rimDir = { rd.x, rd.y, rd.z, (s.rim.enabled && !s.rim.removed) ? s.rim.intensity : 0.0f };
    cb.rimCol = { s.rim.color[0], s.rim.color[1], s.rim.color[2], tanSoft(s.rim.softness) };
    {
        const float k = s.skyLighting ? 1.0f : 0.0f;
        cb.sky = { s.skyColor[0] * k, s.skyColor[1] * k, s.skyColor[2] * k, s.ambient * k };
        cb.groundCol = { s.groundColor[0] * k, s.groundColor[1] * k, s.groundColor[2] * k, 0 };
    }
    cb.bgTop = { s.bgTop[0], s.bgTop[1], s.bgTop[2], s.vignette };
    cb.bgBottom = { s.bgBottom[0], s.bgBottom[1], s.bgBottom[2], 0 };
    cb.floor = { groundY, (s.floorStyle == 1 && s.bgPreset != 5) ? 1.0f : 0.0f, std::max(0.01f, s.floorTile), s.floorLines };
    const float* fcol = s.floorLink == 1 ? s.bgBottom : s.floorColor;
    cb.floorColor = { fcol[0], fcol[1], fcol[2], s.groundShadowOpacity };
    float modelSize = std::max(0.5f, length(bmax - bmin) * 0.5f);
    Vec3 center = (bmin + bmax) * 0.5f;
    cb.floorFog = { modelSize * 1.6f, modelSize * std::max(1.0f, s.floorFog), s.atmosphere, s.floorPool };
    cb.floorCenter = { center.x, 0, center.z, 0 };
    cb.opts = { s.reflections, s.highlightSoftness, s.textures ? 1.0f : 0.0f, 0 };
    cb.clay = { s.clayColor[0], s.clayColor[1], s.clayColor[2], (s.clay && m_rtCheckerSlice < 0) ? clayRoughActual(s.clayRoughness) : -1.0f };
    if (s.clay) for (int c = 0; c < 3; c++) (&cb.clay.x)[c] = srgbToLinear((&cb.clay.x)[c]);
    bool env = s.hdri && m_envSRV;
    cb.env = { env ? 1.0f : 0.0f, s.hdriIntensity, s.hdriRotation * kPi / 180.0f, (env && s.hdriBackground) ? 1.0f : 0.0f };
    cb.env2 = { s.hdriBlur, (s.floorStyle == 0 && s.groundShadow && s.shadows && s.bgPreset != 5) ? 1.0f : 0.0f, s.exposure, s.aces ? 1.0f : 0.0f };
    int n = 0;
    for (int i = 0; i < s.lightCount && i < kMaxExtraLights; i++) {
        const ExtraLight& l = s.lights[i];
        if (!l.enabled || l.intensity <= 0) continue;
        float yaw = l.yaw * kPi / 180.0f, pitch = l.pitch * kPi / 180.0f;
        Vec3 d = normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
        float outer = std::cos(std::clamp(l.spotAngle, 1.0f, 179.0f) * 0.5f * kPi / 180.0f);
        float inner = std::cos(std::clamp(l.spotAngle * (1.0f - l.spotBlend), 0.5f, 179.0f) * 0.5f * kPi / 180.0f);
        cb.lightPos[n] = { l.pos[0], l.pos[1], l.pos[2], (float)l.type };
        cb.lightDir[n] = { d.x, d.y, d.z, outer };
        cb.lightCol[n] = { l.color[0] * l.intensity, l.color[1] * l.intensity, l.color[2] * l.intensity, l.range };
        // directional lights: radius is the angular size (tan), others: the bulb radius
        cb.lightPar[n] = { inner, l.type == LightDirectional ? std::tan(std::clamp(l.radius, 0.0f, 45.0f) * 0.5f * kPi / 180.0f) : l.radius, 0, 0 };
        n++;
    }
    cb.opts.w = (float)n;
    cb.rt = { 0, (float)std::clamp(s.rtBounces, 1, rtInteractive ? 2 : 8), (float)W, (float)H };
    cb.camPos = { cam.position.x, cam.position.y, cam.position.z, 0 };
    // a real lens (thin lens): the aperture from the f-stop and the focal length (35 mm equivalent, 24 mm
    // sensor height), in metres; rays start across it and meet on the focus plane
    {
        cb.lens[0] = cb.lens[1] = cb.lens[2] = cb.lens[3] = 0;
        if (s.dof && !cam.ortho) {
            const float focal = 0.012f / std::tan(std::max(0.01f, cam.fovY) * 0.5f);
            const Vec3 center = (bmin + bmax) * 0.5f;
            const float dist = s.focusDistance > 0.0f ? s.focusDistance : std::max(0.05f, length(center - cam.position));
            cb.lens[0] = 0.5f * focal / std::clamp(s.fStop, 0.7f, 32.0f);
            cb.lens[1] = dist;
            cb.lens[2] = (float)std::clamp(g_lens.bokehBlades, 0, 12);
            cb.lens[3] = g_lens.bokehRotation * kPi / 180.0f;
        }
        const Mat4& V = cam.view;
        cb.camRight[0] = V.m[0][0]; cb.camRight[1] = V.m[0][1]; cb.camRight[2] = V.m[0][2]; cb.camRight[3] = g_lens.bokehRoundness;
        cb.camUp[0] = V.m[1][0]; cb.camUp[1] = V.m[1][1]; cb.camUp[2] = V.m[1][2]; cb.camUp[3] = 0;
        cb.camFwd[0] = -V.m[2][0]; cb.camFwd[1] = -V.m[2][1]; cb.camFwd[2] = -V.m[2][2]; cb.camFwd[3] = 0;
    }

    uint64_t view = 1469598103934665603ull;
    view = fnv(view, &viewProj, sizeof(viewProj));
    RtCB key = cb;
    view = fnv(view, &key, sizeof(key));
    view = fnv(view, mats.data(), mats.size() * sizeof(RtMat));
    view = fnv(view, &m_rtGeoHash, sizeof(m_rtGeoHash));
    const void* envp = m_envSRV;
    view = fnv(view, &envp, sizeof(envp));
    if (view != m_rtViewHash || extras.rtReset || geometryChanged) {
        m_rtSamples = 0; m_rtViewHash = view;
        // a new image: the old denoise is for another picture
        m_rtDenValid = false; m_rtDenEpoch++; m_rtDenNext = 16; m_rtDenDoneAt = -1;
    }

    // 5) Trace
    int count = extras.rtSamples;
    if (m_rtSamples == 0) count = std::max(count, 1);
    auto t1 = clock::now();
    ID3D11ShaderResourceView* srvs[7] = { m_rtNodes.srv, m_rtTris.srv, m_rtAttr.srv, m_rtMats.srv, m_rtBaseArr, m_rtDataArr,
                                          m_envSRV ? m_envSRV : m_whiteTex };
    m_ctx->CSSetShader(m_csTrace, nullptr, 0);
    m_ctx->CSSetShaderResources(0, 7, srvs);
    ID3D11UnorderedAccessView* uavs[2] = { m_rtAccumUAV, m_rtAuxUAV };
    m_ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
    m_ctx->CSSetSamplers(0, 1, &m_sampLinear);
    for (int i = 0; i < count; i++) {
        cb.rt.x = (float)m_rtSamples;
        cb.camPos.w = (float)(m_rtSamples * 7919 + 13);
        D3D11_MAPPED_SUBRESOURCE map;
        if (SUCCEEDED(m_ctx->Map(m_rtCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, &cb, sizeof(cb));
            m_ctx->Unmap(m_rtCB, 0);
        }
        m_ctx->CSSetConstantBuffers(0, 1, &m_rtCB);
        m_ctx->Dispatch((W + 7) / 8, (H + 7) / 8, 1);
        m_rtSamples++;
        if (count > 1) m_ctx->Flush();
    }
    ID3D11UnorderedAccessView* nullUAV[2] = {};
    ID3D11ShaderResourceView* nullSRVs[7] = {};
    m_ctx->CSSetUnorderedAccessViews(0, 2, nullUAV, nullptr);
    m_ctx->CSSetShaderResources(0, 7, nullSRVs);
    m_ctx->CSSetShader(nullptr, nullptr, 0);
    rtLastSampleMs = std::chrono::duration<double, std::milli>(clock::now() - t1).count() / std::max(1, count);
    rtDenoiseStep(extras.rtDenoiseNow);
}

void Renderer::rtReleaseDenoise() {
    safeRelease(m_rtAuxUAV); safeRelease(m_rtAux);
    safeRelease(m_rtDenSRV); safeRelease(m_rtDen);
    safeRelease(m_rtStageA); safeRelease(m_rtStageB);
    m_rtDenValid = false; m_rtDenEpoch++;
}

// The denoiser: a finished job is shown (mixed with the noisy image by Strength); a new one starts when the
// samples reach 8, 32, 128... and when the viewport's target is reached, on a worker thread. sync (exports):
// denoise these samples now and wait.
void Renderer::rtDenoiseStep(bool sync) {
    const int W = m_rtW, H = m_rtH;
    if (rtDenoise <= 0 || !m_rtDen || !m_rtStageA || !m_rtStageB || W <= 0 || H <= 0) { m_rtDenValid = false; return; }
    if (!denoise::available()) { rtDenoiseStatus = "Denoiser not available: " + denoise::loadError(); m_rtDenValid = false; return; }
    auto collect = [&]() {
        std::vector<float> out; int w = 0, h = 0, tag = 0; std::string dev, err;
        if (!denoise::fetch(out, w, h, tag, dev, err)) return false;
        if (!err.empty()) { rtDenoiseStatus = "Denoiser: " + err; return true; }
        if (tag != m_rtDenEpoch || w != W || h != H || out.size() != (size_t)W * H * 3) return true;   // for an older picture
        const float k = std::clamp(rtDenoiseStrength, 0.0f, 1.0f);
        std::vector<float> px((size_t)W * H * 4);
        for (size_t i = 0; i < (size_t)W * H; i++) {
            for (int c = 0; c < 3; c++) {
                const float n = i * 3 + c < m_rtDenNoisy.size() ? m_rtDenNoisy[i * 3 + c] : out[i * 3 + c];
                px[i * 4 + c] = n + (out[i * 3 + c] - n) * k;
            }
            px[i * 4 + 3] = 1.0f;
        }
        m_ctx->UpdateSubresource(m_rtDen, 0, nullptr, px.data(), 0, 0);
        m_rtDenValid = true;
        rtDenoiseStatus = "Denoised at " + std::to_string(m_rtDenPendingSamples) + " samples on the " + dev;
        return true;
    };
    collect();
    const bool done = m_rtSamples >= rtDenoiseTarget;
    const bool due = sync || (m_rtSamples >= m_rtDenNext) || (done && m_rtDenDoneAt != m_rtSamples);
    if (!due || m_rtSamples <= 0 || denoise::busy()) {
        if (sync) { while (denoise::busy()) Sleep(2); collect(); }
        if (!sync) return;
    }
    if (!sync && !due) return;
    // read the samples back (averages: sum / count)
    m_ctx->CopyResource(m_rtStageA, m_rtAccum);
    m_ctx->CopyResource(m_rtStageB, m_rtAux);
    std::vector<float> col((size_t)W * H * 3), alb((size_t)W * H * 3), nrm((size_t)W * H * 3);
    D3D11_MAPPED_SUBRESOURCE ma, mb;
    if (FAILED(m_ctx->Map(m_rtStageA, 0, D3D11_MAP_READ, 0, &ma))) return;
    if (FAILED(m_ctx->Map(m_rtStageB, 0, D3D11_MAP_READ, 0, &mb))) { m_ctx->Unmap(m_rtStageA, 0); return; }
    const float* a = (const float*)ma.pData;
    const float* b = (const float*)mb.pData;
    for (size_t i = 0; i < (size_t)W * H; i++) {
        const float n = std::max(a[i * 4 + 3], 1.0f);
        const float na = std::max(b[i * 8 + 3], 1.0f), nn = std::max(b[i * 8 + 7], 1.0f);
        float nx = b[i * 8 + 4] / nn, ny = b[i * 8 + 5] / nn, nz = b[i * 8 + 6] / nn;
        const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (l > 1e-4f) { nx /= l; ny /= l; nz /= l; }
        for (int c = 0; c < 3; c++) {
            float v = a[i * 4 + c] / n;
            col[i * 3 + c] = std::isfinite(v) ? std::max(v, 0.0f) : 0.0f;
            alb[i * 3 + c] = std::clamp(b[i * 8 + c] / na, 0.0f, 1.0f);
        }
        nrm[i * 3] = nx; nrm[i * 3 + 1] = ny; nrm[i * 3 + 2] = nz;
    }
    m_ctx->Unmap(m_rtStageA, 0);
    m_ctx->Unmap(m_rtStageB, 0);
    if (denoise::start(W, H, col, alb, nrm, rtDenoise == 2 ? denoise::Cpu : denoise::Gpu, rtDenoiseQuality, m_rtDenEpoch)) {
        m_rtDenNoisy.swap(col);
        m_rtDenPendingSamples = m_rtSamples;
        // 16, 64, then every doubling (128, 256, 512...): the sharper result comes through sooner
        if (m_rtSamples >= m_rtDenNext) while (m_rtDenNext <= m_rtSamples) m_rtDenNext *= m_rtDenNext < 64 ? 4 : 2;
        if (done) m_rtDenDoneAt = m_rtSamples;
        if (sync) { while (denoise::busy()) Sleep(2); collect(); }
    }
}
