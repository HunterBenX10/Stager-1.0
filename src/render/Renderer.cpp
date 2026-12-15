// Renderer.cpp - Direct3D 11 implementation.
#include "Renderer.h"
#include "ShaderCache.h"
#include "Shaders.h"
#include <d3dcompiler.h>
#include <dxgi.h>
#include <cstring>

#include "Displace.h"

template <typename T> static void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// Must match FrameCB / DrawCB in Shaders.h exactly.
struct FrameCB {
    Mat4 viewProj;
    Mat4 lightViewProj;
    Vec4 cameraPos, keyDir, keyColor, fillDir, fillColor, rimDir, rimColor;
    Vec4 sky, groundCol, shading, shadowParams, toon, toonShadow, outline, ground, bgTop, bgBottom;
    Vec4 floor, floorColor, floorCenter, extra;
    Mat4 invViewProj;
    Vec4 viewport;
    Vec4 env, lightInfo;
    Vec4 lightPos[8], lightDir[8], lightCol[8], lightPar[8];
    Vec4 rtInfo;
    Vec4 smear, smear2;
    Vec4 toonRim, outlineX, filter, filter2, filterTint;
    Vec4 toon2, toon3, toon4;
    Vec4 dof, flare;
    Vec4 bounce;
    Vec4 lens0, lens1, lens2, lens3;   // bloom size/colour, flare ghosts/streaks, bokeh
    Vec4 grade0, grade1;               // colour correction: brightness, contrast, saturation, hue; temperature, tint
};
struct DrawCB {
    float baseColor[4];
    float material[4];
    uint32_t info[4];
    float material2[4];
    float emissive[4];
    float coat[4];
    float subsurface[4];
    uint32_t texFlags[4];
    float hair[4];
    float sh0[4], sh1[4], sh2[4], shineCol[4], rootCol[4], tipCol[4], fresnelCol[4];
    float sheen[4];
    float film[4];
    float trans[4];
    float trans2[4];
    uint32_t texChan[4];
    float glass[4];
    float glassCol[4];
    float uvXf[4];
    float uvRot[4];
    float pom[4];
    float pom2[4];
    uint32_t texFlags2[4];
    float tp[4];
    float udim[4];
    uint32_t texFlags3[4];
    float aniso[4];
    float glint[4];
    float specWF[4];   // Specular mode: F0 rgb, on
    float fres90[4];   // F90 rgb (Fresnel)
};
struct GridVertex { float pos[3]; float col[4]; };

void RenderTarget::release() {
    safeRelease(msaaRTV); safeRelease(msaaColor);
    safeRelease(colorSRV); safeRelease(colorRTV); safeRelease(color);
    safeRelease(depthDSV); safeRelease(depthSRV); safeRelease(depth);
    safeRelease(depth1DSV); safeRelease(depth1);
    safeRelease(staging);
    width = height = 0; samples = 1;
}

bool Renderer::compileShaders(std::string& error) {
    auto compile = [&](const char* entry, const char* target, ID3DBlob** out) -> bool {
        UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
        std::vector<char> bytes;
        std::string err;
        if (!shadercache::compile(kShaderSource, entry, target, flags, bytes, err)) {
            error = std::string("Shader compile failed (") + entry + "):\n" + err;
            return false;
        }
        if (FAILED(D3DCreateBlob(bytes.size(), out)) || !*out) { error = "Out of memory loading shaders"; return false; }
        std::memcpy((*out)->GetBufferPointer(), bytes.data(), bytes.size());
        return true;
    };
    auto vs = [&](const char* entry, ID3D11VertexShader** vsOut, ID3DBlob** keep) -> bool {
        ID3DBlob* blob = nullptr;
        if (!compile(entry, "vs_5_0", &blob)) return false;
        m_device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, vsOut);
        if (keep) *keep = blob; else blob->Release();
        return true;
    };
    auto ps = [&](const char* entry, ID3D11PixelShader** psOut) -> bool {
        ID3DBlob* blob = nullptr;
        if (!compile(entry, "ps_5_0", &blob)) return false;
        m_device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, psOut);
        blob->Release();
        return true;
    };

    ID3DBlob* meshBlob = nullptr;
    ID3DBlob* gridBlob = nullptr;
    ID3DBlob* jointBlob = nullptr;
    if (!vs("VSJoint", &m_vsJoint, &jointBlob)) return false;
    if (!ps("PSJoint", &m_psJoint)) return false;
    if (!vs("VSFullscreen", &m_vsFullscreen, nullptr)) return false;
    if (!ps("PSFloor", &m_psFloor) || !ps("PSLines", &m_psLines) || !ps("PSInfiniteGrid", &m_psInfGrid)) return false;
    if (!vs("VSWire", &m_vsWire, nullptr) || !ps("PSWire", &m_psWire) || !ps("PSComposite", &m_psComposite) || !ps("PSChroma", &m_psChroma)) return false;
    if (!ps("PSFilter", &m_psFilter) || !ps("PSDof", &m_psDof) || !ps("PSFlare", &m_psFlare)) return false;
    if (!ps("PSMoments", &m_psMoments)) return false;
    if (!vs("VSMain", &m_vsMain, &meshBlob)) return false;
    if (!vs("VSShadow", &m_vsShadow, nullptr)) return false;
    if (!vs("VSOutline", &m_vsOutline, nullptr)) return false;
    if (!vs("VSGrid", &m_vsGrid, &gridBlob)) return false;
    if (!vs("VSGround", &m_vsGround, nullptr)) return false;
    if (!vs("VSBackground", &m_vsBg, nullptr)) return false;
    if (!ps("PSMain", &m_psMain) || !ps("PSShadow", &m_psShadow) || !ps("PSOutline", &m_psOutline) ||
        !ps("PSGrid", &m_psGrid) || !ps("PSGround", &m_psGround) || !ps("PSBackground", &m_psBg))
        return false;

    const D3D11_INPUT_ELEMENT_DESC meshLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    m_device->CreateInputLayout(meshLayout, 6, meshBlob->GetBufferPointer(), meshBlob->GetBufferSize(), &m_layoutMesh);
    const D3D11_INPUT_ELEMENT_DESC gridLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    m_device->CreateInputLayout(gridLayout, 2, gridBlob->GetBufferPointer(), gridBlob->GetBufferSize(), &m_layoutGrid);
    const D3D11_INPUT_ELEMENT_DESC jointLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    m_device->CreateInputLayout(jointLayout, 3, jointBlob->GetBufferPointer(), jointBlob->GetBufferSize(), &m_layoutJoint);
    meshBlob->Release();
    gridBlob->Release();
    jointBlob->Release();
    return m_layoutMesh && m_layoutGrid && m_layoutJoint;
}

bool Renderer::init(ID3D11Device* device, ID3D11DeviceContext* context, std::string& error) {
    static_assert(sizeof(Vertex) == 72, "Vertex layout must match the input layout");
    static_assert(sizeof(FrameCB) % 16 == 0, "cbuffer size");
    m_device = device;
    m_ctx = context;

    // GPU name for the status bar.
    IDXGIDevice* dxgiDevice = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice))) {
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter))) {
            DXGI_ADAPTER_DESC desc;
            if (SUCCEEDED(adapter->GetDesc(&desc))) {
                char name[256];
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr);
                gpuName = name;
            }
            adapter->Release();
        }
        dxgiDevice->Release();
    }

    if (!compileShaders(error)) return false;
    startRtCompile();   // the ray tracer compiles in the background, so it is ready before it is needed

    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(FrameCB);
    device->CreateBuffer(&bd, nullptr, &m_frameCB);
    bd.ByteWidth = sizeof(DrawCB);
    device->CreateBuffer(&bd, nullptr, &m_drawCB);

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.FrontCounterClockwise = TRUE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    rd.CullMode = D3D11_CULL_BACK;  device->CreateRasterizerState(&rd, &m_rsBack);
    rd.CullMode = D3D11_CULL_NONE;  device->CreateRasterizerState(&rd, &m_rsNone);
    rd.CullMode = D3D11_CULL_FRONT; device->CreateRasterizerState(&rd, &m_rsFront);
    rd.FillMode = D3D11_FILL_WIREFRAME;
    rd.AntialiasedLineEnable = TRUE;
    device->CreateRasterizerState(&rd, &m_rsWire);
    rd.FillMode = D3D11_FILL_SOLID;
    rd.AntialiasedLineEnable = FALSE;
    rd.CullMode = D3D11_CULL_NONE;
    rd.MultisampleEnable = FALSE;
    rd.SlopeScaledDepthBias = 1.5f;
    device->CreateRasterizerState(&rd, &m_rsShadow);

    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS;
    device->CreateDepthStencilState(&dd, &m_dsWrite);
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dd, &m_dsRead);
    dd.DepthEnable = FALSE;
    device->CreateDepthStencilState(&dd, &m_dsOff);

    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&bl, &m_blendAlpha);
    D3D11_BLEND_DESC a2c = {};
    a2c.AlphaToCoverageEnable = TRUE;
    a2c.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&a2c, &m_blendA2C);
    D3D11_BLEND_DESC nc = {};
    nc.RenderTarget[0].RenderTargetWriteMask = 0;
    device->CreateBlendState(&nc, &m_blendNoColor);

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 4;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    device->CreateSamplerState(&sd, &m_sampLinear);
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
    sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sd.MaxAnisotropy = 1;
    device->CreateSamplerState(&sd, &m_sampShadow);
    D3D11_SAMPLER_DESC cl = {};
    cl.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    cl.AddressU = cl.AddressV = cl.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    cl.MaxLOD = D3D11_FLOAT32_MAX;
    cl.ComparisonFunc = D3D11_COMPARISON_NEVER;
    device->CreateSamplerState(&cl, &m_sampClamp);

    // 1x1 white texture for untextured materials.
    {
        uint32_t white = 0xffffffff;
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = td.Height = 1; td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init = { &white, 4, 0 };
        ID3D11Texture2D* tex = nullptr;
        device->CreateTexture2D(&td, &init, &tex);
        device->CreateShaderResourceView(tex, nullptr, &m_whiteTex);
        tex->Release();
    }
    ensureShadowMap(2048);

    // Unit sphere for material balls (UV sphere with tangents along U)
    {
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        const int SU = 64, SV = 40;
        for (int y = 0; y <= SV; y++)
            for (int x = 0; x <= SU; x++) {
                float u = (float)x / SU, w = (float)y / SV;
                float phi = u * 2 * kPi, th = w * kPi;
                Vertex vx = {};
                Vec3 n(std::sin(th) * std::sin(phi), std::cos(th), std::sin(th) * std::cos(phi));
                vx.pos[0] = n.x; vx.pos[1] = n.y; vx.pos[2] = n.z;
                vx.nrm[0] = n.x; vx.nrm[1] = n.y; vx.nrm[2] = n.z;
                vx.uv[0] = u * 2.0f; vx.uv[1] = w;
                vx.weights[0] = 1;
                vx.tan[0] = std::cos(phi); vx.tan[1] = 0; vx.tan[2] = -std::sin(phi); vx.tan[3] = 1;
                v.push_back(vx);
            }
        for (int y = 0; y < SV; y++)
            for (int x = 0; x < SU; x++) {
                uint32_t a = y * (SU + 1) + x, b = a + 1, c = a + (SU + 1), d = c + 1;
                idx.insert(idx.end(), { a, c, b, b, c, d });
            }
        D3D11_BUFFER_DESC bd2 = {};
        bd2.Usage = D3D11_USAGE_IMMUTABLE;
        bd2.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd2.ByteWidth = (UINT)(v.size() * sizeof(Vertex));
        D3D11_SUBRESOURCE_DATA init = { v.data(), 0, 0 };
        device->CreateBuffer(&bd2, &init, &m_ballVB);
        bd2.BindFlags = D3D11_BIND_INDEX_BUFFER;
        bd2.ByteWidth = (UINT)(idx.size() * 4);
        init.pSysMem = idx.data();
        device->CreateBuffer(&bd2, &init, &m_ballIB);
        m_ballIndexCount = (UINT)idx.size();
    }
    return true;
}

void Renderer::shutdown() {
    releaseScene();
    safeRelease(m_vsMain); safeRelease(m_vsShadow); safeRelease(m_vsOutline);
    safeRelease(m_vsGrid); safeRelease(m_vsGround); safeRelease(m_vsBg);
    safeRelease(m_psMain); safeRelease(m_psShadow); safeRelease(m_psOutline);
    safeRelease(m_psGrid); safeRelease(m_psGround); safeRelease(m_psBg);
    safeRelease(m_layoutMesh); safeRelease(m_layoutGrid); safeRelease(m_layoutJoint);
    safeRelease(m_vsJoint); safeRelease(m_psJoint); safeRelease(m_jointVB);
    safeRelease(m_vsFloor); safeRelease(m_psFloor); safeRelease(m_psLines); safeRelease(m_lineVB); safeRelease(m_ovVB); m_ovCapacity = 0;
    safeRelease(m_vsFullscreen); safeRelease(m_psInfGrid);
    safeRelease(m_frameCB); safeRelease(m_drawCB);
    safeRelease(m_paletteSRV); safeRelease(m_palette);
    safeRelease(m_rsBack); safeRelease(m_rsNone); safeRelease(m_rsFront); safeRelease(m_rsShadow);
    safeRelease(m_dsWrite); safeRelease(m_dsRead); safeRelease(m_dsOff);
    safeRelease(m_blendAlpha);
    safeRelease(m_sampLinear); safeRelease(m_sampShadow);
    safeRelease(m_shadowSRV); safeRelease(m_shadowDSV); safeRelease(m_shadowTex);
    safeRelease(m_momSRV); safeRelease(m_momRTV); safeRelease(m_momTex); safeRelease(m_psMoments); safeRelease(m_sssLutSRV); safeRelease(m_compCB);
    safeRelease(m_whiteTex);
    safeRelease(m_gridVB);
    safeRelease(m_envSRV); safeRelease(m_vsWire); safeRelease(m_psWire); safeRelease(m_psComposite);
    safeRelease(m_rsWire); safeRelease(m_blendA2C); safeRelease(m_blendNoColor); safeRelease(m_sampClamp);
    safeRelease(m_ballVB); safeRelease(m_ballIB);
    safeRelease(m_psChroma); safeRelease(m_psFilter); safeRelease(m_psDof); safeRelease(m_psFlare); safeRelease(m_postSRV); safeRelease(m_postTex); safeRelease(m_behindSRV); safeRelease(m_behindTex);
    safeRelease(m_csTrace); safeRelease(m_rtCB);
    for (SBuf* b : { &m_rtNodes, &m_rtTris, &m_rtAttr, &m_rtMats }) { safeRelease(b->srv); safeRelease(b->buf); b->capacity = 0; }
    safeRelease(m_rtAccumUAV); safeRelease(m_rtAccumSRV); safeRelease(m_rtAccum);
    rtReleaseDenoise();
    safeRelease(m_rtBaseArr); safeRelease(m_rtDataArr);
}

void Renderer::releaseScene() {
    for (DynVB& d : m_clothVB) safeRelease(d.buf);
    m_clothVB.clear();
    for (GpuMesh& m : m_meshes) { safeRelease(m.vb); safeRelease(m.ib); safeRelease(m.wib); safeRelease(m.smearSRV); safeRelease(m.smear); releaseDisplaced(m); }
    m_meshes.clear();
    for (auto*& t : m_textures) safeRelease(t);
    m_textures.clear();
    m_texUdim.clear();
    safeRelease(m_rtBaseArr); safeRelease(m_rtDataArr);
    m_rtSlice.clear(); m_rtTexKey = 0; m_rtTexScene = nullptr;
    m_rtGeoHash = 0; m_rtSourceTris = 0; m_rtSamples = 0;
}

void Renderer::uploadScene(const Scene& scene) {
    releaseScene();
    for (const Mesh& mesh : scene.meshes) {
        GpuMesh g;
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.ByteWidth = (UINT)(mesh.vertices.size() * sizeof(Vertex));
        D3D11_SUBRESOURCE_DATA init = { mesh.vertices.data(), 0, 0 };
        m_device->CreateBuffer(&bd, &init, &g.vb);
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        bd.ByteWidth = (UINT)(mesh.indices.size() * sizeof(uint32_t));
        init.pSysMem = mesh.indices.data();
        m_device->CreateBuffer(&bd, &init, &g.ib);
        createWireBuffer(mesh, g);
        m_meshes.push_back(g);
    }
    for (size_t mi = 0; mi < scene.meshes.size(); mi++) uploadSmearMask(scene, (int)mi);

    for (const TextureData& t : scene.textures) { m_textures.push_back(makeTexture(t)); m_texUdim.push_back(t.udimCols > 0 ? (t.udimCols | (t.udimRows << 8)) : 0); }
}

void Renderer::uploadNewTextures(const Scene& scene) {
    for (size_t i = m_textures.size(); i < scene.textures.size(); i++) {
        m_textures.push_back(makeTexture(scene.textures[i]));
        m_texUdim.push_back(scene.textures[i].udimCols > 0 ? (scene.textures[i].udimCols | (scene.textures[i].udimRows << 8)) : 0);
    }
}

// ---- Height / Vector displacement: a subdivided, displaced copy of the mesh (Displace.cpp)
void Renderer::releaseDisplaced(GpuMesh& g) {
    safeRelease(g.dvb); safeRelease(g.dib);
    g.dverts.clear(); g.dverts.shrink_to_fit(); g.dindices.clear(); g.dindices.shrink_to_fit();
    g.partStart.clear(); g.partCount.clear();
    g.dispKey = 0;
}

void Renderer::rebuildDisplaced(const Scene& scene, int mi, GpuMesh& g, uint64_t key) {
    releaseDisplaced(g);
    g.dispKey = key;
    g.dispTime = (double)GetTickCount64() / 1000.0;
    m_rtGeoHash = 0;
    if (!key) return;
    DisplacedMesh d;
    if (!buildDisplacedMesh(scene, mi, d) || d.vertices.empty() || d.indices.empty()) return;
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = (UINT)(d.vertices.size() * sizeof(Vertex));
    D3D11_SUBRESOURCE_DATA init = { d.vertices.data(), 0, 0 };
    if (FAILED(m_device->CreateBuffer(&bd, &init, &g.dvb))) return;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = (UINT)(d.indices.size() * sizeof(uint32_t));
    init.pSysMem = d.indices.data();
    if (FAILED(m_device->CreateBuffer(&bd, &init, &g.dib))) { safeRelease(g.dvb); return; }
    g.dverts = std::move(d.vertices); g.dindices = std::move(d.indices);
    g.partStart = std::move(d.partStart); g.partCount = std::move(d.partCount);
}

void Renderer::updateDisplacement(const Scene& scene) {
    const double now = (double)GetTickCount64() / 1000.0;
    const bool dragging = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    for (size_t mi = 0; mi < scene.meshes.size() && mi < m_meshes.size(); mi++) {
        GpuMesh& g = m_meshes[mi];
        const uint64_t key = displacementKey(scene, (int)mi);
        if (key == g.dispKey) continue;
        // while a slider is being dragged, at most a few rebuilds a second (the last one lands on release)
        if (key && g.dispKey && dragging && now - g.dispTime < 0.25) continue;
        rebuildDisplaced(scene, (int)mi, g, key);
    }
}

void Renderer::refreshTexture(const Scene& scene, int i) {
    if (i < 0 || i >= (int)scene.textures.size()) return;
    while ((int)m_textures.size() <= i) m_textures.push_back(nullptr);
    safeRelease(m_textures[i]);
    m_textures[i] = makeTexture(scene.textures[i]);
}

ID3D11ShaderResourceView* Renderer::makeTexture(const TextureData& t) {
    // Colour maps are sRGB; normal / roughness / metallic / AO maps hold linear data.
    DXGI_FORMAT fmt = t.srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    UINT support = 0;
    m_device->CheckFormatSupport(fmt, &support);
    const bool canMip = (support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN) != 0;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = t.width; td.Height = t.height;
    td.MipLevels = canMip ? 0 : 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (canMip ? D3D11_BIND_RENDER_TARGET : 0);
    td.MiscFlags = canMip ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    if (t.width > 0 && SUCCEEDED(m_device->CreateTexture2D(&td, nullptr, &tex))) {
        m_ctx->UpdateSubresource(tex, 0, nullptr, t.rgba.data(), t.width * 4, 0);
        m_device->CreateShaderResourceView(tex, nullptr, &srv);
        if (canMip && srv) m_ctx->GenerateMips(srv);
        tex->Release();
    }
    return srv;
}

void Renderer::ensureShadowMap(int size) {
    if (size == m_shadowSize && m_shadowTex) return;
    safeRelease(m_shadowSRV); safeRelease(m_shadowDSV); safeRelease(m_shadowTex);
    safeRelease(m_momSRV); safeRelease(m_momRTV); safeRelease(m_momTex);
    {
        // the moments: at most 2048 wide (RGBA32F; plenty for the soft part - the sharp part reads the depth)
        const int ms = std::min(size, 2048);
        int mips = 1; while ((ms >> mips) >= 8) mips++;
        D3D11_TEXTURE2D_DESC md = {};
        md.Width = md.Height = ms;
        md.MipLevels = mips; md.ArraySize = 1;
        md.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        md.SampleDesc.Count = 1;
        md.Usage = D3D11_USAGE_DEFAULT;
        md.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        md.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (SUCCEEDED(m_device->CreateTexture2D(&md, nullptr, &m_momTex))) {
            m_device->CreateRenderTargetView(m_momTex, nullptr, &m_momRTV);
            m_device->CreateShaderResourceView(m_momTex, nullptr, &m_momSRV);
            m_momSize = ms;
        }
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = size;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    m_device->CreateTexture2D(&td, nullptr, &m_shadowTex);
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv = {};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    m_device->CreateDepthStencilView(m_shadowTex, &dsv, &m_shadowDSV);
    D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1;
    m_device->CreateShaderResourceView(m_shadowTex, &srv, &m_shadowSRV);
    m_shadowSize = size;
}

int Renderer::ensureTarget(RenderTarget& rt, int width, int height, int samples) {
    width = std::max(16, width);
    height = std::max(16, height);
    samples = std::clamp(samples, 1, 8);
    while (samples > 1) {
        UINT q1 = 0, q2 = 0;
        m_device->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, samples, &q1);
        m_device->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, samples, &q2);
        if (q1 > 0 && q2 > 0) break;
        samples /= 2;
    }
    if (rt.color && rt.width == width && rt.height == height && rt.samples == samples) return samples;
    rt.release();
    rt.width = width; rt.height = height; rt.samples = samples;

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = width; td.Height = height;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    m_device->CreateTexture2D(&td, nullptr, &rt.color);
    m_device->CreateRenderTargetView(rt.color, nullptr, &rt.colorRTV);
    m_device->CreateShaderResourceView(rt.color, nullptr, &rt.colorSRV);

    if (samples > 1) {
        td.SampleDesc.Count = samples;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        m_device->CreateTexture2D(&td, nullptr, &rt.msaaColor);
        m_device->CreateRenderTargetView(rt.msaaColor, nullptr, &rt.msaaRTV);
    }
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = samples;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    m_device->CreateTexture2D(&td, nullptr, &rt.depth);
    {
        D3D11_DEPTH_STENCIL_VIEW_DESC dd = {};
        dd.Format = DXGI_FORMAT_D32_FLOAT;
        dd.ViewDimension = samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        m_device->CreateDepthStencilView(rt.depth, &dd, &rt.depthDSV);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.Format = DXGI_FORMAT_R32_FLOAT;
        sd.ViewDimension = samples > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(rt.depth, &sd, &rt.depthSRV);
    }
    return samples;
}

static Vec3 lightDirection(const LightSettings& l, float extraYaw) {
    float yaw = (l.yaw + extraYaw) * kPi / 180.0f;
    float pitch = l.pitch * kPi / 180.0f;
    return normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
}

// Sets the material constants and textures for one draw.
void Renderer::bindMaterial(const Material& mat, const RenderSettings& s, int passI, uint32_t base) {
    const Pass pass = (Pass)passI;
    const float accent[3] = { 1.0f, 0.62f, 0.15f };
    auto texOk = [&](int t) { return t >= 0 && t < (int)m_textures.size() && m_textures[t]; };
    // a map switched off in the material editor counts as no map
    auto mapOn = [&](int t, int bit) { return texOk(t) && !(mat.texOff & (1u << bit)); };
    bool hasTex = mat.useTexture && mapOn(mat.texture, TexBase);
    float texMode = hasTex ? 1.0f : 0.0f;
    if (hasTex && !s.textures) texMode = mat.alphaCutout ? 2.0f : 0.0f;
    ID3D11ShaderResourceView* extra[7] = { m_whiteTex, m_whiteTex, m_whiteTex, m_whiteTex, m_whiteTex, m_whiteTex, m_whiteTex };
    const int slots[7] = { TexNormal, TexORM, TexRoughness, TexMetallic, TexAO, TexEmissive, TexOpacity };
    const uint32_t bits[7] = { 1, 2, 4, 8, 16, 32, 128 };
    uint32_t texFlags = 0;
    if (mat.useTexture)
        for (int k = 0; k < 7; k++)
            if (mapOn(mat.tex[slots[k]], slots[k])) { extra[k] = m_textures[mat.tex[slots[k]]]; texFlags |= bits[k]; }
    if (!mat.alphaCutout && mat.opacity >= 0.999f) texFlags &= ~128u;
    if (mat.normalFlipY) texFlags |= 64;
    if (mat.normalFlip & 1) texFlags |= 256;
    if (mat.normalFlip & 2) texFlags |= 512;
    if (s.clay) texFlags &= (1 | 16 | 128);
    // Scatter / translucency / fuzz maps (t13-t15) and the channel each single-value map reads
    ID3D11ShaderResourceView* extra2[3] = { m_whiteTex, m_whiteTex, m_whiteTex };
    uint32_t mapFlags = 0;
    {
        const int slots2[3] = { TexSubsurface, TexTranslucency, TexSheen };
        if (mat.useTexture && !s.clay)
            for (int k = 0; k < 3; k++)
                if (mapOn(mat.tex[slots2[k]], slots2[k])) { extra2[k] = m_textures[mat.tex[slots2[k]]]; mapFlags |= 1u << k; }
    }
    uint32_t chan = 0;
    {
        const int chSlots[6] = { TexRoughness, TexMetallic, TexAO, TexOpacity, TexTranslucency, TexSheen };
        for (int k = 0; k < 6; k++) chan |= (uint32_t)(mat.texChannel[chSlots[k]] & 3) << (k * 2);
    }
    // parallax height map (t16), detail normal map (t17) and its mask (t20); inverted single-value maps
    ID3D11ShaderResourceView* extra3[2] = { m_whiteTex, m_whiteTex };
    ID3D11ShaderResourceView* detailMask = m_whiteTex;
    uint32_t flags2 = 0, invert = 0;
    if (mat.useTexture && !s.clay) {
        if (mat.displacement == 1 && mapOn(mat.texHeight, TexExtraHeight) && mat.pomDepth > 0.0f) { extra3[0] = m_textures[mat.texHeight]; flags2 |= 1; }
        if (mat.detailOn && mapOn(mat.texDetail, TexExtraDetail)) {
            extra3[1] = m_textures[mat.texDetail]; flags2 |= 2;
            if (mapOn(mat.texDetailMask, TexExtraDetailMask)) { detailMask = m_textures[mat.texDetailMask]; flags2 |= 4; }
            if (mat.detailFlipY) flags2 |= 8;
        }
    }
    {
        const int chSlots[6] = { TexRoughness, TexMetallic, TexAO, TexOpacity, TexTranslucency, TexSheen };
        for (int k = 0; k < 6; k++) if (mat.texInvert & (1u << chSlots[k])) invert |= 1u << k;
        if (mat.glossMap) invert ^= 1u;   // a gloss map reads as 1 - roughness
    }
    // Texture module: UDIM atlases (per map) and triplanar; reflection lobe extras
    uint32_t udimMask = 0; int udimCols = 0, udimRows = 0;
    {
        auto udimOf = [&](int t, int bit) {
            if (!texOk(t) || t >= (int)m_texUdim.size() || !m_texUdim[t]) return;
            udimMask |= 1u << bit;
            udimCols = std::max(udimCols, m_texUdim[t] & 255); udimRows = std::max(udimRows, m_texUdim[t] >> 8);
        };
        udimOf(mat.texture, TexBase);
        for (int k = 1; k < TexSlotCount; k++) udimOf(mat.tex[k], k);
        udimOf(mat.texDetailMask, TexExtraDetailMask); udimOf(mat.texAnisoDir, TexExtraAniso);
    }
    ID3D11ShaderResourceView* anisoMap = m_whiteTex;
    uint32_t lobe = 0;
    if (!s.clay && mat.shading == 0) {
        if (mat.reflectionLobe == 1) {
            lobe |= 1;
            if (mat.useTexture && mapOn(mat.texAnisoDir, TexExtraAniso)) { anisoMap = m_textures[mat.texAnisoDir]; lobe |= 8; if (mat.anisoSwapXY) lobe |= 16; }
        }
        if (mat.reflectionLobe == 2) lobe |= 2;
    }
    if (!s.clay && mat.emissionMode == 3) lobe |= 4;
    const bool cut = mat.alphaCutout || mat.shading == 2;
    float alphaMode = cut ? ((mat.alphaToCoverage && pass == Pass::Main) ? 2.0f : 1.0f) : 0.0f;
    if (pass == Pass::Transparent) alphaMode = 3.0f;
    const bool checker = m_checker && (pass == Pass::Main || pass == Pass::Transparent) && m_curMesh && m_curMesh->stage == 0;
    if (checker) { texMode = 1.0f; texFlags &= 1 | 64 | 256 | 512; mapFlags = 0; }
    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(m_ctx->Map(m_drawCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        DrawCB* cb = (DrawCB*)map.pData;
        materialShownColor(mat, cb->baseColor);
        if (checker) { cb->baseColor[0] = cb->baseColor[1] = cb->baseColor[2] = 1.0f; }
        cb->material[0] = mat.roughness;
        cb->material[1] = mat.metallic;
        if (s.clay && !checker) {
            cb->baseColor[0] = s.clayColor[0]; cb->baseColor[1] = s.clayColor[1]; cb->baseColor[2] = s.clayColor[2];
            cb->material[0] = clayRoughActual(s.clayRoughness); cb->material[1] = 0.0f;
            texMode = (hasTex && mat.alphaCutout) ? 2.0f : 0.0f;
        }
        if (pass == Pass::Outline) {
            const bool own = m_curMesh && m_curMesh->outlineMode == 2;
            std::memcpy(cb->baseColor, own ? m_curMesh->outlineColor : s.outlineColor, sizeof(float) * 3);
            cb->material[0] = s.outlineWidth * (own ? m_curMesh->outlineWidth : 1.0f);
        } else if (pass == Pass::Selection) {
            std::memcpy(cb->baseColor, accent, sizeof(accent));
            cb->material[0] = 2.5f;
        } else if (pass == Pass::Wire) {
            std::memcpy(cb->baseColor, s.wireColor, sizeof(float) * 3);
            cb->baseColor[3] = s.wireframe == 2 ? std::min(1.0f, s.wireOpacity * 2.0f) : s.wireOpacity;
            if (m_wireHidden) cb->baseColor[3] *= 0.4f;
        }
        cb->material[2] = texMode;
        cb->material[3] = alphaMode;
        if (pass == Pass::Transparent) cb->baseColor[3] *= std::clamp(mat.opacity, 0.0f, 1.0f);
        cb->info[0] = base; cb->info[1] = m_curSmear ? 1u : 0u; cb->info[2] = cb->info[3] = 0;
        cb->material2[0] = s.clay ? 0.6f : mat.specular;
        cb->material2[1] = mat.normalStrength;
        cb->material2[2] = mat.aoStrength;
        cb->material2[3] = mat.subsurfaceRadius / 0.35f * 0.001f;   // Scatter Depth, metres
        cb->emissive[0] = mat.emissive[0]; cb->emissive[1] = mat.emissive[1]; cb->emissive[2] = mat.emissive[2];
        cb->emissive[3] = s.clay ? 0.0f : mat.emissiveStrength;
        cb->coat[0] = s.clay ? 0.0f : mat.coat; cb->coat[1] = mat.coatRoughness;
        cb->coat[2] = s.clay ? 0.0f : mat.subsurface; cb->coat[3] = mat.alphaThreshold;
        cb->subsurface[0] = mat.subsurfaceColor[0]; cb->subsurface[1] = mat.subsurfaceColor[1];
        cb->subsurface[2] = mat.subsurfaceColor[2]; cb->subsurface[3] = s.clay ? (mat.shading == 2 ? 2.0f : 0.0f) : (float)mat.shading;
        cb->texFlags[0] = texFlags; cb->texFlags[1] = cb->texFlags[2] = cb->texFlags[3] = 0;
        cb->hair[0] = mat.hairShift; cb->hair[1] = mat.hairShift2; cb->hair[2] = mat.hairSecondary;
        cb->hair[3] = mat.hairDirection == 1 ? 1.0f : 0.0f;
        auto set4 = [](float* d, float a, float b, float c, float e) { d[0] = a; d[1] = b; d[2] = c; d[3] = e; };
        set4(cb->sh0, mat.shStrands, mat.shGroove, s.clay ? 0.0f : mat.shShine, mat.shShineSharp);
        set4(cb->sh1, mat.shCut, mat.shCutVariation, mat.shCutPointy, mat.shGradientPos);
        set4(cb->sh2, mat.shGradientSoft, mat.shFlipV ? 1.0f : 0.0f, s.clay ? 0.0f : mat.shColorVariation, (mat.shGradient && !s.clay) ? 1.0f : 0.0f);
        set4(cb->shineCol, mat.shShineColor[0], mat.shShineColor[1], mat.shShineColor[2], s.clay ? 0.0f : mat.fresnel);
        set4(cb->rootCol, mat.shRootColor[0], mat.shRootColor[1], mat.shRootColor[2], mat.fresnelPower);
        set4(cb->tipCol, mat.shTipColor[0], mat.shTipColor[1], mat.shTipColor[2], mat.shDebug ? 1.0f : 0.0f);
        set4(cb->fresnelCol, mat.specFresnelColor[0], mat.specFresnelColor[1], mat.specFresnelColor[2], mat.anisoAngle * 3.14159265f / 180.0f);
        set4(cb->sheen, mat.sheenColor[0], mat.sheenColor[1], mat.sheenColor[2], s.clay ? 0.0f : mat.sheen);
        set4(cb->film, s.clay ? 0.0f : mat.thinFilm, mat.thinFilmThickness, mat.thinFilmIOR, mat.sheenRoughness);
        set4(cb->trans, mat.translucencyColor[0], mat.translucencyColor[1], mat.translucencyColor[2], s.clay ? 0.0f : mat.translucency * (1.0f - mat.metallic));
        set4(cb->trans2, std::max(0.001f, mat.translucencyDepth), mat.sssMask,
             (float)((mat.fuzzMaskGloss ? 1 : 0) | (mat.sssMaskAlbedoAlpha ? 2 : 0) | (mat.sssMaskInvert ? 4 : 0)), 0);
        cb->texChan[0] = chan; cb->texChan[1] = mapFlags; cb->texChan[2] = cb->texChan[3] = 0;
        set4(cb->glass, (s.clay || pass != Pass::Transparent) ? 0.0f : std::clamp(mat.transmission, 0.0f, 1.0f), std::max(1.0f, mat.ior), mat.dispersion, mat.roughness);
        set4(cb->glassCol, mat.glassTint[0], mat.glassTint[1], mat.glassTint[2], mat.thinGlass ? 0.0f : std::max(1e-4f, mat.glassDepth));   // w: how deep the bend reaches (0: thin)
        const float rot = mat.uvRotation * kPi / 180.0f;
        set4(cb->uvXf, mat.uvScale[0], mat.uvScale[1], mat.uvOffset[0], mat.uvOffset[1]);
        set4(cb->uvRot, std::cos(rot), std::sin(rot), mat.detailScale[0], mat.detailScale[1]);
        set4(cb->pom, mat.pomDepth, mat.pomDepthCenter, mat.pomContrast, mat.pomContrastCenter);
        static const float steps[4] = { 8, 16, 32, 64 };
        set4(cb->pom2, mat.pomOffset, steps[std::clamp(mat.pomQuality, 0, 3)], mat.detailStrength, 0);
        cb->texFlags2[0] = checker ? 0u : flags2;
        cb->texFlags2[1] = invert;
        cb->texFlags2[2] = (uint32_t)(mat.heightChannel & 3) | ((uint32_t)(mat.detailMaskChannel & 3) << 2);
        cb->texFlags2[3] = (!checker && mat.diffusionMode == 2) ? 1u : 0u;   // 1: unlit
        set4(cb->tp, checker ? 0.0f : mat.texMode == 2 ? 1.0f : mat.texMode == 3 ? 2.0f : 0.0f, mat.texMode == 3 ? mat.screenRepeats : mat.triplanarScale, mat.triplanarSharpness, mat.texMode == 3 ? (mat.screenFollow ? 1.0f : 0.0f) : mat.triplanarSpace == 1 ? 1.0f : 0.0f);
        set4(cb->udim, (float)std::max(udimCols, 1), (float)std::max(udimRows, 1), 0, 0);
        cb->texFlags3[0] = checker ? 0u : udimMask; cb->texFlags3[1] = lobe; cb->texFlags3[2] = cb->texFlags3[3] = 0;
        set4(cb->aniso, std::clamp(mat.anisotropy, -1.0f, 1.0f), mat.anisoAngle * kPi / 180.0f, 0, 0);
        set4(cb->glint, mat.glintIntensity, std::clamp(mat.glintDensity, 0.0f, 1.0f), std::max(1.0f, mat.glintScale), mat.glintRoughness);
        {
            const bool sw = mat.reflectivityMode == 2;
            const float f = sw ? mat.specFresnel : 1.0f;
            set4(cb->specWF, mat.specIntensity * mat.specColor[0], mat.specIntensity * mat.specColor[1], mat.specIntensity * mat.specColor[2], sw ? 1.0f : 0.0f);
            set4(cb->fres90, f * (sw ? mat.specFresnelColor[0] : 1.0f), f * (sw ? mat.specFresnelColor[1] : 1.0f), f * (sw ? mat.specFresnelColor[2] : 1.0f), 0);
        }
        m_ctx->Unmap(m_drawCB, 0);
    }
    ID3D11ShaderResourceView* srv = checker ? m_checker : hasTex ? m_textures[mat.texture] : m_whiteTex;
    m_ctx->PSSetShaderResources(0, 1, &srv);
    if (pass == Pass::Main || pass == Pass::Transparent) {
        m_ctx->PSSetShaderResources(3, 7, extra); m_ctx->PSSetShaderResources(13, 3, extra2);
        m_ctx->PSSetShaderResources(16, 2, extra3); m_ctx->PSSetShaderResources(20, 1, &detailMask);
        m_ctx->PSSetShaderResources(21, 1, &anisoMap);
    }
    if (pass == Pass::Shadow) m_ctx->PSSetShaderResources(9, 1, &extra[6]);
    if (pass == Pass::Main) {
        m_ctx->RSSetState((!s.backfaceCulling || mat.doubleSided || cut || (m_curMesh && m_curMesh->twoSided)) ? m_rsNone : m_rsBack);
        m_ctx->OMSetBlendState(alphaMode > 1.5f ? m_blendA2C : nullptr, nullptr, 0xffffffff);
    }
    if (pass == Pass::Transparent) m_ctx->RSSetState(m_transBack ? m_rsFront : m_rsBack);
}

void Renderer::drawMeshes(const Scene& scene, const RenderSettings& s, Pass pass, int onlyInstance, int onlyMesh) {
    UINT stride = sizeof(Vertex), offset = 0;
    for (size_t ii = 0; ii < m_drawBases.size(); ii++) {
        if (onlyInstance >= 0 && (int)ii != onlyInstance) continue;
        for (size_t mi = 0; mi < scene.meshes.size() && mi < m_meshes.size(); mi++) {
            if (onlyMesh >= 0 && (int)mi != onlyMesh) continue;
            const Mesh& mesh = scene.meshes[mi];
            ID3D11Buffer* vb = m_drawVB[ii][mi] ? m_drawVB[ii][mi] : m_meshes[mi].vb;
            if (!mesh.visible || mesh.deleted || !vb) continue;
            if (pass == Pass::Outline && mesh.outlineMode == 1) continue;
            if ((pass == Pass::Shadow || pass == Pass::Outline) && (mesh.stage == 1 || mesh.stage == 4)) continue;
            m_curMesh = &mesh;
            // displaced copy (Height / Vector displacement) unless cloth moves this mesh; wires stay on the cage
            const GpuMesh& gm = m_meshes[mi];
            const bool disp = !m_drawVB[ii][mi] && gm.dvb && gm.dib && pass != Pass::Wire && gm.partStart.size() == mesh.parts.size();
            if (disp) vb = gm.dvb;
            m_curSmear = (!disp && m_meshes[mi].smearCount == mesh.vertices.size()) ? m_meshes[mi].smearSRV : nullptr;
            m_ctx->VSSetShaderResources(18, 1, &m_curSmear);
            m_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
            if (pass == Pass::Wire && m_meshes[mi].wib && !mesh.parts.empty()) {
                m_ctx->IASetIndexBuffer(m_meshes[mi].wib, DXGI_FORMAT_R32_UINT, 0);
                m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
                for (uint32_t base : m_drawBases[ii][mi]) {
                    bindMaterial(scene.materials[mesh.parts[0].material], s, (int)pass, base);
                    m_ctx->DrawIndexed(m_meshes[mi].wireCount, 0, 0);
                }
                m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                continue;
            }
            m_ctx->IASetIndexBuffer(disp ? gm.dib : m_meshes[mi].ib, DXGI_FORMAT_R32_UINT, 0);
            for (uint32_t base : m_drawBases[ii][mi]) {
                for (size_t pi = 0; pi < mesh.parts.size(); pi++) {
                    const MeshPart& part = mesh.parts[pi];
                    const Material& mat = scene.materials[part.material];
                    if (pass == Pass::Outline && (mat.alphaCutout || mat.shading == 2)) continue;
                    const bool seeThrough = mat.opacity < 0.999f || (mat.transmission > 0.001f && !s.clay);
                    if (seeThrough != (pass == Pass::Transparent) && (pass == Pass::Main || pass == Pass::Transparent || pass == Pass::Depth || pass == Pass::Outline)) continue;
                    if (pass == Pass::Shadow && (mat.opacity < 0.5f || (mat.transmission > 0.6f && !s.clay))) continue;
                    bindMaterial(mat, s, (int)pass, base);
                    if (disp) m_ctx->DrawIndexed(gm.partCount[pi], gm.partStart[pi], 0);
                    else m_ctx->DrawIndexed(part.indexCount, part.indexStart, 0);
                }
            }
        }
    }
    if (pass == Pass::Main) m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    m_curSmear = nullptr;
}

void applyBackgroundPreset(RenderSettings& s, int preset) {
    auto set = [&](float t0, float t1, float t2, float b0, float b1, float b2, float vig) {
        s.bgTop[0] = t0; s.bgTop[1] = t1; s.bgTop[2] = t2;
        s.bgBottom[0] = b0; s.bgBottom[1] = b1; s.bgBottom[2] = b2;
        s.vignette = vig;
    };
    s.bgPreset = preset;
    switch (preset) {
    case 0: set(0.13f, 0.125f, 0.125f, 0.15f, 0.15f, 0.15f, 0.35f); break;
    case 1: set(0.66f, 0.67f, 0.70f, 0.46f, 0.47f, 0.50f, 0.3f); break;
    case 2: set(0.22f, 0.22f, 0.22f, 0.70f, 0.695f, 0.68f, 0.12f); break;
    case 3: set(0.012f, 0.020f, 0.040f, 0.19f, 0.225f, 0.285f, 0.35f); break;
    case 5: set(0.17f, 0.17f, 0.18f, 0.21f, 0.21f, 0.22f, 0.3f); break;   // a soft dark grey around the backdrop (not black)
    default: break;
    }
}

// Maya-style joints: a diamond at each joint and a pyramid-like bone to its parent.
void Renderer::buildJoints(const Scene& scene, const std::vector<DrawInstance>& instances, const RenderSettings& s, float sceneRadius) {
    m_jointVerts.clear();
    if (!s.showJoints || scene.joints.empty()) return;
    const float sideColors[3][3] = { { 0.95f, 0.80f, 0.25f },
                                     { 0.25f, 0.50f, 0.98f },
                                     { 0.95f, 0.25f, 0.22f } };
    const float alpha = s.jointsXRay ? 0.85f : 1.0f;
    const float markerR = sceneRadius * 0.012f * s.jointSize;

    auto tri = [&](const Vec3& a, const Vec3& b, const Vec3& c, const float* col) {
        Vec3 n = normalize(cross(b - a, c - a));
        for (const Vec3* p : { &a, &b, &c })
            m_jointVerts.push_back({ { p->x, p->y, p->z }, { n.x, n.y, n.z }, { col[0], col[1], col[2], alpha } });
    };
    for (const DrawInstance& inst : instances)
    for (const Joint& j : scene.joints) {
        if (!inst.nodeWorld) break;
        if (j.owner < 0) continue;
        const std::vector<Mat4>& nodeWorld = *inst.nodeWorld;
        const float* col = sideColors[j.side];
        Vec3 p = inst.root.transformPoint(nodeWorld[j.node].translation());
        // Joint marker: octahedron
        Vec3 ax[6] = { p + Vec3(markerR, 0, 0), p + Vec3(0, markerR, 0), p + Vec3(-markerR, 0, 0),
                       p + Vec3(0, -markerR, 0), p + Vec3(0, 0, markerR), p + Vec3(0, 0, -markerR) };
        for (int k = 0; k < 4; k++) {
            tri(ax[4], ax[k], ax[(k + 1) % 4], col);
            tri(ax[5], ax[(k + 1) % 4], ax[k], col);
        }
        if (j.parent < 0) continue;
        // Bone from parent to this joint
        Vec3 a = inst.root.transformPoint(nodeWorld[scene.joints[j.parent].node].translation());
        Vec3 d = p - a;
        float len = length(d);
        if (len < markerR * 0.5f) continue;
        Vec3 dir = d * (1.0f / len);
        Vec3 helper = std::fabs(dir.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
        Vec3 u = normalize(cross(dir, helper)), v = cross(dir, u);
        float r = std::min(markerR * 0.8f, len * 0.12f);
        Vec3 m = a + d * 0.15f;
        Vec3 ring[4] = { m + u * r, m + v * r, m - u * r, m - v * r };
        const float* pcol = col;
        for (int k = 0; k < 4; k++) {
            tri(a, ring[(k + 1) % 4], ring[k], pcol);
            tri(p, ring[k], ring[(k + 1) % 4], pcol);
        }
    }
    if (m_jointVerts.size() > m_jointCapacity) {
        safeRelease(m_jointVB);
        m_jointCapacity = m_jointVerts.size() * 3 / 2 + 256;
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = (UINT)(m_jointCapacity * sizeof(JointVertex));
        m_device->CreateBuffer(&bd, nullptr, &m_jointVB);
    }
    D3D11_MAPPED_SUBRESOURCE map;
    if (m_jointVB && SUCCEEDED(m_ctx->Map(m_jointVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, m_jointVerts.data(), m_jointVerts.size() * sizeof(JointVertex));
        m_ctx->Unmap(m_jointVB, 0);
    }
}

void Renderer::uploadMesh(const Scene& scene, int mi) {
    if (mi < 0 || mi >= (int)scene.meshes.size() || mi >= (int)m_meshes.size()) return;
    const Mesh& mesh = scene.meshes[mi];
    GpuMesh& g = m_meshes[mi];
    safeRelease(g.vb); safeRelease(g.ib); safeRelease(g.wib); safeRelease(g.smearSRV); safeRelease(g.smear); g.smearCount = 0;
    releaseDisplaced(g);   // rebuilt by updateDisplacement
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = (UINT)(mesh.vertices.size() * sizeof(Vertex));
    D3D11_SUBRESOURCE_DATA init = { mesh.vertices.data(), 0, 0 };
    m_device->CreateBuffer(&bd, &init, &g.vb);
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = (UINT)(mesh.indices.size() * sizeof(uint32_t));
    init.pSysMem = mesh.indices.data();
    m_device->CreateBuffer(&bd, &init, &g.ib);
    createWireBuffer(mesh, g);
    m_rtGeoHash = 0;
    uploadSmearMask(scene, mi);
}

// The painted smear mask, one float per vertex (red of the "smear (painted)" colour set): 0 never smears, 1 smears fully.
void Renderer::uploadSmearMask(const Scene& scene, int mi) {
    if (mi < 0 || mi >= (int)scene.meshes.size() || mi >= (int)m_meshes.size()) return;
    const Mesh& mesh = scene.meshes[mi];
    GpuMesh& g = m_meshes[mi];
    int set = -1;
    for (size_t k = 0; k < mesh.colorSetNames.size(); k++) if (mesh.colorSetNames[k] == "smear (painted)") set = (int)k;
    const size_t nv = mesh.vertices.size(), sets = mesh.colorSetNames.size();
    if (set < 0 || nv == 0 || mesh.colors.size() < nv * sets * 4) { safeRelease(g.smearSRV); safeRelease(g.smear); g.smearCount = 0; return; }
    std::vector<float> w(nv);
    for (size_t v = 0; v < nv; v++) w[v] = mesh.colors[(v * sets + set) * 4];
    if (g.smear && g.smearCount == nv) { m_ctx->UpdateSubresource(g.smear, 0, nullptr, w.data(), 0, 0); return; }
    safeRelease(g.smearSRV); safeRelease(g.smear); g.smearCount = 0;
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(float);
    bd.ByteWidth = (UINT)(nv * sizeof(float));
    D3D11_SUBRESOURCE_DATA init = { w.data(), 0, 0 };
    if (FAILED(m_device->CreateBuffer(&bd, &init, &g.smear))) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = (UINT)nv;
    if (FAILED(m_device->CreateShaderResourceView(g.smear, &sd, &g.smearSRV))) { safeRelease(g.smear); return; }
    g.smearCount = (UINT)nv;
}

// Line list of the polygon edges, so the wireframe shows quads (not the triangles inside them).
void Renderer::createWireBuffer(const Mesh& mesh, GpuMesh& g) {
    g.wib = nullptr; g.wireCount = 0;
    if (mesh.wireIndices.empty()) return;
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = (UINT)(mesh.wireIndices.size() * sizeof(uint32_t));
    D3D11_SUBRESOURCE_DATA init = { mesh.wireIndices.data(), 0, 0 };
    if (SUCCEEDED(m_device->CreateBuffer(&bd, &init, &g.wib))) g.wireCount = (UINT)mesh.wireIndices.size();
}

static void lightFromYawPitch(float yawDeg, float pitchDeg, Vec3& dir) {
    float yaw = yawDeg * kPi / 180.0f, pitch = pitchDeg * kPi / 180.0f;
    dir = normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
}

// Fills the frame constants shared by every raster pass.
void Renderer::writeFrameCB(const RenderSettings& s, const CameraView& cam, int width, int height, const Mat4& lightViewProj,
                            float shadowK, float normalOffset, const Vec3& center, float groundY, float groundRadius,
                            float spacing, float modelSize, bool shadowsOn, bool previewBg) {
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(m_ctx->Map(m_frameCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    FrameCB* f = (FrameCB*)map.pData;
    *f = FrameCB{};
    {
        float focal = 0.012f / std::tan(std::max(0.01f, cam.fovY) * 0.5f);
        float sDist = s.focusDistance > 0.0f ? s.focusDistance : std::max(0.05f, length(center - cam.position));
        float A = focal / std::clamp(s.fStop, 0.7f, 32.0f);
        float k = A * focal / std::max(1e-4f, sDist - focal) / 0.024f * (float)height;
        f->dof = { sDist, k, (float)height * 0.035f, m_curSamples > 1 ? 2.0f : 1.0f };
        f->flare = { s.lensFlare, s.flareThreshold, 0, 0 };
        f->lens0 = { g_lens.bloomColor[0], g_lens.bloomColor[1], g_lens.bloomColor[2], g_lens.bloomSize };
        f->grade0 = { g_lens.ccBrightness, g_lens.ccContrast, g_lens.ccSaturation, g_lens.ccHue * 3.14159265f / 180.0f };
        f->grade1 = { g_lens.ccTemperature, g_lens.ccTint, 0, 0 };
        f->lens1 = { (float)g_lens.flareGhosts, g_lens.flareSpacing, g_lens.flareHalo, g_lens.flareChromatic };
        f->lens2 = { (float)g_lens.flareStreaks, g_lens.flareStreakLength, g_lens.flareStreakAngle * 3.14159265f / 180.0f, g_lens.flareStreakAmount };
        f->lens3 = { g_lens.flareTint[0] + 4.0f * (float)std::clamp(g_lens.bokehBlades, 0, 12), g_lens.flareTint[1], g_lens.flareTint[2], 0 };
        {
            float rot = std::fmod(g_lens.bokehRotation, 360.0f); if (rot < 0) rot += 360.0f;
            f->lens3.w = rot * 3.14159265f / 180.0f + 10.0f * std::floor(std::clamp(g_lens.bokehRoundness, 0.0f, 1.0f) * 99.0f + 0.5f);
        }
        f->bounce = previewBg ? Vec4{ 0, 0, 0, 0 } : m_bounce;
    }
    float extraYaw = s.lightsFollowCamera ? cam.yawDegrees : s.lightsFollowModel ? s.modelYaw : 0.0f;
    Vec3 keyDir = lightDirection(s.key, extraYaw), fillDir = lightDirection(s.fill, extraYaw), rimDir = lightDirection(s.rim, extraYaw);
    f->viewProj = cam.proj * cam.view;
    f->lightViewProj = lightViewProj;
    float pixelScale = cam.ortho ? -(cam.orthoHeight / (float)height) : 2.0f * std::tan(cam.fovY * 0.5f) / (float)height;
    f->cameraPos = { cam.position.x, cam.position.y, cam.position.z, pixelScale };
    f->keyDir = { keyDir.x, keyDir.y, keyDir.z, (s.key.enabled && !s.key.removed) ? s.key.intensity : 0.0f };
    f->keyColor = { s.key.color[0], s.key.color[1], s.key.color[2], 0 };
    f->fillDir = { fillDir.x, fillDir.y, fillDir.z, (s.fill.enabled && !s.fill.removed) ? s.fill.intensity : 0.0f };
    f->fillColor = { s.fill.color[0], s.fill.color[1], s.fill.color[2], 0 };
    f->rimDir = { rimDir.x, rimDir.y, rimDir.z, (s.rim.enabled && !s.rim.removed) ? s.rim.intensity : 0.0f };
    f->rimColor = { s.rim.color[0], s.rim.color[1], s.rim.color[2], 0 };
    {
        const float k = s.skyLighting ? 1.0f : 0.0f;
        f->sky = { s.skyColor[0] * k, s.skyColor[1] * k, s.skyColor[2] * k, s.ambient * k };
        f->groundCol = { s.groundColor[0] * k, s.groundColor[1] * k, s.groundColor[2] * k, 0 };
    }
    f->shading = { s.exposure, (float)s.mode, s.reflections, (s.aces && s.mode == 0) ? 1.0f : 0.0f };
    f->shadowParams = { 1.0f / m_shadowSize, normalOffset, shadowK, shadowsOn ? 1.0f : 0.0f };
    f->toon = { (float)s.toonBands, s.toonSoftness, s.rimWidth, s.specSize };
    f->toonShadow = { s.toonShadowTint[0], s.toonShadowTint[1], s.toonShadowTint[2], s.rimStrength };
    f->outline = { s.outlineColor[0], s.outlineColor[1], s.outlineColor[2], s.outlineWidth };
    f->ground = { groundY, (shadowsOn && s.groundShadow) ? s.groundShadowOpacity : 0.0f, groundRadius, spacing * 40.0f };
    f->bgTop = { s.bgTop[0], s.bgTop[1], s.bgTop[2], s.vignette };
    f->bgBottom = { s.bgBottom[0], s.bgBottom[1], s.bgBottom[2], previewBg ? 1.0f : 0.0f };
    // The floor reaches "floorFog" model sizes before melting into the background (40 = endless).
    // The spotlight's size is separate (pool radius), so a big floor keeps its pool.
    // ...and it goes with the camera: pulled back, the floor reaches further (so the haze keeps spreading
    // out at the same place in the frame, like real atmosphere); close in, it fades sooner
    const float camK = cam.ortho ? 1.0f : std::clamp(length(cam.position - center) / std::max(0.01f, modelSize * 3.0f), 0.6f, 4.0f);
    float fogStart = s.floorFog >= 39.5f ? 1e7f : modelSize * std::max(1.0f, s.floorFog) * 0.6f * camK;
    float fogEnd = s.floorFog >= 39.5f ? 1e7f : modelSize * std::max(1.0f, s.floorFog) * 0.4f * camK;
    f->floor = { std::max(0.01f, s.floorTile), fogStart, fogEnd, (s.floorStyle == 1 && (s.floorMatch == 1 || s.floorLink == 1)) ? 2.0f : (float)s.floorStyle };
    const float* fcol = s.floorLink == 1 ? s.bgBottom : s.floorColor;
    f->floorColor = { fcol[0], fcol[1], fcol[2], s.floorLines };
    f->floorCenter = { center.x, 0, center.z, modelSize * 1.6f };
    f->extra = { s.highlightSoftness, std::max(0.001f, s.toonSpecSoftness), s.textures ? 1.0f : 0.0f, s.floorPool };
    f->invViewProj = inverse(cam.proj * cam.view);
    f->viewport = { (float)width, (float)height, spacing, s.atmosphere };
    bool env = s.hdri && m_envSRV;
    f->env = { env ? 1.0f : 0.0f, s.hdriIntensity, s.hdriRotation * kPi / 180.0f, (env && s.hdriBackground && !previewBg) ? 1.0f : 0.0f };
    int n = 0;
    for (int i = 0; i < s.lightCount && i < kMaxExtraLights; i++) {
        const ExtraLight& l = s.lights[i];
        if (!l.enabled || l.intensity <= 0) continue;
        Vec3 d;
        lightFromYawPitch(l.yaw, l.pitch, d);
        float outer = std::cos(std::clamp(l.spotAngle, 1.0f, 179.0f) * 0.5f * kPi / 180.0f);
        float inner = std::cos(std::clamp(l.spotAngle * (1.0f - l.spotBlend), 0.5f, 179.0f) * 0.5f * kPi / 180.0f);
        f->lightPos[n] = { l.pos[0], l.pos[1], l.pos[2], (float)l.type };
        f->lightDir[n] = { d.x, d.y, d.z, outer };
        f->lightCol[n] = { l.color[0] * l.intensity, l.color[1] * l.intensity, l.color[2] * l.intensity, l.range };
        f->lightPar[n] = { inner, l.radius, 0, 0 };
        n++;
    }
    f->lightInfo = { (float)n, s.hdriBlur, s.wireOpacity, previewBg ? 0.0f : s.chromatic };
    float scale = std::clamp(s.rtScale, 0.25f, 1.0f);
    f->rtInfo = { (float)std::max(8, (int)(width * scale)), (float)std::max(8, (int)(height * scale)), s.gridOpacity, s.gridReach };
    f->smear = { m_smearOn ? s.smearStrength : 0.0f, s.smearThreshold, s.smearJagged, (float)m_smearOffset };
    f->smear2 = { s.smearDensity, s.smearLength, 0, 0 };
    auto lin = [](float c) { return std::pow(std::max(c, 0.0f), 2.2f); };
    f->toonRim = { lin(s.toonRimColor[0]), lin(s.toonRimColor[1]), lin(s.toonRimColor[2]), s.rimSoftness };
    f->outlineX = { s.outlineWobble, s.outlineWobbleScale, s.outlineEverywhere ? 1.0f : 0.0f, s.outlineDepthThin };
    f->filter = { (float)s.filter, s.filterStrength, s.filterSize, s.filterLevels };
    f->filter2 = { s.bloom, s.bloomThreshold, s.paperGrain, s.inkTint };
    f->filterTint = { lin(s.filterTint[0]), lin(s.filterTint[1]), lin(s.filterTint[2]), 0 };
    f->toon2 = { s.toonDeepTint[0], s.toonDeepTint[1], s.toonDeepTint[2], s.toonTwoTone ? 1.0f : 0.0f };
    f->toon3 = { s.key.softness / 60.0f, s.fill.softness / 60.0f, s.rim.softness / 60.0f, s.toonDeepStart };
    {
        Vec3 zr(lightViewProj.m[2][0], lightViewProj.m[2][1], lightViewProj.m[2][2]);
        float range = 1.0f / std::max(1e-6f, length(zr));
        f->toon4 = { s.toonCastDeep ? 1.0f : 0.0f, s.toonColorBleed, cam.ortho ? 1.0f : 0.0f, range };
    }
    m_ctx->Unmap(m_frameCB, 0);
}

void Renderer::render(RenderTarget& rt, const Scene& scene, const std::vector<DrawInstance>& instances,
                      const RenderSettings& s, const CameraView& cam, const Vec3& bmin, const Vec3& bmax,
                      const RenderExtras& extras) {
    const size_t M = scene.meshes.size();
    updateDisplacement(scene);
    // 1) Bone / object matrices for every instance -> one structured buffer. Entry 0 = identity.
    m_paletteData.clear();
    m_prevPalette.clear();
    // Every matrix also gets its "one frame earlier" twin (motion smear); stored after all of them.
    auto pushMatrix2 = [&](const Mat4& m, const Mat4& prev) {
        for (int r = 0; r < 3; r++) m_paletteData.push_back({ m.m[r][0], m.m[r][1], m.m[r][2], m.m[r][3] });
        for (int r = 0; r < 3; r++) m_prevPalette.push_back({ prev.m[r][0], prev.m[r][1], prev.m[r][2], prev.m[r][3] });
    };
    auto pushMatrix = [&](const Mat4& m) { pushMatrix2(m, m); };
    pushMatrix(Mat4::identity());
    m_smearOn = false;
    m_drawBases.assign(instances.size(), std::vector<std::vector<uint32_t>>(M));
    m_drawVB.assign(instances.size(), std::vector<ID3D11Buffer*>(M, nullptr));
    m_drawCloth.assign(instances.size(), std::vector<const std::vector<Vertex>*>(M, nullptr));
    if (m_clothVB.size() < instances.size() * M) m_clothVB.resize(instances.size() * M);
    for (size_t ii = 0; ii < instances.size(); ii++) {
        const DrawInstance& inst = instances[ii];
        if (!inst.nodeWorld) continue;
        const std::vector<Mat4>& nodeWorld = *inst.nodeWorld;
        const std::vector<Mat4>* prevWorld = (s.smear && inst.prevNodeWorld && inst.prevNodeWorld->size() == nodeWorld.size()) ? inst.prevNodeWorld : nullptr;
        if (prevWorld) m_smearOn = true;
        for (size_t mi = 0; mi < M; mi++) {
            const Mesh& mesh = scene.meshes[mi];
            Mat4 top = inst.root * mesh.userXform;
            const std::vector<Vertex>* cloth = mi < inst.cloth.size() ? inst.cloth[mi] : nullptr;
            if (cloth && !cloth->empty() && cloth->size() == mesh.vertices.size()) {
                DynVB& d = m_clothVB[ii * M + mi];
                if (d.capacity < cloth->size()) {
                    safeRelease(d.buf);
                    D3D11_BUFFER_DESC bd = {};
                    bd.Usage = D3D11_USAGE_DYNAMIC;
                    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                    bd.ByteWidth = (UINT)(cloth->size() * sizeof(Vertex));
                    m_device->CreateBuffer(&bd, nullptr, &d.buf);
                    d.capacity = cloth->size();
                }
                D3D11_MAPPED_SUBRESOURCE vmap;
                if (d.buf && SUCCEEDED(m_ctx->Map(d.buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &vmap))) {
                    std::memcpy(vmap.pData, cloth->data(), cloth->size() * sizeof(Vertex));
                    m_ctx->Unmap(d.buf, 0);
                    m_drawVB[ii][mi] = d.buf;
                    m_drawCloth[ii][mi] = cloth;
                    m_drawBases[ii][mi].push_back((uint32_t)(m_paletteData.size() / 3));
                    pushMatrix(top);
                    continue;
                }
            }
            if (mesh.skinned) {
                m_drawBases[ii][mi].push_back((uint32_t)(m_paletteData.size() / 3));
                for (size_t b = 0; b < mesh.boneNodes.size(); b++)
                    pushMatrix2(top * nodeWorld[mesh.boneNodes[b]] * mesh.geometryToBone[b],
                                top * (prevWorld ? *prevWorld : nodeWorld)[mesh.boneNodes[b]] * mesh.geometryToBone[b]);
            } else {
                for (size_t i = 0; i < mesh.instanceNodes.size(); i++) {
                    m_drawBases[ii][mi].push_back((uint32_t)(m_paletteData.size() / 3));
                    pushMatrix2(top * instanceWorld(nodeWorld, mesh, i), top * instanceWorld(prevWorld ? *prevWorld : nodeWorld, mesh, i));
                }
            }
        }
    }
    m_smearOffset = (int)(m_paletteData.size() / 3);
    m_paletteData.insert(m_paletteData.end(), m_prevPalette.begin(), m_prevPalette.end());
    if (m_paletteData.size() > m_paletteCapacity) {
        safeRelease(m_paletteSRV); safeRelease(m_palette);
        m_paletteCapacity = m_paletteData.size() * 3 / 2 + 64;
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(Vec4);
        bd.ByteWidth = (UINT)(m_paletteCapacity * sizeof(Vec4));
        m_device->CreateBuffer(&bd, nullptr, &m_palette);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
        sd.Format = DXGI_FORMAT_UNKNOWN;
        sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sd.Buffer.NumElements = (UINT)m_paletteCapacity;
        m_device->CreateShaderResourceView(m_palette, &sd, &m_paletteSRV);
    }
    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(m_ctx->Map(m_palette, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, m_paletteData.data(), m_paletteData.size() * sizeof(Vec4));
        m_ctx->Unmap(m_palette, 0);
    }

    // 2) Light + shadow camera fitted around everything drawn.
    ensureShadowMap(s.shadowSize);
    float extraYaw = s.lightsFollowCamera ? cam.yawDegrees : s.lightsFollowModel ? s.modelYaw : 0.0f;
    Vec3 keyDir = lightDirection(s.key, extraYaw);
    Vec3 center = (bmin + bmax) * 0.5f;
    float radius = std::max(1e-3f, length(bmax - bmin) * 0.5f * 1.05f);
    float step = std::pow(2.0f, std::floor(std::log2(radius))) * 0.125f;
    radius = std::ceil(radius / step) * step;
    Vec3 up = std::fabs(keyDir.y) > 0.99f ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
    Mat4 lightView = lookAtRH(Vec3(0, 0, 0), -keyDir, up);
    Vec3 cl = lightView.transformPoint(center);
    float texel = 2.0f * radius / (float)m_shadowSize;
    cl.x = std::floor(cl.x / texel) * texel;
    cl.y = std::floor(cl.y / texel) * texel;
    lightView.m[0][3] = -cl.x;
    lightView.m[1][3] = -cl.y;
    lightView.m[2][3] = -cl.z - 2.0f * radius;
    Mat4 lightViewProj = orthoRH(2 * radius, 2 * radius, 0.0f, (s.bgPreset == 5 ? 10.0f : 4.0f) * radius) * lightView;
    // PCSS: penumbra (in texels) per unit of light-space depth between blocker and receiver
    float softRad = std::clamp(s.key.softness, 0.0f, 60.0f) * kPi / 180.0f;
    float shadowK = 2.0f * (float)m_shadowSize * std::tan(softRad);

    buildJoints(scene, instances, s, radius);
    float groundRadius = radius * 4.0f;
    float spacing = std::pow(10.0f, std::floor(std::log10(radius))) * 0.25f;
    float modelSize = std::max(0.5f, length(bmax - bmin) * 0.5f);

    // Collider / light gizmo lines
    size_t lineCount = 0;
    if (extras.lines && !extras.lines->empty()) {
        std::vector<GridVertex> lv;
        lv.reserve(extras.lines->size());
        for (const Vec3& p : *extras.lines) lv.push_back({ { p.x, p.y, p.z }, { 0.2f, 0.95f, 0.55f, 0.9f } });
        if (lv.size() > m_lineCapacity) {
            safeRelease(m_lineVB);
            m_lineCapacity = lv.size() * 3 / 2 + 64;
            D3D11_BUFFER_DESC bd = {};
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.ByteWidth = (UINT)(m_lineCapacity * sizeof(GridVertex));
            m_device->CreateBuffer(&bd, nullptr, &m_lineVB);
        }
        if (m_lineVB && SUCCEEDED(m_ctx->Map(m_lineVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, lv.data(), lv.size() * sizeof(GridVertex));
            m_ctx->Unmap(m_lineVB, 0);
            lineCount = lv.size();
        }
    }

    // 3) Frame constants.
    m_curSamples = rt.samples;
    {
        float c[3] = { s.bgBottom[0], s.bgBottom[1], s.bgBottom[2] };
        if (s.floorStyle == 1 && s.floorLink != 1) for (int k = 0; k < 3; k++) c[k] = s.floorColor[k];
        if (s.bgPreset == 5)
            for (const Mesh& me : scene.meshes)
                if (me.stage == 1 && me.visible && !me.deleted && !me.parts.empty() && me.parts[0].material >= 0 && me.parts[0].material < (int)scene.materials.size()) {
                    for (int k = 0; k < 3; k++) c[k] = scene.materials[me.parts[0].material].baseColor[k];
                    break;
                }
        auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        const float k = (s.bounce > 200 ? 100 : s.bounce) / 100.0f * (s.skyLighting ? 1.0f : 0.0f) * (s.mode == 0 ? 1.0f : 0.0f);
        m_bounce = { lin(c[0]), lin(c[1]), lin(c[2]), k };
    }
    writeFrameCB(s, cam, rt.width, rt.height, lightViewProj, shadowK, texel * 1.5f, center, scene.groundHeight,
                 groundRadius, spacing, modelSize, s.shadows, false);

    ID3D11Buffer* cbs[2] = { m_frameCB, m_drawCB };
    m_ctx->VSSetConstantBuffers(0, 2, cbs);
    m_ctx->PSSetConstantBuffers(0, 2, cbs);
    ID3D11SamplerState* samplers[3] = { m_sampLinear, m_sampShadow, m_sampClamp };
    m_ctx->PSSetSamplers(0, 3, samplers);
    m_ctx->VSSetShaderResources(2, 1, &m_paletteSRV);
    ID3D11ShaderResourceView* nullSRV = nullptr;
    m_ctx->PSSetShaderResources(1, 1, &nullSRV);
    ID3D11ShaderResourceView* envSRV = m_envSRV ? m_envSRV : m_whiteTex;
    m_ctx->PSSetShaderResources(10, 1, &envSRV);
    m_ctx->IASetInputLayout(m_layoutMesh);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);

    // Ray traced (realistic style only): the path tracer draws the image, overlays go on top.
    // (while the ray tracer is still being prepared the real-time render shows instead)
    const bool rayTraced = s.rayTraced && s.mode == 0 && initRayTracing();
    if (rayTraced) {
        renderRayTraced(rt, scene, instances, s, cam, bmin, bmax, extras, scene.groundHeight);
        // restore raster state for the overlays
        m_ctx->VSSetConstantBuffers(0, 2, cbs);
        m_ctx->PSSetConstantBuffers(0, 2, cbs);
        m_ctx->PSSetSamplers(0, 3, samplers);
        m_ctx->VSSetShaderResources(2, 1, &m_paletteSRV);
        m_ctx->IASetInputLayout(m_layoutMesh);
        m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    // 4) Shadow pass.
    if (s.shadows && !rayTraced) {
        D3D11_VIEWPORT vp = { 0, 0, (float)m_shadowSize, (float)m_shadowSize, 0, 1 };
        m_ctx->RSSetViewports(1, &vp);
        m_ctx->OMSetRenderTargets(0, nullptr, m_shadowDSV);
        m_ctx->ClearDepthStencilView(m_shadowDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
        m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
        m_ctx->RSSetState(m_rsShadow);
        m_ctx->VSSetShader(m_vsShadow, nullptr, 0);
        m_ctx->PSSetShader(m_psShadow, nullptr, 0);
        drawMeshes(scene, s, Pass::Shadow);
        m_ctx->PSSetShaderResources(9, 1, &nullSRV);
        // the depth as moments, then blurred down the mips (soft shadows read them)
        if (m_momRTV && m_psMoments) {
            D3D11_VIEWPORT mvp = { 0, 0, (float)m_momSize, (float)m_momSize, 0, 1 };
            m_ctx->RSSetViewports(1, &mvp);
            m_ctx->OMSetRenderTargets(1, &m_momRTV, nullptr);
            m_ctx->OMSetDepthStencilState(m_dsOff, 0);
            m_ctx->RSSetState(m_rsNone);
            m_ctx->VSSetShader(m_vsFullscreen, nullptr, 0);
            m_ctx->PSSetShader(m_psMoments, nullptr, 0);
            m_ctx->PSSetShaderResources(22, 1, &nullSRV);
            m_ctx->PSSetShaderResources(1, 1, &m_shadowSRV);
            m_ctx->Draw(3, 0);
            m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            m_ctx->PSSetShaderResources(1, 1, &nullSRV);
            m_ctx->GenerateMips(m_momSRV);
        }
    }

    // 5) Main pass.
    ID3D11RenderTargetView* rtv = rt.samples > 1 ? rt.msaaRTV : rt.colorRTV;
    if (rayTraced) rtv = rt.colorRTV;
    m_ctx->OMSetRenderTargets(1, &rtv, rayTraced ? nullptr : rt.depthDSV);
    D3D11_VIEWPORT vp = { 0, 0, (float)rt.width, (float)rt.height, 0, 1 };
    m_ctx->RSSetViewports(1, &vp);
    UINT lstride = sizeof(GridVertex), loffset = 0;

    if (rayTraced) {
        // Composite the ray-traced image
        m_ctx->OMSetDepthStencilState(m_dsOff, 0);
        m_ctx->RSSetState(m_rsNone);
        m_ctx->VSSetShader(m_vsBg, nullptr, 0);
        m_ctx->PSSetShader(m_psComposite, nullptr, 0);
        {
            if (!m_compCB) {
                D3D11_BUFFER_DESC cd = {}; cd.ByteWidth = 16; cd.Usage = D3D11_USAGE_DYNAMIC;
                cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                m_device->CreateBuffer(&cd, nullptr, &m_compCB);
            }
            D3D11_MAPPED_SUBRESOURCE mp;
            if (m_compCB && SUCCEEDED(m_ctx->Map(m_compCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
                float v[4] = { (float)m_rtW, (float)m_rtH, 0, 0 };
                std::memcpy(mp.pData, v, sizeof(v));
                m_ctx->Unmap(m_compCB, 0);
            }
            m_ctx->PSSetConstantBuffers(2, 1, &m_compCB);
        }
        // the denoised image when there is one (the noisy samples until then)
        ID3D11ShaderResourceView* shown = (rtDenoise > 0 && m_rtDenValid && m_rtDenSRV) ? m_rtDenSRV : m_rtAccumSRV;
        m_ctx->PSSetShaderResources(11, 1, &shown);
        m_ctx->Draw(3, 0);
        m_ctx->PSSetShaderResources(11, 1, &nullSRV);
        // Ink lines over the ray-traced image: a depth-only pass of the meshes, then the same
        // inverted-hull outlines as real time, hidden where something is in front.
        // (the depth pass also hides the rig controls behind the meshes, as in real time)
        const bool rtInk = s.outline && s.outlineEverywhere && s.outlineWidth > 0.0f && s.wireframe != 2;
        const bool rtCtrlDepth = extras.overlay && !extras.overlay->empty() && s.wireframe != 2;
        const bool rtWire = s.wireframe == 1;   // wireframe on shaded: lines over the ray-traced image, hidden behind surfaces
        if (rtInk || rtCtrlDepth || rtWire) {
            if (!rt.depth1) {
                D3D11_TEXTURE2D_DESC td = {};
                td.Width = rt.width; td.Height = rt.height; td.MipLevels = td.ArraySize = 1;
                td.Format = DXGI_FORMAT_D32_FLOAT; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
                m_device->CreateTexture2D(&td, nullptr, &rt.depth1);
                if (rt.depth1) m_device->CreateDepthStencilView(rt.depth1, nullptr, &rt.depth1DSV);
            }
            if (rt.depth1DSV) {
                m_ctx->OMSetRenderTargets(1, &rt.colorRTV, rt.depth1DSV);
                m_ctx->ClearDepthStencilView(rt.depth1DSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
                m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
                m_ctx->OMSetBlendState(m_blendNoColor, nullptr, 0xffffffff);
                m_ctx->RSSetState(m_rsNone);
                m_ctx->VSSetShader(m_vsMain, nullptr, 0);
                m_ctx->PSSetShader(nullptr, nullptr, 0);
                drawMeshes(scene, s, Pass::Depth);
                m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
                if (rtInk) {
                    m_ctx->RSSetState(m_rsFront);
                    m_ctx->VSSetShader(m_vsOutline, nullptr, 0);
                    m_ctx->PSSetShader(m_psOutline, nullptr, 0);
                    drawMeshes(scene, s, Pass::Outline);
                }
                if (rtWire) {
                    m_ctx->OMSetDepthStencilState(m_dsRead, 0);
                    m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
                    m_ctx->RSSetState(m_rsWire);
                    m_ctx->VSSetShader(m_vsWire, nullptr, 0);
                    m_ctx->PSSetShader(m_psWire, nullptr, 0);
                    if (s.wireXray) {
                        m_ctx->OMSetDepthStencilState(m_dsOff, 0);
                        m_wireHidden = true;
                        drawMeshes(scene, s, Pass::Wire);
                        m_wireHidden = false;
                        m_ctx->OMSetDepthStencilState(m_dsRead, 0);
                    }
                    drawMeshes(scene, s, Pass::Wire);
                    m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
                }
                m_ctx->OMSetRenderTargets(1, &rtv, nullptr);
                m_ctx->OMSetDepthStencilState(m_dsOff, 0);
                m_ctx->RSSetState(m_rsNone);
            }
        }
    } else {
        m_ctx->ClearDepthStencilView(rt.depthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
        m_ctx->PSSetShaderResources(1, 1, &m_shadowSRV);
        m_ctx->PSSetShaderResources(22, 1, &m_momSRV);
        ensureSssLut();
        m_ctx->PSSetShaderResources(23, 1, &m_sssLutSRV);

        // Background gradient / HDRI
        m_ctx->OMSetDepthStencilState(m_dsOff, 0);
        m_ctx->RSSetState(m_rsNone);
        m_ctx->VSSetShader(m_vsBg, nullptr, 0);
        m_ctx->PSSetShader(m_psBg, nullptr, 0);
        m_ctx->Draw(3, 0);

        if (s.floorStyle == 1 && s.bgPreset != 5) {
            m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
            m_ctx->VSSetShader(m_vsFullscreen, nullptr, 0);
            m_ctx->PSSetShader(m_psFloor, nullptr, 0);
            m_ctx->Draw(3, 0);
        }

        // Characters (or depth only, for "wireframe only")
        m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
        m_ctx->VSSetShader(m_vsMain, nullptr, 0);
        m_ctx->PSSetShader(m_psMain, nullptr, 0);
        if (s.wireframe == 2) {
            // wireframe only (Maya's 4): no surfaces at all, so every edge shows - through the mesh too, to
            // place joints and guides inside it
        } else drawMeshes(scene, s, Pass::Main);

        if ((s.mode == 1 || s.outlineEverywhere) && s.outline && s.outlineWidth > 0.0f && s.wireframe != 2) {
            m_ctx->RSSetState(m_rsFront);
            m_ctx->VSSetShader(m_vsOutline, nullptr, 0);
            m_ctx->PSSetShader(m_psOutline, nullptr, 0);
            drawMeshes(scene, s, Pass::Outline);
        }
        // See-through materials (Opacity < 1): blended over everything solid, inside faces first
        if (s.wireframe != 2) {
            m_ctx->OMSetDepthStencilState(m_dsRead, 0);
            m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
            m_ctx->VSSetShader(m_vsMain, nullptr, 0);
            m_ctx->PSSetShader(m_psMain, nullptr, 0);
            // Glass: a copy of what's drawn so far, to bend (refract) through it
            bool anyGlass = false;
            if (!s.clay) for (const Material& mt : scene.materials) anyGlass |= mt.transmission > 0.001f;
            if (anyGlass) {
                if (!m_behindTex || m_behindW != rt.width || m_behindH != rt.height) {
                    safeRelease(m_behindSRV); safeRelease(m_behindTex);
                    D3D11_TEXTURE2D_DESC td = {};
                    td.Width = rt.width; td.Height = rt.height; td.MipLevels = td.ArraySize = 1;
                    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
                    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    m_device->CreateTexture2D(&td, nullptr, &m_behindTex);
                    if (m_behindTex) m_device->CreateShaderResourceView(m_behindTex, nullptr, &m_behindSRV);
                    m_behindW = rt.width; m_behindH = rt.height;
                }
                if (m_behindTex) {
                    ID3D11RenderTargetView* rtv = nullptr; ID3D11DepthStencilView* dsv = nullptr;
                    m_ctx->OMGetRenderTargets(1, &rtv, &dsv);
                    m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
                    if (rt.samples > 1 && rt.msaaColor) m_ctx->ResolveSubresource(m_behindTex, 0, rt.msaaColor, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
                    else m_ctx->CopyResource(m_behindTex, rt.color);
                    m_ctx->OMSetRenderTargets(1, &rtv, dsv);
                    if (rtv) rtv->Release();
                    if (dsv) dsv->Release();
                    m_ctx->PSSetShaderResources(19, 1, &m_behindSRV);
                }
            }
            m_transBack = true;  drawMeshes(scene, s, Pass::Transparent);
            m_transBack = false; drawMeshes(scene, s, Pass::Transparent);
            if (anyGlass) { ID3D11ShaderResourceView* none = nullptr; m_ctx->PSSetShaderResources(19, 1, &none); }
            m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
            m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
        }
        // Wireframe on top
        if (s.wireframe > 0) {
            m_ctx->OMSetDepthStencilState(m_dsRead, 0);
            m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
            m_ctx->RSSetState(m_rsWire);
            m_ctx->VSSetShader(m_vsWire, nullptr, 0);
            m_ctx->PSSetShader(m_psWire, nullptr, 0);
            if (s.wireXray) {
                // the lines behind the surface first, fainter, then the visible ones on top
                m_ctx->OMSetDepthStencilState(m_dsOff, 0);
                m_wireHidden = true;
                drawMeshes(scene, s, Pass::Wire);
                m_wireHidden = false;
                m_ctx->OMSetDepthStencilState(m_dsRead, 0);
            }
            drawMeshes(scene, s, Pass::Wire);
            m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        }
        if (extras.selectedInstance >= 0 && extras.selectedInstance < (int)instances.size()) {
            m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
            m_ctx->RSSetState(m_rsFront);
            m_ctx->VSSetShader(m_vsOutline, nullptr, 0);
            m_ctx->PSSetShader(m_psOutline, nullptr, 0);
            drawMeshes(scene, s, Pass::Selection, extras.selectedInstance, extras.selectedMesh);
        }

        m_ctx->OMSetDepthStencilState(m_dsRead, 0);
        m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
        m_ctx->RSSetState(m_rsNone);
        // From below the floor there's nothing to catch a shadow (it would show through upside down)
        const bool belowFloor = cam.position.y < scene.groundHeight - 1e-4f;
        if (s.shadows && s.groundShadow && s.floorStyle == 0 && s.bgPreset != 5 && !belowFloor) {
            m_ctx->VSSetShader(m_vsGround, nullptr, 0);
            m_ctx->PSSetShader(m_psGround, nullptr, 0);
            m_ctx->Draw(6, 0);
        }
        if (s.grid) {
            m_ctx->VSSetShader(m_vsFullscreen, nullptr, 0);
            m_ctx->PSSetShader(m_psInfGrid, nullptr, 0);
            m_ctx->Draw(3, 0);
        }
    }

    // Joints (on top of the mesh when X-ray is on; always on top when ray traced)
    if (!m_jointVerts.empty() && m_jointVB) {
        UINT stride = sizeof(JointVertex), offset = 0;
        m_ctx->IASetInputLayout(m_layoutJoint);
        m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_ctx->IASetVertexBuffers(0, 1, &m_jointVB, &stride, &offset);
        bool xray = s.jointsXRay || rayTraced;
        m_ctx->OMSetDepthStencilState(xray ? m_dsOff : m_dsWrite, 0);
        m_ctx->OMSetBlendState(xray ? m_blendAlpha : nullptr, nullptr, 0xffffffff);
        m_ctx->RSSetState(m_rsNone);
        m_ctx->VSSetShader(m_vsJoint, nullptr, 0);
        m_ctx->PSSetShader(m_psJoint, nullptr, 0);
        m_ctx->Draw((UINT)m_jointVerts.size(), 0);
    }
    // Rig controls: hidden where a mesh is in front (no depth to test against when ray traced), then the x-ray ones
    {
        const size_t nA = extras.overlay ? extras.overlay->size() : 0, nB = extras.overlayTop ? extras.overlayTop->size() : 0;
        if (nA + nB > 0) {
            if (nA + nB > m_ovCapacity || !m_ovVB) {
                safeRelease(m_ovVB);
                m_ovCapacity = (nA + nB) * 3 / 2 + 256;
                D3D11_BUFFER_DESC bd = {};
                bd.Usage = D3D11_USAGE_DYNAMIC;
                bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                bd.ByteWidth = (UINT)(m_ovCapacity * sizeof(OverlayVertex));
                m_device->CreateBuffer(&bd, nullptr, &m_ovVB);
            }
            D3D11_MAPPED_SUBRESOURCE om;
            if (m_ovVB && SUCCEEDED(m_ctx->Map(m_ovVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &om))) {
                if (nA) std::memcpy(om.pData, extras.overlay->data(), nA * sizeof(OverlayVertex));
                if (nB) std::memcpy((char*)om.pData + nA * sizeof(OverlayVertex), extras.overlayTop->data(), nB * sizeof(OverlayVertex));
                m_ctx->Unmap(m_ovVB, 0);
                static_assert(sizeof(OverlayVertex) == sizeof(GridVertex), "overlay vertices use the grid layout");
                UINT ostride = sizeof(OverlayVertex), ooff = 0;
                m_ctx->IASetInputLayout(m_layoutGrid);
                m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                m_ctx->IASetVertexBuffers(0, 1, &m_ovVB, &ostride, &ooff);
                m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
                m_ctx->RSSetState(m_rsNone);
                m_ctx->VSSetShader(m_vsGrid, nullptr, 0);
                m_ctx->PSSetShader(m_psLines, nullptr, 0);
                if (nA) {
                    // ray traced: tested against the depth-only pass of the meshes
                    const bool rtDepth = rayTraced && rt.depth1DSV && s.wireframe != 2;
                    if (rtDepth) { ID3D11RenderTargetView* crt = rt.colorRTV; m_ctx->OMSetRenderTargets(1, &crt, rt.depth1DSV); }
                    m_ctx->OMSetDepthStencilState(rayTraced && !rtDepth ? m_dsOff : m_dsRead, 0);
                    m_ctx->Draw((UINT)nA, 0);
                    if (rtDepth) { ID3D11RenderTargetView* crt = rt.colorRTV; m_ctx->OMSetRenderTargets(1, &crt, nullptr); }
                }
                if (nB) { m_ctx->OMSetDepthStencilState(m_dsOff, 0); m_ctx->Draw((UINT)nB, (UINT)nA); }
            }
        }
    }
    if (lineCount > 0) {
        m_ctx->OMSetDepthStencilState(m_dsOff, 0);
        m_ctx->OMSetBlendState(m_blendAlpha, nullptr, 0xffffffff);
        m_ctx->IASetInputLayout(m_layoutGrid);
        m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        m_ctx->IASetVertexBuffers(0, 1, &m_lineVB, &lstride, &loffset);
        m_ctx->VSSetShader(m_vsGrid, nullptr, 0);
        m_ctx->PSSetShader(m_psLines, nullptr, 0);
        m_ctx->Draw((UINT)lineCount, 0);
        m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
    m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);

    // 6) Resolve MSAA and unbind.
    if (rt.samples > 1 && !rayTraced) m_ctx->ResolveSubresource(rt.color, 0, rt.msaaColor, 0, DXGI_FORMAT_R8G8B8A8_UNORM);

    // 7) Look filters, then lens: chromatic aberration (each reads a copy of the image)
    const bool filterOn = s.filter > 0 || s.bloom > 0.001f || s.paperGrain > 0.001f;
    const bool dofOn = s.dof && !cam.ortho && !rayTraced && rt.depthSRV;
    const bool flareOn = s.lensFlare > 0.001f;
    const bool vignetteOn = s.vignette > 0.001f;
    const bool gradeOn = g_lens.ccOn();
    if (s.chromatic > 0.001f || vignetteOn || filterOn || dofOn || flareOn || gradeOn) {
        if (!m_postTex || m_postW != rt.width || m_postH != rt.height) {
            safeRelease(m_postSRV); safeRelease(m_postTex);
            D3D11_TEXTURE2D_DESC td = {};
            // with a full mip chain: bloom and flare read blurred, smaller copies of the image
            td.Width = rt.width; td.Height = rt.height; td.MipLevels = 0; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            m_device->CreateTexture2D(&td, nullptr, &m_postTex);
            if (m_postTex) m_device->CreateShaderResourceView(m_postTex, nullptr, &m_postSRV);
            m_postW = rt.width; m_postH = rt.height;
        }
        auto postPass = [&](ID3D11PixelShader* ps) {
            if (!m_postSRV || !ps) return;
            m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            m_ctx->PSSetShaderResources(12, 1, &nullSRV);
            m_ctx->CopySubresourceRegion(m_postTex, 0, 0, 0, 0, rt.color, 0, nullptr);
            if (ps == m_psFilter || ps == m_psFlare) m_ctx->GenerateMips(m_postSRV);
            m_ctx->OMSetRenderTargets(1, &rt.colorRTV, nullptr);
            m_ctx->OMSetDepthStencilState(m_dsOff, 0);
            m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
            m_ctx->RSSetState(m_rsNone);
            m_ctx->VSSetShader(m_vsBg, nullptr, 0);
            m_ctx->PSSetShader(ps, nullptr, 0);
            m_ctx->PSSetShaderResources(12, 1, &m_postSRV);
            m_ctx->Draw(3, 0);
            m_ctx->PSSetShaderResources(12, 1, &nullSRV);
        };
        if (dofOn) {
            ID3D11ShaderResourceView* d[2] = { rt.samples > 1 ? nullptr : rt.depthSRV, rt.samples > 1 ? rt.depthSRV : nullptr };
            m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            m_ctx->PSSetShaderResources(16, 2, d);
            postPass(m_psDof);
            ID3D11ShaderResourceView* nd[2] = { nullptr, nullptr };
            m_ctx->PSSetShaderResources(16, 2, nd);
        }
        if (filterOn) postPass(m_psFilter);
        if (flareOn) postPass(m_psFlare);
        if (s.chromatic > 0.001f || vignetteOn || gradeOn) postPass(m_psChroma);
    }
    m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    m_ctx->PSSetShaderResources(1, 1, &nullSRV);
}

// A material on a sphere, lit by the current lights (Materials panel thumbnails).
bool Renderer::renderMaterialBall(RenderTarget& rt, const Scene& scene, int material, const RenderSettings& s) {
    if (material < 0 || material >= (int)scene.materials.size() || !m_palette || !m_ballVB) return false;
    CameraView cam;
    cam.position = Vec3(0, 0.15f, 3.4f);
    cam.view = lookAtRH(cam.position, Vec3(0, 0, 0), Vec3(0, 1, 0));
    cam.fovY = 0.62f;
    cam.proj = perspectiveRH(cam.fovY, (float)rt.width / rt.height, 0.1f, 20.0f);
    RenderSettings ps = s;
    ps.lightsFollowCamera = false;
    ps.mode = s.mode;
    ps.lightCount = 0;
    writeFrameCB(ps, cam, rt.width, rt.height, Mat4::identity(), 0, 0, Vec3(0, 0, 0), -10.0f, 1, 1, 1, false, true);
    ID3D11Buffer* cbs[2] = { m_frameCB, m_drawCB };
    m_ctx->VSSetConstantBuffers(0, 2, cbs);
    m_ctx->PSSetConstantBuffers(0, 2, cbs);
    ID3D11SamplerState* samplers[3] = { m_sampLinear, m_sampShadow, m_sampClamp };
    m_ctx->PSSetSamplers(0, 3, samplers);
    m_ctx->VSSetShaderResources(2, 1, &m_paletteSRV);
    ID3D11ShaderResourceView* envSRV = m_envSRV ? m_envSRV : m_whiteTex;
    m_ctx->PSSetShaderResources(10, 1, &envSRV);
    ID3D11ShaderResourceView* nullSRV = nullptr;
    m_ctx->PSSetShaderResources(1, 1, &nullSRV);

    ID3D11RenderTargetView* rtv = rt.samples > 1 ? rt.msaaRTV : rt.colorRTV;
    m_ctx->OMSetRenderTargets(1, &rtv, rt.depthDSV);
    m_ctx->ClearDepthStencilView(rt.depthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
    D3D11_VIEWPORT vp = { 0, 0, (float)rt.width, (float)rt.height, 0, 1 };
    m_ctx->RSSetViewports(1, &vp);
    m_ctx->OMSetDepthStencilState(m_dsOff, 0);
    m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    m_ctx->RSSetState(m_rsNone);
    m_ctx->VSSetShader(m_vsBg, nullptr, 0);
    m_ctx->PSSetShader(m_psBg, nullptr, 0);
    m_ctx->Draw(3, 0);

    UINT stride = sizeof(Vertex), offset = 0;
    m_ctx->IASetInputLayout(m_layoutMesh);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->IASetVertexBuffers(0, 1, &m_ballVB, &stride, &offset);
    m_ctx->IASetIndexBuffer(m_ballIB, DXGI_FORMAT_R32_UINT, 0);
    m_ctx->OMSetDepthStencilState(m_dsWrite, 0);
    m_ctx->VSSetShader(m_vsMain, nullptr, 0);
    m_ctx->PSSetShader(m_psMain, nullptr, 0);
    Material mat = scene.materials[material];
    bindMaterial(mat, ps, (int)Pass::Main, 0);
    m_ctx->RSSetState(m_rsBack);
    m_ctx->DrawIndexed(m_ballIndexCount, 0, 0);
    m_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    if (rt.samples > 1) m_ctx->ResolveSubresource(rt.color, 0, rt.msaaColor, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    return true;
}

// HDRI: stored as half floats with mips (blurred lookups for rough surfaces).
static uint16_t toHalf(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000;
    int exp = (int)((x >> 23) & 0xff) - 127 + 15;
    uint32_t mant = x & 0x7fffff;
    if (exp <= 0) return (uint16_t)sign;
    if (exp >= 31) return (uint16_t)(sign | 0x7bff);
    return (uint16_t)(sign | (exp << 10) | (mant >> 13));
}

void Renderer::setEnvironment(const float* rgb, int width, int height) {
    safeRelease(m_envSRV);
    m_rtViewHash = 0;
    if (!rgb || width <= 0 || height <= 0) return;
    // Keep it to 2048 wide (plenty for lighting, saves memory)
    int w = width, h = height, step = 1;
    while (w / step > 2048) step *= 2;
    w = width / step; h = height / step;
    std::vector<uint16_t> data((size_t)w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float acc[3] = { 0, 0, 0 };
            for (int sy = 0; sy < step; sy++)
                for (int sx = 0; sx < step; sx++) {
                    const float* p = rgb + ((size_t)(y * step + sy) * width + (x * step + sx)) * 3;
                    for (int c = 0; c < 3; c++) acc[c] += std::min(p[c], 60000.0f);
                }
            uint16_t* o = &data[((size_t)y * w + x) * 4];
            for (int c = 0; c < 3; c++) o[c] = toHalf(acc[c] / (step * step));
            o[3] = toHalf(1.0f);
        }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h;
    td.MipLevels = 0; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, &tex))) return;
    m_ctx->UpdateSubresource(tex, 0, nullptr, data.data(), w * 8, 0);
    m_device->CreateShaderResourceView(tex, nullptr, &m_envSRV);
    if (m_envSRV) m_ctx->GenerateMips(m_envSRV);
    tex->Release();
}

ID3D11ShaderResourceView* Renderer::createTexture(const uint8_t* rgba, int width, int height) {
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = width; td.Height = height;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = { rgba, (UINT)width * 4, 0 };
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(m_device->CreateTexture2D(&td, &init, &tex))) {
        m_device->CreateShaderResourceView(tex, nullptr, &srv);
        tex->Release();
    }
    return srv;
}

bool Renderer::readPixels(RenderTarget& rt, std::vector<uint8_t>& rgba) {
    if (!rt.color) return false;
    if (!rt.staging) {
        D3D11_TEXTURE2D_DESC td;
        rt.color->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        td.MiscFlags = 0;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, &rt.staging))) return false;
    }
    m_ctx->CopyResource(rt.staging, rt.color);
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(m_ctx->Map(rt.staging, 0, D3D11_MAP_READ, 0, &map))) return false;
    rgba.resize((size_t)rt.width * rt.height * 4);
    for (int y = 0; y < rt.height; y++)
        std::memcpy(&rgba[(size_t)y * rt.width * 4], (const uint8_t*)map.pData + (size_t)y * map.RowPitch, (size_t)rt.width * 4);
    m_ctx->Unmap(rt.staging, 0);
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    return true;
}

// The subsurface lookup (real time): Lambert's falloff blurred by a Burley diffusion profile around a curved
// surface (Penner's pre-integrated skin, with the Burley profile Marmoset / Disney use). x: N.L from -1 to 1,
// y: sqrt(scatter distance / surface radius / 3). Built once, 128 x 64.
void Renderer::ensureSssLut() {
    if (m_sssLutSRV) return;
    const int W = 128, H = 64, steps = 720;
    std::vector<float> lut((size_t)W * H);
    const float PI_ = 3.14159265f;
    for (int y = 0; y < H; y++) {
        const float v = (float)y / (H - 1);
        const float sr = v * v * 3.0f;   // scatter distance in units of the surface radius
        for (int x = 0; x < W; x++) {
            const float ndl = (float)x / (W - 1) * 2.0f - 1.0f;
            float val;
            if (sr < 1e-4f) val = std::max(ndl, 0.0f);
            else {
                const float th = std::acos(std::clamp(ndl, -1.0f, 1.0f));
                double sum = 0, wsum = 0;
                for (int k = 0; k < steps; k++) {
                    const float a = ((k + 0.5f) / steps * 2.0f - 1.0f) * PI_;
                    const float dist = 2.0f * std::sin(std::fabs(a) * 0.5f);   // chord length on the unit circle
                    const float w = std::exp(-dist / sr) + std::exp(-dist / (3.0f * sr));
                    sum += std::max(std::cos(th + a), 0.0f) * w;
                    wsum += w;
                }
                val = (float)(sum / std::max(wsum, 1e-12));
            }
            lut[(size_t)y * W + x] = val;
        }
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = W; td.Height = H; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_FLOAT; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd = { lut.data(), (UINT)(W * sizeof(float)), 0 };
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(m_device->CreateTexture2D(&td, &sd, &tex)) && tex) {
        m_device->CreateShaderResourceView(tex, nullptr, &m_sssLutSRV);
        tex->Release();
    }
}
