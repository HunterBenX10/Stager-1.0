// Physics.h - game-style secondary motion: spring joints (hair, tails, capes) and
// painted cloth, both colliding with capsules built automatically from the skeleton.
// How it fits in a frame:
//   Scene::evaluate()  -> animated node matrices
//   Physics::step()    -> moves the dynamic joints in those matrices + simulates cloth
//   Renderer::render() -> draws (cloth meshes use the simulated vertices)
// The solver is position-based dynamics (PBD), the same family as Unreal's Chaos Cloth
// and most game hair/jiggle systems: integrate, then fix constraints a few times.
#pragma once
#include "Math.h"
#include "Scene.h"
#include <string>
#include <vector>
#include <map>
#include <unordered_map>

struct ClothMeshSettings {
    bool enabled = false;
    int colorSet = 0;          // which painted colour set holds the cloth weights
    int channel = 0;           // 0 R, 1 G, 2 B, 3 A
    bool invert = false;       // paint black = simulate instead of white
    float maxDistance = 0.5f;  // metres a fully painted vertex may leave its skinned spot
};

// Wiggle (secondary motion, like hair in games): instead of hanging and folding like cloth, every point
// lags behind where the skin puts it on a spring and catches up - no gravity, no crumpling
struct WiggleSettings {
    int on = 0;                // 0 cloth, 1 wiggle
    float stiffness = 0.22f;   // how hard it's pulled back (0 floppy .. 1 stiff)
    float damping = 0.12f;     // how quickly the bounce dies
    float gravity = 0.0f;      // a little droop (0 = none)
    float spare[4] = { 0, 0, 0, 0 };
};

struct PhysicsSettings {
    bool enabled = true;
    bool simulateWhilePaused = true;
    float gravity = 9.81f;          // m/s^2
    float windStrength = 0.0f;      // m/s^2
    float windDirection = 0.0f;     // degrees around Y
    float windTurbulence = 0.5f;

    // Spring joints
    char springKeywords[256] = "hair, dyn, spring, jiggle, tail, cape, skirt, ponytail, braid, strap";
    float springStiffness = 0.15f;  // pull back toward the animated pose (0 = floppy, 1 = stiff)
    float springDamping = 0.12f;    // velocity lost per step
    float springGravity = 0.6f;     // gravity scale for joints
    float springRadius = 0.02f;     // collision thickness of hair joints (m)

    // Cloth
    float clothStretch = 1.0f;      // 0..1 stiffness of edges
    float clothBend = 0.25f;        // 0..1 resistance to folding
    float clothDamping = 0.02f;
    float clothThickness = 0.01f;   // m kept between cloth and colliders
    int clothIterations = 6;
    int clothMaxParticles = 800;    // cloth simulates on at most this many points per mesh; the
                                    // full mesh follows smoothly (keeps dense meshes fast)

    // Colliders
    bool bodyColliders = true;
    float colliderScale = 1.0f;     // grow/shrink the automatic capsules
    bool groundCollision = true;
    bool showColliders = false;
};

struct Capsule {
    int jointA = -1, jointB = -1;   // joint indices (B = -1: a sphere at A)
    int frame = -1;                 // >= 0: a fitted body - its ends la / lb ride on this joint (see buildSimpleBodies)
    Vec3 la, lb;
    float radius = 0.05f;
    float scale = 1.0f, extA = 0.0f, extB = 0.0f;   // edits (Physics edit mode): radius x, ends pushed out (m)
    bool off = false;
    // world space, updated every step
    Vec3 a, b;
};

class Physics {
public:
    PhysicsSettings settings;
    std::vector<ClothMeshSettings> clothMeshes;   // one per Scene::meshes entry
    std::vector<WiggleSettings> wiggleMeshes;   // per mesh, beside clothMeshes

    // Call after loading a scene (detects chains, auto-enables meshes with a "cloth" colour set).
    void setup(const Scene& scene);
    // Rebuild chains/cloth after a setting that changes the structure (keywords, cloth on/off...).
    void rebuild(const Scene& scene, const std::vector<Mat4>& animPose);
    // Snap everything to the animated pose (after a scrub / clip change) and settle briefly.
    void reset(const Scene& scene, std::vector<Mat4>& pose);

    // Advance by dt seconds. `pose` comes in animated and leaves with dynamic joints moved.
    void step(const Scene& scene, std::vector<Mat4>& pose, double dt);

    // Simulated vertices for a cloth mesh (world space), or null if that mesh isn't cloth.
    const std::vector<Vertex>* clothVertices(int meshIndex) const;

    // Debug lines (x0,y0,z0, x1,y1,z1) for drawing the colliders.
    void colliderLines(std::vector<Vec3>& out) const;

    int springChainCount() const { return (int)m_chainRoots.size(); }
    int springJointCount() const { return (int)m_spring.size(); }
    const std::vector<std::string>& springChainNames() const { return m_chainRoots; }
    int colliderCount() const { return (int)m_capsules.size(); }
    const std::vector<Capsule>& bodyCapsules() const { return m_capsules; }
    // Edits to the automatic body capsules, by (joint, child joint): kept when they're rebuilt
    struct BodyEdit { float scale = 1.0f, extA = 0.0f, extB = 0.0f; bool off = false; };
    std::map<std::pair<int, int>, BodyEdit> bodyEdits;
    void applyBodyEdits() { for (Capsule& c : m_capsules) { auto it = bodyEdits.find({ c.jointA, c.jointB }); if (it != bodyEdits.end()) { c.scale = it->second.scale; c.extA = it->second.extA; c.extB = it->second.extB; c.off = it->second.off; } } }

    // Meshes that cloth and hair collide with, by their real surface (1 per Scene::meshes entry; 0 = not a collider).
    // Only triangles near the cloth are used, rebuilt every frame from the current (skinned) pose.
    std::vector<uint8_t> meshColliders;
    int meshColliderTriangles() const { return (int)m_mtri.size(); }

    // Colliders the user placed in the scene (spheres / capsules), in world space, every frame.
    void setExternalColliders(const std::vector<Capsule>& c) { m_external = c; }
    // Mouse grab (Unreal-style poke): grab the nearest hair joint / cloth point near a ray.
    bool beginGrab(const Vec3& origin, const Vec3& dir, float pickRadius);
    void updateGrab(const Vec3& origin, const Vec3& dir);
    void endGrab();
    bool grabbing() const { return m_grab.type != 0; }
    int clothCount() const { return (int)m_cloth.size(); }
    void markDirty() { m_dirty = true; }
    bool active() const;

    // Cached playback: the state of every simulated point, so a frame can be shown again
    // without simulating (like a bake).
    struct State { std::vector<Vec3> spring; std::vector<std::vector<Vec3>> cloth; };
    void saveState(State& out) const;
    // Restores a saved state for this pose. False if the structure changed since it was saved.
    bool loadState(const State& st, const Scene& scene, std::vector<Mat4>& pose);
    size_t stateBytes() const;      // memory one cached frame takes
    int clothParticles() const;     // simulated points in all cloth

private:
    // spring joints
    struct SpringJoint {
        int joint = -1;          // Scene::joints index
        int parent = -1;         // index into m_spring, -1 = pinned chain root
        Vec3 p, prev;            // simulated position
        float restLength = 0;
    };
    std::vector<SpringJoint> m_spring;
    std::vector<int> m_springOfJoint;          // joint -> m_spring index or -1
    std::vector<std::string> m_chainRoots;
    std::vector<Vec3> m_animPrev, m_animCur;   // animated joint positions (for sub-step blending)

    // cloth
    struct Edge { uint32_t a, b; float rest; };
    struct Cloth {
        int mesh = -1;
        bool wiggle = false;
        std::vector<Vec3> p, prev, target, targetPrev;
        std::vector<float> maxDist;            // per particle (0 = pinned to the skin)
        std::vector<float> invMass;
        std::vector<uint32_t> particleOfVertex;
        std::vector<Edge> stretch, bend;
        std::vector<int> colliders;            // capsule indices near this cloth
        std::vector<Vertex> out;               // world-space vertices for drawing
        // Full-resolution points (one per control point) follow the simulated (coarse) points:
        std::vector<int> fineRep;              // a mesh vertex for each fine point
        std::vector<Vec3> fineTarget, finePos;
        std::vector<float> fineWeight;         // painted weight (0 = stays on the skin)
        std::vector<uint32_t> coarseOf;        // fine point -> simulated point it belongs to
        std::vector<float> coarseCount;        // fine points per simulated point
        std::vector<uint32_t> fineMap;         // 4 simulated points per fine point
        std::vector<float> fineW;              // and their weights
        std::vector<int> hintP, hintF;
    };
    std::vector<Cloth> m_cloth;
    std::vector<int> m_clothOfMesh;

    std::vector<Capsule> m_capsules;
    std::vector<Capsule> m_external;
    struct Grab { int type = 0; int cloth = -1; int index = -1; float depth = 0; Vec3 target; float savedInvMass = 1; } m_grab;
    double m_time = 0, m_accum = 0;
    bool m_dirty = true;
    bool m_hasPose = false;

    void buildSprings(const Scene& scene, const std::vector<Mat4>& pose);
    void buildCloth(const Scene& scene, const std::vector<Mat4>& pose);
    void buildColliders(const Scene& scene, const std::vector<Mat4>& pose);
    // mesh colliders: world triangles near the cloth, in a hashed grid
    struct MTri { Vec3 a, b, c, n; };
    std::vector<MTri> m_mtri;
    // dense grid over the region: triangles listed per cell (counting sort), a point looks at its 27 cells
    Vec3 m_gmin;
    int m_gdim[3] = { 0, 0, 0 };
    float m_mcell = 0.04f;
    std::vector<int> m_cellStart, m_cellTris;
    void buildMeshColliders(const Scene& scene, const std::vector<Mat4>& pose);
    void collideMeshes(Vec3& p, float thickness, const Vec3* home, int* hint) const;
    void updateTargets(const Scene& scene, const std::vector<Mat4>& pose);
    void substep(float dt, float blend);
    void collide(Vec3& p, float thickness, const std::vector<int>* subset, float groundY, const Vec3* home = nullptr, bool meshes = true, int* hint = nullptr) const;
    void applySpringsToPose(const Scene& scene, std::vector<Mat4>& pose) const;
    void writeClothVertices(const Scene& scene);
    float m_groundY = 0;
};
