// Shaders.h - all HLSL as strings, compiled at startup with D3DCompile.
// kShaderSource: the real-time (raster) pipeline. kPathTraceSource: the ray-traced mode
// (a progressive path tracer in a compute shader, built only when you switch it on).
#pragma once

static const char* kShaderSource = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gLightViewProj;
    float4 gCameraPos;
    float4 gKeyDir;
    float4 gKeyColor;
    float4 gFillDir;
    float4 gFillColor;
    float4 gRimDir;
    float4 gRimColor;
    float4 gSkyColor;
    float4 gGroundColor;
    float4 gShading;
    float4 gShadowParams;
    float4 gToon;
    float4 gToonShadow;
    float4 gOutline;
    float4 gGround;
    float4 gBgTop;
    float4 gBgBottom;
    float4 gFloor;
    float4 gFloorColor;
    float4 gFloorCenter;
    float4 gExtra;
    row_major float4x4 gInvViewProj;
    float4 gViewport;
    float4 gEnv;
    float4 gLightInfo;
    float4 gLightPos[8];
    float4 gLightDir[8];
    float4 gLightCol[8];
    float4 gLightPar[8];
    float4 gRtInfo;
    float4 gSmear;
    float4 gSmear2;
    float4 gToonRim;
    float4 gOutlineX;
    float4 gFilter;
    float4 gFilter2;
    float4 gFilterTint;
    float4 gToon2;
    float4 gToon3;
    float4 gToon4;
    float4 gDof;
    float4 gFlare;
    float4 gBounce;
    float4 gLens0;   // bloom colour rgb, size
    float4 gLens1;   // flare: ghosts, spacing, halo, chromatic
    float4 gLens2;   // flare: streaks, length, angle, amount
    float4 gLens3;   // flare tint rgb (+ 4 x bokeh blades in x), bokeh rotation + 10 x roundness (0-99)
    float4 gGrade0;  // colour correction: brightness, contrast, saturation, hue (radians)
    float4 gGrade1;  // temperature, tint
};

cbuffer DrawCB : register(b1)
{
    float4 gBaseColor;
    float4 gMaterial;
    uint4  gInfo;
    float4 gMaterial2;
    float4 gEmissive;
    float4 gCoat;
    float4 gSubsurface;
    uint4  gTexFlags;
    float4 gHair;
    float4 gSH0;
    float4 gSH1;
    float4 gSH2;
    float4 gShineCol;
    float4 gRootCol;
    float4 gTipCol;
    float4 gFresnelCol;
    float4 gSheen;
    float4 gFilm;
    float4 gTrans;
    float4 gTrans2;
    uint4 gTexChan;
    float4 gGlass;
    float4 gGlassCol;
    float4 gUVXf;      // material UVs: scale u, scale v, offset u, offset v
    float4 gUVRot;     // cos, sin of the UV rotation; detail normal tiling u, v
    float4 gPom;       // parallax: depth, depth centre, contrast, contrast centre
    float4 gPom2;      // parallax: offset, march steps; detail strength; -
    uint4  gTexFlags2; // x: 1 height map, 2 detail normal, 4 detail mask, 8 detail flip Y; y: invert bits (TexChan slots); z: height channel | detail mask channel << 2
    float4 gTP;        // triplanar: on, repeats per meter, blend sharpness, space (0 object, 1 world)
    float4 gUdim;      // UDIM atlas: columns, rows
    uint4  gTexFlags3; // x: maps that are UDIM atlases (bit = slot); y: 1 anisotropic, 2 glint, 4 fluorescent, 8 direction map, 16 swap X/Y
    float4 gAniso;     // anisotropy, direction (radians)
    float4 gGlint;     // intensity, density, cells per UV unit, facet tilt
    float4 gSpecWF;    // Specular mode (Marmoset): F0 rgb, on
    float4 gFres90;    // reflectance at grazing angles (Fresnel), rgb
};
Texture2D gBehind : register(t19);

// Thin-film interference (soap bubble / oil): the reflected colour for a view angle.
// Three wavelengths through a film of the given thickness; cheap enough for real time.
float3 ThinFilmColor(float cosV, float thicknessNm, float ior)
{
    // Interference over 16 wavelengths, weighted by the eye's colour response (Wyman's fits to CIE 1931),
    // then to linear RGB: the saturated purples / greens / golds real films show, not pastel bands.
    float sinT2 = (1.0 - cosV * cosV) / (ior * ior);
    float opd = 2.0 * ior * thicknessNm * sqrt(saturate(1.0 - sinT2));
    float3 xyz = 0, wsum = 0;
    [unroll] for (int k = 0; k < 16; k++) {
        float l = 400.0 + k * 20.0;
        float r = 0.5 - 0.5 * cos(6.2831853 * opd / l);
        float t1 = (l - 442.0) * (l < 442.0 ? 0.0624 : 0.0374), t2 = (l - 599.8) * (l < 599.8 ? 0.0264 : 0.0323), t3 = (l - 501.1) * (l < 501.1 ? 0.0490 : 0.0382);
        float t4 = (l - 568.8) * (l < 568.8 ? 0.0213 : 0.0247), t5 = (l - 530.9) * (l < 530.9 ? 0.0613 : 0.0322);
        float t6 = (l - 437.0) * (l < 437.0 ? 0.0845 : 0.0278), t7 = (l - 459.0) * (l < 459.0 ? 0.0385 : 0.0725);
        float3 cmf = float3(0.362 * exp(-0.5 * t1 * t1) + 1.056 * exp(-0.5 * t2 * t2) - 0.065 * exp(-0.5 * t3 * t3),
                            0.821 * exp(-0.5 * t4 * t4) + 0.286 * exp(-0.5 * t5 * t5),
                            1.217 * exp(-0.5 * t6 * t6) + 0.681 * exp(-0.5 * t7 * t7));
        xyz += r * cmf; wsum += cmf;
    }
    xyz /= wsum;
    float3 rgb = float3(dot(xyz, float3(3.2406, -1.5372, -0.4986)), dot(xyz, float3(-0.9689, 1.8758, 0.0415)), dot(xyz, float3(0.0557, -0.2040, 1.0570)));
    rgb /= float3(1.2048, 0.9483, 0.9086);
    float lum = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    rgb = lerp(lum.xxx, rgb, 1.7);
    return saturate(rgb * 1.5);
}
// Charlie sheen (fuzz on cloth / velvet): bright at grazing angles
float SheenD(float NdotH, float rough)
{
    float a = max(rough * rough, 0.02);
    float inv = 1.0 / a;
    float sin2 = max(1.0 - NdotH * NdotH, 0.0078125);
    return (2.0 + inv) * pow(sin2, inv * 0.5) / 6.2831853;
}
float SheenV(float NdotV, float NdotL)
{
    return 1.0 / (4.0 * (NdotL + NdotV - NdotL * NdotV) + 1e-4);
}

Texture2D gBaseTex : register(t0);
Texture2D<float> gShadowMap : register(t1);
Texture2D<float4> gShadowMoments : register(t22);   // EVSM: e^(c+ d), e^(2c+ d), -e^(-c- d), e^(-2c- d), mip-mapped
StructuredBuffer<float4> gPalette : register(t2);
Texture2D gNormalTex : register(t3);
Texture2D gOrmTex : register(t4);
Texture2D gRoughTex : register(t5);
Texture2D gMetalTex : register(t6);
Texture2D gAoTex : register(t7);
Texture2D gEmissiveTex : register(t8);
Texture2D gOpacityTex : register(t9);
Texture2D gScatterTex : register(t13);
Texture2D gTransTex : register(t14);
Texture2D gSheenTex : register(t15);
Texture2D gHeightTex : register(t16);
Texture2D gDetailTex : register(t17);
Texture2D gDetailMaskTex : register(t20);
Texture2D gAnisoTex : register(t21);
// One value from a map, from the channel picked in the material (R, G, B or alpha)
float TexChan(float4 t, uint slot)
{
    uint c = (gTexChan.x >> (slot * 2)) & 3u;
    float v = c == 0 ? t.r : (c == 1 ? t.g : (c == 2 ? t.b : t.a));
    return ((gTexFlags2.y >> slot) & 1u) ? 1.0 - v : v;   // inverted (a gloss map read as roughness...)
}
float Chan4(float4 t, uint c) { return c == 0 ? t.r : (c == 1 ? t.g : (c == 2 ? t.b : t.a)); }
// The material's UVs: tiling, rotation, offset (Marmoset's Texture tiling). Hair card coordinates stay raw.
float2 MatUV(float2 uv)
{
    float2 p = uv * gUVXf.xy;
    p = float2(p.x * gUVRot.x - p.y * gUVRot.y, p.x * gUVRot.y + p.y * gUVRot.x);
    return p + gUVXf.zw;
}
// Per-pixel multipliers from the scatter / translucency / fuzz maps (set at the top of PSMain)
static float3 g_sssTint = 1.0;
static float g_transMul = 1.0;
static float g_sssMask = 1.0;
static bool g_fuzzGloss = false;
static float g_sheenMul = 1.0;

Texture2D gEnvTex : register(t10);
StructuredBuffer<float4> gAccumBuf : register(t11);
Texture2D gPostTex : register(t12);
SamplerState gLinear : register(s0);
SamplerComparisonState gShadowSampler : register(s1);
SamplerState gClamp : register(s2);

// Map sampling for the Texture module: UV (tiling), UDIM atlases (per map) or Triplanar (three projections).
// Set up once at the top of PSMain; every map of the material goes through MS().
static float2 g_muv, g_dx, g_dy;
static bool g_tpOn = false;
static float3 g_tpW = float3(0, 0, 1);
static float2 g_tpUV[3], g_tpDx[3], g_tpDy[3];
float2 UdimUV(float2 uv)
{
    float vm = 1.0 - uv.y;
    float2 t = clamp(floor(float2(uv.x, vm)), 0.0, gUdim.xy - 1.0);
    float2 f = clamp(float2(uv.x, vm) - t, 0.001, 0.999);
    return float2((t.x + f.x) / gUdim.x, 1.0 - (t.y + f.y) / gUdim.y);
}
float4 MS(Texture2D t, uint slot)
{
    if (g_tpOn) {
        float4 r = 0;
        [unroll] for (int k = 0; k < 3; k++) r += t.SampleGrad(gLinear, g_tpUV[k], g_tpDx[k], g_tpDy[k]) * g_tpW[k];
        return r;
    }
    if ((gTexFlags3.x >> slot) & 1u) {
        float2 sc = 1.0 / max(gUdim.xy, 1.0);
        return t.SampleGrad(gLinear, UdimUV(g_muv), g_dx * sc, g_dy * sc);
    }
    return t.SampleGrad(gLinear, g_muv, g_dx, g_dy);
}
void SetupTriplanar(float3 P, float3 Nn)
{
    float k = max(gTP.y, 1e-4);
    float3 w = pow(abs(Nn), max(gTP.z, 1.0));
    g_tpW = w / (w.x + w.y + w.z + 1e-8);
    g_tpUV[0] = float2(P.z, -P.y) * k; g_tpUV[1] = float2(P.x, -P.z) * k; g_tpUV[2] = float2(P.x, -P.y) * k;
    [unroll] for (int i = 0; i < 3; i++) { g_tpDx[i] = ddx(g_tpUV[i]); g_tpDy[i] = ddy(g_tpUV[i]); }
}
// A normal map in triplanar: each projection's tangent normal swizzled onto its axis (whiteout blend, Golus)
float3 UnpackNrm(float4 c, uint flags, float strength)
{
    float3 nt = c.xyz * 2.0 - 1.0;
    if (flags & 64) nt.y = -nt.y;
    if (flags & 256) nt.x = -nt.x;
    if (flags & 512) nt.z = -nt.z;
    nt.xy *= strength;
    return nt;
}
float3 TriplanarNormal(Texture2D t, uint flags, float strength, float3 Nn, bool detail, float detailW, float2 detailScale)
{
    float3 tn[3];
    [unroll] for (int k = 0; k < 3; k++) {
        float2 sc = detail ? detailScale : float2(1, 1);
        tn[k] = UnpackNrm(t.SampleGrad(gLinear, g_tpUV[k] * sc, g_tpDx[k] * sc, g_tpDy[k] * sc), detail ? (gTexFlags2.x & 8u ? 64u : 0u) : flags, detail ? detailW : strength);
    }
    float3 x = float3(tn[0].xy + Nn.zy, abs(tn[0].z) * Nn.x);
    float3 y = float3(tn[1].xy + Nn.xz, abs(tn[1].z) * Nn.y);
    float3 z = float3(tn[2].xy + Nn.xy, abs(tn[2].z) * Nn.z);
    return normalize(x.zyx * g_tpW.x + y.xzy * g_tpW.y + z.xyz * g_tpW.z);
}

// Anisotropic GGX (Burley) and glints, for DirectLight. Set per pixel in PSMain.
static bool g_anisoOn = false;
static float g_anisoAmt = 0;
static float3 g_aT = float3(1, 0, 0), g_aB = float3(0, 1, 0);
static bool g_glintOn = false;
static float2 g_glintUV = 0;
static float g_glintFoot = 0;
static float3 g_gT = float3(1, 0, 0), g_gB = float3(0, 1, 0);
float2 Hash22(float2 p)
{
    float3 q = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return frac((q.xx + q.yz) * q.zy);
}
// Sparkles: a grid of cells over the UVs; some hold a tiny tilted mirror facet that flashes when the
// light reflects off it towards the eye. Fades out when the cells get smaller than a pixel.
float GlintTerm(float3 N, float3 H)
{
    float2 cell = floor(g_glintUV), f = frac(g_glintUV);
    float2 h1 = Hash22(cell), h2 = Hash22(cell + 17.31), h3 = Hash22(cell + 5.17);
    if (h1.x > gGlint.y) return 0;
    float2 c = 0.25 + 0.5 * h2;
    float r = 0.10 + 0.10 * h1.y;
    float pixel = max(g_glintFoot, 1e-3);
    float dot2 = saturate((r - length(f - c)) / pixel + 0.5);
    float fade = saturate(1.6 - g_glintFoot);
    float2 tilt = (h3 * 2.0 - 1.0) * gGlint.w;
    float3 mn = normalize(N + g_gT * tilt.x + g_gB * tilt.y);
    float flash = smoothstep(0.9955, 0.9995, saturate(dot(mn, H)));
    return gGlint.x * dot2 * fade * flash * 25.0;
}
// Parallax occlusion mapping from the height map (Marmoset's Parallax): marches the view ray through
// the height field and returns where it lands. The surface's UV gradients come from screen-space
// derivatives, so it works whatever the tangents, mirroring or tiling.
float ParallaxHeight(float2 uv, float2 dx, float2 dy)
{
    float h = Chan4(gHeightTex.SampleGrad(gLinear, uv, dx, dy), gTexFlags2.z & 3u);
    h = (h - gPom.w) * gPom.z + gPom.w + gPom2.x;   // contrast around its centre, then offset
    return saturate(h);
}
float2 ParallaxUV(float2 uv, float3 wpos, float3 N, float2 dx, float2 dy, float3 dpx, float3 dpy)
{
    float3 V = normalize(gCameraPos.xyz - wpos);
    float vn = dot(V, N);
    if (vn < 0.02) return uv;
    // gradients of u and v over the surface (exact, from the pixel footprint)
    float3 p2 = cross(dpy, N), p1 = cross(N, dpx);
    float det = dot(dpx, p2);
    if (abs(det) < 1e-20) return uv;
    float3 Gu = (p2 * dx.x + p1 * dy.x) / det, Gv = (p2 * dx.y + p1 * dy.y) / det;
    float worldPerUV = 2.0 / max(length(Gu) + length(Gv), 1e-6);
    float3 Vlat = (V - N * vn) / max(vn, 0.08);
    float2 P = float2(dot(Gu, Vlat), dot(Gv, Vlat)) * gPom.x * worldPerUV;   // UV shift for the whole depth
    int steps = clamp((int)lerp(gPom2.y, gPom2.y * 0.3, saturate(vn)), 4, 128);
    float layer = 1.0 / steps;
    float L = 1.0;
    float2 cur = uv - P * (gPom.y - L);
    float h = ParallaxHeight(cur, dx, dy);
    if (h >= L) return cur;
    float2 prevUV = cur; float prevD = h - L;
    [loop] for (int k = 0; k < 128; k++) {
        if (k >= steps) break;
        L -= layer;
        cur = uv - P * (gPom.y - L);
        h = ParallaxHeight(cur, dx, dy);
        float d = h - L;
        if (d >= 0.0) {
            float w = d / max(d - prevD, 1e-5);
            return lerp(cur, prevUV, w);
        }
        prevUV = cur; prevD = d;
    }
    return cur;
}

static const float PI = 3.14159265;

struct VSIn
{
    float3 pos     : POSITION;
    float3 nrm     : NORMAL;
    float2 uv      : TEXCOORD0;
    uint4  bones   : BLENDINDICES;
    float4 weights : BLENDWEIGHT;
    float4 tan     : TANGENT;
    uint   vid     : SV_VertexID;
};
StructuredBuffer<float> gSmearMask : register(t18);

float3x4 BoneMatrix(uint b)
{
    uint i = (gInfo.x + b) * 3;
    return float3x4(gPalette[i], gPalette[i + 1], gPalette[i + 2]);
}

float3x4 BoneMatrixPrev(uint b)
{
    uint i = (gInfo.x + b + (uint)gSmear.w) * 3;
    return float3x4(gPalette[i], gPalette[i + 1], gPalette[i + 2]);
}
// Motion smear (2D-style smear frames in 3D): the side of a fast part that trails behind is
// stretched back along its motion, in jagged bands like a seismograph.
float3 SmearOffset(float3 objPos, float4 weights, uint4 bones, float3 wp, float3 wn)
{
    if (gSmear.x <= 0) return 0;
    float3x4 m = BoneMatrixPrev(bones.x) * weights.x;
    if (weights.y > 0) m += BoneMatrixPrev(bones.y) * weights.y;
    if (weights.z > 0) m += BoneMatrixPrev(bones.z) * weights.z;
    if (weights.w > 0) m += BoneMatrixPrev(bones.w) * weights.w;
    float3 pp = mul(m, float4(objPos, 1.0));
    float3 vel = wp - pp;
    float sp = length(vel);
    if (sp <= gSmear.y) return 0;
    float3 d = vel / sp;
    float trailing = saturate(dot(wn, -d) * 1.6 + 0.15);
    // bands: a stable hash per slice of the model, each slice a different length
    float slice = floor(dot(objPos, float3(0.37, 1.0, 0.21)) * gSmear2.x);
    float r = frac(sin(slice * 12.9898 + 4.1414) * 43758.5453);
    float zig = lerp(1.0, r, saturate(gSmear.z));
    return -d * (sp - gSmear.y) * gSmear2.y * gSmear.x * trailing * zig;
}

// Linear blend skinning (rigid meshes use one bone with weight 1).
void SkinT(VSIn v, out float3 worldPos, out float3 worldNrm, out float3 worldTan)
{
    float3x4 m = BoneMatrix(v.bones.x) * v.weights.x;
    if (v.weights.y > 0) m += BoneMatrix(v.bones.y) * v.weights.y;
    if (v.weights.z > 0) m += BoneMatrix(v.bones.z) * v.weights.z;
    if (v.weights.w > 0) m += BoneMatrix(v.bones.w) * v.weights.w;
    worldPos = mul(m, float4(v.pos, 1.0));
    worldNrm = normalize(mul((float3x3)m, v.nrm));
    worldTan = mul((float3x3)m, v.tan.xyz);
}
void Skin(VSIn v, out float3 worldPos, out float3 worldNrm)
{
    float3 t;
    SkinT(v, worldPos, worldNrm, t);
}

// ---------------------------------------------------------------- main pass
struct VSOut
{
    float4 pos      : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 nrm      : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float4 tan      : TEXCOORD3;
    float3 objPos   : TEXCOORD4;   // rest (bind) pose position: triplanar maps stick to a moving model
    float3 objNrm   : TEXCOORD5;
    float3 oX       : TEXCOORD6;   // the rest space's axes in the world (object-space triplanar normals)
    float3 oY       : TEXCOORD7;
    float3 oZ       : TEXCOORD8;
};

VSOut VSMain(VSIn v)
{
    VSOut o;
    float3 wp, wn, wt;
    SkinT(v, wp, wn, wt);
    {
        float3x4 m = BoneMatrix(v.bones.x) * v.weights.x;
        if (v.weights.y > 0) m += BoneMatrix(v.bones.y) * v.weights.y;
        if (v.weights.z > 0) m += BoneMatrix(v.bones.z) * v.weights.z;
        if (v.weights.w > 0) m += BoneMatrix(v.bones.w) * v.weights.w;
        o.oX = mul((float3x3)m, float3(1, 0, 0)); o.oY = mul((float3x3)m, float3(0, 1, 0)); o.oZ = mul((float3x3)m, float3(0, 0, 1));
    }
    o.objPos = v.pos;
    o.objNrm = v.nrm;
    wp += SmearOffset(v.pos, v.weights, v.bones, wp, wn) * (gInfo.y ? gSmearMask[v.vid] : 1.0);
    o.pos = mul(gViewProj, float4(wp, 1.0));
    o.worldPos = wp;
    o.nrm = wn;
    o.uv = v.uv;
    o.tan = float4(wt, v.tan.w);
    return o;
}

// Wireframe: same as the main pass, pulled a hair towards the camera so lines sit on top.
VSOut VSWire(VSIn v)
{
    VSOut o = VSMain(v);
    // Pull the lines towards the camera by a fraction of their distance (0.15%), so they win over
    // their own surface but stay hidden behind anything in front - a fixed depth-buffer offset
    // grew to centimetres at a normal viewing distance and let lines show through clothes.
    float3 toCam = gCameraPos.xyz - o.worldPos;
    float d = length(toCam);
    float3 wp = o.worldPos + toCam * (0.0015 + 0.0004 / max(d, 1e-3));
    o.pos = mul(gViewProj, float4(wp, 1.0));
    o.pos.z = max(o.pos.z, 0.0);
    return o;
}
float4 PSWire(VSOut i) : SV_Target
{
    return float4(gBaseColor.rgb, gBaseColor.a);
}

float3 SrgbToLinear(float3 c) { return pow(max(c, 0.0), 2.2); }

float IGN(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }

static const float2 kPoisson[16] = {
    float2(-0.9420, -0.3991), float2(0.9456, -0.7689), float2(-0.0942, -0.9294), float2(0.3450, 0.2939),
    float2(-0.9159, 0.4577), float2(-0.8154, -0.8791), float2(-0.3828, 0.2768), float2(0.9748, 0.7565),
    float2(0.4432, -0.9751), float2(0.5374, -0.4737), float2(-0.2650, -0.4189), float2(0.7920, 0.1909),
    float2(-0.2419, 0.9971), float2(-0.8141, 0.9144), float2(0.1998, 0.7864), float2(0.1438, -0.1410) };

// EVSM (exponential variance shadow maps): pre-filtered, so a soft edge is a smooth blur at any width
static const float kEvsmPos = 40.0, kEvsmNeg = 8.0;
float2 EvsmWarp(float d) { return float2(exp(kEvsmPos * d), -exp(-kEvsmNeg * d)); }
float Chebyshev(float2 m, float t, float minVar)
{
    float var = max(m.y - m.x * m.x, minVar);
    float dd = t - m.x;
    float p = var / (var + dd * dd);
    return t <= m.x ? 1.0 : p;
}
float EvsmVisibility(float4 m, float d)
{
    float2 w = EvsmWarp(d);
    float dp = 2e-4 * kEvsmPos * w.x, dn = 2e-4 * kEvsmNeg * abs(w.y);
    float pv = Chebyshev(m.xy, w.x, dp * dp);
    float nv = Chebyshev(m.zw, w.y, dn * dn);
    float v = min(pv, nv);
    return saturate((v - 0.15) / 0.85);   // trims the faint light bleed where shadows overlap
}

// Soft shadows (PCSS): the further the shadow is from what casts it, and the bigger the light,
// the softer its edge - like a real area light. Sharp contact edges from the depth map (PCF), wide soft
// edges from the pre-blurred moments, so a big soft light gives clean, smooth shadows instead of grain.
float ShadowFactor(float3 worldPos, float3 n, float2 screen)
{
    if (gShadowParams.w < 0.5) return 1.0;
    float4 sp = mul(gLightViewProj, float4(worldPos + n * gShadowParams.y, 1.0));
    float3 p = sp.xyz / sp.w;
    float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x > 1 || uv.y < 0 || uv.y > 1 || p.z > 1) return 1.0;
    float depth = p.z - 0.0004;
    float texel = gShadowParams.x;
    float k = gShadowParams.z;
    float angle = IGN(screen) * 6.2831853;
    float2x2 rot = float2x2(cos(angle), -sin(angle), sin(angle), cos(angle));

    // 1) How far the blockers are: averaged over the search area from the blurred moments (smooth, no
    //    per-pixel guessing), the way Variance Soft Shadow Mapping estimates it
    float searchR = clamp(k * 0.15, 1.5, 160.0);
    uint mw, mh, mlev; gShadowMoments.GetDimensions(0, mw, mh, mlev);
    float momScale = mw * texel;   // moments texels per shadow-map texel
    float lodS = log2(max(searchR * momScale * 2.0, 1.0));
    float4 ms = gShadowMoments.SampleLevel(gClamp, uv, lodS);
    float wr = EvsmWarp(depth).x;
    float dsr = 2e-4 * kEvsmPos * wr;
    float pLit = Chebyshev(ms.xy, wr, dsr * dsr);
    float pen;
    if (pLit > 0.995) {
        // nothing around blocks it - but a fine detail may still: check the depth map right here
        float d0 = gShadowMap.SampleLevel(gClamp, uv, 0);
        if (d0 >= depth) return 1.0;
        pen = 1.0;
    } else {
        float zb = (ms.x - pLit * wr) / max(1.0 - pLit, 1e-4);
        float blocker = log(max(zb, 1e-6)) / kEvsmPos;
        blocker = min(blocker, depth);
        pen = clamp((depth - blocker) * k, 1.0, 160.0);
    }

    // 2) Sharp part: PCF on the depth map (crisp contact shadows, fine detail)
    float sharp = 0;
    {
        float r = min(pen, 4.0);
        [unroll] for (int s = 0; s < 16; s++)
        {
            float2 o = mul(rot, kPoisson[s]) * r * texel;
            sharp += gShadowMap.SampleCmpLevelZero(gShadowSampler, uv + o, depth - r * texel * 0.25);
        }
        sharp /= 16.0;
    }
    if (pen <= 2.5) return sharp;
    // 3) Soft part: the moments blurred to the penumbra's width (trilinear between mips)
    float lod = log2(max(pen * momScale * 1.6, 1.0));
    float soft = EvsmVisibility(gShadowMoments.SampleLevel(gClamp, uv, lod), depth - 0.0006);
    return lerp(sharp, soft, saturate((pen - 2.5) / 5.0));
}

// How lit the floor is around p (the key's shadow there), averaged over radius r (metres): cheap, 8 taps
float FloorLit(float3 p, float r)
{
    if (gShadowParams.w < 0.5) return 1.0;
    float4 a = mul(gLightViewProj, float4(p, 1.0));
    float4 b = mul(gLightViewProj, float4(p + float3(r, 0, 0), 1.0));
    float3 pa = a.xyz / a.w, pb = b.xyz / b.w;
    float2 uv = pa.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x > 1 || uv.y < 0 || uv.y > 1 || pa.z > 1) return 1.0;
    float ruv = max(length(pb.xy - pa.xy) * 0.5, 1e-5);
    float sum = 0;
    [unroll] for (int k = 0; k < 8; k++)
        sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, uv + kPoisson[k * 2] * ruv, pa.z - 0.002);
    return sum / 8.0;
}

// How much material the key light crosses to reach this point (metres), read from the shadow map:
// the depth here minus the depth of the first surface the light hits. Thin = ears, fingers.
float KeyThickness(float3 worldPos)
{
    if (gShadowParams.w < 0.5) return 0.02;
    float4 sp = mul(gLightViewProj, float4(worldPos, 1.0));
    float3 p = sp.xyz / sp.w;
    float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x > 1 || uv.y < 0 || uv.y > 1) return 0.02;
    float occ = gShadowMap.SampleLevel(gClamp, uv, 0);
    return max(p.z - occ, 0.0) * gToon4.w;
}
// Light through the object: strongest looking towards the light, fading with thickness
// (red travels furthest, like skin).
float3 Translucency(float3 N, float3 V, float3 L, float3 rad, float3 albedo, float thick)
{
    if (gTrans.w <= 0.001) return 0;
    float3 tc = SrgbToLinear(gTrans.rgb);
    float3 Lt = normalize(L + N * 0.25);
    float through = pow(saturate(dot(V, -Lt)), 3.0) * 1.2 + saturate(-dot(N, L)) * 0.6;
    float3 att = exp(-thick / (gTrans2.x * max(tc, 0.08) + 1e-4));
    return gTrans.w * g_transMul * tc * albedo * rad * through * att;
}
// Subsurface scatter: light wraps past the terminator, tinted by the scatter colour (each colour
// channel wraps by its own amount, so the edge goes red / orange like skin).
float3 ScatterWrap(float3 N, float3 L, float3 rad, float3 albedo, float3 sssCol, float sss, float w)
{
    float ndl = dot(N, L);
    float3 wc = w * (0.35 + sssCol);
    float3 wrap = saturate((ndl + wc) / (1.0 + wc)) - saturate(ndl);
    return sss * wrap * sssCol * g_sssTint * albedo * rad * 1.6;
}

// ---- Subsurface scattering (real time): pre-integrated diffusion ----
// gSssLut holds the Lambert falloff convolved with a Burley diffusion profile over a curved surface:
// x = N.L, y = sqrt(scatter distance / surface radius / 3). Each colour channel looks it up with its own
// scatter distance (red travels furthest), so light bleeds past the terminator by the real distance in mm,
// further round tight curves (nose, ears, lips) than over the forehead. The red channel also sees a softer
// normal (pores and fine wrinkles melt in red, stay crisp in blue), and shadow edges bleed the same way.
Texture2D<float> gSssLut : register(t23);
static float g_sssAmt = 0;           // how much of the diffuse light scatters (Scatter x mask), 0 = plain Lambert
static float3 g_sssR = 0;            // per-channel scatter distance, metres
static float g_sssCurv = 1;          // surface curvature, 1 / metres
static float3 g_sssNr = float3(0, 1, 0), g_sssNg = float3(0, 1, 0), g_sssNb = float3(0, 1, 0);
float SssLut(float ndl, float sr) { return gSssLut.SampleLevel(gClamp, float2(ndl * 0.5 + 0.5, sqrt(saturate(sr / 3.0))), 0); }
float3 SssNdotL(float3 L)
{
    float3 sr = g_sssR * g_sssCurv;
    return float3(SssLut(dot(g_sssNr, L), sr.r), SssLut(dot(g_sssNg, L), sr.g), SssLut(dot(g_sssNb, L), sr.b));
}

// GGX microfacet specular
float D_GGX(float NdotH, float a)
{
    // a floor on the width and no added epsilon: at roughness 0 the highlight is small and very bright
    // (the epsilon used to swallow the peak, so the highlight vanished as the roughness went down)
    a = max(a, 0.004);
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-12);
}
float G_Smith(float NdotV, float NdotL, float rough)
{
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float gv = NdotV / (NdotV * (1.0 - k) + k);
    float gl = NdotL / (NdotL * (1.0 - k) + k);
    return gv * gl;
}
static float3 g_f90 = float3(1, 1, 1);   // reflectance at grazing angles (Marmoset's Fresnel)
float3 F_Schlick(float3 f0, float VdotH) { return f0 + (g_f90 - f0) * pow(1.0 - VdotH, 5.0); }

float3 EnvBRDFApprox(float3 f0, float rough, float NdotV)
{
    const float4 c0 = float4(-1, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1, 0.0425, 1.04, -0.04);
    float4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}

// HDRI lookup (equirectangular), blurrier for rough surfaces.
float3 EnvHdri(float3 dir, float blur)
{
    float c = cos(gEnv.z), s = sin(gEnv.z);
    float3 d = float3(dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c);
    float2 uv = float2(atan2(d.x, -d.z) / (2.0 * PI) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / PI);
    uint w, h, levels;
    gEnvTex.GetDimensions(0, w, h, levels);
    return gEnvTex.SampleLevel(gLinear, uv, blur * (levels - 1)).rgb * gEnv.y;
}

// Procedural "studio" environment: sky/floor gradient plus a softbox along the key light.
float3 StudioEnv(float3 dir, float rough)
{
    if (gEnv.x > 0.5) return EnvHdri(dir, sqrt(rough) * 0.85);
    float t = smoothstep(-0.3, 0.5, dir.y);
    float3 env = lerp(gGroundColor.rgb * 0.5, gSkyColor.rgb, t);
    float power = lerp(400.0, 3.0, rough);
    float box = pow(saturate(dot(dir, gKeyDir.xyz)), power) * (power + 2.0) / 8.0;
    env += gKeyColor.rgb * gKeyDir.w * box * 0.25;
    return env;
}
float3 Irradiance(float3 N)
{
    if (gEnv.x > 0.5) return EnvHdri(N, 0.92) * 1.0;
    return lerp(gGroundColor.rgb, gSkyColor.rgb, N.y * 0.5 + 0.5) * gSkyColor.w;
}

float3 DirectLight(float3 N, float3 V, float3 L, float3 radiance, float3 albedo, float rough, float metal, float3 f0, float specScale)
{
    float NdotL = saturate(dot(N, L));
    // subsurface: the diffuse part sees the scattered falloff (it reaches past the terminator)
    float3 dNL = NdotL;
    if (g_sssAmt > 0.001) dNL = lerp(dNL, SssNdotL(L), g_sssAmt);
    if (NdotL <= 0 && dot(dNL, 1) <= 1e-5) return 0;
    float3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = saturate(dot(N, H));
    float a = rough * rough;
    float3 F = F_Schlick(f0, saturate(dot(V, H)));
    float3 spec;
    if (g_anisoOn) {
        // Burley's anisotropic GGX with the height-correlated Smith visibility
        float an = abs(g_anisoAmt), aspect = sqrt(1.0 - 0.9 * an);
        float ax = max(a / aspect, 0.002), ay = max(a * aspect, 0.002);
        float3 T = g_anisoAmt >= 0 ? g_aT : g_aB, B = g_anisoAmt >= 0 ? g_aB : g_aT;
        float th = dot(T, H) / ax, bh = dot(B, H) / ay;
        float dd = th * th + bh * bh + NdotH * NdotH;
        float D = 1.0 / (PI * ax * ay * dd * dd);
        float lv = NdotL * sqrt(ax * ax * dot(T, V) * dot(T, V) + ay * ay * dot(B, V) * dot(B, V) + NdotV * NdotV);
        float ll = NdotV * sqrt(ax * ax * dot(T, L) * dot(T, L) + ay * ay * dot(B, L) * dot(B, L) + NdotL * NdotL);
        spec = D * (0.5 / (lv + ll + 1e-5)) * F * specScale;
    } else spec = D_GGX(NdotH, a) * G_Smith(NdotV, NdotL, rough) * F / (4.0 * NdotV * NdotL + 1e-4) * specScale;
    if (g_glintOn) spec += GlintTerm(N, H) * lerp(float3(1, 1, 1), f0 / max(max(f0.r, f0.g), max(f0.b, 1e-3)), metal) * specScale;
    float3 kd = (1.0 - F) * (1.0 - metal);
    return (kd * albedo / PI * dNL + spec * NdotL) * radiance * PI;
}

// Hair: Kajiya-Kay strands with two shifted highlights (Scheuermann / Marschner style):
// a sharp white one and a wider one tinted by the hair colour.
float StrandSpec(float3 T, float3 H, float exponent)
{
    float th = dot(T, H);
    float s = sqrt(max(0.0, 1.0 - th * th));
    return smoothstep(-1.0, 0.0, th) * pow(s, exponent);
}
float3 HairLight(float3 N, float3 T, float3 V, float3 L, float3 radiance, float3 albedo, float rough, float specAmt)
{
    float ndl = dot(N, L);
    float diff = saturate((ndl + 0.5) / 1.5);
    float3 H = normalize(L + V);
    if (gSubsurface.w > 1.5) {
        // Stylized: one bright shine band along the clumps, crisp like a toon highlight
        float e = lerp(300.0, 20.0, rough);
        float sp = StrandSpec(normalize(T + N * gHair.x), H, e);
        float w = (1.0 - gSH0.w) * 0.45 + 0.02;
        sp = lerp(sp, smoothstep(0.45 - w, 0.45 + w, sp), saturate(gSH0.w));
        float vis = smoothstep(-0.2, 0.3, ndl);
        return (albedo * diff + SrgbToLinear(gShineCol.rgb) * sp * gSH0.z * vis) * radiance;
    }
    float e1 = lerp(500.0, 24.0, rough), e2 = e1 * 0.3;
    float3 T1 = normalize(T + N * gHair.x), T2 = normalize(T + N * gHair.y);
    float vis = smoothstep(-0.3, 0.3, ndl);
    float3 spec = StrandSpec(T1, H, e1) * specAmt * 0.22 * vis;
    spec += StrandSpec(T2, H, e2) * albedo * gHair.z * 0.55 * vis;
    return (albedo * diff + spec) * radiance;
}

float3 ACES(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

// Lights added in the Outliner (no shadows in real time; ray tracing gives them shadows).
float3 ExtraLightDir(int i, float3 P, out float3 radiance)
{
    float type = gLightPos[i].w;
    radiance = gLightCol[i].rgb;
    if (type < 0.5) return -gLightDir[i].xyz;
    float3 d = gLightPos[i].xyz - P;
    float dist2 = max(dot(d, d), 1e-6);
    float dist = sqrt(dist2);
    float3 L = d / dist;
    float r = gLightPar[i].y;
    float win = saturate(1.0 - pow(dist / max(gLightCol[i].w, 1e-3), 4.0));
    radiance *= win * win / (dist2 + r * r);
    if (type < 1.5) radiance *= smoothstep(gLightDir[i].w, gLightPar[i].x, dot(-L, gLightDir[i].xyz));
    else if (type > 2.5) radiance *= saturate(dot(-L, gLightDir[i].xyz));
    return L;
}

// Stylized hair: everything is made from the card's UVs, no textures needed.
// Across the card it is split into clumps; each clump gets a rounded "tube" normal (so the
// shine forms bands), its own shade, and its own tip length. Near the tip each clump narrows
// to a point and the rest is cut away, so cards read as separate clumps.
float Hash11(float x) { return frac(sin(x * 127.1 + 11.7) * 43758.5453); }
void SHairCoords(float2 uv, out float tip, out float x, out float seed)
{
    float along = gHair.w > 0.5 ? uv.y : uv.x;
    float across = gHair.w > 0.5 ? uv.x : uv.y;
    tip = gSH2.y > 0.5 ? 1.0 - along : along;
    float u = across * max(gSH0.x, 1.0);
    seed = Hash11(floor(u));
    x = frac(u) * 2.0 - 1.0;
}
float SHairCut(float2 uv)
{
    float tip, x, seed;
    SHairCoords(uv, tip, x, seed);
    float cutLen = gSH1.x * (1.0 - gSH1.y * seed);
    if (tip >= cutLen) return 1.0;
    float k = pow(saturate(tip / max(cutLen, 1e-4)), max(gSH1.z, 0.05) * 0.5);
    return saturate(0.5 + (k - abs(x)) * 6.0);
}

float4 PSMain(VSOut i, bool front : SV_IsFrontFace) : SV_Target
{
    bool texOn = gExtra.z > 0.5;
    uint flags = texOn ? gTexFlags.x : (gTexFlags.x & 128);
    uint flags2 = texOn ? gTexFlags2.x : 0u;
    // the material's UVs (tiling / offset / rotation), then parallax moves them over the height map
    float2 muv = MatUV(i.uv);
    float2 muvDx = ddx(muv), muvDy = ddy(muv);
    float3 wpDx = ddx(i.worldPos), wpDy = ddy(i.worldPos);
    const float uvFoot = max(length(ddx(i.uv)), length(ddy(i.uv)));
    // Triplanar: three projections in the rest pose (object) or the world; set up before any branch (derivatives)
    const bool worldTp = gTP.w > 0.5;
    float3 tpN = normalize(worldTp ? i.nrm : i.objNrm);
    SetupTriplanar(worldTp ? i.worldPos : i.objPos, tpN);
    g_tpOn = gTP.x > 0.5 && gTP.x < 1.5;
    // Screen: the maps are laid on the screen (repeats down its height); "follow" pins the pattern to the model's origin
    {
        float2 suv = i.pos.xy / max(gViewport.y, 1.0);
        float3 originW = i.worldPos - (i.oX * i.objPos.x + i.oY * i.objPos.y + i.oZ * i.objPos.z);
        float4 oc = mul(float4(originW, 1), gViewProj);
        float2 os = float2(oc.x / max(oc.w, 1e-4) * 0.5 + 0.5, 0.5 - oc.y / max(oc.w, 1e-4) * 0.5) * gViewport.xy / max(gViewport.y, 1.0);
        if (gTP.w > 0.5) suv -= os;
        suv *= gTP.y;
        float2 sdx = ddx(suv), sdy = ddy(suv);
        if (gTP.x > 1.5) { muv = suv; muvDx = sdx; muvDy = sdy; }
    }
    if ((flags2 & 1u) && front && !g_tpOn && gTP.x < 1.5) muv = ParallaxUV(muv, i.worldPos, normalize(i.nrm), muvDx, muvDy, wpDx, wpDy);
    g_muv = muv; g_dx = muvDx; g_dy = muvDy;
    float4 tex = gMaterial.z > 0.5 ? MS(gBaseTex, 0) : float4(1, 1, 1, 1);
    if (gMaterial.z > 1.5) tex.rgb = float3(1, 1, 1);
    float alpha = gBaseColor.a * tex.a;
    if (flags & 128) alpha = gBaseColor.a * TexChan(MS(gOpacityTex, 7), 3);
    if (gTexChan.y & 1u) g_sssTint = SrgbToLinear(MS(gScatterTex, 8).rgb);
    if (gTexChan.y & 2u) g_transMul = TexChan(MS(gTransTex, 9), 4);
    if (gTexChan.y & 4u) g_sheenMul = TexChan(MS(gSheenTex, 10), 5);
    // Marmoset's scatter mask (x Mask, from the albedo's alpha, inverted or not)
    {
        const uint mf = (uint)(gTrans2.z + 0.5);
        g_sssMask = gTrans2.y;
        if (mf & 2u) { float a = tex.a; g_sssMask *= (mf & 4u) ? 1.0 - a : a; }
        g_fuzzGloss = (mf & 1u) != 0;
    }
    bool sHair = gSubsurface.w > 1.5;
    if (sHair && gTipCol.w > 0.5) {
        float dt, dx, ds;
        SHairCoords(i.uv, dt, dx, ds);
        return float4(dt, dx * 0.5 + 0.5, ds * 0.3, 1.0);
    }
    if (sHair) alpha = min(alpha, SHairCut(i.uv));
    float aw = max(fwidth(alpha), 1e-4);
    if (gMaterial.w > 2.5) {
        alpha = saturate(alpha);
    } else if (gMaterial.w > 1.5) {
        // Alpha to coverage: sharpen so the edge is crisp but anti-aliased across MSAA samples
        alpha = saturate((alpha - gCoat.w) / aw + 0.5);
        clip(alpha - 0.01);
    } else if (gMaterial.w > 0.5) {
        clip(alpha - gCoat.w);
        alpha = 1.0;
    } else alpha = 1.0;

    float3 albedo = SrgbToLinear(gBaseColor.rgb) * tex.rgb;
    float rough = gMaterial.x;
    float metal = gMaterial.y;
    float ao = 1.0;
    if (flags & 2) {
        float3 orm = MS(gOrmTex, 2).rgb;
        ao = orm.r; rough *= orm.g; metal *= orm.b;
    }
    if (flags & 4) rough *= TexChan(MS(gRoughTex, 3), 0);
    if (flags & 8) metal *= TexChan(MS(gMetalTex, 4), 1);
    if (flags & 16) ao *= TexChan(MS(gAoTex, 5), 2);
    // Emission: Fluorescent - glows with the light that falls on it (added to the diffuse colour, not on top)
    if ((gTexFlags3.y & 4u) && gEmissive.w > 0) {
        float3 fl = SrgbToLinear(gEmissive.rgb) * gEmissive.w;
        if (flags & 32) fl *= MS(gEmissiveTex, 6).rgb;
        albedo += fl * (1.0 - metal);
    }
    ao = lerp(1.0, ao, gMaterial2.z);
    rough = clamp(rough + gExtra.x, 0.04, 1.0);
    metal = saturate(metal);
    float specAmt = gMaterial2.x;

    float3 N = normalize(i.nrm);
    float3 Tg = i.tan.xyz - N * dot(N, i.tan.xyz);
    bool hasT = dot(Tg, Tg) > 1e-10;
    Tg = hasT ? normalize(Tg) : normalize(cross(N, abs(N.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
    float3 Bt = cross(N, Tg) * (i.tan.w < 0 ? -1.0 : 1.0);
    if (g_tpOn && ((flags & 1) || (flags2 & 2u))) {
        // triplanar normals: built in the projection space, then into the world
        float3 n = tpN;
        if (flags & 1) n = TriplanarNormal(gNormalTex, flags, gMaterial2.y, n, false, 0, float2(1, 1));
        if (flags2 & 2u) {
            float w = gPom2.z;
            if (flags2 & 4u) w *= Chan4(MS(gDetailMaskTex, 17), (gTexFlags2.z >> 2) & 3u);
            n = TriplanarNormal(gDetailTex, flags, 1.0, n, true, w, gUVRot.zw);
        }
        N = worldTp ? n : normalize(i.oX * n.x + i.oY * n.y + i.oZ * n.z);
    } else if (((flags & 1) || (flags2 & 2u)) && hasT) {
        float3 nt = float3(0, 0, 1);
        if (flags & 1) {
            nt = MS(gNormalTex, 1).xyz * 2.0 - 1.0;
            if (flags & 64) nt.y = -nt.y;
            if (flags & 256) nt.x = -nt.x;
            if (flags & 512) nt.z = -nt.z;
            nt.xy *= gMaterial2.y;
            nt = normalize(float3(nt.xy, max(nt.z, 0.05)));
        }
        // detail normals (pores, weave, scratches): a tiling map blended on top (reoriented normal mapping)
        if (flags2 & 2u) {
            float2 duv = muv * gUVRot.zw;
            float3 nd = gDetailTex.SampleGrad(gLinear, duv, muvDx * gUVRot.zw, muvDy * gUVRot.zw).xyz * 2.0 - 1.0;
            if (flags2 & 8u) nd.y = -nd.y;
            float w = gPom2.z;
            if (flags2 & 4u) w *= Chan4(MS(gDetailMaskTex, 17), (gTexFlags2.z >> 2) & 3u);
            nd = normalize(float3(nd.xy * w, max(nd.z, 0.05)));
            float3 t = nt + float3(0, 0, 1), u = nd * float3(-1, -1, 1);
            nt = normalize(t * dot(t, u) / max(t.z, 1e-4) - u);
        }
        N = normalize(Tg * nt.x + Bt * nt.y + N * max(nt.z, 0.05));
    }
    // Reflection: Anisotropic (direction from the angle and the direction map) / Glint
    g_anisoOn = (gTexFlags3.y & 1u) != 0 && gSubsurface.w < 0.5;
    if (g_anisoOn) {
        float2 d = float2(cos(gAniso.y), sin(gAniso.y));
        if (gTexFlags3.y & 8u) {
            float2 m = MS(gAnisoTex, 19).rg * 2.0 - 1.0;
            if (gTexFlags3.y & 16u) m = m.yx;
            if (dot(m, m) > 1e-6) { m = normalize(m); d = float2(m.x * d.x - m.y * d.y, m.x * d.y + m.y * d.x); }
        }
        float3 t = Tg * d.x + Bt * d.y;
        g_aT = normalize(t - N * dot(N, t));
        g_aB = cross(N, g_aT);
        g_anisoAmt = gAniso.x;
    }
    g_glintOn = (gTexFlags3.y & 2u) != 0 && gSubsurface.w < 0.5 && gGlint.x > 0;
    if (g_glintOn) {
        g_glintUV = i.uv * gGlint.z;
        g_glintFoot = uvFoot * gGlint.z;
        g_gT = normalize(Tg - N * dot(N, Tg)); g_gB = cross(N, g_gT);
    }
    float shSeed = 0;
    if (sHair) {
        float tip, x;
        SHairCoords(i.uv, tip, x, shSeed);
        float3 acrossT = gHair.w > 0.5 ? Tg : Bt;
        float slope = x / sqrt(max(1.0 - x * x * 0.97, 0.03));
        N = normalize(N - acrossT * slope * gSH0.y * 0.6);
        if (gSH2.w > 0.5) {
            float g = smoothstep(gSH1.w - gSH2.x * 0.5, gSH1.w + gSH2.x * 0.5 + 1e-3, tip);
            albedo = lerp(SrgbToLinear(gTipCol.rgb), SrgbToLinear(gRootCol.rgb), g) * tex.rgb;
        }
        albedo *= 1.0 + (shSeed - 0.5) * 2.0 * gSH2.z;
    }
    if (!front) N = -N;
    float3 V = normalize(gCameraPos.xyz - i.worldPos);
    g_sssAmt = (gShading.y < 0.5 && gSubsurface.w < 0.5) ? saturate(gCoat.z * g_sssMask) * (1.0 - metal) : 0.0;
    if (g_sssAmt > 0.001) {
        float3 Nv = normalize(i.nrm) * (front ? 1.0 : -1.0);
        float dP = length(fwidth(i.worldPos));
        g_sssCurv = clamp(length(fwidth(Nv)) / max(dP, 1e-7), 2.0, 2000.0);
        // Scatter Color sets how far each channel travels (white = all the same; skin's red goes furthest)
        float3 sc = max(gSubsurface.rgb * sqrt(g_sssTint), 0.04);
        g_sssR = max(gMaterial2.w, 1e-6) * sc;
        float3 bl = saturate(g_sssR * 1000.0 / 2.5) * g_sssAmt;   // 2.5 mm+: the normal map's fine detail fully melts
        g_sssNr = normalize(lerp(N, Nv, bl.r * 0.85));
        g_sssNg = normalize(lerp(N, Nv, bl.g * 0.85));
        g_sssNb = normalize(lerp(N, Nv, bl.b * 0.85));
    }
    float shadow = ShadowFactor(i.worldPos, normalize(i.nrm) * (front ? 1 : -1), i.pos.xy);
    float3 color;
    bool hair = gSubsurface.w > 0.5;
    float3 strand = gHair.w > 0.5 ? Bt : Tg;
    if (gFresnelCol.w != 0) strand = normalize(strand * cos(gFresnelCol.w) + (gHair.w > 0.5 ? Tg : Bt) * sin(gFresnelCol.w));
    int lightCount = (int)gLightInfo.x;

    if (gShading.y < 0.5)
    {
        // ---------- Realistic (PBR) ----------
        float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);
        // Reflectivity: Specular (Marmoset) - the reflectance is set directly, head-on and at grazing angles
        if (gSpecWF.w > 0.5) { f0 = gSpecWF.rgb; metal = 0; }
        g_f90 = gFres90.rgb;
        float specScale = lerp(specAmt, 1.0, metal);
        if (gFilm.x > 0.001) {
            float3 film = ThinFilmColor(saturate(dot(N, V)), gFilm.y, max(gFilm.z, 1.01));
            f0 = lerp(f0, film * max(max(f0.r, f0.g), max(f0.b, 0.25)) * 2.2, gFilm.x);
            specScale = lerp(specScale, max(specScale, 1.0), gFilm.x);
            albedo *= 1.0 - 0.55 * gFilm.x;
        }
        // glass has no diffuse colour of its own: what's behind shows through (added below), the surface only
        // reflects (lights and surroundings) - otherwise it lights up like white plastic and turns milky
        albedo *= 1.0 - saturate(gGlass.x);
        const float3 sheenCol = SrgbToLinear(gSheen.rgb) * gSheen.w * g_sheenMul * (g_fuzzGloss ? rough : 1.0);   // Mask Fuzz with Gloss
        if (hair) {
            color  = HairLight(N, strand, V, gKeyDir.xyz,  gKeyColor.rgb  * gKeyDir.w,  albedo, rough, specAmt) * shadow;
            color += HairLight(N, strand, V, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, rough, specAmt);
            color += HairLight(N, strand, V, gRimDir.xyz,  gRimColor.rgb  * gRimDir.w,  albedo, rough, specAmt);
        } else {
            // Subsurface: the shadow's edge bleeds too, each channel by its own distance (red reaches furthest)
            float3 shadowC = shadow;
            if (g_sssAmt > 0.001) {
                float3 k = saturate(g_sssR * 1000.0 / 3.0) * g_sssAmt * 4.0;
                shadowC = pow(max(shadow, 1e-4), 1.0 / (1.0 + k));
            }
            color  = DirectLight(N, V, gKeyDir.xyz,  gKeyColor.rgb  * gKeyDir.w,  albedo, rough, metal, f0, specScale) * shadowC;
            color += DirectLight(N, V, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, rough, metal, f0, specScale);
            color += DirectLight(N, V, gRimDir.xyz,  gRimColor.rgb  * gRimDir.w,  albedo, rough, metal, f0, specScale);
        }
        [loop] for (int li = 0; li < lightCount; li++) {
            float3 rad;
            float3 L = ExtraLightDir(li, i.worldPos, rad);
            color += hair ? HairLight(N, strand, V, L, rad, albedo, rough, specAmt)
                          : DirectLight(N, V, L, rad, albedo, rough, metal, f0, specScale);
            color += Translucency(N, V, L, rad, albedo, gTrans2.x * 0.5);
            if (gSheen.w > 0.001) {
                float nl = saturate(dot(N, L)), nv = max(dot(N, V), 1e-4);
                color += sheenCol * SheenD(saturate(dot(N, normalize(L + V))), gFilm.w) * SheenV(nv, nl) * nl * rad * PI;
            }
        }
        if (gSheen.w > 0.001) {
            float nv = max(dot(N, V), 1e-4);
            float4 dirs[3] = { gKeyDir, gFillDir, gRimDir };
            float3 cols[3] = { gKeyColor.rgb, gFillColor.rgb, gRimColor.rgb };
            [unroll] for (int k = 0; k < 3; k++) {
                float nl = saturate(dot(N, dirs[k].xyz));
                color += sheenCol * SheenD(saturate(dot(N, normalize(dirs[k].xyz + V))), gFilm.w) * SheenV(nv, nl) * nl * cols[k] * dirs[k].w * PI * (k == 0 ? shadow : 1.0);
            }
        }

        if (gTrans.w > 0.001) {
            color += Translucency(N, V, gKeyDir.xyz, gKeyColor.rgb * gKeyDir.w, albedo, KeyThickness(i.worldPos));
            color += Translucency(N, V, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, gTrans2.x * 0.5);
            color += Translucency(N, V, gRimDir.xyz, gRimColor.rgb * gRimDir.w, albedo, gTrans2.x * 0.5);
        }

        float NdotV = saturate(dot(N, V));
        float3 irradiance = Irradiance(N);
        float3 specColor = EnvBRDFApprox(f0, rough, NdotV);
        float3 kd = (1.0 - specColor) * (1.0 - metal);
        float3 R = reflect(-V, N);
        if (g_anisoOn) {
            float3 B = g_anisoAmt >= 0 ? g_aB : g_aT;
            float3 at = cross(B, V), an = cross(at, B);
            R = reflect(-V, normalize(lerp(N, an, abs(g_anisoAmt) * saturate(rough * 4.0))));
        }
        float occl = lerp(0.6, 1.0, shadow);
        float3 irrD = irradiance;
        if (g_sssAmt > 0.001) irrD = lerp(irrD, float3(Irradiance(g_sssNr).r, Irradiance(g_sssNg).g, Irradiance(g_sssNb).b), g_sssAmt);
        color += kd * albedo * irrD * ao;
        if (gBounce.w > 0.001) {
            // Bounce light from the floor: the lights hitting the ground (minus the model's own shadow on
            // the floor below) light the undersides - chin, arms, the inside of the legs. Moves with the lights.
            float hgt = max(i.worldPos.y - gGround.x, 0.0);
            float facing = saturate(0.5 - 0.5 * N.y);
            float lit = FloorLit(float3(i.worldPos.x, gGround.x, i.worldPos.z), hgt * 0.8 + 0.05);
            float3 E = gKeyColor.rgb * gKeyDir.w * saturate(gKeyDir.y) * lit + gFillColor.rgb * gFillDir.w * saturate(gFillDir.y) + gRimColor.rgb * gRimDir.w * saturate(gRimDir.y);
            color += kd * albedo * gBounce.rgb * E * facing * ao * gBounce.w;
        }
        float envSpec = hair ? 0.4 : 1.0;
        color += specColor * StudioEnv(R, rough) * (gEnv.x > 0.5 ? 1.0 : gSkyColor.w) * gShading.z * occl * specScale * ao * envSpec;
        if (gSheen.w > 0.001 && !hair)
            color += sheenCol * pow(1.0 - NdotV, 4.0) * irradiance * ao * 0.8;

        float coat = gCoat.x;
        g_anisoOn = false; g_glintOn = false;   // the clear coat on top is plain GGX
        if (coat > 0.001 && !hair) {
            float cr = clamp(gCoat.y, 0.02, 1.0);
            float3 cf0 = float3(0.04, 0.04, 0.04);
            float Fc = (cf0 + (1.0 - cf0) * pow(1.0 - NdotV, 5.0)).x * coat;
            float3 coatSpec = DirectLight(N, V, gKeyDir.xyz, gKeyColor.rgb * gKeyDir.w, float3(0, 0, 0), cr, 1.0, cf0, 1.0) * shadow;
            coatSpec += EnvBRDFApprox(cf0, cr, NdotV) * StudioEnv(R, cr) * (gEnv.x > 0.5 ? 1.0 : gSkyColor.w) * gShading.z * occl;
            color = color * (1.0 - Fc) + coatSpec * coat;
        }
    }
    else
    {
        // ---------- Stylized (toon) ----------
        float ndl = dot(N, gKeyDir.xyz);
        float soft = max(gToon.y, 0.001);
        float keySoft = max(soft, gToon3.x);
        // Stylized skin: any subsurface material (Skin) gets the painted-skin look - a softer edge to the
        // shade, a warm saturated band where light turns to shadow, shadows tinted by the Scatter Color
        const float tSss = saturate(gCoat.z * g_sssMask) * (1.0 - metal) * (gSubsurface.w < 0.5 ? 1.0 : 0.0);
        const float3 tSssCol = SrgbToLinear(gSubsurface.rgb) * g_sssTint;
        keySoft *= 1.0 + tSss * 1.5;
        float form = smoothstep(-keySoft, keySoft, ndl);
        if (gToon.x > 2.5) form = form * 0.55 + smoothstep(0.5 - keySoft, 0.5 + keySoft, ndl) * 0.45;
        float cast = smoothstep(0.3, 0.7, shadow);
        float light = form * cast;
        // Every light counts here too: the key's colour AND intensity, the fill, and added lights,
        // each as a crisp toon band
        float keyI = gKeyDir.w;
        float3 lit = albedo * gKeyColor.rgb * keyI;
        float3 shade = albedo * gToonShadow.rgb * saturate(keyI);
        if (gToon2.w > 0.5) {
            // Two shadow tones like a painted cel: the core shadow (and cast shadows) go deeper
            float3 deep = albedo * gToon2.rgb * saturate(keyI);
            float t = gToon3.w * 2.0 - 1.0;
            float core = smoothstep(t - keySoft, t + keySoft, ndl);
            float3 s2 = lerp(deep, shade, core);
            if (gToon4.x > 0.5) s2 = lerp(deep, s2, saturate(cast + (1.0 - form)));
            shade = s2;
        }
        shade = lerp(shade, shade * normalize(gKeyColor.rgb + 1e-3) * 1.7, gToon4.y);
        if (tSss > 0.001) {
            // warm shade: the scatter colour, kept as bright as the plain shade so only the hue shifts
            float3 warm = shade * tSssCol / max(dot(tSssCol, float3(0.2126, 0.7152, 0.0722)), 0.05);
            shade = lerp(shade, warm, tSss * 0.55);
        }
        color = lerp(shade, lit, light);
        if (tSss > 0.001) {
            // the terminator band: strongest exactly where light meets shade
            float edge = saturate(light * (1.0 - light) * 4.0);
            color += albedo * tSssCol * gKeyColor.rgb * saturate(keyI) * edge * tSss * 0.45;
        }
        float fillSoft = max(soft, gToon3.y);
        float fillBand = smoothstep(-fillSoft, fillSoft, dot(N, gFillDir.xyz));
        color += albedo * gFillColor.rgb * gFillDir.w * fillBand * 0.35;
        [loop] for (int tl = 0; tl < (int)gLightInfo.x; tl++) {
            float3 rad;
            float3 L = ExtraLightDir(tl, i.worldPos, rad);
            float ls = max(soft, gLightPar[tl].y * 0.5);
            float band = smoothstep(-ls, ls, dot(N, L));
            if (gToon.x > 2.5) band = band * 0.55 + smoothstep(0.5 - ls, 0.5 + ls, dot(N, L)) * 0.45;
            color += albedo * rad * band;
        }
        color += albedo * gSkyColor.rgb * gSkyColor.w * 0.15;
        color *= lerp(1.0, ao, 0.5);

        float3 H = normalize(V + gKeyDir.xyz);
        float specEdge = 1.0 - gToon.w * 0.1;
        float spec;
        if (hair) spec = smoothstep(0.5 - gExtra.y * 4.0, 0.5 + gExtra.y * 4.0, StrandSpec(normalize(strand + N * gHair.x), H, 80.0)) * light * specAmt;
        else spec = smoothstep(specEdge - gExtra.y, specEdge + gExtra.y, saturate(dot(N, H))) * light * (1.0 - rough) * specAmt;
        color += spec * gKeyColor.rgb * saturate(keyI) * 0.7;

        float fres = 1.0 - saturate(dot(N, V));
        float rimMask = saturate(dot(N, gRimDir.xyz) * 0.5 + 0.5);
        float rs = max(gToonRim.w, 0.005);
        float rim = smoothstep(1.0 - gToon.z - rs, 1.0 - gToon.z + rs, fres) * rimMask * gToonShadow.w;
        color += rim * gToonRim.rgb * gRimColor.rgb * saturate(gRimDir.w);
    }

    if (gShineCol.w > 0) {
        float fr = pow(1.0 - saturate(dot(N, V)), max(gRootCol.w, 0.5));
        color += SrgbToLinear(gFresnelCol.rgb) * gShineCol.w * fr;
    }
    if (gEmissive.w > 0 && !(gTexFlags3.y & 4u)) {
        float3 e = SrgbToLinear(gEmissive.rgb);
        if (flags & 32) e *= MS(gEmissiveTex, 6).rgb;
        color += e * gEmissive.w;
    }

    color *= gShading.x;
    if (gTexFlags2.w & 1u) color = albedo;   // Diffusion: Unlit - the albedo as it is, no lighting
    if (gShading.w > 0.5 && !(gTexFlags2.w & 1u)) color = ACES(color); else color = saturate(color);
    float3 outC = pow(color, 1.0 / 2.2);
    if (gGlass.x > 0.001) {
        // Glass: what's behind, bent by the surface (more for a higher IOR), split by colour (dispersion),
        // blurred when rough, tinted; reflections take over at grazing angles (Fresnel)
        uint bw, bh; gBehind.GetDimensions(bw, bh);
        float2 suv = i.pos.xy / float2(bw, bh);
        // the bend: follow the refracted ray (IOR) down to what lies behind - `depth` behind the surface (the
        // material's Depth behind: a cornea over an iris ~3 mm, a shell lying on the skin almost none) - and see
        // where that lands on the screen. It scales with the object and its distance, unlike a fixed shift.
        float2 bend = 0;
        if (gGlassCol.w > 1e-5) {
            float3 Rr = refract(-V, N, 1.0 / max(gGlass.y, 1.0001));
            float3 Rs = -V;   // straight through
            float4 a = mul(gViewProj, float4(i.worldPos + Rs * gGlassCol.w, 1));
            float4 b2 = mul(gViewProj, float4(i.worldPos + Rr * gGlassCol.w, 1));
            if (a.w > 1e-4 && b2.w > 1e-4) {
                float2 sa = a.xy / a.w, sb = b2.xy / b2.w;
                bend = -float2(sb.x - sa.x, -(sb.y - sa.y)) * 0.5;
                float lb = length(bend);
                if (lb > 0.08) bend *= 0.08 / lb;   // never more than 8% of the screen (Marmoset's distortion limit)
            }
        }
        float d = gGlass.z * 0.35;
        float blur = gGlass.w * gGlass.w * 0.03;
        float3 b = 0;
        [unroll] for (int k = 0; k < 4; k++) {
            float2 j = blur * float2(k == 0 ? 1 : k == 1 ? -1 : 0, k == 2 ? 1 : k == 3 ? -1 : 0);
            b.r += gBehind.SampleLevel(gLinear, suv - bend * (1.0 - d) + j, 0).r;
            b.g += gBehind.SampleLevel(gLinear, suv - bend + j, 0).g;
            b.b += gBehind.SampleLevel(gLinear, suv - bend * (1.0 + d) + j, 0).b;
        }
        b *= 0.25 * gGlassCol.rgb;
        float f0 = saturate(pow((gGlass.y - 1.0) / (gGlass.y + 1.0), 2.0) * specAmt * specAmt);   // Specular: glass reflection strength
        float F = f0 + (1.0 - f0) * pow(1.0 - saturate(abs(dot(N, V))), 5.0);
        if (gGlassCol.w <= 1e-5) F = 2 * F / (1 + F);   // a thin shell reflects from both faces
        // what's behind, through the glass, plus the glass's own reflections and highlights on top (outC)
        outC = saturate(outC + b * gGlass.x * (1.0 - F));
        return float4(outC, 1.0);
    }
    return float4(outC, alpha);
}

// ---------------------------------------------------------------- shadow map
struct ShadowOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
ShadowOut VSShadow(VSIn v)
{
    ShadowOut o;
    float3 wp, wn;
    Skin(v, wp, wn);
    o.pos = mul(gLightViewProj, float4(wp, 1.0));
    o.uv = v.uv;
    return o;
}
void PSShadow(ShadowOut i)
{
    if (gMaterial.w > 0.5) {
        float a = gBaseColor.a;
        float2 suv = MatUV(i.uv);
        if (gTexFlags.x & 128) a *= TexChan(gOpacityTex.Sample(gLinear, ((gTexFlags3.x >> 7) & 1u) ? UdimUV(suv) : suv), 3);
        else if (gMaterial.z > 0.5) a *= gBaseTex.Sample(gLinear, (gTexFlags3.x & 1u) ? UdimUV(suv) : suv).a;
        if (gSubsurface.w > 1.5) a = min(a, SHairCut(i.uv));
        clip(a - gCoat.w);
    }
}

// ---------------------------------------------------------------- outline (inverted hull)
float4 VSOutline(VSIn v) : SV_Position
{
    float3 wp, wn;
    Skin(v, wp, wn);
    wp += SmearOffset(v.pos, v.weights, v.bones, wp, wn) * (gInfo.y ? gSmearMask[v.vid] : 1.0);
    float k = gCameraPos.w;
    float dist = k < 0 ? 1.0 : length(gCameraPos.xyz - wp);
    float width = gMaterial.x;
    if (k >= 0) {
        // Hand-drawn: the pen pressure wanders along the line (smooth noise on the model's surface)
        if (gOutlineX.x > 0) {
            float3 q = v.pos * gOutlineX.y;
            float n = sin(q.x * 1.7 + sin(q.y * 2.3)) * 0.5 + sin(q.y * 3.1 + q.z * 1.3) * 0.3 + sin(q.z * 4.7 + q.x * 2.9) * 0.2;
            width *= max(0.0, 1.0 + gOutlineX.x * n * 1.4);
        }
        if (gOutlineX.w > 0) width *= lerp(1.0, 1.0 / (1.0 + dist * 0.25), gOutlineX.w);
    }
    wp += wn * width * dist * abs(k);
    return mul(gViewProj, float4(wp, 1.0));
}
float4 PSOutline() : SV_Target
{
    return float4(gBaseColor.rgb, 1.0);
}

// ---------------------------------------------------------------- grid
struct GridIn  { float3 pos : POSITION; float4 col : COLOR; };
struct GridOut { float4 pos : SV_Position; float4 col : COLOR; float3 wp : TEXCOORD0; };
GridOut VSGrid(GridIn v)
{
    GridOut o;
    o.pos = mul(gViewProj, float4(v.pos, 1.0));
    o.col = v.col;
    o.wp = v.pos;
    return o;
}
float4 PSGrid(GridOut i) : SV_Target
{
    float d = length(i.wp.xz);
    float fade = 1.0 - smoothstep(gGround.w * 0.5, gGround.w, d);
    return float4(i.col.rgb, i.col.a * fade);
}

// ---------------------------------------------------------------- ground shadow catcher
struct GroundOut { float4 pos : SV_Position; float3 wp : TEXCOORD0; };
GroundOut VSGround(uint id : SV_VertexID)
{
    float2 c[6] = { float2(-1, -1), float2(-1, 1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(1, -1) };
    GroundOut o;
    float3 wp = float3(c[id].x * gGround.z, gGround.x, c[id].y * gGround.z);
    o.pos = mul(gViewProj, float4(wp, 1.0));
    o.wp = wp;
    return o;
}
float4 PSGround(GroundOut i) : SV_Target
{
    float s = ShadowFactor(i.wp, float3(0, 1, 0), i.pos.xy);
    float fade = 1.0 - smoothstep(gGround.z * 0.4, gGround.z, length(i.wp.xz));
    return float4(0, 0, 0, (1.0 - s) * gGround.y * fade);
}

// ---------------------------------------------------------------- joints (Maya-style bones)
struct JointIn  { float3 pos : POSITION; float3 nrm : NORMAL; float4 col : COLOR; };
struct JointOut { float4 pos : SV_Position; float3 wp : TEXCOORD0; float3 nrm : TEXCOORD1; float4 col : COLOR; };
JointOut VSJoint(JointIn v)
{
    JointOut o;
    o.pos = mul(gViewProj, float4(v.pos, 1.0));
    o.wp = v.pos;
    o.nrm = v.nrm;
    o.col = v.col;
    return o;
}
float4 PSJoint(JointOut i) : SV_Target
{
    float3 V = normalize(gCameraPos.xyz - i.wp);
    float facing = abs(dot(normalize(i.nrm), V));
    float3 c = i.col.rgb * (0.35 + 0.65 * facing);
    return float4(c, i.col.a);
}

// ---------------------------------------------------------------- background
float3 ViewRay(float2 svpos)
{
    float2 ndc = float2(svpos.x / gViewport.x * 2.0 - 1.0, 1.0 - svpos.y / gViewport.y * 2.0);
    float4 a = mul(gInvViewProj, float4(ndc, 0.0, 1.0));
    float4 b = mul(gInvViewProj, float4(ndc, 1.0, 1.0));
    return normalize(b.xyz / b.w - a.xyz / a.w);
}
float3 BackgroundGradient(float2 uv)
{
    float3 c = lerp(gBgTop.rgb, gBgBottom.rgb, saturate(uv.y));
    float2 d = uv - 0.5;
    return c;
}
float3 BackgroundAt(float2 svpos)
{
    float2 uv = svpos / gViewport.xy;
    if (gEnv.x > 0.5 && gEnv.w > 0.5) {
        float3 c = EnvHdri(ViewRay(svpos), gLightInfo.y);
        // HDRIs are linear and bright: show them through the same exposure/tonemap as the model
        c *= gShading.x;
        c = gShading.w > 0.5 ? ACES(c) : saturate(c);
        c = pow(c, 1.0 / 2.2);
        float2 d = uv - 0.5;
        return c;
    }
    return BackgroundGradient(uv);
}

// ---------------------------------------------------------------- infinite floor + grid
struct PlaneHit { float3 wp; float depth; float dist; bool ok; };
PlaneHit RayToFloor(float4 svpos)
{
    PlaneHit h;
    float2 ndc = float2(svpos.x / gViewport.x * 2.0 - 1.0, 1.0 - svpos.y / gViewport.y * 2.0);
    float4 a = mul(gInvViewProj, float4(ndc, 0.0, 1.0));
    float4 b = mul(gInvViewProj, float4(ndc, 1.0, 1.0));
    float3 p0 = a.xyz / a.w, p1 = b.xyz / b.w;
    float3 dir = p1 - p0;
    h.ok = false; h.wp = 0; h.depth = 1; h.dist = 0;
    if (abs(dir.y) < 1e-7) return h;
    float t = (gGround.x - p0.y) / dir.y;
    if (t <= 0.0 || t > 1.0) return h;
    h.wp = p0 + dir * t;
    float4 c = mul(gViewProj, float4(h.wp, 1.0));
    h.depth = c.z / c.w;
    h.dist = length(h.wp - gCameraPos.xyz);
    h.ok = true;
    return h;
}

float4 VSFullscreen(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

// The shadow map's depth as EVSM moments (several depth texels averaged when the moments are smaller)
float4 PSMoments(float4 pos : SV_Position) : SV_Target
{
    uint sw, sh; gShadowMap.GetDimensions(sw, sh);
    int f = max(1, (int)sw / 2048);   // the moments are at most 2048 wide (Renderer::ensureShadowMap)
    int2 base = int2(pos.xy) * f;
    float4 acc = 0;
    for (int y = 0; y < f; y++)
        for (int x = 0; x < f; x++) {
            float d = gShadowMap.Load(int3(base + int2(x, y), 0));
            float2 w = EvsmWarp(d);
            acc += float4(w.x, w.x * w.x, w.y, w.y * w.y);
        }
    return acc / (f * f);
}

float GridLine(float2 uv)
{
    float2 w = max(fwidth(uv), 1e-5);
    float2 g = abs(frac(uv - 0.5) - 0.5) / w;
    float fade = saturate(1.0 - max(w.x, w.y) * 1.5);
    return (1.0 - saturate(min(g.x, g.y))) * fade;
}

struct FloorOut { float4 color : SV_Target; float depth : SV_Depth; };

FloorOut PSFloor(float4 svpos : SV_Position)
{
    PlaneHit h = RayToFloor(svpos);
    if (!h.ok) discard;
    FloorOut o;
    float2 uv = h.wp.xz / gFloor.x;
    float major = GridLine(uv);
    float minor = GridLine(uv * 4.0);
    float2 cell = floor(uv);
    float checker = abs(fmod(cell.x + cell.y, 2.0));
    float r = length(h.wp.xz - gFloorCenter.xz);
    float shadow = (gCameraPos.y >= gGround.x) ? ShadowFactor(h.wp, float3(0, 1, 0), svpos.xy) : 1.0;
    float pool = exp(-(r * r) / (gFloorCenter.w * gFloorCenter.w));
    // Lit by the same lights as the model: key (with its shadow), fill, rim, added lights, sky / HDRI.
    float3 albedo = SrgbToLinear(gFloorColor.rgb * (0.93 + 0.07 * checker));
    albedo = lerp(albedo, albedo * 1.6 + 0.01, major * gFloorColor.w);
    albedo = lerp(albedo, albedo * 1.2, minor * gFloorColor.w * 0.6);
    const float3 N = float3(0, 1, 0);
    float keyVis = lerp(1.0 - gGround.y, 1.0, shadow);
    float3 lit = albedo * Irradiance(N);
    lit += albedo * saturate(gKeyDir.y) * gKeyColor.rgb * gKeyDir.w * keyVis;
    lit += albedo * saturate(gFillDir.y) * gFillColor.rgb * gFillDir.w;
    lit += albedo * saturate(gRimDir.y) * gRimColor.rgb * gRimDir.w;
    [loop] for (int li = 0; li < (int)gLightInfo.x; li++) {
        float3 rad;
        float3 L = ExtraLightDir(li, h.wp, rad);
        lit += albedo * saturate(L.y) * rad;
    }
    lit *= lerp(1.0 - gExtra.w, 1.0 + gExtra.w * 0.35, pool);
    lit *= gShading.x;
    lit = gShading.w > 0.5 ? ACES(lit) : saturate(lit);
    float3 c = pow(lit, 1.0 / 2.2);
    if (gFloor.w > 1.5) {
        // "Match the background": the floor shows its own colour as picked (like a photo backdrop), so
        // brighter or dimmer lights don't push it away from the background - only shadows and the pool darken it.
        float3 disp = gFloorColor.rgb * (0.93 + 0.07 * checker);
        disp = lerp(disp, disp * 1.35 + 0.01, major * gFloorColor.w);
        disp = lerp(disp, disp * 1.12, minor * gFloorColor.w * 0.6);
        float keyShade = lerp(1.0 - gGround.y * 0.85, 1.0, shadow);
        c = saturate(disp * keyShade * lerp(1.0 - gExtra.w, 1.0 + gExtra.w * 0.2, pool));
    }
    // Melts into the background past the floor's reach (Floor reach in the Lighting panel; 40 = endless),
    // measured from the model so the camera distance doesn't change it. Atmosphere thickens it.
    float haze = 1.0 - exp(-max(r - gFloor.y, 0.0) / max(gFloor.z, 1e-3) * (0.5 + 2.0 * gViewport.w));
    float3 bg = BackgroundAt(svpos.xy);
    o.color = float4(lerp(c, bg, saturate(haze)), 1.0);
    o.depth = h.depth;
    return o;
}

// Orthographic front / side views: the floor is edge-on, so draw Maya's grid in the plane facing
// the camera instead, behind everything, with the ground line and the centre line marked.
bool OrthoSideGrid(float4 svpos, out FloorOut o)
{
    o.color = 0; o.depth = 1;
    if (gToon4.z < 0.5) return false;
    float2 ndc = float2(svpos.x / gViewport.x * 2.0 - 1.0, 1.0 - svpos.y / gViewport.y * 2.0);
    float4 a = mul(gInvViewProj, float4(ndc, 0.0, 1.0));
    float4 b = mul(gInvViewProj, float4(ndc, 1.0, 1.0));
    float3 p0 = a.xyz / a.w, dir = normalize(b.xyz / b.w - p0);
    if (abs(dir.y) > 0.5) return false;
    bool alongX = abs(dir.x) > abs(dir.z);
    float t = alongX ? -p0.x / dir.x : -p0.z / dir.z;
    float3 wp = p0 + dir * t;
    float2 q = float2(alongX ? wp.z : wp.x, wp.y - gGround.x);
    float s = gViewport.z;
    float minor = GridLine(q / s), major = GridLine(q / (s * 5.0)), big = GridLine(q / (s * 25.0));
    float2 w = max(fwidth(q), 1e-5);
    float ground = 1.0 - saturate(abs(q.y) / (w.y * 1.5));
    float centre = 1.0 - saturate(abs(q.x) / (w.x * 1.5));
    float al = max(max(minor * 0.16, major * 0.32), big * 0.42);
    float3 c = float3(0.6, 0.6, 0.6);
    if (centre > 0.01) { c = lerp(c, alongX ? float3(0.25, 0.45, 0.95) : float3(0.85, 0.25, 0.25), centre); al = max(al, centre * 0.6); }
    if (ground > 0.01) { c = lerp(c, float3(0.9, 0.9, 0.9), ground); al = max(al, ground * 0.85); }
    al = saturate(al * gRtInfo.z);
    if (al < 0.003) return false;
    o.color = float4(c, al);
    o.depth = 0.999999;
    return true;
}

FloorOut PSInfiniteGrid(float4 svpos : SV_Position)
{
    FloorOut og;
    if (OrthoSideGrid(svpos, og)) return og;
    PlaneHit h = RayToFloor(svpos);
    if (!h.ok) discard;
    FloorOut o;
    float s = gViewport.z;
    // Four sizes of lines (x1, x5, x25, x125): far away the small ones fade out and the bigger ones
    // take over, so the grid stays readable at a distance instead of turning to mush.
    float minor = GridLine(h.wp.xz / s);
    float major = GridLine(h.wp.xz / (s * 5.0));
    float big   = GridLine(h.wp.xz / (s * 25.0));
    float huge  = GridLine(h.wp.xz / (s * 125.0));
    float2 w = max(fwidth(h.wp.xz), 1e-5);
    float axisX = 1.0 - saturate(abs(h.wp.z) / (w.y * 1.5));
    float axisZ = 1.0 - saturate(abs(h.wp.x) / (w.x * 1.5));
    float reach = max(gRtInfo.w, 1.0) * s;
    float fade = 1.0 - smoothstep(reach * 0.35, reach, h.dist);
    float a = max(max(minor * 0.18, major * 0.35), max(big * 0.45, huge * 0.5));
    float3 c = float3(0.6, 0.6, 0.6);
    if (axisX > 0.01) { c = lerp(c, float3(0.85, 0.25, 0.25), axisX); a = max(a, axisX * 0.75); }
    if (axisZ > 0.01) { c = lerp(c, float3(0.25, 0.45, 0.95), axisZ); a = max(a, axisZ * 0.75); }
    a = saturate(a * fade * gRtInfo.z);
    if (a < 0.003) discard;
    o.color = float4(c, a);
    o.depth = h.depth;
    return o;
}

float4 PSLines(GridOut i) : SV_Target
{
    return i.col;
}

struct BgOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
BgOut VSBackground(uint id : SV_VertexID)
{
    BgOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uv;
    return o;
}
float4 PSBackground(BgOut i) : SV_Target
{
    if (gBgBottom.w > 0.5) {
        float2 d = i.uv - float2(0.5, 0.35);
        return float4(lerp(float3(0.22, 0.22, 0.23), float3(0.09, 0.09, 0.10), saturate(length(d) * 1.4)), 1.0);
    }
    return float4(BackgroundAt(i.pos.xy), 1.0);
}

// Chromatic aberration: red and blue split outwards towards the edges, like a real lens.
// ---------------------------------------------------------------- lens: depth of field, flare
Texture2D<float> gSceneDepth : register(t16);
Texture2DMS<float> gSceneDepthMS : register(t17);
float SceneDist(float2 uv)
{
    int2 p = int2(uv * gViewport.xy);
    p = clamp(p, int2(0, 0), int2(gViewport.xy) - 1);
    float d = gDof.w > 1.5 ? gSceneDepthMS.Load(p, 0) : gSceneDepth.Load(int3(p, 0));
    float4 w = mul(gInvViewProj, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0));
    return d >= 1.0 ? 1e6 : length(w.xyz / w.w - gCameraPos.xyz);
}
float CoC(float dist) { return min(gDof.y * abs(dist - gDof.x) / max(dist, 1e-3), gDof.z); }
// Gather blur: 48 taps on a disc the size of this pixel's blur. Each tap only counts if its own
// blur reaches this pixel, so sharp things in focus don't smear over the blurred background.
float4 PSDof(BgOut i) : SV_Target
{
    float2 px = 1.0 / gViewport.xy;
    float dc = SceneDist(i.uv);
    float cc = CoC(dc);
    float3 base = gPostTex.SampleLevel(gClamp, i.uv, 0).rgb;
    if (cc < 0.5) return float4(base, 1.0);
    float3 sum = base; float wsum = 1.0;
    const float golden = 2.39996323;
    [loop] for (int k = 1; k < 48; k++) {
        float r = sqrt(k / 47.0) * cc;
        float a = k * golden;
        // the aperture's shape: a polygon of N blades (rotated, rounded) or a circle
        {
            const float blades = floor(gLens3.x / 4.0);
            if (blades >= 3) {
                const float q = floor(gLens3.w / 10.0);   // roundness 0-99, rotation in radians below 10
                const float rnd = q / 99.0;
                const float rot = gLens3.w - q * 10.0;
                const float seg = 6.2831853 / blades;
                const float t = fmod(a - rot + 62.831853, seg) - seg * 0.5;
                const float poly = cos(seg * 0.5) / cos(t);
                r *= lerp(poly, 1.0, rnd);
            }
        }
        float2 o = float2(cos(a), sin(a)) * r;
        float2 uv = i.uv + o * px;
        float dt = SceneDist(uv);
        float ct = CoC(dt);
        // behind us: blur by our own size; in front: only if its blur reaches us
        float w = dt >= dc ? saturate(cc - r + 1.0) : saturate(ct - r + 1.0);
        sum += gPostTex.SampleLevel(gClamp, uv, 0).rgb * w;
        wsum += w;
    }
    return float4(sum / wsum, 1.0);
}
// Lens flare: bright spots mirrored through the centre as coloured ghosts, a halo ring, and a
// soft horizontal streak (anamorphic look).
float3 FlareBright(float2 uv)
{
    if (any(uv < 0.0) || any(uv > 1.0)) return 0;
    float3 c = gPostTex.SampleLevel(gClamp, uv, 2.0).rgb;
    return max(c - gFlare.y, 0.0) / max(1.0 - gFlare.y, 0.05);
}
float3 FlareBrightL(float2 uv, float lod)
{
    if (any(uv < 0.0) || any(uv > 1.0)) return 0;
    float3 c = gPostTex.SampleLevel(gClamp, uv, lod).rgb;
    return max(c - gFlare.y, 0.0) / max(1.0 - gFlare.y, 0.05);
}
float4 PSFlare(BgOut i) : SV_Target
{
    float3 col = gPostTex.SampleLevel(gClamp, i.uv, 0).rgb;
    float2 uv = 1.0 - i.uv;
    float2 ghostVec = (0.5 - uv) * gLens1.y;
    float3 flare = 0;
    const float3 tints[8] = { float3(1.0, 0.75, 0.45), float3(0.5, 0.8, 1.0), float3(0.9, 0.5, 1.0), float3(0.6, 1.0, 0.7),
                              float3(1.0, 0.6, 0.6), float3(0.7, 0.7, 1.0), float3(1.0, 0.9, 0.6), float3(0.6, 0.9, 0.9) };
    const int ghosts = (int)gLens1.x;
    [loop] for (int g = 0; g < ghosts; g++) {
        float2 suv = frac(uv + ghostVec * g);
        float fall = pow(1.0 - saturate(length(0.5 - suv) / 0.7071), 6.0);
        // chromatic: red and blue sampled a little apart (rainbow-edged ghosts)
        float2 cd = (0.5 - suv) * 0.03 * gLens1.w;
        float3 c3 = float3(FlareBrightL(suv + cd, 3.0).r, FlareBrightL(suv, 3.0).g, FlareBrightL(suv - cd, 3.0).b);
        flare += c3 * tints[g] * fall;
    }
    float2 hv = normalize(0.5 - uv + 1e-5) * 0.42;
    float halo = pow(1.0 - saturate(length(0.5 - frac(uv + hv)) / 0.7071), 6.0);
    flare += FlareBrightL(frac(uv + hv), 3.0) * halo * float3(0.8, 0.85, 1.0) * gLens1.z;
    // streaks: 1 horizontal, 2 a cross, 3+ a star - each a line through the bright spot
    const int nst = (int)gLens2.x;
    float3 streak = 0;
    [loop] for (int k = 0; k < nst; k++) {
        const float ang = gLens2.z + k * 3.14159265 / max(nst, 1);
        const float2 dir = float2(cos(ang), sin(ang) * gViewport.x / max(gViewport.y, 1.0));
        [unroll] for (int t = -8; t <= 8; t++) {
            float2 o = dir * (t * 0.036 * gLens2.y);
            streak += FlareBrightL(i.uv + o, 1.0) * (1.0 - abs(t) / 9.0);
        }
    }
    flare += streak * float3(0.55, 0.7, 1.0) * 0.12 * gLens2.w * 2.0;
    const float3 tint = float3(frac(gLens3.x / 4.0) * 4.0, gLens3.y, gLens3.z);
    return float4(col + flare * tint * gFlare.x * 0.6, 1.0);
}

float4 PSChroma(BgOut i) : SV_Target
{
    float2 d = i.uv - 0.5;
    float2 o = d * dot(d, d) * gLightInfo.w * 0.12;
    float r = gPostTex.SampleLevel(gClamp, i.uv - o, 0).r;
    float g = gPostTex.SampleLevel(gClamp, i.uv - o * 0.5, 0).g;
    float b = gPostTex.SampleLevel(gClamp, i.uv, 0).b;
    // vignette: the whole frame darkens toward its corners, like a lens (not just the background)
    float v = 1.0 - dot(d, d) * gBgTop.w * 1.5;
    float3 c = float3(r, g, b) * v;
    // colour correction (Marmoset's camera Color): white balance, hue, saturation, contrast, brightness
    c *= float3(1.0 + gGrade1.x * 0.25, 1.0 - gGrade1.y * 0.15, 1.0 - gGrade1.x * 0.25) * float3(1.0 + gGrade1.y * 0.08, 1.0, 1.0 + gGrade1.y * 0.08);
    if (gGrade0.w != 0) {
        // hue: rotate around the grey axis
        const float3 k = float3(0.57735, 0.57735, 0.57735);
        const float ca = cos(gGrade0.w), sa = sin(gGrade0.w);
        c = c * ca + cross(k, c) * sa + k * dot(k, c) * (1.0 - ca);
    }
    const float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(float3(l, l, l), c, gGrade0.z);
    c = (c - 0.5) * gGrade0.y + 0.5;
    c *= gGrade0.x;
    return float4(saturate(c), 1.0);
}

// ---------------------------------------------------------------- look filters (post process)
float FLum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float FHash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float3 FTap(float2 uv) { return gPostTex.SampleLevel(gClamp, uv, 0).rgb; }
// Edges for ink: Sobel on brightness
float FEdge(float2 uv, float2 px)
{
    float tl = FLum(FTap(uv + px * float2(-1, -1))), t = FLum(FTap(uv + px * float2(0, -1))), tr = FLum(FTap(uv + px * float2(1, -1)));
    float l = FLum(FTap(uv + px * float2(-1, 0))), r = FLum(FTap(uv + px * float2(1, 0)));
    float bl = FLum(FTap(uv + px * float2(-1, 1))), b = FLum(FTap(uv + px * float2(0, 1))), br = FLum(FTap(uv + px * float2(1, 1)));
    float gx = (tr + 2 * r + br) - (tl + 2 * l + bl), gy = (bl + 2 * b + br) - (tl + 2 * t + tr);
    return sqrt(gx * gx + gy * gy);
}
// Kuwahara (four quadrants): every pixel takes the average of its calmest neighbourhood, so
// flat areas become smooth paint and edges stay sharp - an oil / gouache look.
float3 FKuwahara(float2 uv, float2 px, int r)
{
    float3 mean[4]; float var[4];
    const int2 dir[4] = { int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1) };
    [unroll] for (int q = 0; q < 4; q++) {
        float3 sum = 0, sum2 = 0; float n = 0;
        [loop] for (int y = 0; y <= r; y++)
            [loop] for (int x = 0; x <= r; x++) {
                float3 c = FTap(uv + px * float2(x * dir[q].x, y * dir[q].y));
                sum += c; sum2 += c * c; n += 1;
            }
        mean[q] = sum / n;
        float3 v = sum2 / n - mean[q] * mean[q];
        var[q] = v.r + v.g + v.b;
    }
    float best = var[0]; float3 col = mean[0];
    [unroll] for (int k = 1; k < 4; k++) if (var[k] < best) { best = var[k]; col = mean[k]; }
    return col;
}
float4 PSFilter(BgOut i) : SV_Target
{
    float w, h;
    gPostTex.GetDimensions(w, h);
    float2 px = 1.0 / float2(w, h);
    float2 uv = i.uv;
    float3 src = FTap(uv);
    float3 c = src;
    int mode = (int)gFilter.x;
    float size = max(gFilter.z, 1.0);
    if (mode == 1) {
        c = FKuwahara(uv, px * max(size / 3.0, 1.0), 3);
        c = lerp(c, c * (0.92 + 0.16 * FHash(floor(uv * float2(w, h) / (size * 1.5)))), 0.5);
    } else if (mode == 2 || mode == 5) {
        float2 p = uv * float2(w, h);
        float a = 0.785398;
        float2 rp = float2(p.x * cos(a) - p.y * sin(a), p.x * sin(a) + p.y * cos(a)) / size;
        float2 cell = frac(rp) - 0.5;
        float l = FLum(src);
        float radius = sqrt(saturate(1.0 - l)) * 0.62;
        float dotMask = 1.0 - smoothstep(radius - 0.08, radius + 0.08, length(cell));
        if (mode == 2) c = lerp(src * 1.15, src * 0.25, dotMask * smoothstep(0.85, 0.35, l));
        else {
            float3 flat = floor(src * 4.0 + 0.5) / 4.0;
            c = lerp(flat * 1.1, flat * 0.35, dotMask * smoothstep(0.75, 0.25, l));
            c *= 1.0 - saturate((FEdge(uv, px) - 0.15) * 4.0);
        }
    } else if (mode == 3) {
        float lv = max(gFilter.w, 2.0);
        c = floor(src * lv + 0.5) / lv;
    } else if (mode == 4) {
        float lv = max(gFilter.w, 2.0);
        float l = floor(FLum(src) * lv + 0.5) / lv;
        float3 paper = lerp(float3(0.92, 0.94, 0.97), gFilterTint.rgb * 2.2, 0.15);
        c = lerp(gFilterTint.rgb * 0.25, paper, l);
        c = lerp(c, src * l * 1.2 + gFilterTint.rgb * 0.1, gFilter2.w * 0.5);
        c *= 1.0 - saturate((FEdge(uv, px) - 0.12) * 5.0) * 0.9;
    }
    if (gFilter2.x > 0) {
        // bloom from the image's blurred mip levels: small levels for a tight core, big ones for a wide soft
        // glow (Size), each read with a 9-tap tent so it stays smooth, thresholded and tinted (Color)
        float3 glow = 0; float wsum = 0;
        const float maxLod = 2.0 + gLens0.w * 6.0;
        [loop] for (float lod = 1.0; lod <= maxLod; lod += 1.0) {
            const float2 tp = px * exp2(lod);
            float3 t = 0;
            [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {
                const float wt = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);
                t += gPostTex.SampleLevel(gClamp, uv + float2(x, y) * tp, lod).rgb * wt;
            }
            t /= 16.0;
            const float w = 1.0 / (1.0 + (maxLod - lod) * 0.35);
            glow += max(t - gFilter2.y * 0.8, 0.0) * w;
            wsum += w;
        }
        c += glow / max(wsum, 1e-4) * gLens0.rgb * gFilter2.x * 1.5;
    }
    if (gFilter2.z > 0) {
        float g = FHash(uv * float2(w, h)) - 0.5;
        c *= 1.0 + g * gFilter2.z * 0.35;
    }
    c = lerp(src, c, saturate(gFilter.y));
    return float4(saturate(c), 1.0);
}

// the ray-traced image's real size this frame (it shrinks while the camera moves), set just before compositing
cbuffer CompCB : register(b2) { float4 gCompSize; };
// Ray-traced image -> screen: average of the samples so far, exposure, tonemap, gamma.
float4 PSComposite(BgOut i) : SV_Target
{
    // bilinear read of the (possibly smaller) accumulation buffer
    float2 size = max(gCompSize.xy, 1.0);
    float2 p = i.uv * size - 0.5;
    int2 p0 = (int2)floor(p);
    float2 f = p - p0;
    int2 lo = clamp(p0, 0, (int2)size - 1), hi = clamp(p0 + 1, 0, (int2)size - 1);
    uint W = (uint)size.x;
    float4 a00 = gAccumBuf[lo.y * W + lo.x], a10 = gAccumBuf[lo.y * W + hi.x];
    float4 a01 = gAccumBuf[hi.y * W + lo.x], a11 = gAccumBuf[hi.y * W + hi.x];
    float3 c00 = a00.rgb / max(a00.w, 1.0), c10 = a10.rgb / max(a10.w, 1.0);
    float3 c01 = a01.rgb / max(a01.w, 1.0), c11 = a11.rgb / max(a11.w, 1.0);
    float3 c = lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
    c *= gShading.x;
    c = gShading.w > 0.5 ? ACES(c) : saturate(c);
    return float4(pow(c, 1.0 / 2.2), 1.0);
}
)HLSL";

// Ray tracing: progressive path tracer (compute shader, cs_5_0)
// The CPU skins the meshes, builds a BVH (bounding volume hierarchy) and uploads it. Every
// dispatch traces one more sample per pixel and adds it to an accumulation texture, so the
// image cleans up over time. Lights are sampled directly (soft shadows come from the size of
// each light), and rays bounce off surfaces for real reflections and bounce light.
static const char* kPathTraceSource = R"HLSL(
cbuffer RtCB : register(b0)
{
    row_major float4x4 gInvViewProj;
    float4 gCamPos;
    float4 gRt;
    float4 gKeyDir;
    float4 gKeyCol;
    float4 gFillDir;
    float4 gFillCol;
    float4 gRimDir;
    float4 gRimCol;
    float4 gSky;
    float4 gGroundCol;
    float4 gBgTop;
    float4 gBgBottom;
    float4 gFloor;
    float4 gFloorColor;
    float4 gFloorFog;
    float4 gFloorCenter;
    float4 gOpts;
    float4 gClay;
    float4 gEnv;
    float4 gEnv2;
    float4 gLightPos[8];
    float4 gLightDir[8];
    float4 gLightCol[8];
    float4 gLightPar[8];
    row_major float4x4 gViewProj;
    float4 gLens;        // aperture radius (m), focus distance (m), blades, rotation
    float4 gCamRight;    // w: bokeh roundness
    float4 gCamUp;
    float4 gCamFwd;
};

struct Node { float3 bmin; uint left; float3 bmax; uint count; };
struct Tri  { float3 v0; uint mat; float3 e1; uint pad0; float3 e2; float pad1; };
struct Attr { float3 n0; float3 n1; float3 n2; float2 uv0; float2 uv1; float2 uv2; float4 tan; float pad; float3 rp0; float3 rp1; float3 rp2; float3 pad2; };
struct Mat
{
    float4 base;
    float4 params;
    float4 emissive;
    float4 sss;
    int4 texA;
    int4 texB;
    float4 extra;
    uint4 flags;
    float4 hair;
    float4 sh0;
    float4 sh1;
    float4 sh2;
    float4 shineCol;
    float4 rootCol;
    float4 tipCol;
    float4 fresCol;
    float4 sheen;
    float4 film;
    float4 trans;
    float4 trans2;
    float4 glass;
    float4 glassCol;
    float4 tp;      // triplanar: on, repeats per meter, sharpness, space
    float4 udim;    // UDIM atlas columns, rows
    uint4 flags2;   // x: UDIM maps, y: 1 aniso 2 glint 4 fluorescent 8 direction map 16 swap, z: direction map slice
    float4 aniso;
    float4 glint;
    float4 specWF;   // Specular mode: F0 rgb, on
    float4 fres90;   // F90 rgb (Fresnel)
    int4 det;        // detail normal: slice, mask slice, mask channel, flip Y
    float4 detP;     // detail tiling u, v, strength
};

StructuredBuffer<Node> gNodes : register(t0);
StructuredBuffer<Tri>  gTris  : register(t1);
StructuredBuffer<Attr> gAttr  : register(t2);
StructuredBuffer<Mat>  gMats  : register(t3);
Texture2DArray gBaseArr : register(t4);
Texture2DArray gDataArr : register(t5);
Texture2D gEnvTex : register(t6);
RWStructuredBuffer<float4> gAccum : register(u0);
RWStructuredBuffer<float4> gAux : register(u1);   // per pixel: first hit's surface colour, normal (for the denoiser)
SamplerState gLinear : register(s0);

static const float PI = 3.14159265;

// random numbers (PCG)
uint Pcg(inout uint s) { s = s * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u; return (w >> 22u) ^ w; }
float Rand(inout uint s) { return (Pcg(s) >> 8) * (1.0 / 16777216.0); }

float3 SrgbToLinear(float3 c) { return pow(max(c, 0.0), 2.2); }

void Basis(float3 n, out float3 t, out float3 b)
{
    float s = n.z >= 0 ? 1.0 : -1.0;
    float a = -1.0 / (s + n.z);
    float bb = n.x * n.y * a;
    t = float3(1.0 + s * n.x * n.x * a, s * bb, -s * n.x);
    b = float3(bb, s + n.y * n.y * a, -n.y);
}
float3 CosineSample(float3 n, float u1, float u2)
{
    float r = sqrt(u1), phi = 2 * PI * u2;
    float3 t, b; Basis(n, t, b);
    return normalize(t * r * cos(phi) + b * r * sin(phi) + n * sqrt(max(0, 1 - u1)));
}
float3 ConeSample(float3 dir, float tanR, float u1, float u2)
{
    float cosMax = 1.0 / sqrt(1.0 + tanR * tanR);
    float c = 1.0 - u1 * (1.0 - cosMax);
    float s = sqrt(max(0, 1 - c * c)), phi = 2 * PI * u2;
    float3 t, b; Basis(dir, t, b);
    return normalize(t * s * cos(phi) + b * s * sin(phi) + dir * c);
}

// textures
float4 SampleBase(int slice, float2 uv, float lod) { return gBaseArr.SampleLevel(gLinear, float3(uv, slice), lod); }
float4 SampleData(int slice, float2 uv, float lod) { return gDataArr.SampleLevel(gLinear, float3(uv, slice), lod); }
// the material's tiling / rotation / offset (as in the real-time view)
float2 MatUV(Mat m, float2 uv)
{
    float2 p = uv * m.trans2.yz;
    float c = cos(m.trans2.w), s = sin(m.trans2.w);
    return float2(p.x * c - p.y * s, p.x * s + p.y * c) + float2(m.film.w, m.glassCol.w);
}

// Texture module per hit: UDIM atlases (per map) and triplanar (three projections)
static bool g_tpOn = false;
static float3 g_tpW = float3(0, 0, 1);
static float2 g_tpUV[3];
static uint g_udimMask = 0;
static float2 g_udim = float2(1, 1);
float2 UdimUV(float2 uv)
{
    float vm = 1.0 - uv.y;
    float2 t = clamp(floor(float2(uv.x, vm)), 0.0, g_udim - 1.0);
    float2 f = clamp(float2(uv.x, vm) - t, 0.001, 0.999);
    return float2((t.x + f.x) / g_udim.x, 1.0 - (t.y + f.y) / g_udim.y);
}
float4 TexB(int slice, uint slot, float2 uv, float lod)
{
    if (g_tpOn) return SampleBase(slice, g_tpUV[0], lod) * g_tpW.x + SampleBase(slice, g_tpUV[1], lod) * g_tpW.y + SampleBase(slice, g_tpUV[2], lod) * g_tpW.z;
    return SampleBase(slice, ((g_udimMask >> slot) & 1u) ? UdimUV(uv) : uv, lod);
}
float4 TexD(int slice, uint slot, float2 uv, float lod)
{
    if (g_tpOn) return SampleData(slice, g_tpUV[0], lod) * g_tpW.x + SampleData(slice, g_tpUV[1], lod) * g_tpW.y + SampleData(slice, g_tpUV[2], lod) * g_tpW.z;
    return SampleData(slice, ((g_udimMask >> slot) & 1u) ? UdimUV(uv) : uv, lod);
}
// Maps vector v from frame (b1, b2, bn) to frame (a1, a2, an): rest pose <-> posed triangle
float3 Remap(float3 a1, float3 a2, float3 an, float3 b1, float3 b2, float3 bn, float3 v)
{
    float3 c0 = cross(b2, bn), c1 = cross(bn, b1), c2 = cross(b1, b2);
    float det = dot(b1, c0);
    if (abs(det) < 1e-20) return v;
    return (a1 * dot(c0, v) + a2 * dot(c1, v) + an * dot(c2, v)) / det;
}
float2 Hash22(float2 p)
{
    float3 q = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return frac((q.xx + q.yz) * q.zy);
}
float Hash11(float x) { return frac(sin(x * 127.1 + 11.7) * 43758.5453); }
void SHairCoords(Mat m, float2 uv, out float tip, out float x, out float seed)
{
    bool alongV = (m.flags.x & 4) != 0;
    float along = alongV ? uv.y : uv.x;
    float across = alongV ? uv.x : uv.y;
    tip = m.sh2.y > 0.5 ? 1.0 - along : along;
    float u = across * max(m.sh0.x, 1.0);
    seed = Hash11(floor(u));
    x = frac(u) * 2.0 - 1.0;
}
float SHairCut(Mat m, float2 uv)
{
    float tip, x, seed;
    SHairCoords(m, uv, tip, x, seed);
    float cutLen = m.sh1.x * (1.0 - m.sh1.y * seed);
    if (tip >= cutLen) return 1.0;
    float k = pow(saturate(tip / max(cutLen, 1e-4)), max(m.sh1.z, 0.05) * 0.5);
    return (k - abs(x)) > 0 ? 1.0 : 0.0;
}
float AlphaAt(Mat m, float2 uv)
{
    float a = m.base.a;
    if (m.extra.y > 1.5) a = min(a, SHairCut(m, uv));
    float2 muv = MatUV(m, uv);
    g_udim = max(m.udim.xy, 1.0);
    if (m.texB.w >= 0) a *= SampleData(m.texB.w, ((m.flags2.x >> 7) & 1u) ? UdimUV(muv) : muv, 1).r;
    else if (m.texA.x >= 0) a *= SampleBase(m.texA.x, (m.flags2.x & 1u) ? UdimUV(muv) : muv, 1).a;
    return a;
}

// traversal
float2 SlabT(float3 o, float3 inv, float3 bmin, float3 bmax)
{
    float3 t0 = (bmin - o) * inv, t1 = (bmax - o) * inv;
    float3 lo = min(t0, t1), hi = max(t0, t1);
    return float2(max(max(lo.x, lo.y), lo.z), min(min(hi.x, hi.y), hi.z));
}

struct Hit { float t; uint tri; float u; float v; };

// Closest hit (or any hit when anyHit). Cut-out pixels (hair cards, leaves) let rays through;
// partly transparent ones are stochastic, which averages into soft hair over the samples.
bool Trace(float3 o, float3 d, float tmax, bool anyHit, inout uint rng, out Hit hit)
{
    hit.t = tmax; hit.tri = 0; hit.u = 0; hit.v = 0;
    bool found = false;
    float3 inv = (step(0.0, d) * 2.0 - 1.0) / max(abs(d), 1e-9);
    uint stack[40];
    uint sp = 0;
    uint node = 0;
    float2 rootT = SlabT(o, inv, gNodes[0].bmin, gNodes[0].bmax);
    if (rootT.x > rootT.y || rootT.y < 0) return false;
    [loop] for (int iter = 0; iter < 4096; iter++)
    {
        Node n = gNodes[node];
        if (n.count > 0)
        {
            [loop] for (uint k = 0; k < n.count; k++)
            {
                uint ti = n.left + k;
                Tri tr = gTris[ti];
                float3 p = cross(d, tr.e2);
                float det = dot(tr.e1, p);
                if (abs(det) < 1e-12) continue;
                float invDet = 1.0 / det;
                float3 s = o - tr.v0;
                float u = dot(s, p) * invDet;
                if (u < 0 || u > 1) continue;
                float3 q = cross(s, tr.e1);
                float v = dot(d, q) * invDet;
                if (v < 0 || u + v > 1) continue;
                float t = dot(tr.e2, q) * invDet;
                if (t <= 1e-4 || t >= hit.t) continue;
                Mat m = gMats[tr.mat];
                if (m.tipCol.w < 0.999 && Rand(rng) > m.tipCol.w) continue;
                if (anyHit && (m.flags.x & 64)) continue;
                if (anyHit && m.glass.x > 0.001 && Rand(rng) < m.glass.x * 0.85) continue;
                if (m.flags.x & 1)
                {
                    Attr at = gAttr[ti];
                    float2 uv = at.uv0 * (1 - u - v) + at.uv1 * u + at.uv2 * v;
                    float a = AlphaAt(m, uv);
                    if (m.extra.y > 0.5 && m.extra.y < 1.5) { if (a < Rand(rng)) continue; }
                    else if (a < m.extra.x) continue;
                }
                hit.t = t; hit.tri = ti; hit.u = u; hit.v = v;
                found = true;
                if (anyHit) return true;
            }
        }
        else
        {
            uint c0 = n.left, c1 = n.left + 1;
            float2 a = SlabT(o, inv, gNodes[c0].bmin, gNodes[c0].bmax);
            float2 b = SlabT(o, inv, gNodes[c1].bmin, gNodes[c1].bmax);
            bool hitA = a.x <= a.y && a.y >= 0 && a.x < hit.t;
            bool hitB = b.x <= b.y && b.y >= 0 && b.x < hit.t;
            if (hitA && hitB)
            {
                uint nearC = a.x <= b.x ? c0 : c1, farC = a.x <= b.x ? c1 : c0;
                if (sp < 40) stack[sp++] = farC;
                node = nearC;
                continue;
            }
            if (hitA) { node = c0; continue; }
            if (hitB) { node = c1; continue; }
        }
        if (sp == 0) break;
        node = stack[--sp];
    }
    return found;
}

// environment
float3 EnvHdri(float3 dir, float lod01)
{
    float c = cos(gEnv.z), s = sin(gEnv.z);
    float3 d = float3(dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c);
    float2 uv = float2(atan2(d.x, -d.z) / (2.0 * PI) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / PI);
    uint w, h, levels;
    gEnvTex.GetDimensions(0, w, h, levels);
    return gEnvTex.SampleLevel(gLinear, uv, lod01 * (levels - 1)).rgb * gEnv.y;
}
float3 Sky(float3 d)
{
    if (gEnv.x > 0.5) return EnvHdri(d, 0.0);
    float t = smoothstep(-0.3, 0.5, d.y);
    return lerp(gGroundCol.rgb * 0.5, gSky.rgb, t) * gSky.w;
}
float3 BackgroundGradient(float2 uv)
{
    float3 c = lerp(gBgTop.rgb, gBgBottom.rgb, saturate(uv.y));
    float2 d = uv - 0.5;
    return SrgbToLinear(c);
}
// What the camera sees with nothing in front (in linear light, before exposure)
float3 BackgroundRadiance(float2 uv, float3 d)
{
    if (gEnv.x > 0.5 && gEnv.w > 0.5) {
        float2 c = uv - 0.5;
        return EnvHdri(d, gEnv2.x);
    }
    // The gradient is a display colour: undo the tonemap and exposure so it shows exactly as picked
    float3 g = min(BackgroundGradient(uv), 0.985);
    if (gEnv2.w > 0.5) {
        float3 A = 2.43 * g - 2.51, B = 0.59 * g - 0.03, C = 0.14 * g;
        g = (-B - sqrt(max(B * B - 4.0 * A * C, 0.0))) / (2.0 * A);
    }
    return max(g, 0.0) / max(gEnv2.z, 1e-4);
}

// shading
// (a floor on the width, and no added epsilon: a near-mirror surface keeps a small, very bright highlight
// instead of the epsilon swallowing its peak and the highlight vanishing as the roughness goes to 0)
float D_GGX(float NdotH, float a) { a = max(a, 0.004); float a2 = a * a; float d = NdotH * NdotH * (a2 - 1.0) + 1.0; return a2 / max(PI * d * d, 1e-12); }
float G1(float NdotX, float k) { return NdotX / (NdotX * (1.0 - k) + k); }
float3 F_Schlick(float3 f0, float c) { return f0 + (1.0 - f0) * pow(1.0 - c, 5.0); }

struct Surface
{
    bool thinGlass;
    int part;      // EvalBsdf: 0 everything, 1 all but the highlights, 2 the highlights only
    float lw;      // highlights only: how much the light's size widens them (its angular radius / 2)
    float3 P; float3 N; float3 Ng; float3 T; float3 albedo; float rough; float metal; float spec;
    float3 emissive; float coat; float coatRough; float3 sssCol; float sss; float3 sssR; bool hair; float4 hairP;
    bool sHair; float4 sh0; float3 shine; float3 fres; float fresAmt; float fresPow;
    float3 sheen; float sheenRough; float3 film;
    float3 transCol; float trans; float transDepth;
    float glass; float ior; float disp; float3 glassCol;
    float aniso; float3 aT; float3 aB;            // anisotropic GGX
    float4 glint; float2 guv; float3 gT; float3 gB; // glints
    float4 specWF; float3 f90;                     // Specular mode (F0, on) and the grazing reflectance
    float3 Po;                                     // where rays leave from: on the smooth surface the normals describe
};

float3 RtThinFilm(float cosV, float thicknessNm, float ior)
{
    // Interference over 16 wavelengths, weighted by the eye's colour response (Wyman's fits to CIE 1931),
    // then to linear RGB: the saturated purples / greens / golds real films show, not pastel bands.
    float sinT2 = (1.0 - cosV * cosV) / (ior * ior);
    float opd = 2.0 * ior * thicknessNm * sqrt(saturate(1.0 - sinT2));
    float3 xyz = 0, wsum = 0;
    [unroll] for (int k = 0; k < 16; k++) {
        float l = 400.0 + k * 20.0;
        float r = 0.5 - 0.5 * cos(6.2831853 * opd / l);
        float t1 = (l - 442.0) * (l < 442.0 ? 0.0624 : 0.0374), t2 = (l - 599.8) * (l < 599.8 ? 0.0264 : 0.0323), t3 = (l - 501.1) * (l < 501.1 ? 0.0490 : 0.0382);
        float t4 = (l - 568.8) * (l < 568.8 ? 0.0213 : 0.0247), t5 = (l - 530.9) * (l < 530.9 ? 0.0613 : 0.0322);
        float t6 = (l - 437.0) * (l < 437.0 ? 0.0845 : 0.0278), t7 = (l - 459.0) * (l < 459.0 ? 0.0385 : 0.0725);
        float3 cmf = float3(0.362 * exp(-0.5 * t1 * t1) + 1.056 * exp(-0.5 * t2 * t2) - 0.065 * exp(-0.5 * t3 * t3),
                            0.821 * exp(-0.5 * t4 * t4) + 0.286 * exp(-0.5 * t5 * t5),
                            1.217 * exp(-0.5 * t6 * t6) + 0.681 * exp(-0.5 * t7 * t7));
        xyz += r * cmf; wsum += cmf;
    }
    xyz /= wsum;
    float3 rgb = float3(dot(xyz, float3(3.2406, -1.5372, -0.4986)), dot(xyz, float3(-0.9689, 1.8758, 0.0415)), dot(xyz, float3(0.0557, -0.2040, 1.0570)));
    rgb /= float3(1.2048, 0.9483, 0.9086);
    float lum = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    rgb = lerp(lum.xxx, rgb, 1.7);
    return saturate(rgb * 1.5);
}
// Base reflectance, tinted by a thin film when the material has one
float3 SurfF0(Surface s, float cosA)
{
    float3 f0 = s.specWF.w > 0.5 ? s.specWF.rgb : lerp(0.04, s.albedo, s.metal);
    if (s.film.x > 0.001)
        f0 = lerp(f0, RtThinFilm(cosA, s.film.y, max(s.film.z, 1.01)) * max(max(f0.r, f0.g), max(f0.b, 0.25)) * 2.2, s.film.x);
    return f0;
}

float3 EvalBsdf(Surface s, float3 V, float3 L)
{
    float NdotL = dot(s.N, L);
    if (s.sHair)
    {
        float diff = saturate((NdotL + 0.5) / 1.5);
        float3 H = normalize(L + V);
        float e = lerp(300.0, 20.0, s.rough);
        float3 T1 = normalize(s.T + s.N * s.hairP.x);
        float th = dot(T1, H);
        float sp = smoothstep(-1.0, 0.0, th) * pow(sqrt(max(0, 1 - th * th)), e);
        float w = (1.0 - s.sh0.w) * 0.45 + 0.02;
        sp = lerp(sp, smoothstep(0.45 - w, 0.45 + w, sp), saturate(s.sh0.w));
        return s.albedo * diff + s.shine * sp * s.sh0.z * smoothstep(-0.2, 0.3, NdotL);
    }
    if (s.hair)
    {
        float diff = saturate((NdotL + 0.5) / 1.5);
        float3 H = normalize(L + V);
        float e1 = lerp(500.0, 24.0, s.rough), e2 = e1 * 0.3;
        float3 T1 = normalize(s.T + s.N * s.hairP.x), T2 = normalize(s.T + s.N * s.hairP.y);
        float th1 = dot(T1, H), th2 = dot(T2, H);
        float vis = smoothstep(-0.3, 0.3, NdotL);
        float3 sp = smoothstep(-1.0, 0.0, th1) * pow(sqrt(max(0, 1 - th1 * th1)), e1) * s.spec * 0.45 * vis;
        sp += smoothstep(-1.0, 0.0, th2) * pow(sqrt(max(0, 1 - th2 * th2)), e2) * s.albedo * s.hairP.z * 0.9 * vis;
        return s.albedo * diff + sp;
    }
    float3 col = 0;
    if (NdotL <= 0) return col;
    float NdotV = max(dot(s.N, V), 1e-4);
    float3 H = normalize(V + L);
    float NdotH = saturate(dot(s.N, H));
    float VdotH = saturate(dot(V, H));
    float3 f0 = SurfF0(s, NdotV);
    float a = max(s.rough * s.rough, 0.004);   // (0 zeroed the light-size scaling below)
    float k = (s.rough + 1) * (s.rough + 1) / 8.0;
    float3 F = f0 + (s.f90 - f0) * pow(1.0 - VdotH, 5.0);
    float specScale = lerp(s.spec, 1.0, s.metal);
    float3 sp;
    if (s.aniso != 0) {
        // Burley's anisotropic GGX with the height-correlated Smith visibility
        float an = abs(s.aniso), aspect = sqrt(1.0 - 0.9 * an);
        float ax = max(a / aspect, 0.002), ay = max(a * aspect, 0.002);
        float3 Ta = s.aniso >= 0 ? s.aT : s.aB, Ba = s.aniso >= 0 ? s.aB : s.aT;
        float th = dot(Ta, H) / ax, bh = dot(Ba, H) / ay;
        float dd = th * th + bh * bh + NdotH * NdotH;
        float D = 1.0 / (PI * ax * ay * dd * dd);
        float tv = dot(Ta, V), bv = dot(Ba, V), tl = dot(Ta, L), bl = dot(Ba, L);
        float lv = NdotL * sqrt(ax * ax * tv * tv + ay * ay * bv * bv + NdotV * NdotV);
        float ll = NdotV * sqrt(ax * ax * tl * tl + ay * ay * bl * bl + NdotL * NdotL);
        sp = D * (0.5 / (lv + ll + 1e-5)) * F * specScale;
    } else sp = D_GGX(NdotH, a) * G1(NdotV, k) * G1(NdotL, k) * F / (4.0 * NdotV * NdotL + 1e-4) * specScale;
    // a light with a size: L aims at the closest point of the light to the reflection, and the lobe's peak is
    // spread over the light (Karis' sphere-light normalisation) - a disc as big as the light, sharp-edged on a
    // glossy surface
    if (s.lw > 0) { float aw = saturate(a + s.lw); sp *= (a / aw) * (a / aw); }
    if (s.part == 1) sp = 0;
    if (s.glint.x > 0 && s.part != 1) {
        // sparkles: tilted mirror facets in some UV cells (the samples average them, so no fade is needed)
        float2 cell = floor(s.guv), f = frac(s.guv);
        float2 h1 = Hash22(cell), h2 = Hash22(cell + 17.31), h3 = Hash22(cell + 5.17);
        if (h1.x <= s.glint.y && length(f - (0.25 + 0.5 * h2)) < 0.10 + 0.10 * h1.y) {
            float2 tilt = (h3 * 2.0 - 1.0) * s.glint.w;
            float3 mn = normalize(s.N + s.gT * tilt.x + s.gB * tilt.y);
            float flash = smoothstep(0.9955, 0.9995, saturate(dot(mn, H)));
            sp += s.glint.x * flash * 25.0 * lerp(float3(1, 1, 1), f0 / max(max(f0.r, f0.g), max(f0.b, 1e-3)), s.metal) * specScale;
        }
    }
    float3 kd = (1.0 - F) * (1.0 - s.metal);
    // the scattered share of the diffuse light comes back out elsewhere (the random walk), not here
    col += ((s.part == 2 ? 0 : kd * s.albedo * (1.0 - s.sss) / PI) + sp) * NdotL * PI;
    if (s.sheenRough >= 0 && dot(s.sheen, 1) > 0.001 && s.part != 2)
    {
        float sa = max(s.sheenRough * s.sheenRough, 0.02), inv = 1.0 / sa;
        float sin2 = max(1.0 - NdotH * NdotH, 0.0078125);
        float D = (2.0 + inv) * pow(sin2, inv * 0.5) / (2.0 * PI);
        float Vis = 1.0 / (4.0 * (NdotL + NdotV - NdotL * NdotV) + 1e-4);
        col += s.sheen * D * Vis * NdotL * PI;
    }
    if (s.coat > 0.001)
    {
        float ca = max(s.coatRough * s.coatRough, 0.004);
        float ck = (s.coatRough + 1) * (s.coatRough + 1) / 8.0;
        float Fc = F_Schlick(0.04, VdotH).x * s.coat;
        float cs = D_GGX(NdotH, ca) * G1(NdotV, ck) * G1(NdotL, ck) * Fc / (4.0 * NdotV * NdotL + 1e-4);
        if (s.lw > 0) { float caw = saturate(ca + s.lw); cs *= (ca / caw) * (ca / caw); }
        if (s.part == 1) cs = 0;
        col = col * (1.0 - Fc) + cs * NdotL * PI;
    }
    return col;
}

Surface GetSurface(Hit h, float3 d, float lod)
{
    Surface s = (Surface)0;
    s.f90 = 1;   // (nothing left as GPU garbage)
    Tri tr = gTris[h.tri];
    Attr at = gAttr[h.tri];
    Mat m = gMats[tr.mat];
    float w = 1 - h.u - h.v;
    float2 uv = at.uv0 * w + at.uv1 * h.u + at.uv2 * h.v;
    float2 muv = MatUV(m, uv);
    float3 Ng = normalize(cross(tr.e1, tr.e2));
    float3 N = normalize(at.n0 * w + at.n1 * h.u + at.n2 * h.v);
    bool back = dot(Ng, d) > 0;
    if (back) { Ng = -Ng; N = -N; }
    if (dot(N, Ng) < 0) N = Ng;
    bool tex = gOpts.z > 0.5;
    s.P = tr.v0 + tr.e1 * h.u + tr.e2 * h.v;
    // shadow terminator fix (Hanika, "Hacking the Shadow Terminator"): rays leave from the curved surface the
    // smooth normals describe, not the flat triangle - otherwise curved low-poly areas (ear rims, nostrils, the
    // jaw) shadow themselves in dark facet-shaped bands
    {
        const float sg = back ? -1.0 : 1.0;
        const float3 p0 = tr.v0, p1 = tr.v0 + tr.e1, p2 = tr.v0 + tr.e2;
        const float3 n0 = normalize(at.n0) * sg, n1 = normalize(at.n1) * sg, n2 = normalize(at.n2) * sg;
        s.Po = s.P - (w * min(0.0, dot(s.P - p0, n0)) * n0 + h.u * min(0.0, dot(s.P - p1, n1)) * n1 + h.v * min(0.0, dot(s.P - p2, n2)) * n2);
    }
    // texture module: UDIM per map; triplanar in the rest pose (object) or the world
    g_udimMask = m.flags2.x; g_udim = max(m.udim.xy, 1.0);
    g_tpOn = m.tp.x > 0.5 && m.tp.x < 1.5;
    const bool objTp = m.tp.w < 0.5;
    if (m.tp.x > 1.5) {
        // Screen: where this point lands on the image (also in reflections, close enough)
        float4 c = mul(float4(s.P, 1), gViewProj);
        float aspect = gRt.z / max(gRt.w, 1.0);
        float2 suv = float2((c.x / max(c.w, 1e-4) * 0.5 + 0.5) * aspect, 0.5 - c.y / max(c.w, 1e-4) * 0.5);
        if (m.tp.w > 0.5) {
            float3 ow = s.P - Remap(tr.e1, tr.e2, normalize(cross(tr.e1, tr.e2)), at.rp1 - at.rp0, at.rp2 - at.rp0, normalize(cross(at.rp1 - at.rp0, at.rp2 - at.rp0)), at.rp0 * w + at.rp1 * h.u + at.rp2 * h.v);
            float4 o = mul(float4(ow, 1), gViewProj);
            suv -= float2((o.x / max(o.w, 1e-4) * 0.5 + 0.5) * aspect, 0.5 - o.y / max(o.w, 1e-4) * 0.5);
        }
        muv = suv * m.tp.y;
    }
    float3 re1 = at.rp1 - at.rp0, re2 = at.rp2 - at.rp0;
    float3 rNg = normalize(cross(re1, re2)), wNg = normalize(cross(tr.e1, tr.e2));
    float3 tpN = N;
    if (g_tpOn) {
        float3 tpP = objTp ? at.rp0 * w + at.rp1 * h.u + at.rp2 * h.v : s.P;
        tpN = objTp ? normalize(Remap(re1, re2, rNg, tr.e1, tr.e2, wNg, N)) : N;
        float3 ww = pow(abs(tpN), max(m.tp.z, 1.0));
        g_tpW = ww / (ww.x + ww.y + ww.z + 1e-8);
        float k = max(m.tp.y, 1e-4);
        g_tpUV[0] = float2(tpP.z, -tpP.y) * k; g_tpUV[1] = float2(tpP.x, -tpP.z) * k; g_tpUV[2] = float2(tpP.x, -tpP.y) * k;
    }
    s.albedo = m.base.rgb;
    if (tex && m.texA.x >= 0) s.albedo *= TexB(m.texA.x, 0, muv, lod).rgb;
    s.rough = m.params.x; s.metal = m.params.y; s.spec = m.params.z;
    float ao = 1;
    if (tex) {
        if (m.texA.z >= 0) { float3 orm = TexD(m.texA.z, 2, muv, lod).rgb; ao = orm.r; s.rough *= orm.g; s.metal *= orm.b; }
        if (m.texA.w >= 0) { float r = TexD(m.texA.w, 3, muv, lod).r; s.rough *= (m.flags.x & 128) ? 1.0 - r : r; }
        if (m.texB.x >= 0) s.metal *= TexD(m.texB.x, 4, muv, lod).r;
        if (m.texB.y >= 0) ao *= TexD(m.texB.y, 5, muv, lod).r;
    }
    s.albedo *= lerp(1.0, ao, m.extra.z * 0.5);
    if (gClay.w >= 0) { s.albedo = gClay.rgb; s.rough = gClay.w; s.metal = 0; s.spec = 0.6; }
    s.rough = clamp(s.rough + gOpts.y, 0.04, 1.0);
    s.metal = saturate(s.metal);
    float3 T = at.tan.xyz - N * dot(N, at.tan.xyz);
    T = dot(T, T) > 1e-10 ? normalize(T) : normalize(cross(N, abs(N.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
    float3 B = cross(N, T) * (at.tan.w < 0 ? -1.0 : 1.0);
    if (tex && m.texA.y >= 0 && g_tpOn)
    {
        // triplanar normal map: whiteout blend in the projection space, then into the world
        float3 tn[3];
        [unroll] for (int k = 0; k < 3; k++) {
            tn[k] = SampleData(m.texA.y, g_tpUV[k], lod).xyz * 2.0 - 1.0;
            if (m.flags.x & 2) tn[k].y = -tn[k].y;
            if (m.flags.x & 16) tn[k].x = -tn[k].x;
            if (m.flags.x & 32) tn[k].z = -tn[k].z;
            tn[k].xy *= m.params.w;
        }
        float3 x = float3(tn[0].xy + tpN.zy, abs(tn[0].z) * tpN.x);
        float3 y = float3(tn[1].xy + tpN.xz, abs(tn[1].z) * tpN.y);
        float3 z = float3(tn[2].xy + tpN.xy, abs(tn[2].z) * tpN.z);
        float3 n = normalize(x.zyx * g_tpW.x + y.xzy * g_tpW.y + z.xyz * g_tpW.z);
        float3 Nn = normalize(objTp ? Remap(tr.e1, tr.e2, wNg, re1, re2, rNg, n) : n);
        if (dot(Nn, Ng) > 0.05) N = Nn;
    }
    else if (tex && (m.texA.y >= 0 || m.det.x >= 0))
    {
        float3 nt = float3(0, 0, 1);
        if (m.texA.y >= 0) {
            nt = TexD(m.texA.y, 1, muv, lod).xyz * 2.0 - 1.0;
            if (m.flags.x & 2) nt.y = -nt.y;
            if (m.flags.x & 16) nt.x = -nt.x;
            if (m.flags.x & 32) nt.z = -nt.z;
            nt.xy *= m.params.w;
            nt = normalize(float3(nt.xy, max(nt.z, 0.05)));
        }
        // detail normal on top (reoriented normal mapping, as in the real-time view)
        if (m.det.x >= 0) {
            float3 nd = SampleData(m.det.x, muv * m.detP.xy, lod).xyz * 2.0 - 1.0;
            if (m.det.w) nd.y = -nd.y;
            float w = m.detP.z;
            if (m.det.y >= 0) { float4 mk = SampleData(m.det.y, muv, lod); w *= m.det.z == 0 ? mk.r : m.det.z == 1 ? mk.g : m.det.z == 2 ? mk.b : mk.a; }
            nd = normalize(float3(nd.xy * w, max(nd.z, 0.05)));
            float3 t = nt + float3(0, 0, 1), u = nd * float3(-1, -1, 1);
            nt = normalize(t * dot(t, u) / max(t.z, 1e-4) - u);
        }
        float3 Nn = normalize(T * nt.x + B * nt.y + N * max(nt.z, 0.05));
        if (dot(Nn, Ng) > 0.05) N = Nn;
    }
    s.sHair = m.extra.y > 1.5 && gClay.w < 0;
    s.sh0 = m.sh0;
    s.shine = m.shineCol.rgb;
    s.fres = m.fresCol.rgb; s.fresAmt = gClay.w >= 0 ? 0 : m.shineCol.w; s.fresPow = m.rootCol.w;
    if (s.sHair)
    {
        float tip, x, seed;
        SHairCoords(m, uv, tip, x, seed);
        float3 acrossT = (m.flags.x & 4) ? T : B;
        float slope = x / sqrt(max(1.0 - x * x * 0.97, 0.03));
        N = normalize(N - acrossT * slope * m.sh0.y * 0.6);
        if (m.sh2.w > 0.5)
        {
            float g = smoothstep(m.sh1.w - m.sh2.x * 0.5, m.sh1.w + m.sh2.x * 0.5 + 1e-3, tip);
            float3 tc = tex && m.texA.x >= 0 ? SampleBase(m.texA.x, muv, lod).rgb : float3(1, 1, 1);
            s.albedo = lerp(m.tipCol.rgb, m.rootCol.rgb, g) * tc;
        }
        s.albedo *= 1.0 + (seed - 0.5) * 2.0 * m.sh2.z;
    }
    s.N = N; s.Ng = Ng;
    s.hair = m.extra.y > 0.5 && gClay.w < 0;
    s.T = (m.flags.x & 4) ? B : T;
    if (m.fresCol.w != 0) s.T = normalize(s.T * cos(m.fresCol.w) + ((m.flags.x & 4) ? T : B) * sin(m.fresCol.w));
    s.hairP = m.hair;
    s.emissive = m.emissive.rgb;
    if (tex && m.texB.z >= 0) s.emissive *= TexB(m.texB.z, 6, muv, lod).rgb;
    if (gClay.w >= 0) s.emissive = 0;
    s.coat = gClay.w >= 0 ? 0 : m.emissive.w;
    s.coatRough = clamp(m.extra.w, 0.02, 1.0);
    s.specWF = gClay.w >= 0 ? 0 : m.specWF; s.f90 = gClay.w >= 0 ? 1 : m.fres90.rgb;
    if (s.specWF.w > 0.5) s.metal = 0;
    s.sssCol = m.sss.rgb; s.sss = gClay.w >= 0 ? 0 : m.sss.w * (1 - s.metal);
    s.sssR = max(m.fres90.w, 1e-6) * max(sqrt(m.sss.rgb), 0.04);   // per channel, metres (Scatter Depth x Scatter Color)
    s.sheen = gClay.w >= 0 ? 0 : m.sheen.rgb; s.sheenRough = m.sheen.w;
    {
        // Marmoset's scatter mask (x Mask, from the albedo's alpha, inverted or not) and Mask Fuzz with Gloss
        const uint mf = (uint)(m.aniso.w + 0.5);
        float mk = m.aniso.z;
        if ((mf & 2u) && tex && m.texA.x >= 0) { float a = TexB(m.texA.x, 0, muv, lod).a; mk *= (mf & 4u) ? 1.0 - a : a; }
        s.sss *= mk;
        if (mf & 1u) s.sheen *= s.rough;
    }
    s.film = gClay.w >= 0 ? 0 : m.film.xyz;
    if (s.film.x > 0.001 && s.metal < 0.5) s.albedo *= 1.0 - 0.55 * s.film.x;
    s.transCol = m.trans.rgb; s.trans = gClay.w >= 0 ? 0 : m.trans.w; s.transDepth = max(m.trans2.x, 1e-3);
    s.glass = gClay.w >= 0 ? 0 : m.glass.x; s.ior = max(m.glass.y, 1.0); s.disp = m.glass.z; s.glassCol = m.glassCol.rgb; s.thinGlass = m.glass.w > 0.5; s.part = 0; s.lw = 0;
    // Fluorescent: the emission colour lights up with the light falling on it (it joins the diffuse colour)
    if ((m.flags2.y & 4u) && gClay.w < 0) { s.albedo += s.emissive * (1.0 - s.metal); s.emissive = 0; }
    // Anisotropic / glint reflection
    s.aniso = 0; s.aT = T; s.aB = B; s.glint = 0; s.guv = 0; s.gT = T; s.gB = B;
    if ((m.flags2.y & 1u) && gClay.w < 0 && !s.hair && !s.sHair) {
        float2 dd = float2(cos(m.aniso.y), sin(m.aniso.y));
        if ((m.flags2.y & 8u) && tex) {
            float2 mm = SampleData((int)m.flags2.z, ((g_udimMask >> 19) & 1u) ? UdimUV(muv) : muv, lod).rg * 2.0 - 1.0;
            if (m.flags2.y & 16u) mm = mm.yx;
            if (dot(mm, mm) > 1e-6) { mm = normalize(mm); dd = float2(mm.x * dd.x - mm.y * dd.y, mm.x * dd.y + mm.y * dd.x); }
        }
        float3 t3 = T * dd.x + B * dd.y;
        s.aT = normalize(t3 - s.N * dot(s.N, t3));
        s.aB = cross(s.N, s.aT);
        s.aniso = m.aniso.x;
    }
    if ((m.flags2.y & 2u) && gClay.w < 0 && !s.hair && !s.sHair) {
        s.glint = m.glint; s.guv = uv * m.glint.z;
        s.gT = normalize(T - s.N * dot(s.N, T)); s.gB = cross(s.N, s.gT);
    }
    if ((m.flags.x & 256) && gClay.w < 0) { s.emissive += s.albedo; s.albedo = 0; s.spec = 0; s.metal = 0; s.sheen = 0; s.coat = 0; s.sss = 0; s.trans = 0; s.film = 0; }
    return s;
}

// Floor (rendered): matte, with the same tile lines as the real-time floor.
Surface FloorSurface(float3 P)
{
    // every field starts at 0: the floor used to leave its glass, anisotropy and glint fields unset - GPU garbage
    // that now and then made a floor point a sparkly, stretched mirror with a near-infinite highlight (white
    // specks on the floor that the denoiser spread into big white blotches, more of them the longer it ran)
    Surface s = (Surface)0;
    s.f90 = 1;
    s.thinGlass = false; s.part = 0; s.lw = 0;
    s.P = P; s.Po = P; s.N = float3(0, 1, 0); s.Ng = s.N; s.T = float3(1, 0, 0);
    float2 uv = P.xz / max(gFloor.z, 1e-3);
    float2 g = abs(frac(uv - 0.5) - 0.5);
    float tileLine = 1.0 - smoothstep(0.0, 0.015, min(g.x, g.y));
    float2 cell = floor(uv);
    float checker = abs(fmod(cell.x + cell.y, 2.0));
    float r = length(P.xz - gFloorCenter.xz);
    float pool = exp(-(r * r) / max(gFloorFog.x * gFloorFog.x, 1e-4));
    // far away the tiles are smaller than a pixel: fade the pattern out (as mipmaps would), or it aliases
    // into horizontal stripes that the denoiser then keeps as streaks
    float tileFade = saturate(1.0 - length(P - gCamPos.xyz) / max(gFloor.z * 25.0, 1e-3));
    tileLine *= tileFade; checker = lerp(0.5, checker, tileFade);
    float3 c = SrgbToLinear(gFloorColor.rgb) * (0.93 + 0.07 * checker);
    c *= lerp(1.0 - gFloorFog.w, 1.0, pool);
    c = lerp(c, c * 1.45 + 0.01, tileLine * gFloor.w);
    s.albedo = c; s.rough = 0.8; s.metal = 0; s.spec = 0.4;
    s.emissive = 0; s.coat = 0; s.coatRough = 0.5; s.sssCol = 0; s.sss = 0; s.hair = false; s.hairP = 0;
    s.sHair = false; s.sh0 = 0; s.shine = 0; s.fres = 0; s.fresAmt = 0; s.fresPow = 1;
    s.sheen = 0; s.sheenRough = 0.5; s.film = 0;
    s.transCol = 0; s.trans = 0; s.transDepth = 0.03;
    return s;
}

bool HitFloor(float3 o, float3 d, float tmax, out float t)
{
    t = 0;
    if (abs(d.y) < 1e-7) return false;
    t = (gFloor.x - o.y) / d.y;
    return t > 1e-4 && t < tmax;
}

// Direct light from every light, with shadow rays. One loop (studio lights first, then added
// lights) so the traversal code is only inlined once.
// Subsurface scattering, ray traced: a random walk through the inside of the object (as Arnold, Cycles,
// Marmoset). Light enters, scatters off the material over and over - each colour with its own mean free
// path (Scatter Depth x Scatter Color) - and leaves wherever the walk reaches the surface again: through
// the thin ear, out of the far side of the nose, softly around every pore. The single-scatter albedo is
// chosen so the whole walk reflects the surface's own colour (Van de Hulst's inversion).
bool SssWalk(Surface s, uint mat, inout uint rng, inout float3 thr, out Surface sx)
{
    sx = s;
    const float3 sigT = 1.0 / max(s.sssR, 1e-6);
    const float3 A = saturate(s.albedo);
    const float3 q = 4.09712 + 4.20863 * A - sqrt(9.59217 + 41.6808 * A + 17.7126 * A * A);
    const float3 alpha = saturate(1.0 - q * q);
    const float eps = min(2e-5, min(s.sssR.r, min(s.sssR.g, s.sssR.b)) * 0.05);
    float3 p = s.P - s.Ng * eps;
    float3 d = CosineSample(-s.Ng, Rand(rng), Rand(rng));
    [loop] for (int k = 0; k < 64; k++) {
        const int c = min(2, (int)(Rand(rng) * 3.0));
        const float sc = c == 0 ? sigT.r : c == 1 ? sigT.g : sigT.b;
        const float t = -log(max(1.0 - Rand(rng), 1e-7)) / sc;
        Hit h;
        if (Trace(p, d, t, false, rng, h)) {
            if (gTris[h.tri].mat != mat) {
                // something else inside or poking into this object (an eyeball in its socket, hair sunk into
                // the scalp, a tooth): the light bounces off it and stays inside - it never comes out there
                const Tri tr = gTris[h.tri];
                float3 n = normalize(cross(tr.e1, tr.e2));
                if (dot(n, d) > 0) n = -n;
                p += d * h.t + n * 2e-5;
                d = reflect(d, n);
                thr *= exp(-sigT * h.t) / max(dot(exp(-sigT * h.t), 1.0 / 3.0), 1e-8);
                continue;
            }
            // out through the surface: this is where the light comes back out
            const float3 Tr = exp(-sigT * h.t);
            thr *= Tr / max(dot(Tr, 1.0 / 3.0), 1e-8);
            sx = GetSurface(h, d, 2.5);
            sx.Ng = -sx.Ng; sx.N = -sx.N;   // GetSurface faces them at the ray (inwards here): point them back out
            if (dot(sx.N, sx.Ng) < 0) sx.N = sx.Ng;
            sx.P = p + d * h.t; sx.Po = sx.P;
            sx.albedo = 1; sx.metal = 0; sx.spec = 0; sx.specWF = 0; sx.f90 = 0; sx.sss = 0; sx.trans = 0; sx.sheen = 0;
            sx.coat = 0; sx.film = 0; sx.glass = 0; sx.emissive = 0; sx.glint = 0; sx.aniso = 0; sx.hair = false; sx.sHair = false;
            return true;
        }
        p += d * t;
        const float3 Tr = exp(-sigT * t);
        thr *= alpha * sigT * Tr / max(dot(sigT * Tr, 1.0 / 3.0), 1e-8);
        // isotropic: any direction
        const float z = 1.0 - 2.0 * Rand(rng), r = sqrt(max(0.0, 1.0 - z * z)), ph = 2.0 * PI * Rand(rng);
        d = float3(r * cos(ph), r * sin(ph), z);
        if (k >= 8) {
            const float pr = clamp(max(thr.x, max(thr.y, thr.z)), 0.05, 0.98);
            if (Rand(rng) > pr) return false;
            thr /= pr;
        }
    }
    return false;
}

float3 DirectLighting(Surface s, float3 V, inout uint rng)
{
    float3 L0 = 0;
    float3 o = s.Po + s.Ng * 1e-3;
    Hit h;
    int n = 3 + (int)gOpts.w;
    [loop] for (int k = 0; k < n; k++)
    {
        float3 L;
        float3 rad;
        float dist = 1e30;
        float3 Lc;          // to the light's centre
        float tanR = 0;     // the light's angular radius (tan)
        if (k < 3)
        {
            float4 dir = k == 0 ? gKeyDir : (k == 1 ? gFillDir : gRimDir);
            float4 col = k == 0 ? gKeyCol : (k == 1 ? gFillCol : gRimCol);
            if (dir.w <= 0) continue;
            L = ConeSample(dir.xyz, col.w, Rand(rng), Rand(rng));
            rad = col.rgb * dir.w;
            Lc = dir.xyz; tanR = col.w;
        }
        else
        {
            int e = k - 3;
            float type = gLightPos[e].w;
            rad = gLightCol[e].rgb;
            if (type < 0.5) {
                L = ConeSample(-gLightDir[e].xyz, gLightPar[e].y, Rand(rng), Rand(rng));
                Lc = -gLightDir[e].xyz; tanR = gLightPar[e].y;
            } else {
                float r = gLightPar[e].y;
                float3 dc = gLightPos[e].xyz - s.P;
                float dcl = max(length(dc), 1e-4);
                Lc = dc / dcl; tanR = min(r / dcl, 3.0);
                float3 jitter = (float3(Rand(rng), Rand(rng), Rand(rng)) * 2 - 1) * r;
                float3 dv = gLightPos[e].xyz + jitter - s.P;
                float d2 = max(dot(dv, dv), 1e-6);
                dist = sqrt(d2);
                L = dv / dist;
                float win = saturate(1.0 - pow(dist / max(gLightCol[e].w, 1e-3), 4.0));
                rad *= win * win / (d2 + r * r);
                if (type < 1.5) rad *= smoothstep(gLightDir[e].w, gLightPar[e].x, dot(-L, gLightDir[e].xyz));
                else if (type > 2.5) rad *= saturate(dot(-L, gLightDir[e].xyz));
            }
        }
        if (dot(rad, 1) <= 0) continue;
        if (s.trans > 0.001 && dot(L, s.N) < 0 && !s.sHair) {
            // Translucency, for real: how far the light travels through the object to get here,
            // then whether the light reaches the far side at all.
            Hit hx, hv;
            float3 oi = s.P - s.Ng * 1e-3;
            if (Trace(oi, L, dist, false, rng, hx)) {
                float3 pe = oi + L * (hx.t + 2e-3);
                if (!Trace(pe, L, dist - hx.t - 4e-3, true, rng, hv)) {
                    float3 att = exp(-hx.t / (s.transDepth * max(s.transCol, 0.08)));
                    L0 += s.trans * s.transCol * s.albedo * rad * saturate(-dot(L, s.N)) * att;
                }
            }
            continue;
        }
        if (dot(L, s.Ng) <= -0.3 && !s.hair && !s.sHair) continue;
        float3 f;
        if (s.hair || s.sHair) f = EvalBsdf(s, V, L);
        else {
            // the soft part (diffuse, sheen, wrap) from a point on the light; the highlights from the point of
            // the light nearest the mirror direction, spread to the light's size - crisp, the light's own size,
            // and without the grain of finding a small light's reflection by chance
            Surface sd = s; sd.part = 1; sd.lw = 0;
            f = EvalBsdf(sd, V, L);
            float3 R = reflect(-V, s.N);
            float cosT = 1.0 / sqrt(1.0 + tanR * tanR), sinT = tanR * cosT;
            float3 Lr = Lc;
            float rc = dot(R, Lc);
            if (rc >= cosT) Lr = R;
            else { float3 pp = R - Lc * rc; if (dot(pp, pp) > 1e-8) Lr = normalize(Lc * cosT + normalize(pp) * sinT); }
            Surface ss = s; ss.part = 2; ss.lw = tanR * 0.5;
            if (dot(Lr, s.Ng) > -0.05) f += EvalBsdf(ss, V, Lr);
        }
        if (dot(f, 1) <= 0) continue;
        if (Trace(o, L, dist - 2e-3, true, rng, h)) continue;
        L0 += f * rad;
    }
    return L0;
}

float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

[numthreads(8, 8, 1)]
void CSTrace(uint3 id : SV_DispatchThreadID)
{
    uint W = (uint)gRt.z, Hh = (uint)gRt.w;
    if (id.x >= W || id.y >= Hh) return;
    // a well-mixed seed per pixel and sample (a straight sum of the pixel and frame lined neighbouring
    // pixels' random numbers up: blotchy, blocky noise)
    uint rng = id.x + id.y * 4099u;
    rng = rng * 747796405u + 2891336453u; rng = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u; rng = (rng >> 22u) ^ rng;
    rng ^= (uint)gCamPos.w * 0x9E3779B9u;
    rng = rng * 747796405u + 2891336453u; rng = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u; rng = (rng >> 22u) ^ rng;
    rng |= 1u;
    Pcg(rng);

    float2 px = float2(id.xy) + float2(Rand(rng), Rand(rng));
    float2 uv = px / float2(W, Hh);
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float4 a = mul(gInvViewProj, float4(ndc, 0, 1));
    float4 b = mul(gInvViewProj, float4(ndc, 1, 1));
    float3 ro = a.xyz / a.w;
    float3 rd = normalize(b.xyz / b.w - ro);
    // depth of field: the ray starts somewhere on the lens and passes through the same point of the focus plane,
    // so what's at the focus distance stays sharp and the rest blurs the way a real lens does (bokeh included)
    if (gLens.x > 0) {
        const float tf = gLens.y / max(dot(rd, gCamFwd.xyz), 1e-4);
        const float3 pf = gCamPos.xyz + rd * tf;
        float2 lp;
        const float u1 = Rand(rng), u2 = Rand(rng);
        const int nb = (int)gLens.z;
        if (nb >= 3 && Rand(rng) >= gCamRight.w) {
            // a polygon aperture (the blades): pick a wedge, then a point in it
            const float k = floor(u1 * nb), f = frac(u1 * nb);
            const float a0 = gLens.w + 6.2831853 * k / nb, a1 = gLens.w + 6.2831853 * (k + 1) / nb;
            const float su = sqrt(u2);
            const float2 p0 = float2(cos(a0), sin(a0)), p1 = float2(cos(a1), sin(a1));
            lp = su * lerp(p0, p1, f);
        } else {
            const float r = sqrt(u1), ph = 6.2831853 * u2;
            lp = r * float2(cos(ph), sin(ph));
        }
        const float3 o2 = gCamPos.xyz + (gCamRight.xyz * lp.x + gCamUp.xyz * lp.y) * gLens.x;
        ro = o2;
        rd = normalize(pf - o2);
    }

    float3 L = 0, thr = 1;
    float3 bg = BackgroundRadiance(uv, rd);
    float haze = 0;
    int chan = -1;
    bool viaGlass = true;
    int glassSteps = 0;
    int bounces = (int)gRt.y;
    // the denoiser's guides: the colour and normal of the first thing seen (through clear glass)
    float3 aovAlb = 0, aovN = 0;
    bool aovSet = false;
    // path regularization (as Marmoset, Blender's Filter Glossy, Arnold...): once light has bounced off
    // something matte, shiny things it meets later are treated as at least this rough, and glass lets it
    // straight through - sharp highlights and caustics found by chance otherwise come out as specks and
    // blotches that the denoiser smears over the floor
    float minRough = 0;
    [loop] for (int bounce = 0; bounce <= bounces; bounce++)
    {
        Hit h;
        bool hitTri = Trace(ro, rd, 1e30, false, rng, h);
        float tf;
        bool hitFloor = gFloor.y > 0.5 && HitFloor(ro, rd, hitTri ? h.t : 1e30, tf);
        Surface s;
        if (hitFloor)
        {
            s = FloorSurface(ro + rd * tf);
            if (bounce == 0) {
                float3 fp = ro + rd * tf;
                float dist = length(fp.xz - gFloorCenter.xz);
                haze = 1.0 - exp(-max(dist - gFloorFog.x, 0.0) / max(gFloorFog.y, 1e-3) * (0.5 + 2.0 * gFloorFog.z));
            }
        }
        else if (!hitTri)
        {
            // Shadow catcher: an invisible floor that only darkens where the key light is blocked
            float tc;
            if (bounce == 0 && gEnv2.y > 0.5 && HitFloor(ro, rd, 1e30, tc))
            {
                float3 P = ro + rd * tc;
                Hit hs;
                float3 Lk = ConeSample(gKeyDir.xyz, gKeyCol.w, Rand(rng), Rand(rng));
                float vis = Trace(P + float3(0, 1e-3, 0), Lk, 1e30, true, rng, hs) ? 0.0 : 1.0;
                L += thr * bg * lerp(1.0, vis, gFloorColor.w);
                if (!aovSet) { aovAlb = saturate(bg); aovN = float3(0, 1, 0); aovSet = true; }
                break;
            }
            if (!aovSet) { aovAlb = saturate(bounce == 0 ? bg : Sky(rd)); aovN = 0; aovSet = true; }
            {
                float3 add = thr * ((bounce == 0 || viaGlass) ? bg : Sky(rd));
                // light from a bright sky focused through glass onto something matte (a caustic) is found by
                // chance and comes out as bright specks; capped after a bounce, it averages out cleanly
                if (bounce > 0 && glassSteps > 0) { float l = Luma(add); if (l > 2.0) add *= 2.0 / l; }
                // bounced light from the sky is capped too (Blender's Clamp Indirect): a studio sky's small, very
                // bright panels, found now and then by a bounce off the floor, otherwise outshine everything and
                // wash the floor white once averaged / denoised
                else if (bounce > 0) { float l = Luma(add); if (l > 3.0) add *= 3.0 / l; }
                L += add;
            }
            break;
        }
        else s = GetSurface(h, rd, bounce == 0 ? 0.0 : 2.5);
        if (bounce >= 4) s.sss = 0;   // deep bounces: plain diffuse (invisible difference, much faster)
        if (minRough > 0) { s.rough = max(s.rough, minRough); s.coatRough = max(s.coatRough, minRough); }
        if (!aovSet && (hitFloor || s.glass <= 0.5)) {
            aovAlb = saturate(lerp(s.albedo, float3(1, 1, 1) * 0.8, s.metal * 0.5));
            aovN = s.N; aovSet = true;
        }

        // Glass: reflect or refract (Fresnel), rough glass blurs; dispersion bends each colour differently
        if (!hitFloor && s.glass > 0.001 && Rand(rng) < s.glass)
        {
            if (minRough > 0) {
                // bounced light: straight through, tinted (no caustics)
                const float side = dot(rd, s.Ng) > 0 ? 1.0 : -1.0;
                if (side < 0) thr *= s.glassCol;
                ro = s.P + s.Ng * 1e-3 * side;
                if (glassSteps < 8) { glassSteps++; bounce--; }
                else if (bounce == bounces) { L += thr * Sky(rd); break; }
                continue;
            }
            const bool entering = dot(rd, s.Ng) < 0;
            float3 n = entering ? s.N : -s.N;
            float3 ng = entering ? s.Ng : -s.Ng;
            float ior = s.ior;
            if (s.disp > 0.001) {
                if (chan < 0) { chan = min(2, (int)(Rand(rng) * 3.0)); thr *= (chan == 0 ? float3(3, 0, 0) : chan == 1 ? float3(0, 3, 0) : float3(0, 0, 3)); }
                ior += (chan - 1) * s.disp * 0.06;
            }
            // the lights' highlights on the glass (a cornea's catch-lights): the glass picks a reflect or
            // refract path below, which never sees a light on its own
            if (entering) {
                Surface sp = s;
                sp.albedo = 0; sp.metal = 0; sp.spec = s.spec; sp.sss = 0; sp.trans = 0; sp.sheen = 0; sp.coat = 0; sp.film = 0; sp.aniso = 0; sp.glint = 0;
                sp.ior = ior;
                float3 hl = thr * DirectLighting(sp, -rd, rng);
                // seen after a bounce (the floor's light reaching it at random), a mirror-sharp highlight is a
                // one-in-a-thousand bright speck: capped there, like the other bounced light
                if (bounce > 0) { float l = Luma(hl); if (l > 1.0) hl *= 1.0 / l; }
                L += hl;
            }
            // thin glass (a shell): in and straight back out again - it reflects but doesn't bend the light
            if (s.thinGlass) {
                float3 Ht = n;
                if (s.rough > 0.03) {
                    float a = s.rough * s.rough;
                    float u1 = Rand(rng), u2 = Rand(rng);
                    float cosT = sqrt((1 - u1) / (1 + (a * a - 1) * u1)), sinT = sqrt(max(0, 1 - cosT * cosT)), phi = 2 * PI * u2;
                    float3 t, bb; Basis(n, t, bb);
                    Ht = normalize(t * sinT * cos(phi) + bb * sinT * sin(phi) + n * cosT);
                }
                float ci = saturate(dot(-rd, Ht));
                float r0 = (ior - 1) / (ior + 1); r0 *= r0;
                r0 = saturate(r0 * s.spec * s.spec);   // Reflectivity > Specular: how strongly the glass reflects (Marmoset-style)
                float Fs = r0 + (1 - r0) * pow(1 - ci, 5);
                Fs = 2 * Fs / (1 + Fs);   // both faces of the shell
                float3 nd;
                if (Rand(rng) < Fs) { nd = reflect(rd, Ht); if (dot(nd, ng) <= 0) nd = reflect(rd, ng); }
                else {
                    // rough thin glass blurs what's behind a little; clear thin glass is see-through
                    nd = s.rough > 0.03 ? normalize(rd + (Ht - n) * 0.5) : rd;
                    if (dot(nd, ng) >= 0) nd = rd;
                    thr *= s.glassCol;
                }
                ro = s.P + ng * 1e-3 * (dot(nd, ng) > 0 ? 1 : -1);
                rd = nd;
                if (glassSteps < 8) { glassSteps++; bounce--; }
                else if (bounce == bounces) { L += thr * (viaGlass ? bg : Sky(nd)); break; }
                continue;
            }
            float eta = entering ? 1.0 / ior : ior;
            float3 H = n;
            if (s.rough > 0.03) {
                float a = s.rough * s.rough;
                float u1 = Rand(rng), u2 = Rand(rng);
                float cosT = sqrt((1 - u1) / (1 + (a * a - 1) * u1)), sinT = sqrt(max(0, 1 - cosT * cosT)), phi = 2 * PI * u2;
                float3 t, bb; Basis(n, t, bb);
                H = normalize(t * sinT * cos(phi) + bb * sinT * sin(phi) + n * cosT);
            }
            float cosI = saturate(dot(-rd, H));
            float sin2T = eta * eta * (1 - cosI * cosI);
            float F = 1.0;
            if (sin2T < 1.0) {
                float cosT = sqrt(1 - sin2T);
                float rs = (eta * cosI - cosT) / (eta * cosI + cosT), rp = (cosI - eta * cosT) / (cosI + eta * cosT);
                F = saturate(0.5 * (rs * rs + rp * rp));
                F = saturate(F * s.spec * s.spec);   // Specular: stronger / weaker reflection (1 = as the IOR gives)
            }
            float3 nd;
            if (Rand(rng) < F) { nd = reflect(rd, H); if (dot(nd, ng) <= 0) nd = reflect(rd, ng); }
            else {
                nd = refract(rd, H, eta);
                if (dot(nd, ng) >= 0) nd = refract(rd, ng, eta);
                if (dot(nd, nd) < 0.25) nd = reflect(rd, ng);   // no way through (total internal reflection): it reflects
                if (entering) thr *= s.glassCol;
            }
            ro = s.P + ng * 1e-3 * (dot(nd, ng) > 0 ? 1 : -1);
            rd = nd;
            if (glassSteps < 8) { glassSteps++; bounce--; }
            else if (bounce == bounces) { L += thr * (viaGlass ? bg : Sky(nd)); break; }
            continue;
        }
        viaGlass = false;

        float3 V = -rd;
        L += thr * s.emissive;
        if (bounce == 0 && s.fresAmt > 0) L += thr * s.fres * s.fresAmt * pow(1.0 - saturate(dot(s.N, V)), max(s.fresPow, 0.5));
        float3 direct = DirectLighting(s, V, rng);
        if (bounce > 0) { float l = Luma(direct * thr); if (l > 3.0) direct *= 3.0 / l; }
        L += thr * direct;
        if (bounce == bounces) break;

        // Next direction: specular or diffuse lobe
        float NdotV = max(dot(s.N, V), 1e-4);
        float3 f0 = SurfF0(s, NdotV);
        float3 Fv = f0 + (s.f90 - f0) * pow(1.0 - NdotV, 5.0);
        float pSpec = s.hair ? 0.3 : clamp(Luma(Fv) * lerp(s.spec, 1.0, s.metal) * 2.0 + s.metal * 0.6, 0.08, 0.92);
        float3 nd;
        if (Rand(rng) < pSpec)
        {
            float a = max(s.rough * s.rough, 0.002);
            float u1 = Rand(rng), u2 = Rand(rng);
            float3 H;
            if (s.aniso != 0) {
                // the anisotropic GGX distribution: a stretched lobe along the direction
                float an = abs(s.aniso), aspect = sqrt(1.0 - 0.9 * an);
                float ax = max(a / aspect, 0.002), ay = max(a * aspect, 0.002);
                float3 Ta = s.aniso >= 0 ? s.aT : s.aB, Ba = s.aniso >= 0 ? s.aB : s.aT;
                float phi = atan2(ay * sin(2 * PI * u2), ax * cos(2 * PI * u2));
                float cp = cos(phi), sp2 = sin(phi);
                float a2 = 1.0 / (cp * cp / (ax * ax) + sp2 * sp2 / (ay * ay));
                float tan2 = a2 * u1 / max(1 - u1, 1e-6);
                float cosT = 1.0 / sqrt(1 + tan2), sinT = sqrt(max(0, 1 - cosT * cosT));
                H = normalize(Ta * sinT * cp + Ba * sinT * sp2 + s.N * cosT);
            } else {
                float cosT = sqrt((1 - u1) / (1 + (a * a - 1) * u1));
                float sinT = sqrt(max(0, 1 - cosT * cosT));
                float phi = 2 * PI * u2;
                float3 t, bb; Basis(s.N, t, bb);
                H = normalize(t * sinT * cos(phi) + bb * sinT * sin(phi) + s.N * cosT);
            }
            nd = reflect(-V, H);
            float NdotL = dot(s.N, nd);
            if (NdotL <= 0) break;
            // a direction that dips under the flat triangle (grazing angles on smooth normals): mirrored back above
            // it rather than ending the path - ending it darkened silhouettes and creases
            if (dot(nd, s.Ng) <= 0) nd = normalize(nd - 2.0 * dot(nd, s.Ng) * s.Ng);
            float VdotH = saturate(dot(V, H)), NdotH = saturate(dot(s.N, H));
            float k = (s.rough + 1) * (s.rough + 1) / 8.0;
            float3 F = f0 + (s.f90 - f0) * pow(1.0 - VdotH, 5.0);
            float3 wgt = F * G1(NdotV, k) * G1(NdotL, k) * VdotH / (NdotH * NdotV + 1e-5) * lerp(s.spec, 1.0, s.metal) * gOpts.x;
            thr *= wgt / pSpec;
            minRough = max(minRough, s.rough);
        }
        else if (!hitFloor && s.sss > 0.001 && !s.hair && !s.sHair && Rand(rng) < s.sss)
        {
            // into the material: walk until it comes out, light the exit point, carry on from there
            thr *= (1.0 - s.metal) * (1.0 - Fv * 0.5) / (1.0 - pSpec);
            Surface sx;
            if (!SssWalk(s, gTris[h.tri].mat, rng, thr, sx)) break;
            float3 dx = DirectLighting(sx, sx.N, rng);
            if (bounce > 0) { float l = Luma(dx * thr); if (l > 3.0) dx *= 3.0 / l; }
            L += thr * dx;
            if (bounce + 1 >= bounces) break;
            nd = CosineSample(sx.N, Rand(rng), Rand(rng));
            if (dot(nd, sx.Ng) <= 0) nd = normalize(nd - 2.0 * dot(nd, sx.Ng) * sx.Ng);
            minRough = max(minRough, 0.5);
            ro = sx.P + sx.Ng * 1e-4;
            rd = nd;
            continue;
        }
        else
        {
            nd = CosineSample(s.N, Rand(rng), Rand(rng));
            if (dot(nd, s.Ng) <= 0) nd = normalize(nd - 2.0 * dot(nd, s.Ng) * s.Ng);
            thr *= s.albedo * (1.0 - s.metal) * (1.0 - Fv * 0.5) / (1.0 - pSpec);
            minRough = max(minRough, 0.5);
        }
        if (bounce >= 2)
        {
            float p = clamp(max(thr.x, max(thr.y, thr.z)), 0.05, 0.95);
            if (Rand(rng) > p) break;
            thr /= p;
        }
        ro = (dot(nd, s.Ng) > 0 ? s.Po : s.P) + s.Ng * 1e-3 * (dot(nd, s.Ng) > 0 ? 1 : -1);
        rd = nd;
    }
    L = lerp(L, bg, saturate(haze));
    if (any(isnan(L)) || any(isinf(L))) L = 0;
    // a safety net: no one sample may be absurdly bright (a speck like that never averages out, and the
    // denoiser spreads it into a blotch); far above anything a light or a highlight really gives
    { float l = Luma(L); if (l > 500.0) L *= 500.0 / l; }

    uint idx = id.y * W + id.x;
    float4 prev = gRt.x > 0.5 ? gAccum[idx] : float4(0, 0, 0, 0);
    gAccum[idx] = prev + float4(L, 1.0);
    float4 pa = gRt.x > 0.5 ? gAux[idx * 2] : float4(0, 0, 0, 0);
    float4 pn = gRt.x > 0.5 ? gAux[idx * 2 + 1] : float4(0, 0, 0, 0);
    gAux[idx * 2] = pa + float4(aovAlb, 1.0);
    gAux[idx * 2 + 1] = pn + float4(aovN, 1.0);
}
)HLSL";
