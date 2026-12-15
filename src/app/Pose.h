#pragma once
#include <map>
// Per-frame evaluation: animation, rig, attachments, physics and the simulation cache.

// Sockets (Unreal): named attach points on joints, with an offset. A prop attached to a socket
// snaps its pivot there (weapon in the hand, sword on the back) and follows the joint.
struct Socket { char name[48] = "socket"; int node = -1; Mat4 offset = Mat4::identity(); float size = 0.08f; int pad = 0; };
inline std::vector<Socket> g_sockets;
inline int g_selSocket = -1;
inline std::map<std::string, float> g_keyApplied;
inline std::map<std::string, Mat4> g_keyAppliedM;
inline double g_keyTime = -1e30;
inline bool g_keyDirty = true;
// Rig controls (curves that drive joints)
struct RigControl {
    char name[48] = "ctrl";
    int shape = 0;
    int axis = 0;                        // which local axis the flat shapes face along
    float color[3] = { 1.0f, 0.85f, 0.1f };
    float size = 0.1f;
    int parent = -1;                     // parent control (its local is relative to it)
    Mat4 local = Mat4::identity(), bindLocal = Mat4::identity();
    int joint = -1;                      // node it drives
    int con = 0;                         // 0 none, 1 parent (move + turn), 2 orient (turn), 3 point (move)
    Mat4 offset = Mat4::identity();      // joint world = control world * offset (at the time it was made)
    int ikUpper = -1, ikLower = -1;      // IK handle: the two-bone chain upper -> lower -> joint (the end)
    int pole = -1;                       // the pole vector control
    bool visible = true;
};
struct RigState { std::vector<RigControl> controls; bool on = true; int sel = -1; bool show = true; };
// custom control shapes (shape 11, "Custom (CVs)"): loops of CVs in the control's own unit space, drawn as
// Maya-style cubic curves (the curve passes near, not through, the CVs) or as straight lines between them
struct CVLoop { std::vector<Vec3> p; bool closed = true; bool linear = false; };
inline std::map<int, std::vector<CVLoop>> g_ctrlCVs;
inline RigState g_rig;
inline Vec3 g_rigForward(0, 0, 1);   // the way the character being rigged faces (knee poles go this way, elbow poles the other)
// Rig Builder extras (kept beside RigControl so older saved rigs still load)
struct RigControlX {
    int kind = 0;
                                   // 5 face driver (ribbon), 6 eye aim (sub: -1 master, else the eye joint node), 7 eyelid, 8 IK foot
    int sub = 0;
    float ikfk = 1.0f;             // IK handle: 1 IK, 0 FK (keyable "ikfk")
    int fk[3] = { -1, -1, -1 };
    int spaces[4] = { -1, -1, -1, -1 };
    float space = 0;               // which space (keyable "space", stepped)
    int ribbon = -1; float u = 0;  // face driver: which ribbon, where along it (0..1)
    int segA = -1, segB = -1;      // bend: the segment's joints (nodes)
    float roll = 0;
    int joint2 = -1;               // eyelid / foot: a second node (lid joint / ball joint)
    Mat4 rest = Mat4::identity();  // the control's rest world (drivers measure their move from here)
    float pad[4] = { 0, 0, 0, 0 };
};
inline std::vector<RigControlX> g_rigX;
// offset groups (Maya's zero / offset group above each control): where a control's channels read zero.
// A control's world = its parent's world * zero * local, so a built rig's controls start at 0 0 0.
inline std::vector<Mat4> g_ctrlZero;
// General constraints (Maya's parent / point / orient / scale / aim): any joint, control or mesh follows
// one or more targets, blended by weight. References keep a name so they survive renumbering.
struct RigRef { int kind = -1; int index = -1; char name[64] = {}; };   // kind: 0 joint (node), 1 control, 2 mesh
struct RigConstraint {
    int type = 0;                 // 0 parent, 1 point, 2 orient, 3 scale, 4 aim
    RigRef driven;
    RigRef tgt[4];
    float w[4] = { 1, 1, 1, 1 };
    Mat4 off[4];                  // maintain offset: the driven's place relative to each target when made
    int nT = 0;
    int maintain = 1;
    int aimAxis = 0, upAxis = 1;  // 0..5: +X +Y +Z -X -Y -Z
    int on = 1;
    int pad = 0;
};
inline std::vector<RigConstraint> g_constraints;
// Set Driven Key: a driver channel drives a driven channel through key pairs (linear between, held past the ends)
struct RigSDK { char driver[96] = {}; char driven[96] = {}; int n = 0; float dv[12] = {}; float v[12] = {}; int on = 1; };
inline std::vector<RigSDK> g_sdks;
// selection mask (Rig workspace): a click on the body picks the mesh too (for painting its weights), not just controls
inline bool g_rigPickMeshes = false;
inline const Mat4& ctrlZero(int i) { static const Mat4 I = Mat4::identity(); return i >= 0 && i < (int)g_ctrlZero.size() ? g_ctrlZero[i] : I; }
// how each control looks (beside RigControl so older saved rigs still load)
// (and its animator attributes: fingers on a hand settings control, reverse-foot pivots on an IK foot)
struct RigLook {
    float opacity = 1.0f; float width = 1.0f;
    float off[3] = { 0, 0, 0 };    // the shape drawn this far from the pivot (control's own space)
    int xray = -1;                 // drawn through meshes: -1 by kind (poles, bends, feet), 0 no, 1 yes
    float fist = 0, cup = 0, spread = 0, relax = 0;           // hand settings control (0..10)
    float bank = 0, heelTwist = 0, toeTwist = 0, toeTap = 0;  // IK foot (degrees)
    int flipCurl = 0;              // curl the other way (a hand whose palm the rig guessed wrong)
    float scl[3] = { 1, 1, 1 };    // the shape stretched along the control's own axes (boxes)
    // (1.1 beta 3)
    float rot[3] = { 0, 0, 0 };    // the shape turned (degrees, control space) - its pivot and the joint stay
    int stretch = 0;               // IK limb: stretches past its length to reach the handle
    float upperLen = 1, lowerLen = 1;   // IK limb: the upper / lower bone's length (x)
    float spare2[4] = { 0, 0, 0, 0 };   // 0 ball roll, 1 toe roll, 2 heel roll (IK foot)
    // (1.1 beta 4)
    float fingerCurl[5] = { 0, 0, 0, 0, 0 };   // hand settings: thumb, index, middle, ring, pinky (0..10, like Fist)
    float spare3[3] = { 0, 0, 0 };
};
// the 1.1 beta 3 layout (everything up to spare2)
struct RigLookV3 {
    float opacity, width, off[3]; int xray; float fist, cup, spread, relax, bank, heelTwist, toeTwist, toeTap; int flipCurl; float scl[3];
    float rot[3]; int stretch; float upperLen, lowerLen; float spare2[4];
};
// the 1.1 beta 2 layout (read from scenes saved then)
struct RigLookV2 { float opacity, width, off[3]; int xray; float fist, cup, spread, relax, bank, heelTwist, toeTwist, toeTap; int flipCurl; float scl[3]; };
// the controls as triangles for the renderer: depth tested, and on top (x-ray)
inline std::vector<OverlayVertex> g_ctrlTris, g_ctrlTrisTop;
// the IK spine curves (drawn faintly)
inline std::vector<std::vector<Vec3>> g_spineCurves;
inline std::vector<RigLook> g_rigLook;
inline RigLook& rigLook(int i) { if (i >= (int)g_rigLook.size()) g_rigLook.resize(i + 1); return g_rigLook[i]; }
// twist joints: take a share of the end joint's twist around the bone
struct RigTwist { int node = -1, start = -1, end = -1; float t = 0.5f; int mode = 0; Mat4 restLocal = Mat4::identity(); };
// face ribbons (lips, brows): joints along a curve follow the drivers around them, like point-on-curve
struct RigRibbon { std::vector<int> joints; std::vector<float> ju; std::vector<Mat4> restLocal; std::vector<int> drivers; std::vector<float> du; };
// IK spine: joints along a curve from the hips control through the mid to the chest
struct RigSpineIK { std::vector<int> joints; int hips = -1, mid = -1, chest = -1; std::vector<Mat4> rest; };
// corrective joints (_cor): take part of a joint's turn and push out as it bends, so elbows, knees,
// chest and back keep their volume
// Two kinds, as in the Biped Rig Builder (Jigsaw) rig:
//  mode 0 pivot: rides on `parent` (thigh for the knee) and turns about the pivot joint (the knee) by a share
//         of the pivot's bend - Maya's half-way pivot (point constraint 0.5 / 0.5 between rest and now)
//  mode 1 anchor: its spot blends between where `parent` (the chest) and `pivot` (the upper arm) carry it
//         (pec, lat, chest: 0.8 / 0.2), turning with the parent
struct RigCorrective {
    int node = -1;      // the _cor joint
    int parent = -1;    // the joint it rides on
    int pivot = -1;     // the joint whose turn drives it
    int child = -1;     // the pivot's child (measures the bend)
    float follow = 0.5f;   // share of the pivot's turn (mode 0) / of the pivot's carry (mode 1)
    float push = 0;        // metres it moves out of the bend per 90 degrees (- into the crease)
    Mat4 restLocal = Mat4::identity();    // rest, relative to parent
    int mode = 0;
    Mat4 restLocal2 = Mat4::identity();   // rest, relative to pivot (mode 1)
    // driven range (Maya: set driven key min / max): at rest the joint sits where it was built; at `maxAngle`
    // degrees of the pivot's bend it has moved by `move` (metres: out from the body, up, forward - carried by
    // its parent) and grown by `bulge` (1 = none). In between it blends; past it, it holds.
    float maxAngle = 90.0f;
    float move[3] = { 0, 0, 0 };
    float bulge = 1.0f;
    float spare[4] = { 0, 0, 0, 0 };
};
// the 1.1 beta layout (saved under "RCOR")
struct RigCorrectiveV1 { int node, parent, pivot, child; float follow, push; Mat4 restLocal; int mode; Mat4 restLocal2; };
inline std::vector<RigCorrective> g_correctives;
// more controls picked with Shift / Ctrl + click (g_rig.sel is the one the gizmo sits on)
inline std::vector<int> g_rigMulti;
// Curves (Maya: CV / EP curves): drawn in the viewport, then used as control shapes, motion paths,
// spline IK and point-on-curve (lips, brows - a ribbon). Smooth curves pass through their points.
struct RigCurve {
    std::string name = "curve";
    std::vector<Vec3> pts;          // in the space of what carries each point (its control, else the curve's parent)
    std::vector<int> cvCtrl;        // per point: the control carrying it (-1: the curve's parent)
    int parentCtrl = -1;            // the curve rides on this control ...
    int parentNode = -1;            // ... or this joint (else it stays in the world)
    bool closed = false, smooth = true, visible = true;
    bool asShape = false;           // it's parentCtrl's shape (drawn and picked as the control)
    float color[3] = { 0.35f, 0.85f, 1.0f };
    int owner = 0;
};
// spline IK: a joint chain laid along a curve
struct RigCurveIK { int curve = -1; std::vector<int> joints; bool stretch = true; };
// point on curve: a joint follows the curve's move at the spot nearest it
struct RigCurveAttach { int curve = -1; int node = -1; float u = 0; Vec3 restPos; };
// motion path: a control rides along a curve (keyable "pathU", 0..1)
struct RigCurvePath { int ctrl = -1; int curve = -1; float u = 0; bool follow = true; };
inline std::vector<RigCurve> g_curves;
inline std::vector<RigCurveIK> g_curveIKs;
inline std::vector<RigCurveAttach> g_curveAttach;
inline std::vector<RigCurvePath> g_curvePaths;
inline int g_curveSel = -1;
inline std::vector<RigTwist> g_twists;
inline std::vector<RigRibbon> g_ribbons;
inline std::vector<RigSpineIK> g_spineIKs;   // one per rigged character
// Physics edit mode and the ragdoll
struct PhysEdit { bool editMode = false; int body = -1; };   // body: index into bodyCapsules()
inline PhysEdit g_pe;
struct RagdollJoint { int joint = -1; int parent = -1; float limit = 45.0f; float radius = 0.05f; };   // parent: index into the list
struct Ragdoll {
    bool on = false;
    int startFrame = 0;
    bool selfCollision = true;
    float damping = 0.02f, limitScale = 1.0f, stiffness = 1.0f;
    std::vector<RagdollJoint> joints;
    std::map<int, std::vector<Vec3>> cache;     // frame -> particle positions (the frame before is kept for velocity)
    std::vector<Vec3> rest;                     // start pose positions
    std::vector<Mat4> startPose;                // node worlds at the start (directions to turn from)
    int lastFrame = -1;
};
inline Ragdoll g_rd;
inline int g_pulledCam = -2;

RenderSettings lightsForModel(const App& app, const RenderSettings& in, float turntableDegrees);
void addGlowLights(App& app, RenderSettings& s);
int attachKeyIndex(const Mesh& m, double frame);
Mat4 attachParent(const std::vector<Mat4>& W, int node);
Mat4 attachXform(const Mesh& m, const std::vector<Mat4>& W, double frame);
Mesh::AttachKey& attachKeyAt(Mesh& m, int frame);
void attachToSocket(App& app, int mi, int si, int frame);
void socketMoved(App& app, int si, const Mat4& oldOffset);
RigControlX& rx(int i);
// The selected control's look and attributes (Scene panel > Properties, Rigging Toolkit)
void rigControlProperties(App& app);
// The Scene panel's "Rig controls" rows
void rigControlsTree(App& app);
void rigExtrasClear();
// Several characters can carry a Rig Builder rig: each control knows its character (0 main, k + 1 added k)
int ctrlOwner(int i);
void setCtrlOwner(int i, int owner);
// The scene inserted a node at atNode and a joint at atJoint (Scene::addJointNode): rig data follows
void rigNodesInserted(App& app, int atNode, int atJoint);
// Removes one character's controls, twists, ribbons and spine IK (keys of the others are kept)
void rigRemoveOwner(App& app, int owner);
// Bakes the playing clip onto the rig's controls (owner -1: all of them; else that character's, over its clip)
void bakeClipToRig(App& app, int owner);
void pushView(App& app);
void pullView(App& app);
int cutCameraAt(const App& app, double t);   // the camera a cut picks at t: user camera index, or 1000 + file camera
void setViewCam(App& app, int i, bool byHand = true);
void computePose(App& app, double time, float turntableDegrees);
void updateBounds(App& app);
void simulate(App& app, double dt, bool reset);
int frameOf(const App& app, double t);
void clearSimCache(App& app);
void simulateLive(App& app, double dt, bool jumped);
void startBake(App& app);
void stepBake(App& app);
std::vector<DrawInstance> buildInstances(App& app, bool includeSnapshots = true);
void sceneLoaded(App& app);
void clearKeys(App& app);
void loadFile(App& app, const std::string& path);
void loadDemo(App& app, bool cloth);
