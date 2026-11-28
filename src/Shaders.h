// Shaders.h - all HLSL as strings, compiled at startup with D3DCompile.
// kShaderSource: the real-time (raster) pipeline. kPathTraceSource: the ray-traced mode
// (a progressive path tracer in a compute shader, built only when you switch it on).
#pragma once

static const char* kShaderSource = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    row_major float4x4 gLightViewProj;
    float4 gCameraPos;     // xyz camera position, w = outline pixel->world scale
    float4 gKeyDir;        // xyz direction TO the light, w intensity
    float4 gKeyColor;
    float4 gFillDir;
    float4 gFillColor;
    float4 gRimDir;
    float4 gRimColor;
    float4 gSkyColor;      // w = ambient intensity
    float4 gGroundColor;
    float4 gShading;       // x exposure, y mode (0 realistic, 1 stylized), z reflections, w tonemap
    float4 gShadowParams;  // x 1/size, y normal offset, z penumbra texels per unit of light-space depth, w enabled
    float4 gToon;          // x bands, y softness, z rim width, w spec size
    float4 gToonShadow;    // rgb shadow tint, w rim strength
    float4 gOutline;       // rgb colour, w width (pixels)
    float4 gGround;        // x height, y shadow opacity, z radius, w grid fade
    float4 gBgTop;         // w vignette
    float4 gBgBottom;      // w = 1: preview background (material balls)
    float4 gFloor;         // x tile size, y fog start, z fog end, w style (1 = rendered floor, 2 = rendered, matching the background)
    float4 gFloorColor;    // rgb, w line strength
    float4 gFloorCenter;   // x,z centre of the floor glow / fog
    float4 gExtra;         // x highlight softness, y toon highlight softness, z textures on, w floor pool
    row_major float4x4 gInvViewProj;   // screen -> world (infinite floor / grid / HDRI background)
    float4 gViewport;      // x width, y height, z grid spacing, w atmosphere (haze) strength
    float4 gEnv;           // x HDRI on, y HDRI intensity, z HDRI rotation (radians), w HDRI as background (blur in gLightInfo.y)
    float4 gLightInfo;     // x extra light count, y background blur, z wire opacity, w chromatic aberration
    float4 gLightPos[8];   // xyz position, w type (0 directional, 1 spot, 2 omni)
    float4 gLightDir[8];   // xyz direction the light shines, w cos(outer cone)
    float4 gLightCol[8];   // rgb * intensity, w range
    float4 gLightPar[8];   // x cos(inner cone), y radius
    float4 gRtInfo;        // x, y size of the ray-traced image
    float4 gSmear;         // x strength (0 = off), y speed threshold, z jaggedness, w previous-pose palette offset (matrices)
    float4 gSmear2;        // x line density, y trail length (frames)
    float4 gToonRim;       // rgb stylized rim colour (linear), w rim softness
    float4 gOutlineX;      // x hand-drawn wobble, y wobble scale, z outline in every renderer (1), w depth thinning
    float4 gFilter;        // x look filter (0 none, 1 painterly, 2 halftone, 3 posterize, 4 ink & paper, 5 comic dots), y strength, z size, w levels
    float4 gFilter2;       // x bloom amount, y bloom threshold, z paper grain, w ink tint mix
    float4 gFilterTint;    // rgb ink / paper tint (linear)
    float4 gToon2;         // rgb deep shadow tint (2nd tone, sRGB-ish multiplier), w two-tone on (1)
    float4 gToon3;         // x key band softness (from the light's size), y fill band softness, z rim softness from rim light, w where the 2nd tone starts (0..1)
    float4 gToon4;         // x cast shadows use the deep tone (1), y light colour bleeds into shadow
    float4 gDof;           // x focus distance (m), y CoC scale (px), z max CoC (px), w 1 depth / 2 MSAA depth
    float4 gFlare;         // x lens flare strength, y threshold
    float4 gBounce;        // floor bounce: rgb floor colour (linear), w strength (0 off)
};

cbuffer DrawCB : register(b1)
{
    float4 gBaseColor;     // sRGB (alpha)
    float4 gMaterial;      // x roughness (outline pass: width px), y metallic, z texture (1 colour+alpha, 2 alpha only), w alpha mode (0 opaque, 1 cut-out, 2 alpha to coverage)
    uint4  gInfo;          // x palette base (in matrices)
    float4 gMaterial2;     // x specular strength, y normal strength, z AO strength, w subsurface wrap
    float4 gEmissive;      // rgb emissive colour (sRGB), w strength
    float4 gCoat;          // x coat amount, y coat roughness, z subsurface amount, w alpha threshold
    float4 gSubsurface;    // rgb subsurface colour (sRGB), w shading model (0 standard, 1 hair)
    uint4  gTexFlags;      // x: 1 normal, 2 ORM, 4 roughness, 8 metallic, 16 AO, 32 emissive, 64 flip normal Y, 128 opacity
    float4 gHair;          // x primary shift, y secondary shift, z secondary strength, w strands along V (1) or U (0)
    float4 gSH0;           // stylized hair: x clumps, y groove, z shine, w shine sharpness
    float4 gSH1;           // x cut length, y cut variation, z pointy, w gradient position
    float4 gSH2;           // x gradient softness, y flip (tips at v = 1), z colour variation, w gradient on
    float4 gShineCol;      // rgb shine colour (sRGB), w fresnel amount
    float4 gRootCol;       // rgb (sRGB), w fresnel power
    float4 gTipCol;        // rgb (sRGB)
    float4 gFresnelCol;    // rgb (sRGB)
    float4 gSheen;         // rgb sheen colour (sRGB), w amount
    float4 gFilm;          // x thin film amount, y thickness (nm), z film IOR, w sheen roughness
    float4 gTrans;         // rgb translucency colour (sRGB), w amount
    float4 gTrans2;        // x translucency depth (m)
    uint4 gTexChan;        // x channels (2 bits: rough, metal, AO, opacity, translucency, fuzz), y maps (1 scatter, 2 translucency, 4 fuzz)
    float4 gGlass;         // x transmission (transparent pass only), y IOR, z dispersion, w roughness
    float4 gGlassCol;      // tint (sRGB)
};
Texture2D gBehind : register(t19);   // glass: the image so far, to refract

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
        float r = 0.5 - 0.5 * cos(6.2831853 * opd / l);   // (half-wave shift at the top surface)
        float t1 = (l - 442.0) * (l < 442.0 ? 0.0624 : 0.0374), t2 = (l - 599.8) * (l < 599.8 ? 0.0264 : 0.0323), t3 = (l - 501.1) * (l < 501.1 ? 0.0490 : 0.0382);
        float t4 = (l - 568.8) * (l < 568.8 ? 0.0213 : 0.0247), t5 = (l - 530.9) * (l < 530.9 ? 0.0613 : 0.0322);
        float t6 = (l - 437.0) * (l < 437.0 ? 0.0845 : 0.0278), t7 = (l - 459.0) * (l < 459.0 ? 0.0385 : 0.0725);
        float3 cmf = float3(0.362 * exp(-0.5 * t1 * t1) + 1.056 * exp(-0.5 * t2 * t2) - 0.065 * exp(-0.5 * t3 * t3),
                            0.821 * exp(-0.5 * t4 * t4) + 0.286 * exp(-0.5 * t5 * t5),
                            1.217 * exp(-0.5 * t6 * t6) + 0.681 * exp(-0.5 * t7 * t7));
        xyz += r * cmf; wsum += cmf;
    }
    xyz /= wsum;   // a perfect mirror (r = 1) gives white
    float3 rgb = float3(dot(xyz, float3(3.2406, -1.5372, -0.4986)), dot(xyz, float3(-0.9689, 1.8758, 0.0415)), dot(xyz, float3(0.0557, -0.2040, 1.0570)));
    rgb /= float3(1.2048, 0.9483, 0.9086);   // (white XYZ 1,1,1 -> RGB 1,1,1)
    float lum = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    rgb = lerp(lum.xxx, rgb, 1.7);           // a little extra colour, like the photos people expect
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
StructuredBuffer<float4> gPalette : register(t2); // 3 rows per matrix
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
// One value from a map, from the channel picked in the material (R, G, B or alpha)
float TexChan(float4 t, uint slot)
{
    uint c = (gTexChan.x >> (slot * 2)) & 3u;
    return c == 0 ? t.r : (c == 1 ? t.g : (c == 2 ? t.b : t.a));
}
// Per-pixel multipliers from the scatter / translucency / fuzz maps (set at the top of PSMain)
static float3 g_sssTint = 1.0;
static float g_transMul = 1.0;
static float g_sheenMul = 1.0;
Texture2D gEnvTex : register(t10);                // HDRI, equirectangular, with mips
StructuredBuffer<float4> gAccumBuf : register(t11); // ray-traced image (composite pass)
Texture2D gPostTex : register(t12);               // finished image (lens effects)
SamplerState gLinear : register(s0);
SamplerComparisonState gShadowSampler : register(s1);
SamplerState gClamp : register(s2);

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
StructuredBuffer<float> gSmearMask : register(t18);   // painted: where it may smear (gInfo.y = 1 when bound)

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
    float3 vel = wp - pp;   // movement over one frame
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
};

VSOut VSMain(VSIn v)
{
    VSOut o;
    float3 wp, wn, wt;
    SkinT(v, wp, wn, wt);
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
    o.pos.z = max(o.pos.z, 0.0);   // never past the near plane (would be clipped when close)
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

// Soft shadows (PCSS): the further the shadow is from what casts it, and the bigger the light,
// the softer its edge - like a real area light.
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

    // 1) Blocker search
    float searchR = clamp(k * 0.15, 1.5, 120.0);
    float size = 1.0 / texel;
    float blockSum = 0, blockN = 0;
    [unroll] for (int b = 0; b < 16; b++)
    {
        float2 o = mul(rot, kPoisson[b]) * searchR * texel;
        float d = gShadowMap.SampleLevel(gClamp, uv + o, 0);
        if (d < depth) { blockSum += d; blockN += 1; }
    }
    if (blockN < 0.5) return 1.0;
    float blocker = blockSum / blockN;
    float pen = clamp((depth - blocker) * k, 1.0, 160.0);

    // 2) Filter with a radius matching the penumbra (twice the taps when it's wide, so big soft
    //    shadows stay smooth)
    float sum = 0;
    [unroll] for (int s = 0; s < 16; s++)
    {
        float2 o = mul(rot, kPoisson[s]) * pen * texel;
        sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, uv + o, depth - pen * texel * 0.5);
    }
    if (pen > 3.0) {   // (any real penumbra: 32 taps, so soft edges are smooth instead of grainy)
        float2x2 rot2 = float2x2(rot[1][0], rot[0][0], -rot[0][0], rot[1][0]);   // the same set turned 90 degrees
        [unroll] for (int s2 = 0; s2 < 16; s2++)
        {
            float2 o = mul(rot2, kPoisson[s2]) * pen * texel * 0.72;
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, uv + o, depth - pen * texel * 0.5);
        }
        return sum / 32.0;
    }
    return sum / 16.0;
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

// GGX microfacet specular
float D_GGX(float NdotH, float a)
{
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d + 1e-6);
}
float G_Smith(float NdotV, float NdotL, float rough)
{
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float gv = NdotV / (NdotV * (1.0 - k) + k);
    float gl = NdotL / (NdotL * (1.0 - k) + k);
    return gv * gl;
}
float3 F_Schlick(float3 f0, float VdotH) { return f0 + (1.0 - f0) * pow(1.0 - VdotH, 5.0); }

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
    if (NdotL <= 0) return 0;
    float3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = saturate(dot(N, H));
    float a = rough * rough;
    float3 F = F_Schlick(f0, saturate(dot(V, H)));
    float3 spec = D_GGX(NdotH, a) * G_Smith(NdotV, NdotL, rough) * F / (4.0 * NdotV * NdotL + 1e-4) * specScale;
    float3 kd = (1.0 - F) * (1.0 - metal);
    return (kd * albedo / PI + spec) * radiance * NdotL * PI;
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
    float3 spec = StrandSpec(T1, H, e1) * specAmt * 0.22 * vis;          // (real hair: a soft sheen, not a mirror)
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
    else if (type > 2.5) radiance *= saturate(dot(-L, gLightDir[i].xyz));   // area: a panel lights its front only
    return L;
}

// ---- Stylized hair: everything is made from the card's UVs, no textures needed.
// Across the card it is split into clumps; each clump gets a rounded "tube" normal (so the
// shine forms bands), its own shade, and its own tip length. Near the tip each clump narrows
// to a point and the rest is cut away, so cards read as separate clumps.
float Hash11(float x) { return frac(sin(x * 127.1 + 11.7) * 43758.5453); }
void SHairCoords(float2 uv, out float tip, out float x, out float seed)
{
    float along = gHair.w > 0.5 ? uv.y : uv.x;
    float across = gHair.w > 0.5 ? uv.x : uv.y;
    tip = gSH2.y > 0.5 ? 1.0 - along : along;      // 0 at the tip, 1 at the root
    float u = across * max(gSH0.x, 1.0);
    seed = Hash11(floor(u));
    x = frac(u) * 2.0 - 1.0;                        // -1..1 across one clump
}
float SHairCut(float2 uv)
{
    float tip, x, seed;
    SHairCoords(uv, tip, x, seed);
    float cutLen = gSH1.x * (1.0 - gSH1.y * seed);
    if (tip >= cutLen) return 1.0;
    float k = pow(saturate(tip / max(cutLen, 1e-4)), max(gSH1.z, 0.05) * 0.5);   // 0 at the point
    return saturate(0.5 + (k - abs(x)) * 6.0);
}

float4 PSMain(VSOut i, bool front : SV_IsFrontFace) : SV_Target
{
    bool texOn = gExtra.z > 0.5;
    uint flags = texOn ? gTexFlags.x : (gTexFlags.x & 128);
    float4 tex = gMaterial.z > 0.5 ? gBaseTex.Sample(gLinear, i.uv) : float4(1, 1, 1, 1);
    if (gMaterial.z > 1.5) tex.rgb = float3(1, 1, 1);   // clay / textures off: keep only the cut-out alpha
    float alpha = gBaseColor.a * tex.a;
    if (flags & 128) alpha = gBaseColor.a * TexChan(gOpacityTex.Sample(gLinear, i.uv), 3);
    if (gTexChan.y & 1u) g_sssTint = SrgbToLinear(gScatterTex.Sample(gLinear, i.uv).rgb);
    if (gTexChan.y & 2u) g_transMul = TexChan(gTransTex.Sample(gLinear, i.uv), 4);
    if (gTexChan.y & 4u) g_sheenMul = TexChan(gSheenTex.Sample(gLinear, i.uv), 5);
    bool sHair = gSubsurface.w > 1.5;
    if (sHair && gTipCol.w > 0.5) {   // strand coordinates: red = tip (0) -> root (1), green = across a clump
        float dt, dx, ds;
        SHairCoords(i.uv, dt, dx, ds);
        return float4(dt, dx * 0.5 + 0.5, ds * 0.3, 1.0);
    }
    if (sHair) alpha = min(alpha, SHairCut(i.uv));
    float aw = max(fwidth(alpha), 1e-4);
    if (gMaterial.w > 2.5) {
        alpha = saturate(alpha);   // see-through (blended pass)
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
        float3 orm = gOrmTex.Sample(gLinear, i.uv).rgb;
        ao = orm.r; rough *= orm.g; metal *= orm.b;
    }
    if (flags & 4) rough *= TexChan(gRoughTex.Sample(gLinear, i.uv), 0);
    if (flags & 8) metal *= TexChan(gMetalTex.Sample(gLinear, i.uv), 1);
    if (flags & 16) ao *= TexChan(gAoTex.Sample(gLinear, i.uv), 2);
    ao = lerp(1.0, ao, gMaterial2.z);
    rough = clamp(rough + gExtra.x, 0.04, 1.0);
    metal = saturate(metal);
    float specAmt = gMaterial2.x;

    float3 N = normalize(i.nrm);
    float3 Tg = i.tan.xyz - N * dot(N, i.tan.xyz);
    bool hasT = dot(Tg, Tg) > 1e-10;
    Tg = hasT ? normalize(Tg) : normalize(cross(N, abs(N.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
    float3 Bt = cross(N, Tg) * (i.tan.w < 0 ? -1.0 : 1.0);
    if ((flags & 1) && hasT) {
        float3 nt = gNormalTex.Sample(gLinear, i.uv).xyz * 2.0 - 1.0;
        if (flags & 64) nt.y = -nt.y;
        if (flags & 256) nt.x = -nt.x;
        if (flags & 512) nt.z = -nt.z;
        nt.xy *= gMaterial2.y;
        N = normalize(Tg * nt.x + Bt * nt.y + N * max(nt.z, 0.05));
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
    float shadow = ShadowFactor(i.worldPos, normalize(i.nrm) * (front ? 1 : -1), i.pos.xy);
    float3 color;
    bool hair = gSubsurface.w > 0.5;
    float3 strand = gHair.w > 0.5 ? Bt : Tg;
    if (gFresnelCol.w != 0) strand = normalize(strand * cos(gFresnelCol.w) + (gHair.w > 0.5 ? Tg : Bt) * sin(gFresnelCol.w));   // anisotropy direction
    int lightCount = (int)gLightInfo.x;

    if (gShading.y < 0.5)
    {
        // ---------- Realistic (PBR) ----------
        float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);
        float specScale = lerp(specAmt, 1.0, metal);
        if (gFilm.x > 0.001) {   // iridescence: the film tints what's reflected
            float3 film = ThinFilmColor(saturate(dot(N, V)), gFilm.y, max(gFilm.z, 1.01));
            f0 = lerp(f0, film * max(max(f0.r, f0.g), max(f0.b, 0.25)) * 2.2, gFilm.x);
            specScale = lerp(specScale, max(specScale, 1.0), gFilm.x);
            albedo *= 1.0 - 0.55 * gFilm.x;
        }
        const float3 sheenCol = SrgbToLinear(gSheen.rgb) * gSheen.w * g_sheenMul;
        if (hair) {
            color  = HairLight(N, strand, V, gKeyDir.xyz,  gKeyColor.rgb  * gKeyDir.w,  albedo, rough, specAmt) * shadow;
            color += HairLight(N, strand, V, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, rough, specAmt);
            color += HairLight(N, strand, V, gRimDir.xyz,  gRimColor.rgb  * gRimDir.w,  albedo, rough, specAmt);
        } else {
            // Subsurface: shadows soften and take the scatter colour at their edges (light bleeds under)
            float sssA = gCoat.z * (1.0 - metal) * dot(g_sssTint, 0.3333);
            float3 sssC = SrgbToLinear(gSubsurface.rgb);
            float3 shadowC = shadow;
            if (sssA > 0.001) {
                float3 lift = saturate(sssA * gMaterial2.w * 2.0 * (0.4 + sssC));
                shadowC = pow(max(shadow, 1e-4), 1.0 / (1.0 + 3.0 * lift)) + (1.0 - shadow) * lift * 0.12;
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
            color += ScatterWrap(N, L, rad, albedo, SrgbToLinear(gSubsurface.rgb), gCoat.z * (1.0 - metal), gMaterial2.w);
            color += Translucency(N, V, L, rad, albedo, gTrans2.x * 0.5);   // hair too: back-lit strands glow
            if (gSheen.w > 0.001) {
                float nl = saturate(dot(N, L)), nv = max(dot(N, V), 1e-4);
                color += sheenCol * SheenD(saturate(dot(N, normalize(L + V))), gFilm.w) * SheenV(nv, nl) * nl * rad * PI;
            }
        }
        if (gSheen.w > 0.001) {   // fuzz from the key / fill / rim lights (hair too)
            float nv = max(dot(N, V), 1e-4);
            float4 dirs[3] = { gKeyDir, gFillDir, gRimDir };
            float3 cols[3] = { gKeyColor.rgb, gFillColor.rgb, gRimColor.rgb };
            [unroll] for (int k = 0; k < 3; k++) {
                float nl = saturate(dot(N, dirs[k].xyz));
                color += sheenCol * SheenD(saturate(dot(N, normalize(dirs[k].xyz + V))), gFilm.w) * SheenV(nv, nl) * nl * cols[k] * dirs[k].w * PI * (k == 0 ? shadow : 1.0);
            }
        }

        float sss = gCoat.z * (1.0 - metal);
        float3 sssTintCol = SrgbToLinear(gSubsurface.rgb) * g_sssTint;
        if (sss > 0.001) {
            float w = gMaterial2.w;
            float3 sssCol = SrgbToLinear(gSubsurface.rgb);
            float shadowSoft = lerp(0.35, 1.0, shadow);
            color += ScatterWrap(N, gKeyDir.xyz, gKeyColor.rgb * gKeyDir.w * shadowSoft, albedo, sssCol, sss, w);
            color += ScatterWrap(N, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, sssCol, sss, w);
            color += ScatterWrap(N, gRimDir.xyz, gRimColor.rgb * gRimDir.w, albedo, sssCol, sss, w);
            color = lerp(color, color * lerp(float3(1, 1, 1), sssTintCol * 1.4, 0.25), sss * saturate(dot(g_sssTint, 0.3333)));
        }
        if (gTrans.w > 0.001) {   // light through thin parts (and hair): key uses the real thickness
            color += Translucency(N, V, gKeyDir.xyz, gKeyColor.rgb * gKeyDir.w, albedo, KeyThickness(i.worldPos));
            color += Translucency(N, V, gFillDir.xyz, gFillColor.rgb * gFillDir.w, albedo, gTrans2.x * 0.5);
            color += Translucency(N, V, gRimDir.xyz, gRimColor.rgb * gRimDir.w, albedo, gTrans2.x * 0.5);
        }

        float NdotV = saturate(dot(N, V));
        float3 irradiance = Irradiance(N);
        float3 specColor = EnvBRDFApprox(f0, rough, NdotV);
        float3 kd = (1.0 - specColor) * (1.0 - metal);
        float3 R = reflect(-V, N);
        float occl = lerp(0.6, 1.0, shadow);
        color += kd * albedo * irradiance * ao;
        if (gBounce.w > 0.001) {
            // Bounce light from the floor: the lights hitting the ground (minus the model's own shadow on
            // the floor below) light the undersides - chin, arms, the inside of the legs. Moves with the lights.
            float hgt = max(i.worldPos.y - gGround.x, 0.0);
            float facing = saturate(0.5 - 0.5 * N.y);   // how much of the floor this side sees
            float lit = FloorLit(float3(i.worldPos.x, gGround.x, i.worldPos.z), hgt * 0.8 + 0.05);
            float3 E = gKeyColor.rgb * gKeyDir.w * saturate(gKeyDir.y) * lit + gFillColor.rgb * gFillDir.w * saturate(gFillDir.y) + gRimColor.rgb * gRimDir.w * saturate(gRimDir.y);
            color += kd * albedo * gBounce.rgb * E * facing * ao * gBounce.w;
        }
        float envSpec = hair ? 0.4 : 1.0;
        color += specColor * StudioEnv(R, rough) * (gEnv.x > 0.5 ? 1.0 : gSkyColor.w) * gShading.z * occl * specScale * ao * envSpec;
        if (gSheen.w > 0.001 && !hair)   // fuzz catching the sky at grazing angles
            color += sheenCol * pow(1.0 - NdotV, 4.0) * irradiance * ao * 0.8;

        float coat = gCoat.x;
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
        float keySoft = max(soft, gToon3.x);           // a bigger key light = a softer terminator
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
            float core = smoothstep(t - keySoft, t + keySoft, ndl);      // 0 deep in the core, 1 near the light
            float3 s2 = lerp(deep, shade, core);
            if (gToon4.x > 0.5) s2 = lerp(deep, s2, saturate(cast + (1.0 - form)));   // cast shadows: deep tone
            shade = s2;
        }
        shade = lerp(shade, shade * normalize(gKeyColor.rgb + 1e-3) * 1.7, gToon4.y);   // light colour bleeding into the shade
        color = lerp(shade, lit, light);
        float fillSoft = max(soft, gToon3.y);
        float fillBand = smoothstep(-fillSoft, fillSoft, dot(N, gFillDir.xyz));
        color += albedo * gFillColor.rgb * gFillDir.w * fillBand * 0.35;
        [loop] for (int tl = 0; tl < (int)gLightInfo.x; tl++) {
            float3 rad;
            float3 L = ExtraLightDir(tl, i.worldPos, rad);
            float ls = max(soft, gLightPar[tl].y * 0.5);   // each light's size sets how soft its edge is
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

    if (gShineCol.w > 0) {   // Fresnel edge glow
        float fr = pow(1.0 - saturate(dot(N, V)), max(gRootCol.w, 0.5));
        color += SrgbToLinear(gFresnelCol.rgb) * gShineCol.w * fr;
    }
    if (gEmissive.w > 0) {
        float3 e = SrgbToLinear(gEmissive.rgb);
        if (flags & 32) e *= gEmissiveTex.Sample(gLinear, i.uv).rgb;
        color += e * gEmissive.w;
    }

    color *= gShading.x;
    if (gShading.w > 0.5) color = ACES(color); else color = saturate(color);
    float3 outC = pow(color, 1.0 / 2.2);
    if (gGlass.x > 0.001) {
        // Glass: what's behind, bent by the surface (more for a higher IOR), split by colour (dispersion),
        // blurred when rough, tinted; reflections take over at grazing angles (Fresnel)
        uint bw, bh; gBehind.GetDimensions(bw, bh);
        float2 suv = i.pos.xy / float2(bw, bh);
        float3 cn = mul(gViewProj, float4(N, 0)).xyz;
        float2 bend = float2(cn.x, -cn.y) * (gGlass.y - 1.0) * 0.12;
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
        float f0 = pow((gGlass.y - 1.0) / (gGlass.y + 1.0), 2.0);
        float F = f0 + (1.0 - f0) * pow(1.0 - saturate(abs(dot(N, V))), 5.0);
        outC = lerp(outC, b, gGlass.x * (1.0 - F));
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
        if (gTexFlags.x & 128) a *= TexChan(gOpacityTex.Sample(gLinear, i.uv), 3);
        else if (gMaterial.z > 0.5) a *= gBaseTex.Sample(gLinear, i.uv).a;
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
        if (gOutlineX.w > 0) width *= lerp(1.0, 1.0 / (1.0 + dist * 0.25), gOutlineX.w);   // thinner far away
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
    return c * (1.0 - dot(d, d) * gBgTop.w * 1.5);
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
        return c * (1.0 - dot(d, d) * gBgTop.w * 1.5);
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
    float shadow = (gCameraPos.y >= gGround.x) ? ShadowFactor(h.wp, float3(0, 1, 0), svpos.xy) : 1.0;   // no shadow seen from underneath
    float pool = exp(-(r * r) / (gFloorCenter.w * gFloorCenter.w));
    // Lit by the same lights as the model: key (with its shadow), fill, rim, added lights, sky / HDRI.
    float3 albedo = SrgbToLinear(gFloorColor.rgb * (0.93 + 0.07 * checker));
    albedo = lerp(albedo, albedo * 1.6 + 0.01, major * gFloorColor.w);
    albedo = lerp(albedo, albedo * 1.2, minor * gFloorColor.w * 0.6);
    const float3 N = float3(0, 1, 0);
    float keyVis = lerp(1.0 - gGround.y, 1.0, shadow);   // "Shadow strength" lightens it
    float3 lit = albedo * Irradiance(N);
    lit += albedo * saturate(gKeyDir.y) * gKeyColor.rgb * gKeyDir.w * keyVis;
    lit += albedo * saturate(gFillDir.y) * gFillColor.rgb * gFillDir.w;
    lit += albedo * saturate(gRimDir.y) * gRimColor.rgb * gRimDir.w;
    [loop] for (int li = 0; li < (int)gLightInfo.x; li++) {
        float3 rad;
        float3 L = ExtraLightDir(li, h.wp, rad);
        lit += albedo * saturate(L.y) * rad;
    }
    lit *= lerp(1.0 - gExtra.w, 1.0 + gExtra.w * 0.35, pool);   // optional spotlight pool around the model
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
    if (abs(dir.y) > 0.5) return false;            // looking down / up: the floor grid works
    bool alongX = abs(dir.x) > abs(dir.z);          // side view: the grid lies in Z-Y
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
    o.depth = 0.999999;   // behind everything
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
    float reach = max(gRtInfo.w, 1.0) * s;            // how far the grid reaches (Visuals > Grid)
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
    if (gBgBottom.w > 0.5) {   // material ball backdrop: a soft dark studio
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
float4 PSFlare(BgOut i) : SV_Target
{
    float3 col = gPostTex.SampleLevel(gClamp, i.uv, 0).rgb;
    float2 uv = 1.0 - i.uv;                 // flipped through the centre
    float2 ghostVec = (0.5 - uv) * 0.38;
    float3 flare = 0;
    const float3 tints[5] = { float3(1.0, 0.75, 0.45), float3(0.5, 0.8, 1.0), float3(0.9, 0.5, 1.0), float3(0.6, 1.0, 0.7), float3(1.0, 0.6, 0.6) };
    [unroll] for (int g = 0; g < 5; g++) {
        float2 suv = frac(uv + ghostVec * g);
        float fall = pow(1.0 - saturate(length(0.5 - suv) / 0.7071), 6.0);
        flare += FlareBright(suv) * tints[g] * fall;
    }
    float2 hv = normalize(0.5 - uv + 1e-5) * 0.42;
    float halo = pow(1.0 - saturate(length(0.5 - frac(uv + hv)) / 0.7071), 6.0);
    flare += FlareBright(frac(uv + hv)) * halo * float3(0.8, 0.85, 1.0) * 0.8;
    float3 streak = 0;
    [unroll] for (int s = -8; s <= 8; s++) {
        float2 o = float2(s * 0.018, 0.0);
        streak += FlareBright(i.uv + o) * (1.0 - abs(s) / 9.0);
    }
    flare += streak * float3(0.55, 0.7, 1.0) * 0.12;
    return float4(col + flare * gFlare.x * 0.6, 1.0);
}

float4 PSChroma(BgOut i) : SV_Target
{
    float2 d = i.uv - 0.5;
    float2 o = d * dot(d, d) * gLightInfo.w * 0.12;
    float r = gPostTex.SampleLevel(gClamp, i.uv - o, 0).r;
    float g = gPostTex.SampleLevel(gClamp, i.uv - o * 0.5, 0).g;
    float b = gPostTex.SampleLevel(gClamp, i.uv, 0).b;
    return float4(r, g, b, 1.0);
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
    if (mode == 1) {   // painterly
        c = FKuwahara(uv, px * max(size / 3.0, 1.0), 3);
        c = lerp(c, c * (0.92 + 0.16 * FHash(floor(uv * float2(w, h) / (size * 1.5)))), 0.5);   // dabs of slightly different paint
    } else if (mode == 2 || mode == 5) {   // halftone / comic dots (Ben-Day)
        float2 p = uv * float2(w, h);
        float a = 0.785398;   // 45 degrees, like print
        float2 rp = float2(p.x * cos(a) - p.y * sin(a), p.x * sin(a) + p.y * cos(a)) / size;
        float2 cell = frac(rp) - 0.5;
        float l = FLum(src);
        float radius = sqrt(saturate(1.0 - l)) * 0.62;
        float dotMask = 1.0 - smoothstep(radius - 0.08, radius + 0.08, length(cell));
        if (mode == 2) c = lerp(src * 1.15, src * 0.25, dotMask * smoothstep(0.85, 0.35, l));
        else {
            float3 flat = floor(src * 4.0 + 0.5) / 4.0;
            c = lerp(flat * 1.1, flat * 0.35, dotMask * smoothstep(0.75, 0.25, l));
            c *= 1.0 - saturate((FEdge(uv, px) - 0.15) * 4.0);   // ink lines
        }
    } else if (mode == 3) {   // posterize
        float lv = max(gFilter.w, 2.0);
        c = floor(src * lv + 0.5) / lv;
    } else if (mode == 4) {   // ink & paper: tones of one ink on paper, inked edges, grain
        float lv = max(gFilter.w, 2.0);
        float l = floor(FLum(src) * lv + 0.5) / lv;
        float3 paper = lerp(float3(0.92, 0.94, 0.97), gFilterTint.rgb * 2.2, 0.15);
        c = lerp(gFilterTint.rgb * 0.25, paper, l);
        c = lerp(c, src * l * 1.2 + gFilterTint.rgb * 0.1, gFilter2.w * 0.5);
        c *= 1.0 - saturate((FEdge(uv, px) - 0.12) * 5.0) * 0.9;
    }
    if (gFilter2.x > 0) {   // bloom: bright parts glow (a cheap ring of taps)
        float3 glow = 0;
        [unroll] for (int k = 0; k < 12; k++) {
            float ang = k * 0.5235988;
            [unroll] for (int ring = 1; ring <= 3; ring++) {
                float3 t = FTap(uv + float2(cos(ang), sin(ang)) * px * ring * 7.0);
                glow += max(t - gFilter2.y * 0.8, 0.0) / ring;
            }
        }
        c += glow / 12.0 * gFilter2.x;
    }
    if (gFilter2.z > 0) {   // paper grain
        float g = FHash(uv * float2(w, h)) - 0.5;
        c *= 1.0 + g * gFilter2.z * 0.35;
    }
    c = lerp(src, c, saturate(gFilter.y));
    return float4(saturate(c), 1.0);
}

// Ray-traced image -> screen: average of the samples so far, exposure, tonemap, gamma.
float4 PSComposite(BgOut i) : SV_Target
{
    // bilinear read of the (possibly smaller) accumulation buffer
    float2 size = max(gRtInfo.xy, 1.0);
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

// ============================================================================
// Ray tracing: progressive path tracer (compute shader, cs_5_0)
// ============================================================================
// The CPU skins the meshes, builds a BVH (bounding volume hierarchy) and uploads it. Every
// dispatch traces one more sample per pixel and adds it to an accumulation texture, so the
// image cleans up over time. Lights are sampled directly (soft shadows come from the size of
// each light), and rays bounce off surfaces for real reflections and bounce light.
static const char* kPathTraceSource = R"HLSL(
cbuffer RtCB : register(b0)
{
    row_major float4x4 gInvViewProj;
    float4 gCamPos;        // xyz, w frame seed
    float4 gRt;            // x sample index, y bounces, z width, w height
    float4 gKeyDir;        // xyz to light, w intensity
    float4 gKeyCol;        // rgb, w tan(angular radius)
    float4 gFillDir;
    float4 gFillCol;
    float4 gRimDir;
    float4 gRimCol;
    float4 gSky;           // rgb, w ambient
    float4 gGroundCol;
    float4 gBgTop;         // w vignette
    float4 gBgBottom;
    float4 gFloor;         // x height, y style (1 floor, 0 shadow catcher), z tile, w lines
    float4 gFloorColor;    // rgb, w shadow-catcher opacity
    float4 gFloorFog;      // x fog start, y fog end, z atmosphere, w pool
    float4 gFloorCenter;
    float4 gOpts;          // x reflections, y highlight softness, z textures on, w light count
    float4 gClay;          // rgb, w roughness (w < 0: clay off)
    float4 gEnv;           // x HDRI on, y intensity, z rotation, w HDRI background
    float4 gEnv2;          // x background blur, y shadow catcher on, z exposure, w ACES on
    float4 gLightPos[8];
    float4 gLightDir[8];
    float4 gLightCol[8];
    float4 gLightPar[8];
};

struct Node { float3 bmin; uint left; float3 bmax; uint count; };
struct Tri  { float3 v0; uint mat; float3 e1; uint pad0; float3 e2; float pad1; };
struct Attr { float3 n0; float3 n1; float3 n2; float2 uv0; float2 uv1; float2 uv2; float4 tan; float pad; };
struct Mat
{
    float4 base;      // linear rgb, alpha
    float4 params;    // rough, metal, specular, normal strength
    float4 emissive;  // linear rgb * strength, w coat
    float4 sss;       // linear rgb, w amount
    int4 texA;        // base, normal, orm, rough  (slices, -1 none)
    int4 texB;        // metal, ao, emissive, opacity
    float4 extra;     // alpha threshold, shading (1 hair), ao strength, coat roughness
    uint4 flags;      // x: 1 cut-out, 2 flip normal Y, 4 strands along V, 8 double sided
    float4 hair;      // shift1, shift2, secondary
    float4 sh0;       // stylized hair: clumps, groove, shine, sharpness
    float4 sh1;       // cut, variation, pointy, gradient pos
    float4 sh2;       // gradient soft, flip, colour variation, gradient on
    float4 shineCol;  // linear rgb, w fresnel
    float4 rootCol;   // linear rgb, w fresnel power
    float4 tipCol;    // linear rgb
    float4 fresCol;   // linear rgb
    float4 sheen;     // linear rgb * amount, w sheen roughness
    float4 film;      // x thin film amount, y thickness (nm), z film IOR
    float4 trans;     // linear rgb translucency colour, w amount
    float4 trans2;    // x translucency depth (m)
    float4 glass;     // x transmission, y IOR, z dispersion
    float4 glassCol;  // linear tint
};

StructuredBuffer<Node> gNodes : register(t0);
StructuredBuffer<Tri>  gTris  : register(t1);
StructuredBuffer<Attr> gAttr  : register(t2);
StructuredBuffer<Mat>  gMats  : register(t3);
Texture2DArray gBaseArr : register(t4);   // sRGB colour maps
Texture2DArray gDataArr : register(t5);   // linear maps (normal, ORM, roughness...)
Texture2D gEnvTex : register(t6);
RWStructuredBuffer<float4> gAccum : register(u0);   // (typed float4 UAV reads are optional on DX11)
SamplerState gLinear : register(s0);

static const float PI = 3.14159265;

// ---- random numbers (PCG)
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

// ---- textures
float4 SampleBase(int slice, float2 uv, float lod) { return gBaseArr.SampleLevel(gLinear, float3(uv, slice), lod); }
float4 SampleData(int slice, float2 uv, float lod) { return gDataArr.SampleLevel(gLinear, float3(uv, slice), lod); }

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
    if (m.texB.w >= 0) a *= SampleData(m.texB.w, uv, 1).r;
    else if (m.texA.x >= 0) a *= SampleBase(m.texA.x, uv, 1).a;
    return a;
}

// ---- traversal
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
                if (m.tipCol.w < 0.999 && Rand(rng) > m.tipCol.w) continue;   // see-through (Opacity): light passes this often
                if (anyHit && (m.flags.x & 64)) continue;   // the studio backdrop doesn't block lights (rim lights stand inside the set)
                if (anyHit && m.glass.x > 0.001 && Rand(rng) < m.glass.x * 0.85) continue;   // glass lets most light through (tinted shadows are approximate)
                if (m.flags.x & 1)
                {
                    Attr at = gAttr[ti];
                    float2 uv = at.uv0 * (1 - u - v) + at.uv1 * u + at.uv2 * v;
                    float a = AlphaAt(m, uv);
                    if (m.extra.y > 0.5 && m.extra.y < 1.5) { if (a < Rand(rng)) continue; }     // hair: stochastic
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

// ---- environment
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
    return SrgbToLinear(c * (1.0 - dot(d, d) * gBgTop.w * 1.5));
}
// What the camera sees with nothing in front (in linear light, before exposure)
float3 BackgroundRadiance(float2 uv, float3 d)
{
    if (gEnv.x > 0.5 && gEnv.w > 0.5) {
        float2 c = uv - 0.5;
        return EnvHdri(d, gEnv2.x) * (1.0 - dot(c, c) * gBgTop.w * 1.5);
    }
    // The gradient is a display colour: undo the tonemap and exposure so it shows exactly as picked
    float3 g = min(BackgroundGradient(uv), 0.985);
    if (gEnv2.w > 0.5) {   // inverse of the ACES fit used for display
        float3 A = 2.43 * g - 2.51, B = 0.59 * g - 0.03, C = 0.14 * g;
        g = (-B - sqrt(max(B * B - 4.0 * A * C, 0.0))) / (2.0 * A);
    }
    return max(g, 0.0) / max(gEnv2.z, 1e-4);
}

// ---- shading
float D_GGX(float NdotH, float a) { float a2 = a * a; float d = NdotH * NdotH * (a2 - 1.0) + 1.0; return a2 / (PI * d * d + 1e-7); }
float G1(float NdotX, float k) { return NdotX / (NdotX * (1.0 - k) + k); }
float3 F_Schlick(float3 f0, float c) { return f0 + (1.0 - f0) * pow(1.0 - c, 5.0); }

struct Surface
{
    float3 P; float3 N; float3 Ng; float3 T; float3 albedo; float rough; float metal; float spec;
    float3 emissive; float coat; float coatRough; float3 sssCol; float sss; bool hair; float4 hairP;
    bool sHair; float4 sh0; float3 shine; float3 fres; float fresAmt; float fresPow;
    float3 sheen; float sheenRough; float3 film;   // film: amount, thickness, IOR
    float3 transCol; float trans; float transDepth;
    float glass; float ior; float disp; float3 glassCol;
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
        float r = 0.5 - 0.5 * cos(6.2831853 * opd / l);   // (half-wave shift at the top surface)
        float t1 = (l - 442.0) * (l < 442.0 ? 0.0624 : 0.0374), t2 = (l - 599.8) * (l < 599.8 ? 0.0264 : 0.0323), t3 = (l - 501.1) * (l < 501.1 ? 0.0490 : 0.0382);
        float t4 = (l - 568.8) * (l < 568.8 ? 0.0213 : 0.0247), t5 = (l - 530.9) * (l < 530.9 ? 0.0613 : 0.0322);
        float t6 = (l - 437.0) * (l < 437.0 ? 0.0845 : 0.0278), t7 = (l - 459.0) * (l < 459.0 ? 0.0385 : 0.0725);
        float3 cmf = float3(0.362 * exp(-0.5 * t1 * t1) + 1.056 * exp(-0.5 * t2 * t2) - 0.065 * exp(-0.5 * t3 * t3),
                            0.821 * exp(-0.5 * t4 * t4) + 0.286 * exp(-0.5 * t5 * t5),
                            1.217 * exp(-0.5 * t6 * t6) + 0.681 * exp(-0.5 * t7 * t7));
        xyz += r * cmf; wsum += cmf;
    }
    xyz /= wsum;   // a perfect mirror (r = 1) gives white
    float3 rgb = float3(dot(xyz, float3(3.2406, -1.5372, -0.4986)), dot(xyz, float3(-0.9689, 1.8758, 0.0415)), dot(xyz, float3(0.0557, -0.2040, 1.0570)));
    rgb /= float3(1.2048, 0.9483, 0.9086);   // (white XYZ 1,1,1 -> RGB 1,1,1)
    float lum = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    rgb = lerp(lum.xxx, rgb, 1.7);           // a little extra colour, like the photos people expect
    return saturate(rgb * 1.5);
}
// Base reflectance, tinted by a thin film when the material has one
float3 SurfF0(Surface s, float cosA)
{
    float3 f0 = lerp(0.04, s.albedo, s.metal);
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
        return s.albedo * diff + sp;   // already includes the cosine, like the real-time shader
    }
    float3 col = 0;
    if (s.sss > 0.001)
    {
        float w = 0.5;
        float wrap = saturate((NdotL + w) / (1.0 + w)) - saturate(NdotL);
        col += s.sss * wrap * s.sssCol * s.albedo * 1.6;
    }
    if (NdotL <= 0) return col;
    float NdotV = max(dot(s.N, V), 1e-4);
    float3 H = normalize(V + L);
    float NdotH = saturate(dot(s.N, H));
    float VdotH = saturate(dot(V, H));
    float3 f0 = SurfF0(s, NdotV);
    float a = s.rough * s.rough;
    float k = (s.rough + 1) * (s.rough + 1) / 8.0;
    float3 F = F_Schlick(f0, VdotH);
    float specScale = lerp(s.spec, 1.0, s.metal);
    float3 sp = D_GGX(NdotH, a) * G1(NdotV, k) * G1(NdotL, k) * F / (4.0 * NdotV * NdotL + 1e-4) * specScale;
    float3 kd = (1.0 - F) * (1.0 - s.metal);
    col += (kd * s.albedo / PI + sp) * NdotL * PI;
    if (s.sheenRough >= 0 && dot(s.sheen, 1) > 0.001)   // fuzz (Charlie sheen)
    {
        float sa = max(s.sheenRough * s.sheenRough, 0.02), inv = 1.0 / sa;
        float sin2 = max(1.0 - NdotH * NdotH, 0.0078125);
        float D = (2.0 + inv) * pow(sin2, inv * 0.5) / (2.0 * PI);
        float Vis = 1.0 / (4.0 * (NdotL + NdotV - NdotL * NdotV) + 1e-4);
        col += s.sheen * D * Vis * NdotL * PI;
    }
    if (s.coat > 0.001)
    {
        float ca = s.coatRough * s.coatRough;
        float ck = (s.coatRough + 1) * (s.coatRough + 1) / 8.0;
        float Fc = F_Schlick(0.04, VdotH).x * s.coat;
        float cs = D_GGX(NdotH, ca) * G1(NdotV, ck) * G1(NdotL, ck) * Fc / (4.0 * NdotV * NdotL + 1e-4);
        col = col * (1.0 - Fc) + cs * NdotL * PI;
    }
    return col;
}

Surface GetSurface(Hit h, float3 d, float lod)
{
    Surface s;
    Tri tr = gTris[h.tri];
    Attr at = gAttr[h.tri];
    Mat m = gMats[tr.mat];
    float w = 1 - h.u - h.v;
    float2 uv = at.uv0 * w + at.uv1 * h.u + at.uv2 * h.v;
    float3 Ng = normalize(cross(tr.e1, tr.e2));
    float3 N = normalize(at.n0 * w + at.n1 * h.u + at.n2 * h.v);
    bool back = dot(Ng, d) > 0;
    if (back) { Ng = -Ng; N = -N; }
    if (dot(N, Ng) < 0) N = Ng;
    bool tex = gOpts.z > 0.5;
    s.P = tr.v0 + tr.e1 * h.u + tr.e2 * h.v;
    s.albedo = m.base.rgb;
    if (tex && m.texA.x >= 0) s.albedo *= SampleBase(m.texA.x, uv, lod).rgb;
    s.rough = m.params.x; s.metal = m.params.y; s.spec = m.params.z;
    float ao = 1;
    if (tex) {
        if (m.texA.z >= 0) { float3 orm = SampleData(m.texA.z, uv, lod).rgb; ao = orm.r; s.rough *= orm.g; s.metal *= orm.b; }
        if (m.texA.w >= 0) s.rough *= SampleData(m.texA.w, uv, lod).r;
        if (m.texB.x >= 0) s.metal *= SampleData(m.texB.x, uv, lod).r;
        if (m.texB.y >= 0) ao *= SampleData(m.texB.y, uv, lod).r;
    }
    s.albedo *= lerp(1.0, ao, m.extra.z * 0.5);   // light-touch AO: real occlusion comes from the rays
    if (gClay.w >= 0) { s.albedo = gClay.rgb; s.rough = gClay.w; s.metal = 0; s.spec = 0.6; }
    s.rough = clamp(s.rough + gOpts.y, 0.04, 1.0);
    s.metal = saturate(s.metal);
    float3 T = at.tan.xyz - N * dot(N, at.tan.xyz);
    T = dot(T, T) > 1e-10 ? normalize(T) : normalize(cross(N, abs(N.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
    float3 B = cross(N, T) * (at.tan.w < 0 ? -1.0 : 1.0);
    if (tex && m.texA.y >= 0)
    {
        float3 nt = SampleData(m.texA.y, uv, lod).xyz * 2.0 - 1.0;
        if (m.flags.x & 2) nt.y = -nt.y;
        if (m.flags.x & 16) nt.x = -nt.x;
        if (m.flags.x & 32) nt.z = -nt.z;
        nt.xy *= m.params.w;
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
            float3 tc = tex && m.texA.x >= 0 ? SampleBase(m.texA.x, uv, lod).rgb : float3(1, 1, 1);
            s.albedo = lerp(m.tipCol.rgb, m.rootCol.rgb, g) * tc;
        }
        s.albedo *= 1.0 + (seed - 0.5) * 2.0 * m.sh2.z;
    }
    s.N = N; s.Ng = Ng;
    s.hair = m.extra.y > 0.5 && gClay.w < 0;
    s.T = (m.flags.x & 4) ? B : T;
    if (m.fresCol.w != 0) s.T = normalize(s.T * cos(m.fresCol.w) + ((m.flags.x & 4) ? T : B) * sin(m.fresCol.w));   // anisotropy direction
    s.hairP = m.hair;
    s.emissive = m.emissive.rgb;
    if (tex && m.texB.z >= 0) s.emissive *= SampleBase(m.texB.z, uv, lod).rgb;
    if (gClay.w >= 0) s.emissive = 0;
    s.coat = gClay.w >= 0 ? 0 : m.emissive.w;
    s.coatRough = clamp(m.extra.w, 0.02, 1.0);
    s.sssCol = m.sss.rgb; s.sss = gClay.w >= 0 ? 0 : m.sss.w * (1 - s.metal);
    s.sheen = gClay.w >= 0 ? 0 : m.sheen.rgb; s.sheenRough = m.sheen.w;
    s.film = gClay.w >= 0 ? 0 : m.film.xyz;
    if (s.film.x > 0.001 && s.metal < 0.5) s.albedo *= 1.0 - 0.55 * s.film.x;   // (as in real time: the film's colours read over a darker base)
    s.transCol = m.trans.rgb; s.trans = gClay.w >= 0 ? 0 : m.trans.w; s.transDepth = max(m.trans2.x, 1e-3);
    s.glass = gClay.w >= 0 ? 0 : m.glass.x; s.ior = max(m.glass.y, 1.0); s.disp = m.glass.z; s.glassCol = m.glassCol.rgb;
    return s;
}

// Floor (rendered): matte, with the same tile lines as the real-time floor.
Surface FloorSurface(float3 P)
{
    Surface s;
    s.P = P; s.N = float3(0, 1, 0); s.Ng = s.N; s.T = float3(1, 0, 0);
    float2 uv = P.xz / max(gFloor.z, 1e-3);
    float2 g = abs(frac(uv - 0.5) - 0.5);
    float tileLine = 1.0 - smoothstep(0.0, 0.015, min(g.x, g.y));
    float2 cell = floor(uv);
    float checker = abs(fmod(cell.x + cell.y, 2.0));
    float r = length(P.xz - gFloorCenter.xz);
    float pool = exp(-(r * r) / max(gFloorFog.x * gFloorFog.x, 1e-4));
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
float3 DirectLighting(Surface s, float3 V, inout uint rng)
{
    float3 L0 = 0;
    float3 o = s.P + s.Ng * 1e-3;
    Hit h;
    int n = 3 + (int)gOpts.w;
    [loop] for (int k = 0; k < n; k++)
    {
        float3 L;
        float3 rad;
        float dist = 1e30;
        if (k < 3)
        {
            float4 dir = k == 0 ? gKeyDir : (k == 1 ? gFillDir : gRimDir);
            float4 col = k == 0 ? gKeyCol : (k == 1 ? gFillCol : gRimCol);
            if (dir.w <= 0) continue;
            L = ConeSample(dir.xyz, col.w, Rand(rng), Rand(rng));
            rad = col.rgb * dir.w;
        }
        else
        {
            int e = k - 3;
            float type = gLightPos[e].w;
            rad = gLightCol[e].rgb;
            if (type < 0.5) {
                L = ConeSample(-gLightDir[e].xyz, gLightPar[e].y, Rand(rng), Rand(rng));
            } else {
                float r = gLightPar[e].y;
                float3 jitter = (float3(Rand(rng), Rand(rng), Rand(rng)) * 2 - 1) * r;
                float3 dv = gLightPos[e].xyz + jitter - s.P;
                float d2 = max(dot(dv, dv), 1e-6);
                dist = sqrt(d2);
                L = dv / dist;
                float win = saturate(1.0 - pow(dist / max(gLightCol[e].w, 1e-3), 4.0));
                rad *= win * win / (d2 + r * r);
                if (type < 1.5) rad *= smoothstep(gLightDir[e].w, gLightPar[e].x, dot(-L, gLightDir[e].xyz));
                else if (type > 2.5) rad *= saturate(dot(-L, gLightDir[e].xyz));   // area panel: front only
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
        float3 f = EvalBsdf(s, V, L);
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
    uint rng = (id.x * 1973u + id.y * 9277u + (uint)gCamPos.w * 26699u) | 1u;
    Pcg(rng);

    float2 px = float2(id.xy) + float2(Rand(rng), Rand(rng));
    float2 uv = px / float2(W, Hh);
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float4 a = mul(gInvViewProj, float4(ndc, 0, 1));
    float4 b = mul(gInvViewProj, float4(ndc, 1, 1));
    float3 ro = a.xyz / a.w;
    float3 rd = normalize(b.xyz / b.w - ro);

    float3 L = 0, thr = 1;
    float3 bg = BackgroundRadiance(uv, rd);
    float haze = 0;
    int chan = -1;          // dispersion: the colour this path carries once it splits (0 red, 1 green, 2 blue)
    bool viaGlass = true;   // only glass so far: what's behind is the backdrop
    int glassSteps = 0;
    int bounces = (int)gRt.y;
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
                float dist = length(fp.xz - gFloorCenter.xz);   // from the model, like the real-time floor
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
                break;
            }
            L += thr * ((bounce == 0 || viaGlass) ? bg : Sky(rd));
            break;
        }
        else s = GetSurface(h, rd, bounce == 0 ? 0.0 : 2.5);

        // Glass: reflect or refract (Fresnel), rough glass blurs; dispersion bends each colour differently
        if (!hitFloor && s.glass > 0.001 && Rand(rng) < s.glass)
        {
            const bool entering = dot(rd, s.Ng) < 0;
            float3 n = entering ? s.N : -s.N;
            float3 ng = entering ? s.Ng : -s.Ng;
            float ior = s.ior;
            if (s.disp > 0.001) {
                if (chan < 0) { chan = min(2, (int)(Rand(rng) * 3.0)); thr *= (chan == 0 ? float3(3, 0, 0) : chan == 1 ? float3(0, 3, 0) : float3(0, 0, 3)); }
                ior += (chan - 1) * s.disp * 0.06;   // red bends least, blue most
            }
            float eta = entering ? 1.0 / ior : ior;
            float3 H = n;
            if (s.rough > 0.03) {   // rough glass: a GGX microfacet normal
                float a = s.rough * s.rough;
                float u1 = Rand(rng), u2 = Rand(rng);
                float cosT = sqrt((1 - u1) / (1 + (a * a - 1) * u1)), sinT = sqrt(max(0, 1 - cosT * cosT)), phi = 2 * PI * u2;
                float3 t, bb; Basis(n, t, bb);
                H = normalize(t * sinT * cos(phi) + bb * sinT * sin(phi) + n * cosT);
            }
            float cosI = saturate(dot(-rd, H));
            float sin2T = eta * eta * (1 - cosI * cosI);
            float F = 1.0;
            if (sin2T < 1.0) {   // exact dielectric Fresnel
                float cosT = sqrt(1 - sin2T);
                float rs = (eta * cosI - cosT) / (eta * cosI + cosT), rp = (cosI - eta * cosT) / (cosI + eta * cosT);
                F = saturate(0.5 * (rs * rs + rp * rp));
            }
            float3 nd;
            if (Rand(rng) < F) { nd = reflect(rd, H); if (dot(nd, ng) <= 0) nd = reflect(rd, ng); }
            else {
                nd = refract(rd, H, eta);
                if (dot(nd, ng) >= 0) nd = refract(rd, ng, eta);
                if (entering) thr *= s.glassCol;   // tinted by the glass it goes into
            }
            ro = s.P + ng * 1e-3 * (dot(nd, ng) > 0 ? 1 : -1);
            rd = nd;
            if (glassSteps < 8) { glassSteps++; bounce--; }   // going in and out of glass doesn't use up the bounces
            else if (bounce == bounces) { L += thr * (viaGlass ? bg : Sky(nd)); break; }
            continue;
        }
        viaGlass = false;

        float3 V = -rd;
        L += thr * s.emissive;
        if (bounce == 0 && s.fresAmt > 0) L += thr * s.fres * s.fresAmt * pow(1.0 - saturate(dot(s.N, V)), max(s.fresPow, 0.5));
        float3 direct = DirectLighting(s, V, rng);
        if (bounce > 0) { float l = Luma(direct * thr); if (l > 8.0) direct *= 8.0 / l; }   // fireflies
        L += thr * direct;
        if (bounce == bounces) break;

        // Next direction: specular or diffuse lobe
        float NdotV = max(dot(s.N, V), 1e-4);
        float3 f0 = SurfF0(s, NdotV);
        float3 Fv = F_Schlick(f0, NdotV);
        float pSpec = s.hair ? 0.3 : clamp(Luma(Fv) * lerp(s.spec, 1.0, s.metal) * 2.0 + s.metal * 0.6, 0.08, 0.92);
        float3 nd;
        if (Rand(rng) < pSpec)
        {
            float a = max(s.rough * s.rough, 0.002);
            float u1 = Rand(rng), u2 = Rand(rng);
            float cosT = sqrt((1 - u1) / (1 + (a * a - 1) * u1));
            float sinT = sqrt(max(0, 1 - cosT * cosT));
            float phi = 2 * PI * u2;
            float3 t, bb; Basis(s.N, t, bb);
            float3 H = normalize(t * sinT * cos(phi) + bb * sinT * sin(phi) + s.N * cosT);
            nd = reflect(-V, H);
            float NdotL = dot(s.N, nd);
            if (NdotL <= 0 || dot(nd, s.Ng) <= 0) break;
            float VdotH = saturate(dot(V, H)), NdotH = saturate(dot(s.N, H));
            float k = (s.rough + 1) * (s.rough + 1) / 8.0;
            float3 F = F_Schlick(f0, VdotH);
            float3 wgt = F * G1(NdotV, k) * G1(NdotL, k) * VdotH / (NdotH * NdotV + 1e-5) * lerp(s.spec, 1.0, s.metal) * gOpts.x;
            thr *= wgt / pSpec;
        }
        else
        {
            nd = CosineSample(s.N, Rand(rng), Rand(rng));
            if (dot(nd, s.Ng) <= 0) break;
            thr *= s.albedo * (1.0 - s.metal) * (1.0 - Fv * 0.5) / (1.0 - pSpec);
        }
        if (bounce >= 2)
        {
            float p = clamp(max(thr.x, max(thr.y, thr.z)), 0.05, 0.95);
            if (Rand(rng) > p) break;
            thr /= p;
        }
        ro = s.P + s.Ng * 1e-3 * (dot(nd, s.Ng) > 0 ? 1 : -1);
        rd = nd;
    }
    L = lerp(L, bg, saturate(haze));
    if (any(isnan(L)) || any(isinf(L))) L = 0;

    uint idx = id.y * W + id.x;
    float4 prev = gRt.x > 0.5 ? gAccum[idx] : float4(0, 0, 0, 0);
    gAccum[idx] = prev + float4(L, 1.0);
}
)HLSL";
