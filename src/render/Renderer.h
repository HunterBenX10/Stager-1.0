// Renderer.h - Direct3D 11 renderer: shadow pass, character pass, outlines, ground, grid.
#pragma once
#include "Math.h"
#include "Scene.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3d11.h>
#include <string>
#include <vector>

// Clay roughness slider 0..1 -> the roughness used (0.4..1): clay never looks wet, and 0.3 reads as soft matte.
inline float clayRoughActual(float slider) { return 0.4f + 0.6f * (slider < 0 ? 0 : slider > 1 ? 1 : slider); }

struct LightSettings {
    float yaw = 0, pitch = 45;  // degrees
    float intensity = 1;
    float color[3] = { 1, 1, 1 };
    float softness = 2.0f;      // size of the light in degrees: bigger = softer shadows
    bool enabled = true;        // the eye in the Outliner
    bool removed = false;       // deleted from the scene (a lighting setup / Add light brings it back)
    bool follow = false;        // turns with the model even when the others stay fixed
};

// Lights you add (Add > Light). Directional and spot / omni lights at a position.
enum LightType { LightDirectional = 0, LightSpot = 1, LightOmni = 2, LightArea = 3 };   // sun, spot, point, area (a soft panel shining one way)
struct ExtraLight {
    char name[32] = "Light";
    int type = LightOmni;
    bool enabled = true;
    bool follow = false;        // turns with the model even when the others stay fixed
    float pos[3] = { 1, 2, 1 };
    float yaw = 0, pitch = -45;     // where a spot / directional light points (degrees)
    float color[3] = { 1, 1, 1 };
    float intensity = 5.0f;         // omni / spot: brightness at 1 m. Directional: like the key light
    float range = 10.0f;            // fades out by this distance (m)
    float radius = 0.1f;            // size of the bulb: bigger = softer shadows (ray traced)
    float spotAngle = 40.0f;        // cone (degrees, full angle)
    float spotBlend = 0.3f;         // soft edge of the cone
};
static const int kMaxExtraLights = 8;

// Everything the UI can tweak. Saved and loaded as one block with the scene.
// Lens settings beyond RenderSettings (saved in their own block): Marmoset-like bloom, flare and bokeh
struct LensFX {
    float bloomSize = 0.5f;                    // 0 tight .. 1 wide (how far the glow spreads)
    float bloomColor[3] = { 1, 1, 1 };
    int flareGhosts = 5;                       // 0-8 ghosts mirrored through the centre
    float flareSpacing = 0.38f;                // ghost spacing
    float flareHalo = 0.8f;                    // the halo ring
    float flareChromatic = 0.4f;               // red / blue split of the ghosts
    int flareStreaks = 1;                      // 0 none, 1 horizontal, 2 cross, 3 / 4 / 6 a star
    float flareStreakLength = 0.5f, flareStreakAngle = 0.0f, flareStreakAmount = 0.5f;
    float flareTint[3] = { 1, 1, 1 };
    int bokehBlades = 0;                       // 0 round, else the aperture's blade count (3-12)
    float bokehRotation = 0.0f;                // degrees
    float bokehRoundness = 0.0f;               // 0 straight blades .. 1 round
    // colour correction of the final image (Marmoset's camera Color): after tone mapping
    float ccBrightness = 1.0f, ccContrast = 1.0f, ccSaturation = 1.0f, ccHue = 0.0f;   // hue in degrees
    float ccTemperature = 0.0f, ccTint = 0.0f;                                        // -1..1: cool..warm, green..magenta
    bool ccOn() const { return ccBrightness != 1.0f || ccContrast != 1.0f || ccSaturation != 1.0f || ccHue != 0.0f || ccTemperature != 0.0f || ccTint != 0.0f; }
};
inline LensFX g_lens;

struct RenderSettings {
    int mode = 0;                 // 0 = realistic, 1 = stylized
    float exposure = 1.0f;
    bool aces = true;

    LightSettings key  { 40, 45, 2.3f, { 1.00f, 0.96f, 0.90f } };
    LightSettings fill { -70, 20, 0.6f, { 0.70f, 0.80f, 1.00f } };
    LightSettings rim  { 150, 35, 2.0f, { 1.00f, 1.00f, 1.00f } };
    bool lightsFollowCamera = false;
    bool lightsFollowModel = false;  // lights turn with the character (turntable / its rotation)
    float modelYaw = 0.0f;           // set every frame: the character's turn, for lightsFollowModel
    float skyColor[3] = { 0.60f, 0.65f, 0.75f };
    float groundColor[3] = { 0.25f, 0.22f, 0.20f };
    float ambient = 0.6f;
    float reflections = 1.0f;
    float highlightSoftness = 0.0f;   // added to every material's roughness (-0.5..0.5)
    float toonSpecSoftness = 0.01f;   // edge width of the toon highlight

    bool shadows = true;
    int shadowSize = 4096;
    int shadowSoftness = 1;       // PCF radius in texels
    bool groundShadow = true;
    float groundShadowOpacity = 1.0f;
    bool grid = true;
    float gridOpacity = 1.0f;     // strength of the viewport grid lines
    float gridReach = 150.0f;     // how far the grid shows, in grid squares

    int toonBands = 2;
    float toonSoftness = 0.03f;
    float toonShadowTint[3] = { 0.55f, 0.50f, 0.65f };
    float rimWidth = 0.35f;
    float rimStrength = 0.6f;
    float specSize = 0.4f;
    bool outline = true;
    bool outlineEverywhere = false; // ink outlines in the real-time / ray traced renderers too
    float outlineWobble = 0.0f;     // hand-drawn: the line width wanders along the outline
    float outlineWobbleScale = 8.0f;// how quickly it wanders (per metre)
    float outlineDepthThin = 0.0f;  // lines get thinner further away
    float toonRimColor[3] = { 1.0f, 1.0f, 1.0f };
    float rimSoftness = 0.03f;
    // Painted-cel shadows: a second, deeper shadow tone in the core and in cast shadows
    bool toonTwoTone = false;
    float toonDeepTint[3] = { 0.30f, 0.30f, 0.55f };
    float toonDeepStart = 0.3f;     // how far into the shadow the deep tone begins
    bool toonCastDeep = true;       // cast shadows use the deep tone
    float toonColorBleed = 0.0f;    // the key light's colour tints the shadows (warm light -> warm shade)
    // Look filters (post process): painterly (Kuwahara), halftone, posterize, ink & paper, comic dots
    int filter = 0;
    float filterStrength = 1.0f;
    float filterSize = 4.0f;        // brush / dot size in pixels
    float filterLevels = 5.0f;      // posterize tones
    float bloom = 0.0f, bloomThreshold = 1.0f;
    float paperGrain = 0.0f;
    float inkTint = 0.0f;
    float filterTint[3] = { 0.25f, 0.33f, 0.62f };   // ink-wash blue
    float outlineWidth = 2.0f;    // pixels
    float outlineColor[3] = { 0.05f, 0.04f, 0.05f };

    float bgTop[3] = { 0.27f, 0.27f, 0.27f };
    float bgBottom[3] = { 0.15f, 0.15f, 0.15f };
    float vignette = 0.35f;

    int bgPreset = 0;

    bool showJoints = true;
    bool jointsXRay = true;       // draw joints through the mesh
    float jointSize = 1.0f;

    // Reel look
    int floorStyle = 0;           // 0 = invisible shadow catcher, 1 = reel grid floor
    float floorColor[3] = { 0.42f, 0.47f, 0.54f };
    float floorLines = 0.8f;      // grid line strength on the reel floor
    float floorTile = 1.0f;       // metres per tile
    float floorFog = 12.0f;       // how far the floor reaches before it fades (x model size); 40 = endless
    bool clay = false;            // override every material's colour with clay
    bool textures = true;         // show texture maps (off = plain material colours)
    float atmosphere = 0.5f;      // how quickly the far floor melts into the background
    float floorPool = 0.5f;       // how much darker the floor gets away from the character
    float clayColor[3] = { 0.4235f, 0.3843f, 0.3098f };   // warm grey-brown (#6C624F)
    float clayRoughness = 0.45f;

    int msaa = 4;
    bool backfaceCulling = true;
    bool wireXray = false;          // wireframe also shows through the meshes (hidden lines fainter)

    ExtraLight lights[kMaxExtraLights];
    int lightCount = 0;

    // Sky (HDRI): an image of a real place lights the scene
    bool hdri = false;              // an HDRI is loaded and used
    float hdriIntensity = 1.0f;
    float hdriRotation = 0.0f;      // degrees
    bool hdriBackground = false;    // show it behind the character
    float hdriBlur = 0.25f;         // background blur
    char hdriName[96] = "";

    // Ray tracing (progressive path tracing on the GPU)
    bool rayTraced = false;
    int rtBounces = 3;
    int rtMaxSamples = 512;         // viewport stops refining here
    float rtScale = 1.0f;           // viewport resolution scale (0.5 = faster)
    int rtRenderSamples = 64;       // samples per exported frame

    // Camera lens
    float chromatic = 0.0f;         // chromatic aberration: colour fringes towards the edges (0..1)
    bool dof = false;               // depth of field (real time / stylized)
    float focusDistance = 0.0f;     // metres from the camera; 0 = auto (the model)
    float fStop = 2.8f;             // lower = blurrier background (1.4 .. 22)
    float lensFlare = 0.0f;         // ghosts + streak from bright spots (0..1)
    float flareThreshold = 0.75f;   // how bright a spot must be to flare

    // Display
    int wireframe = 0;              // 0 off, 1 on top of shading, 2 wireframe only
    float wireColor[3] = { 0.85f, 0.88f, 0.95f };
    float wireOpacity = 0.8f;
    bool wireInRenders = true;
    // Motion smear: fast parts stretch back along their motion in jagged bands (2D smear frames)
    bool smear = false;
    float smearStrength = 1.0f;
    float smearThreshold = 0.005f;  // metres per frame before anything smears
    float smearJagged = 0.7f;       // 0 smooth trail, 1 very jagged bands
    float smearDensity = 12.0f;     // bands per metre
    float smearLength = 2.5f;       // how many frames of motion the trail covers
    bool skyLighting = true;
    uint8_t floorLink = 1;
    uint8_t floorMatch = 0;
    uint8_t bounce = 100;
};

// Background presets for the toolbar / B key.
void applyBackgroundPreset(RenderSettings& s, int preset);

// One posed copy of the scene to draw: the live model, or a snapshot (ZBrush Shift+S style).
struct DrawInstance {
    const std::vector<Mat4>* nodeWorld = nullptr;
    const std::vector<Mat4>* prevNodeWorld = nullptr;   // the pose one frame earlier (motion smear)
    Mat4 root = Mat4::identity();                       // extra transform for the whole copy
    std::vector<const std::vector<Vertex>*> cloth;      // per mesh: simulated vertices or null
};

// Optional extras for one render() call.
struct OverlayVertex { float pos[3]; float col[4]; };
struct RenderExtras {
    const std::vector<OverlayVertex>* overlay = nullptr;     // triangles hidden behind the meshes (rig controls)
    const std::vector<OverlayVertex>* overlayTop = nullptr;  // triangles drawn on top
    int selectedInstance = -1;    // highlight outline
    int selectedMesh = -1;        // -1 = every mesh of that instance
    const std::vector<Vec3>* lines = nullptr;  // pairs of points (collider debug)
    int rtSamples = 1;            // ray traced: samples to add in this call (0 = just show)
    bool rtReset = false;         // ray traced: start the image again
    bool rtDenoiseNow = false;    // ray traced: denoise before showing (exports wait for it)
};

struct CameraView {
    Mat4 view = Mat4::identity();
    Mat4 proj = Mat4::identity();
    Vec3 position;
    float fovY = 0.7f;            // radians
    float yawDegrees = 0;         // used when lights follow the camera
    bool ortho = false;           // orthographic (turnaround sheets)
    float orthoHeight = 2.0f;     // world units visible top to bottom
};

// An offscreen image we render into (the viewport, or an export frame).
struct RenderTarget {
    int width = 0, height = 0, samples = 1;
    ID3D11Texture2D* msaaColor = nullptr;      // only when samples > 1
    ID3D11RenderTargetView* msaaRTV = nullptr;
    ID3D11Texture2D* color = nullptr;          // resolved, shown by ImGui
    ID3D11RenderTargetView* colorRTV = nullptr;
    ID3D11ShaderResourceView* colorSRV = nullptr;
    ID3D11Texture2D* depth = nullptr;
    ID3D11DepthStencilView* depthDSV = nullptr;
    ID3D11ShaderResourceView* depthSRV = nullptr;  // the scene depth for lens effects (depth of field)
    ID3D11Texture2D* depth1 = nullptr;          // single-sample depth: ink lines over ray-traced images
    ID3D11DepthStencilView* depth1DSV = nullptr;
    ID3D11Texture2D* staging = nullptr;        // for reading pixels back
    void release();
};

class Renderer {
public:
    void invalidateRayTracing() { m_rtGeoHash = 0; m_rtSamples = 0; }
    bool init(ID3D11Device* device, ID3D11DeviceContext* context, std::string& error);
    void shutdown();

    void uploadScene(const Scene& scene);   // call after loading
    void uploadNewTextures(const Scene& scene);  // after Scene::addTextureFromFile
    void refreshTexture(const Scene& scene, int index);   // its pixels changed (texture painting)
    // UV checker preview: every (non-stage) mesh shows this texture as its colour, unlit-flat materials aside
    void setChecker(ID3D11ShaderResourceView* srv, const TextureData* cpu = nullptr) {   // cpu: the same image, for ray tracing
        if (srv != m_checker) { m_checkerData = cpu; m_rtTexKey = (size_t)-1; m_rtSamples = 0; }
        m_checker = srv;
    }
    ID3D11ShaderResourceView* createColorTexture(const TextureData& t) { return makeTexture(t); }
    ID3D11ShaderResourceView* textureSRV(int index) const { return index >= 0 && index < (int)m_textures.size() ? m_textures[index] : nullptr; }
    void uploadMesh(const Scene& scene, int meshIndex);  // after subdivision changed a mesh
    void uploadSmearMask(const Scene& scene, int meshIndex);  // after painting the smear mask (the "smear (painted)" colour set)
    void releaseScene();

    // Creates/resizes the target if needed. Returns the MSAA count actually used.
    int ensureTarget(RenderTarget& rt, int width, int height, int samples);

    void render(RenderTarget& rt, const Scene& scene, const std::vector<DrawInstance>& instances,
                const RenderSettings& s, const CameraView& cam, const Vec3& boundsMin, const Vec3& boundsMax,
                const RenderExtras& extras = RenderExtras());

    // Copies the resolved image into rgba (width*height*4). Slow-ish: for export only.
    bool readPixels(RenderTarget& rt, std::vector<uint8_t>& rgba);

    ID3D11Device* device() const { return m_device; }

    // Ray tracing state (viewport)
    int rtSampleCount() const { return m_rtSamples; }
    bool rtAvailable() const { return m_rtOk; }
    const std::string& rtError() const { return m_rtError; }
    bool rtPreparing() const;   // the ray tracer is still compiling (first launch after an update)
    void rtWaitReady();         // exports: wait for it
    void startRtCompile();
    double rtLastBuildMs = 0, rtLastSampleMs = 0;
    // Denoiser (Open Image Denoise): 0 off, 1 GPU (NVIDIA, else CPU), 2 CPU (high detail); quality 0 fast,
    // 1 balanced, 2 high; strength 0..1 (how much of the denoised image is shown over the noisy one)
    int rtDenoise = 1, rtDenoiseQuality = 2;
    bool rtFastPreview = true;   // half resolution, 2 bounces while the camera moves; full quality once it stops
    int rtTextureSize() const { return m_rtTexSize; }
    float rtDenoiseStrength = 1.0f;
    int rtDenoiseTarget = 512;           // the viewport's sample target: denoised when it gets there
    std::string rtDenoiseStatus;         // what it last did (shown in the panel)
    bool rtDenoiseShown() const { return m_rtDenValid; }
    void rtRedenoise() { m_rtDenDoneAt = -1; if (m_rtSamples < rtDenoiseTarget) m_rtDenNext = std::max(1, m_rtSamples); }   // settings changed: run it again
    int rtTriangles = 0;

    // Environment map (HDRI): equirectangular RGB floats. Pass null to clear.
    void setEnvironment(const float* rgb, int width, int height);

    // Material ball for the Materials panel.
    bool renderMaterialBall(RenderTarget& rt, const Scene& scene, int material, const RenderSettings& s);
    // Small helper for UI images (the logo). Caller releases.
    ID3D11ShaderResourceView* createTexture(const uint8_t* rgba, int width, int height);
    std::string gpuName;

private:
    struct GpuMesh { ID3D11Buffer* vb = nullptr; ID3D11Buffer* ib = nullptr; ID3D11Buffer* wib = nullptr; UINT wireCount = 0;
                     ID3D11Buffer* smear = nullptr; ID3D11ShaderResourceView* smearSRV = nullptr; UINT smearCount = 0;   // smear: painted mask (where it can smear)
                     // Height / Vector displacement: the subdivided, displaced copy (drawn instead when there's no cloth)
                     ID3D11Buffer* dvb = nullptr; ID3D11Buffer* dib = nullptr;
                     std::vector<Vertex> dverts; std::vector<uint32_t> dindices;
                     std::vector<uint32_t> partStart, partCount;
                     uint64_t dispKey = 0; double dispTime = 0; };
    void createWireBuffer(const Mesh& mesh, GpuMesh& g);
    void releaseDisplaced(GpuMesh& g);
    void rebuildDisplaced(const Scene& scene, int mi, GpuMesh& g, uint64_t key);
public:
    // Rebuilds the displaced meshes whose materials changed (call once a frame before drawing)
    void updateDisplacement(const Scene& scene);
    size_t displacedTriangles(int mi) const { return mi >= 0 && mi < (int)m_meshes.size() ? m_meshes[mi].dindices.size() / 3 : 0; }
private:
    std::vector<int> m_texUdim;   // per texture: UDIM columns | rows << 8 (0: not an atlas)

    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_ctx = nullptr;

    ID3D11VertexShader *m_vsMain = nullptr, *m_vsShadow = nullptr, *m_vsOutline = nullptr,
                       *m_vsGrid = nullptr, *m_vsGround = nullptr, *m_vsBg = nullptr, *m_vsJoint = nullptr,
                       *m_vsFloor = nullptr, *m_vsFullscreen = nullptr;
    ID3D11PixelShader *m_psMain = nullptr, *m_psShadow = nullptr, *m_psOutline = nullptr,
                      *m_psGrid = nullptr, *m_psGround = nullptr, *m_psBg = nullptr, *m_psJoint = nullptr,
                      *m_psFloor = nullptr, *m_psLines = nullptr, *m_psInfGrid = nullptr;
    ID3D11Buffer* m_lineVB = nullptr;
    ID3D11Buffer* m_ovVB = nullptr;      // rig control triangles
    size_t m_ovCapacity = 0;
    size_t m_lineCapacity = 0;
    struct DynVB { ID3D11Buffer* buf = nullptr; size_t capacity = 0; };
    std::vector<DynVB> m_clothVB;       // [instance * meshCount + mesh]
    ID3D11InputLayout *m_layoutMesh = nullptr, *m_layoutGrid = nullptr, *m_layoutJoint = nullptr;

    ID3D11Buffer* m_jointVB = nullptr;
    size_t m_jointCapacity = 0;          // in vertices
    struct JointVertex { float pos[3]; float nrm[3]; float col[4]; };
    std::vector<JointVertex> m_jointVerts;
    void buildJoints(const Scene& scene, const std::vector<DrawInstance>& instances, const RenderSettings& s, float sceneRadius);

    ID3D11Buffer *m_frameCB = nullptr, *m_drawCB = nullptr;
    ID3D11Buffer* m_palette = nullptr;
    ID3D11ShaderResourceView* m_paletteSRV = nullptr;
    size_t m_paletteCapacity = 0;   // in float4s

    ID3D11RasterizerState *m_rsBack = nullptr, *m_rsNone = nullptr, *m_rsFront = nullptr, *m_rsShadow = nullptr;
    ID3D11DepthStencilState *m_dsWrite = nullptr, *m_dsRead = nullptr, *m_dsOff = nullptr;
    bool m_wireHidden = false;   // drawing the hidden lines of an x-ray wireframe
    ID3D11BlendState* m_blendAlpha = nullptr;
    ID3D11SamplerState *m_sampLinear = nullptr, *m_sampShadow = nullptr;

    ID3D11Texture2D* m_shadowTex = nullptr;
    // soft shadows: the shadow map's depth as exponential moments (EVSM), mip-mapped, so a wide penumbra
    // is a smooth pre-filtered blur instead of a few scattered samples
    ID3D11Texture2D* m_momTex = nullptr;
    ID3D11RenderTargetView* m_momRTV = nullptr;
    ID3D11ShaderResourceView* m_momSRV = nullptr;
    ID3D11ShaderResourceView* m_sssLutSRV = nullptr;
    ID3D11Buffer* m_compCB = nullptr;   // the ray-traced image size for the composite (b2)   // pre-integrated subsurface falloff (N.L x scatter / curvature)
    void ensureSssLut();
    ID3D11PixelShader* m_psMoments = nullptr;
    int m_momSize = 0;
    ID3D11DepthStencilView* m_shadowDSV = nullptr;
    ID3D11ShaderResourceView* m_shadowSRV = nullptr;
    int m_shadowSize = 0;
    Vec4 m_bounce = { 0, 0, 0, 0 };   // floor bounce: rgb floor colour (linear), w strength

    ID3D11ShaderResourceView* m_whiteTex = nullptr;
    ID3D11ShaderResourceView* m_envSRV = nullptr;      // HDRI (null = none)
    ID3D11VertexShader* m_vsWire = nullptr;
    ID3D11PixelShader *m_psWire = nullptr, *m_psComposite = nullptr, *m_psChroma = nullptr;
    ID3D11Texture2D* m_postTex = nullptr;
    ID3D11Texture2D* m_behindTex = nullptr; ID3D11ShaderResourceView* m_behindSRV = nullptr; int m_behindW = 0, m_behindH = 0;   // glass: what's behind it
    ID3D11ShaderResourceView* m_postSRV = nullptr;
    int m_postW = 0, m_postH = 0;
    ID3D11RasterizerState* m_rsWire = nullptr;
    ID3D11BlendState *m_blendA2C = nullptr, *m_blendNoColor = nullptr;
    ID3D11SamplerState* m_sampClamp = nullptr;
    ID3D11Buffer *m_ballVB = nullptr, *m_ballIB = nullptr;
    UINT m_ballIndexCount = 0;

    // Ray tracing
    bool m_rtOk = false, m_rtTried = false;
    std::string m_rtError;
    ID3D11ComputeShader* m_csTrace = nullptr;
    ID3D11Buffer* m_rtCB = nullptr;
    struct SBuf { ID3D11Buffer* buf = nullptr; ID3D11ShaderResourceView* srv = nullptr; size_t capacity = 0; };
    SBuf m_rtNodes, m_rtTris, m_rtAttr, m_rtMats;
    ID3D11Buffer* m_rtAccum = nullptr;   // float4 per pixel (structured: read-write works on every DX11 GPU)
    ID3D11UnorderedAccessView* m_rtAccumUAV = nullptr;
    ID3D11ShaderResourceView* m_rtAccumSRV = nullptr;
    int m_rtW = 0, m_rtH = 0;
    ID3D11Buffer* m_rtAux = nullptr;     // 2 x float4 per pixel: first hit's colour, normal (denoiser guides)
    ID3D11UnorderedAccessView* m_rtAuxUAV = nullptr;
    ID3D11Buffer* m_rtDen = nullptr;     // the denoised image (float4 per pixel, w = 1)
    ID3D11ShaderResourceView* m_rtDenSRV = nullptr;
    ID3D11Buffer *m_rtStageA = nullptr, *m_rtStageB = nullptr;   // read-back copies
    bool m_rtDenValid = false;
    int m_rtDenEpoch = 0, m_rtDenNext = 16, m_rtDenDoneAt = -1, m_rtDenPendingSamples = 0;
    std::vector<float> m_rtDenNoisy;      // the noisy image the running job started from (for Strength)
    void rtDenoiseStep(bool sync);
    void rtReleaseDenoise();
    ID3D11ShaderResourceView *m_rtBaseArr = nullptr, *m_rtDataArr = nullptr;
    std::vector<int> m_rtSlice;          // per scene texture: slice in its array (-1 none)
    size_t m_rtTexKey = 0;               // textures.size() when the arrays were built
    const Scene* m_rtTexScene = nullptr;
    int m_rtSamples = 0;
    uint64_t m_rtGeoHash = 0, m_rtViewHash = 0;
    uint64_t m_rtCamKey = 0; int m_rtStill = 1000;   // frames the camera has been still (fast preview while it moves)
    std::vector<Vec4> m_prevPalette;
    int m_smearOffset = 0;
    bool m_smearOn = false;
    bool m_transBack = false;   // transparent pass: inside faces first, then the outside
    const Mesh* m_curMesh = nullptr;
    ID3D11ShaderResourceView* m_checker = nullptr;
    const TextureData* m_checkerData = nullptr;
    int m_rtCheckerSlice = -1;
    int m_rtTexSize = 0;   // ray tracer texture slice size (for the Render panel readout)
    ID3D11ShaderResourceView* m_curSmear = nullptr;
    ID3D11PixelShader* m_psFilter = nullptr;
    ID3D11PixelShader* m_psDof = nullptr;
    ID3D11PixelShader* m_psFlare = nullptr;
    int m_curSamples = 1;
    std::vector<uint32_t> m_rtOrder;     // BVH leaf order -> source triangle
    std::vector<float> m_rtNodeData;     // CPU copy of the nodes (for refits)
    size_t m_rtSourceTris = 0;
    int m_rtRefits = 0;
    bool initRayTracing();
    void renderRayTraced(RenderTarget& rt, const Scene& scene, const std::vector<DrawInstance>& instances,
                         const RenderSettings& s, const CameraView& cam, const Vec3& bmin, const Vec3& bmax,
                         const RenderExtras& extras, float groundY);
    void buildRtTextures(const Scene& scene);
    void ensureSBuf(SBuf& b, size_t count, size_t stride);
    void bindMaterial(const Material& mat, const RenderSettings& s, int pass, uint32_t base);
    void writeFrameCB(const RenderSettings& s, const CameraView& cam, int width, int height, const Mat4& lightViewProj,
                      float shadowK, float normalOffset, const Vec3& center, float groundY, float groundRadius,
                      float spacing, float modelSize, bool shadowsOn, bool previewBg);

    ID3D11Buffer* m_gridVB = nullptr;
    int m_gridVertexCount = 0;
    float m_gridKey = -1;           // spacing+ground used to build the current grid

    std::vector<GpuMesh> m_meshes;
    std::vector<ID3D11ShaderResourceView*> m_textures;
    std::vector<Vec4> m_paletteData;
    // per draw instance, per mesh: palette bases (one per FBX instance node) and the cloth VB if any
    std::vector<std::vector<std::vector<uint32_t>>> m_drawBases;
    std::vector<std::vector<ID3D11Buffer*>> m_drawVB;
    std::vector<std::vector<const std::vector<Vertex>*>> m_drawCloth;   // simulated cloth (ray tracing reads it)

    bool compileShaders(std::string& error);
    void ensureShadowMap(int size);
    ID3D11ShaderResourceView* makeTexture(const TextureData& t);
    enum class Pass { Shadow, Main, Outline, Selection, Wire, Depth, Transparent };
    void drawMeshes(const Scene& scene, const RenderSettings& s, Pass pass, int onlyInstance = -1, int onlyMesh = -1);
};
