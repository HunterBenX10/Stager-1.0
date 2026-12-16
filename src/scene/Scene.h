// Scene.h - CPU-side scene data: meshes, materials, textures, cameras, animation.
// Loads FBX/OBJ through ufbx. Nothing in here touches the GPU (see Renderer).
#pragma once
#include "Math.h"
#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <map>
#include <cmath>

struct ufbx_scene;

// 72 bytes per vertex. Every mesh is drawn through the skinning path:
// rigid meshes just use bone 0 with weight 1.
struct Vertex {
    float pos[3];
    float nrm[3];
    float uv[2];
    uint16_t bones[4];
    float weights[4];
    float tan[4];        // tangent (xyz) + handedness (w), for normal maps
};

std::string canonicalJointName(const std::string& name);   // "thigh_l", "spine", "hips"... ("" if not a main humanoid bone)
void meshComputeTangents(std::vector<Vertex>& v, const std::vector<uint32_t>& idx);

struct TextureData {
    std::string name;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;   // 8-bit RGBA
    bool hasAlpha = false;       // any pixel with alpha < 250
    bool srgb = true;            // colour maps are sRGB; normal/roughness/metal/AO are linear
    std::string path;            // where it was loaded from (for the UI)
    int udimCols = 0, udimRows = 0;
};

// Texture slots of a material (indices into Scene::textures, -1 = none).
enum TexSlot { TexBase, TexNormal, TexORM, TexRoughness, TexMetallic, TexAO, TexEmissive, TexOpacity, TexSubsurface, TexTranslucency, TexSheen, TexSlotCount };

struct Material {
    std::string name;
    float baseColor[4] = { 0.8f, 0.8f, 0.8f, 1.0f }; // sRGB, like a colour picker
    float roughness = 0.5f;
    float metallic = 0.0f;
    float specular = 1.0f;       // highlight / reflection strength
    int texture = -1;            // base colour map (kept as its own name for clarity)
    int tex[TexSlotCount] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };  // tex[TexBase] mirrors `texture`
    uint8_t texChannel[TexSlotCount] = {};   // single-value maps: which channel to read (0 R, 1 G, 2 B, 3 alpha)
    bool useTexture = true;
    bool alphaCutout = false;    // for hair cards / leaves
    bool doubleSided = true;      // both sides render (most imported meshes have open or flipped parts)
    // Normal map
    float normalStrength = 1.0f;
    bool normalFlipY = false;    // DirectX-style normal maps (Unreal, some Substance presets)
    float aoStrength = 1.0f;
    // Emission
    float emissive[3] = { 1, 1, 1 };
    float emissiveStrength = 0.0f;
    // Clear coat (car paint, lacquer, wet look)
    float coat = 0.0f;
    float coatRoughness = 0.1f;
    // Subsurface (skin, wax, marble): light bleeds into the shadow side, tinted
    float subsurface = 0.0f;
    float subsurfaceColor[3] = { 0.9f, 0.35f, 0.25f };
    float subsurfaceRadius = 0.5f;          // the scatter's reach (shown as Scatter Depth in mm: radius / 0.35)
    // Marmoset-style masks: how much scatter where (x the Mask value; from the albedo's alpha, inverted or not),
    // and fuzz only where the surface is rough (Mask Fuzz with Gloss)
    float sssMask = 1.0f;
    bool sssMaskAlbedoAlpha = false, sssMaskInvert = false, fuzzMaskGloss = false;
    float translucency = 0.0f;              // light passing through thin parts (ears, fingers, leaves, cloth)
    float translucencyColor[3] = { 1.0f, 0.42f, 0.28f };
    float translucencyDepth = 0.03f;        // metres: how thick a part can be and still glow through
    // Shading model: 0 standard (PBR), 1 hair (anisotropic strands, Kajiya-Kay / Marschner style),
    // 2 stylized hair (procedural clumps, banded shine, cut tips)
    int shading = 0;
    int preset = -1;                  // the last preset applied (shown in the Materials panel)
    float hairShift = 0.05f;          // moves the primary highlight along the strand
    // Hair colour from melanin, like Maya / Arnold's aiStandardHair: how dark (0 white / blonde .. 1 black)
    // and how red (pheomelanin: ginger / auburn); the albedo colour then only tints it. <0: off (the colour as picked)
    float melanin = -1.0f;
    float melaninRedness = 0.15f;
    float hairShift2 = -0.1f;         // secondary (tinted) highlight
    float hairSecondary = 0.6f;       // strength of the secondary highlight
    int hairDirection = 1;            // strands run along 0 = U, 1 = V of the texture
    float anisoAngle = 0.0f;
    bool emitLight = true;
    float opacity = 1.0f;
    // Stylized hair (shading 2): procedural clumps on hair cards / ribbons, cut tips, colour gradient
    float shStrands = 5.0f;           // clumps across the card
    float shGroove = 0.7f;            // how rounded each clump is (fake bump)
    float shShine = 1.0f;             // shine strength
    float shShineSharp = 0.75f;       // 0 soft highlight, 1 crisp toon band
    float shShineColor[3] = { 1.0f, 0.95f, 0.95f };
    float shCut = 0.0f;
    float shCutVariation = 0.6f;      // tips at different lengths
    float shCutPointy = 1.5f;         // how pointed each clump ends
    bool shGradient = true;           // colour gradient root -> tip
    float shRootColor[3] = { 0.30f, 0.19f, 0.12f };   // brown roots...
    float shTipColor[3] = { 0.93f, 0.84f, 0.62f };    // ...fading to pale blond tips
    bool shDebug = false;
    float shGradientPos = 0.5f;
    float shGradientSoft = 0.6f;
    float shColorVariation = 0.08f;   // each clump a slightly different shade
    bool shFlipV = false;             // tips at the other end of the card
    // Fresnel: a glow on the edges facing away from the camera (any material)
    float fresnel = 0.0f;
    float fresnelColor[3] = { 1, 1, 1 };
    float fresnelPower = 3.0f;
    // Fuzz / sheen (velvet, cotton, peach fuzz): a soft glow at grazing angles
    float sheen = 0.0f;
    float sheenColor[3] = { 1.0f, 1.0f, 1.0f };
    float sheenRoughness = 0.5f;
    // Iridescence / thin film (soap bubbles, oil, beetles, anodised metal)
    float thinFilm = 0.0f;            // amount
    float thinFilmThickness = 400.0f; // nanometres: shifts the colours
    float thinFilmIOR = 1.4f;
    // Transparency
    float alphaThreshold = 0.5f;      // cut-out threshold
    bool alphaToCoverage = true;      // soft edges with MSAA (hair cards)
    uint8_t normalFlip = 0;
    // Glass: light goes through and bends (refraction); dispersion splits it into colours
    float transmission = 0.0f;        // 0 solid, 1 clear glass
    float ior = 1.5f;                 // index of refraction: water 1.33, glass 1.5, diamond 2.42
    float dispersion = 0.0f;          // 0 none, 1 strong rainbow fringes
    float glassTint[3] = { 1.0f, 1.0f, 1.0f };   // the colour light picks up passing through
    bool thinGlass = false;
    float glassDepth = 0.01f;         // real-time: how far behind the surface what it shows lies (m) - sets how far it bends           // thin (a shell: a cornea, a bubble, a window pane): reflects, doesn't bend the light
    // --- Marmoset-style modules (Stager 1.1) ---
    // Texture: tiling / offset / rotation of the UVs every map reads (Marmoset's Texture tiling)
    float uvScale[2] = { 1.0f, 1.0f };
    float uvOffset[2] = { 0.0f, 0.0f };
    float uvRotation = 0.0f;          // degrees
    // Maps can be switched off without removing them (bit = TexSlot; extra maps: bits 16+)
    uint32_t texOff = 0;
    uint32_t texInvert = 0;           // single-value maps read 1 - value (e.g. a gloss map as roughness)
    bool glossMap = false;            // Microsurface: the map is gloss (white = sharp), not roughness
    int normalConvention = 0;         // 0 OpenGL (Y+), 1 DirectX (Y-), 2 custom flips; detected from the map
    // Detail normals: a tiling normal map blended on top (pores, fabric weave, scratches)
    bool detailOn = false;
    int texDetail = -1;
    int texDetailMask = -1;           // where the detail shows (white); none = everywhere
    uint8_t detailMaskChannel = 0;
    float detailScale[2] = { 8.0f, 8.0f };
    float detailStrength = 1.0f;
    bool detailFlipY = false;
    // Displacement: parallax (occlusion) mapping from a height map, like Marmoset's Parallax
    int displacement = 0;             // 0 none, 1 parallax, 2 height, 3 vector
    int texHeight = -1;
    uint8_t heightChannel = 0;
    float pomDepth = 0.05f;           // in UV units at scale 1
    float pomDepthCenter = 0.5f;      // the height that stays where the surface is
    float pomContrast = 1.0f;
    float pomContrastCenter = 0.5f;
    float pomOffset = 0.0f;
    int pomQuality = 2;               // 0 low .. 3 very high (march steps)
    // Module modes, Marmoset-style (what each module bar's picker is set to). modesSet = false: read them
    // from the values (older files, imports, presets).
    bool modesSet = false;
    int diffusionMode = 0;            // 0 Lambertian, 1 Microfiber, 2 Unlit
    int transMode = 0;                // 0 None, 1 Subsurface scattering, 2 Thin surface, 3 Refraction
    int reflectivityMode = 0;         // 0 Metalness, 1 Reflective index (IOR), 2 Specular (Marmoset)
    // Specular mode: reflectance head-on (Intensity x colour, F0: 0.04 skin / plastic) and at grazing angles
    // (Fresnel x colour, F90); the albedo is the diffuse colour, no metalness
    float specIntensity = 0.04f, specColor[3] = { 1, 1, 1 };
    float specFresnel = 1.0f, specFresnelColor[3] = { 1, 1, 1 };
    float reflectiveIndex = 1.5f;
    int coatMode = 0;                 // 0 None, 1 GGX, 2 Thin film (Newton's rings)
    int emissionMode = 0;             // 0 None, 1 Emissive, 2 Heat
    float heatKelvin = 1800.0f;
    int transparencyMode = 0;         // 0 None, 1 Cutout, 2 Dither, 3 Fade
    // Texture module: 0 UV, 1 UDIM (tile sets load as one atlas), 2 Triplanar (no UVs needed), 3 Screen (maps fixed to the screen: halftone, comic dots)
    int texMode = 0;
    float screenRepeats = 24.0f;     // Screen: repeats down the screen's height
    bool screenFollow = true;        // Screen: the pattern moves with the model (else it stays fixed to the screen)
    int triplanarSpace = 0;           // 0 object (sticks to the model, also when it's skinned), 1 world
    float triplanarScale = 1.0f;      // repeats per meter
    float triplanarSharpness = 4.0f;  // how hard the three projections blend at the corners
    // Reflection lobe of the GGX model: 0 GGX, 1 Anisotropic, 2 Glint (sparkles)
    int reflectionLobe = 0;
    float anisotropy = 0.6f;          // -1..1: stretched across / along the direction
    int texAnisoDir = -1;             // direction map (RG = a 2D direction in tangent space)
    bool anisoSwapXY = false;
    float glintIntensity = 1.0f;
    float glintDensity = 0.35f;       // how many cells hold a sparkle (0..1)
    float glintScale = 120.0f;        // sparkle cells per UV unit
    float glintRoughness = 0.12f;     // how much the sparkles' facets tilt (more = more of them light up)
    // Height / Vector displacement: the mesh is subdivided and moved (real geometry: silhouette, shadows, ray tracing)
    float dispScale = 0.5f;           // cm at full white (height) / at a vector length of 1
    float dispMid = 0.5f;             // the height that stays on the surface
    int dispSubdiv = 4;               // each triangle is split into dispSubdiv^2
    bool dispSmooth = true;           // Phong tessellation: rounds the new triangles first
    bool dispRecalcNormals = false;   // shade with the displaced shape's own normals
    int texVector = -1;               // vector displacement map
    int vectorSpace = 0;              // 0 tangent, 1 object
};
// The colour a material shows (sRGB, like baseColor): hair with melanin on gets its colour from melanin,
// absorbed along the strand (eumelanin brown / black, pheomelanin red: d'Eon / Chiang), tinted by baseColor.
inline void materialShownColor(const Material& m, float out[4]) {
    for (int c = 0; c < 4; c++) out[c] = m.baseColor[c];
    if (m.shading != 1 || m.melanin < 0) return;
    const float mel = std::fmin(std::fmax(m.melanin, 0.0f), 1.0f), red = std::fmin(std::fmax(m.melaninRedness, 0.0f), 1.0f);
    const float conc = mel * mel * 8.0f;
    const float eu = conc * (1.0f - red), pheo = conc * red;
    const float se[3] = { 0.419f, 0.697f, 1.37f }, sp[3] = { 0.187f, 0.4f, 1.05f };
    for (int c = 0; c < 3; c++) {
        const float lin = std::exp(-(eu * se[c] + pheo * sp[c]));
        out[c] = m.baseColor[c] * std::pow(lin, 1.0f / 2.2f);
    }
}

enum { TexExtraDetail = 16, TexExtraDetailMask = 17, TexExtraHeight = 18, TexExtraAniso = 19, TexExtraVector = 20 };   // texOff / texInvert bits of the extra maps

// Normal map convention from the image: 0 OpenGL (Y+), 1 DirectX (Y-), -1 can't tell.
// The file name decides when it says ("_dx", "directx", "_gl", "opengl"); otherwise the map is read:
// with the right green sign the slopes it encodes add up to a surface (no curl), with the wrong one they don't.
int detectNormalConvention(const struct TextureData& t);

struct MeshPart {
    uint32_t indexStart = 0, indexCount = 0;
    int material = 0;
};

struct Mesh {
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<MeshPart> parts;
    bool visible = true;
    bool deleted = false;   // removed in the Outliner (kept so Undo can bring it back; never drawn)
    bool prop = false;
    int stage = 0;
    int role = 0;           // Scene setup type: 0 character, 1 prop, 2 set, 3 cloth, 4 VFX
    // Follow a joint over time (a sword in a hand, an arrow that's let go): keys of parent + offset.
    // node -1 = the world. Between two keys with the same parent the offset blends.
    struct AttachKey { int frame = 0; int node = -1; Mat4 offset = Mat4::identity(); };
    std::vector<AttachKey> attachKeys;
    Mat4 attachLast = Mat4::identity();   // what the keys produced last frame (an edit since = auto-key)
    bool attachValid = false;
    mutable std::vector<Vec3> boneBoxMin, boneBoxMax;
    int owner = 0;
    bool autoUVs = false;
    // Ink outline for this object: 0 like the rest, 1 none, 2 its own colour / width
    int outlineMode = 0;
    float outlineColor[3] = { 0.05f, 0.04f, 0.05f };
    float outlineWidth = 1.0f;
    std::string sourcePath; // props: the file it came from (scene files reload it)
    bool twoSided = false;
    bool edited = false;
    // Wireframe: the edges of the original polygons (quads stay quads), as pairs of vertex
    // indices. Empty = draw the triangles (e.g. after subdivision).
    std::vector<uint32_t> wireIndices, baseWireIndices;

    bool skinned = false;
    // Skinned: one entry per bone (skin cluster).
    std::vector<int> boneNodes;      // node index of each bone
    std::vector<Mat4> geometryToBone; // inverse bind matrices from the FBX
    // Rigid: one draw per instance node.
    std::vector<int> instanceNodes;
    std::vector<Mat4> geometryToNode;

    Vec3 localMin, localMax;         // bounds in geometry space

    // For cloth: which original FBX control point each vertex came from (vertices split at
    // UV seams share one control point = one cloth particle), plus painted colour sets.
    std::vector<uint32_t> controlPoint;        // per vertex
    std::vector<std::string> colorSetNames;    // up to 4
    std::vector<float> colors;                 // per vertex: colorSetNames.size() * RGBA

    // Moved/rotated/scaled by the user with the gizmo (world space, applied after skinning).
    Mat4 userXform = Mat4::identity();
    Vec3 pivot;                                // bind-pose centre, where the gizmo sits
    Vec3 pivotOffset;                          // moved by the user (D key), added to the centre
    bool locked = false;                       // can't be selected in the viewport

    // Subdivision preview (Loop). The original mesh is kept so the level can change any time.
    float normalAngle = -1;                    // shading normals: <0 as imported, 180 soft (Maya Soften Edge), else auto smooth up to this angle
    float normalAngleApplied = -1;
    std::vector<float> importNormals;          // the file's own normals (to go back to "as imported")
    int subdivLevel = 0;                       // wanted
    int subdivApplied = 0;                     // currently in vertices / indices
    int subdivMode = 0;                        // 0 Catmull-Clark (smooth), 1 PN triangles, 2 flat
    int subdivModeApplied = 0;
    // The original polygons (quads stay quads), for Catmull-Clark: corner counts, the corners'
    // vertex indices (into the unsubdivided mesh) and each polygon's first triangle.
    std::vector<uint32_t> faceSizes, faceVerts, faceFirstTri;
    std::vector<Vertex> baseVertices;
    std::vector<uint32_t> baseIndices;
    std::vector<MeshPart> baseParts;
    std::vector<float> baseColors;
    std::vector<uint32_t> baseControlPoint;
};

// World matrix of instance i of a rigid mesh (props have node -1: geometryToNode is already world).
inline Mat4 instanceWorld(const std::vector<Mat4>& nodeWorld, const Mesh& m, size_t i) {
    int n = m.instanceNodes[i];
    return n >= 0 ? nodeWorld[n] * m.geometryToNode[i] : m.geometryToNode[i];
}

struct CameraInfo {
    std::string name;
    int node = -1;
    float fovYDegrees = 40.0f;
    float nearZ = 0.1f, farZ = 1000.0f;
};

// A light from the file (Maya / Blender scene export). Placed by its node.
struct LightInfo {
    std::string name;
    int node = -1;
    int type = 0;                 // 0 point, 1 directional, 2 spot, 3 area
    float color[3] = { 1, 1, 1 };
    float intensity = 1.0f;       // as in the file (relative)
    float outerAngle = 45.0f;     // spot cone, degrees
    Vec3 localDir = Vec3(0, 0, -1);
};

// A skeleton joint (FBX LimbNode / Maya joint, or any node a skin is bound to).
struct Joint {
    std::string name;
    int node = -1;      // index into the scene's nodes
    int parent = -1;    // index into Scene::joints, -1 for a root joint
    int side = 0;       // 0 centre, 1 left, 2 right (from the name)
    int depth = 0;      // hierarchy depth (parents have smaller depth)
    int owner = 0;      // 0 the main character, k + 1 the k-th added character (Scene::extras)
};

struct AnimClip {
    std::string name;
    double timeBegin = 0, timeEnd = 0;
    int external = -1;    // >= 0: animation imported from another FBX (see importAnimation)
    double fps = 0;       // external clips keep their own frame rate
    int stack = -1;
};

class Scene {
public:
    Scene() = default;
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    bool loadFile(const std::string& path, std::string& error);
    // OBJ text in memory (built-in shapes / props); `name` becomes the path, e.g. "builtin:cube"
    bool loadObjText(const std::string& name, const std::string& obj, const std::string& mtl, std::string& error);
    // Adds the meshes of another FBX / OBJ as static props (no skin, no animation). Returns how many.
    int appendProps(const std::string& path, std::string& error);   // also "mem:<key>": OBJ text in memFiles()
    static std::map<std::string, std::string>& memFiles();          // OBJ text made in Stager (Quad Draw meshes)
    // A copy of mesh i (Ctrl+D), added at the end; a scene file replays it. Returns the copy's index (-1: none).
    int duplicateMesh(int i);
    // Unreal-style: play the takes of another FBX on this skeleton, matching joints by name.
    // Returns the number of clips added (0 = failed, see error).
    int importAnimation(const std::string& path, std::string& error, int& jointsMatched, int& jointsTotal);
    std::vector<std::string> lastRetargetMissing;   // main joints the last import couldn't match
    std::string lastRetargetReport;                 // how every joint was matched (for troubleshooting)
    // Everything added on top of the loaded file, in order - a scene file replays it.
    struct Op { int type = 0; std::string path; bool srgb = true; int target = 0; };
    std::vector<Op> ops;
    // Another character with its skeleton, skin and animation (Import > Add to the scene).
    // Its file stays loaded to play its own clips; its nodes, joints and meshes are appended
    // to this scene's (offset), so drawing, joints and physics work as for the first character.
    struct ExtraChar {
        std::unique_ptr<Scene> scene;
        std::string path, name;
        int nodeOffset = 0, nodeCount = 0, jointOffset = 0, jointCount = 0;
        Mat4 xform = Mat4::identity();   // moved / turned with the gizmo
        bool removed = false;
        bool pivotSet = false;           // a pivot you placed (D / Insert), in the character's own space
        Vec3 pivot = Vec3(0, 0, 0);
    };
    std::vector<ExtraChar> extras;
    int appendCharacter(const std::string& path, std::string& error);   // 1 = added
    // Plays another FBX's animation on added character k (same matching as importAnimation)
    int importAnimationFor(int k, const std::string& path, std::string& error, int& jointsMatched, int& jointsTotal);
    void selectExtraClip(int k, int clip);
    void removeClip(int clip);   // Outliner > Delete on a clip (the sequencer and selection follow)
    int mainNodeCount() const { return m_mainNodes >= 0 ? m_mainNodes : nodeCount(); }
    // Rig Builder: a new joint (node) under parentNode at this rest matrix, for character `owner`
    // (0 the main one, k + 1 added character k: restWorld is then in that character's own space).
    // It goes at the end of that character's nodes / joints, so every node index at or after
    // lastInsertedNode (and joint index at or after lastInsertedJoint) moves up by one.
    // Returns its joint index, or -1. Animated clips: it follows its parent.
    int addJointNode(const std::string& name, int parentNode, const Mat4& restWorld, int owner = 0);
    int lastInsertedNode = -1, lastInsertedJoint = -1;
    // Nodes that came from the loaded FBX (the rest were added in Stager)
    int fbxNodeCount() const;
    // Which character a node belongs to: 0 main, k + 1 added character k, -1 none / out of range
    int nodeOwner(int node) const;
    // UDIMs: the mesh's vertices with UVs moved into its material's UDIM atlas (false: it uses no UDIM set)
    bool udimVertices(int mi, std::vector<Vertex>& out) const;
    const Mat4& restWorld(int node) const { return m_restWorld[node]; }

    // Sequencer: clips placed on this character's track (like Unreal's Sequencer). Each has its own
    // start; where two overlap they crossfade, in a gap the last pose holds.
    struct SeqItem {
        int clip = -1;
        double start = -1;                // seconds on the track (-1: not placed yet - laid out after the others)
        double trimIn = 0, trimOut = 0;   // seconds into the clip (trimOut <= 0: to the end)
        double blend = 0.2;
        float speed = 1.0f;
        int loops = 1;
        bool matchRoot = true;            // carry on from where the previous clip ended (no snapping back)
    };
    std::vector<SeqItem> sequence;
    bool sequenceOn = false;
    double sequenceRange = 0;
    double keyRange = 0;
    void sortSequence();              // by start (after dragging)
    void updateSequence();
    double sequenceLength() const;
    double seqItemStart(int i) const;            // where item i starts on the track
    double seqItemLength(int i) const;           // its length on the track (trim, speed, loops)
    double clipLength(int clip) const;           // a clip's full length (seconds)
    void makeEmpty();     // nothing loaded: an empty stage (File > New Scene)
    void makeDefault(bool single = false);   // demo spheres (single: one clay ball, a new empty stage)
    void makeClothDemo(); // a cloth sheet dropping onto a sphere
    // Loads an image as a texture (PNG/JPG/TGA/BMP/PSD). Returns its index or -1.
    int addTextureFromFile(const std::string& path, bool srgb, std::string& error);
    // Rebuilds a mesh at its subdivLevel (0-3). Returns false if it can't be subdivided (cloth).
    bool applySubdivision(int meshIndex);
    void applyNormals(int meshIndex);          // normalAngle -> the shading normals (no new geometry)
    void clear();

    // Animation ------------------------------------------------------------
    // Bakes the selected clip to world matrices for every node, once per frame.
    // Playback then just reads/lerps the cache, which is very cheap.
    void selectClip(int clipIndex);
    double timeBegin() const;
    double timeEnd() const;
    int frameCount() const;          // number of whole frames in the clip
    // Fills nodeWorld (size = nodeCount()) for the given time in seconds.
    void evaluate(double timeSeconds, std::vector<Mat4>& nodeWorld) const;

    // Bounds of the animated character at the given pose.
    void computeBounds(const std::vector<Mat4>& nodeWorld, Vec3& outMin, Vec3& outMax) const;

    int nodeCount() const { return (int)nodeNames.size(); }

    // Data -------------------------------------------------------------------
    std::string path;
    std::string displayName = "Demo";
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<TextureData> textures;
    std::vector<CameraInfo> cameras;
    std::vector<LightInfo> lights;     // lights in the file (Scene setup can bring them in)
    std::vector<Joint> joints;
    std::vector<AnimClip> clips;
    std::vector<std::string> nodeNames;
    std::vector<int> nodeParents;    // parent node index, -1 for the root
    struct Sphere { Vec3 center; float radius; };
    std::vector<Sphere> demoColliders; // extra collision spheres (cloth demo)
    double fps = 30.0;          // the scene's frame rate (playback, frame numbers, renders)
    double fpsOverride = 0;     // set in the Timeline; 0 = use the file's / clip's own rate
    double timeScale = 1.0;     // "keep frame numbers" retime: > 1 plays the motion faster
    double nativeFps() const;   // the playing clip's own frame rate
    int currentClip = -1;
    float groundHeight = 0.0f;       // lowest point of the bind pose
    int totalTriangles = 0;
    int totalBones = 0;
    std::vector<std::string> warnings;

private:
    ufbx_scene* m_fbx = nullptr;
    std::vector<Mat4> m_restWorld;   // node world matrices with no animation
    std::vector<Mat4> m_restLocal;   // node local (parent-relative) matrices with no animation
    struct ExternalClip {
        std::vector<int> nodes;          // target nodes driven by this clip
        std::vector<char> useTranslation;
        std::vector<float> xforms;       // [frame][node]: translation(3) rotation quat(4) scale(3)
        int frames = 0;
    };
    std::vector<ExternalClip> m_external;
    double m_fileFps = 30.0;
    int m_mainNodes = -1, m_mainJoints = -1;
    struct PoseCache { std::vector<Mat4> m; int frames = 0; double t0 = 0, t1 = 0, fps = 30; };
    std::map<int, PoseCache> m_seqCache;          // per clip used on the track
    std::vector<Vec3> m_seqOffset;                // per item: root carry-over (x, z)
    std::vector<Vec3> m_seqLoopDelta;             // per item: how far one pass of the clip travels (x, z)
    void seqItemPose(int i, double t, Mat4* out, int nodes) const;
    std::vector<double> m_seqStart;
    uint64_t m_seqKey = 0, m_seqCacheKey = 0;
    int m_rootNode = -1;
    void evalCache(const PoseCache& c, double t, Mat4* out, int nodes) const;   // the main file's nodes / joints (added characters follow)
    void selectExternal(int clipIndex);
    std::vector<Mat4> m_cache;       // [frame * nodeCount + node]
    double m_cacheFps = 30.0;   // rate the pose cache was sampled at
    int m_cacheFrames = 0;
    double m_cacheT0 = 0, m_cacheT1 = 0;
    std::vector<int> m_boundsNodes;  // nodes used for animated bounds
    float m_meshRadius = 1.0f;
};

// Largest texture side kept in memory (bigger ones are halved). Lower = less VRAM.
extern int g_maxTextureSize;
