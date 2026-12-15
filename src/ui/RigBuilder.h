#pragma once
// Rig Builder: modules, guides, skeleton and control generation, sockets.

// Rig Builder. Like AccuRIG / Auto-Rig Pro, but modular:
//   1. Guides: a template of circles (spine, neck / head, arms, hands, legs, face, extra chains) fitted to
//      the mesh, dragged into place in the front / side views (mirrored left <-> right).
//   2. Build: joints from the guides (Unreal names, twist joints, face joints), skin bound by distance.
//   3. Controls: global, COG, IK or FK spine, neck / head (space switch), arms and legs with FK + IK
//      (IK/FK blend, pole, space switch, bendy mid controls, foot roll), fingers, face (jaw, eye aim, lids,
//      brow and lip ribbons, cheeks, nose), extra chains.
enum RBModType { RBSpine = 0, RBNeck, RBArm, RBHand, RBLeg, RBFace, RBChain, RBModCount };
struct RBGuide { std::string name; Vec3 pos; int parent = -1; int mirror = -1; int side = 0; int mod = -1; bool face = false; };
struct RBModule {
    int type = 0, side = 0;            // side: 0 centre, 1 left, 2 right
    bool on = true;
    int count = 3;                     // spine / neck joints, chain length
    int twist = 2;                     // twist joints per segment (arms / legs)
    bool bendy = false, ikfk = true;   // bendy mid controls: off unless asked for
    uint8_t spineMode = 2;             // spine: 0 FK, 1 IK (hips / mid / chest), 2 both (FK controls carry the IK ones)
    bool fingers[5] = { true, true, true, true, true };
    bool ikFingers = false;            // hand: an IK handle per finger too (FK / IK blend like the arms)
    bool metacarpals = true;           // hand: a palm bone before each finger's 3 joints (Jigsaw: index_meta_l)
    std::string name;
    std::string parentGuide;           // chain: what it hangs from
};
struct RigBuilder {
    std::vector<RBGuide> g;
    std::vector<RBModule> mods;
    bool editing = false, symmetry = true, show = true;
    float guideSize = 1.0f;
    int hover = -1, drag = -1, sel = -1;   // sel: the guide with the move gizmo (W)
    Vec3 dragPlaneN, dragOff;
    float height = 1.8f;
    Vec3 origin = Vec3(0, 0, 0);       // where the template's (0, 0, 0) went (the fit)
    bool bindSkin = true;
    bool useFileSkeleton = true;       // rig the character's own skeleton (from its file) instead of building new joints
    int firstAddedNode = -1;           // joints the builder added (saved with the stage)
    // world: for an added character, in that character's own space; owner: 0 main, k + 1 added k
    struct Added { std::string name; int parent = -1; Mat4 world; int opPos = 0; int owner = 0; };
    std::vector<Added> added;
    std::vector<int> retired;          // joints of the old skeleton, set aside when the rig was built
};

bool guideViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void rbMatchIKtoFK(App& app, int ik);
void rbMatchFKtoIK(App& app, int ik);
void rbSetSpace(App& app, int i, int slot);
void rigBuilderPanel(App& app);
void rbReadJoint(App& app, const std::string& v);
void rbVisit(App& app, Archive& ar);
void g_rbResetAdded();
void rbWriteOps(App& app, FILE* f, const std::function<std::string(const std::string&)>& ref);
// The Rig builder's options, saved with the scene as opt.rb.* lines
void rbWriteOptions(FILE* f);
bool rbReadOption(const std::string& k, const std::string& v);
void rbResetAll();
bool rbGuideSelected();
// Outliner > Delete on a whole character: its rig and skeleton go, its meshes are deleted (Undo brings it back)
void rbRemoveCharacter(App& app, int owner);
// The Rig Builder works on this character (0 main, k + 1 added k)
void rbSetTarget(App& app, int owner);
bool socketOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void socketsPanel(App& app);
void rbAnimationButtons(App& app);
