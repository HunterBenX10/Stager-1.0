#pragma once
#include <set>
#include <functional>
#include <string>
// Rig controls, constraints, IK and skin binding.

inline std::vector<Mat4> g_ctrlWorld;
inline float g_ctrlThick = 1.0f;

bool bindSkin(App& app, int mi);
void unbindSkin(App& app, int mi);
// a mesh's weights by joint name, so a rebuilt skeleton can take them back (painting kept across Rebuild rig)
struct SkinByName { size_t nv = 0; std::vector<std::vector<std::pair<std::string, float>>> w; std::vector<Vec3> pos; std::set<std::string> names; };
bool skinSaveByName(App& app, int mi, SkinByName& out);
bool skinRestoreByName(App& app, int mi, int owner, const SkinByName& in, float cell = 0.01f, bool nearestOnly = false);
struct RigCorrective;
struct RigSpineIK;
int spineCog(const RigSpineIK& sp);
float correctiveDrive(const Scene& sc, const std::vector<Mat4>& W, const RigCorrective& cr);
Vec3 correctiveMoveWorld(const Scene& sc, const std::vector<Mat4>& W, const RigCorrective& cr);
Mat4 rotBetween(Vec3 a, Vec3 b);
Mat4 orthoNormal(Mat4 m);
Mat4 ctrlParentWorld(int i);
void rigControlWorlds();
bool ctrlTouches(int i, const std::function<bool(const Vec3&)>& inside);
void nodeOrder(const Scene& sc);
void setNodeWorld(const Scene& sc, std::vector<Mat4>& W, int node, const Mat4& nw);
void rigApply(App& app, std::vector<Mat4>& W);
void sideColor(int side, float* c);
int addControl(App& app, int node, int con, int shape, float size, const char* suffix = "ctrl");
int addLocator(const char* name, const Vec3& pos, int shape, float size, const float* col, int parent);
void quickAutoRigOnBuilt(App& app);
bool copySkinFromMesh(App& app, int dst, int src);   // Maya Copy Skin Weights (closest point on surface)
void rebindCharacter(App& app, int owner);   // heat map the body, clothes copy it
int characterBodyMesh(const App& app, int owner, int exclude = -1);
int addIK(App& app, int upper, int lower, int end, float size, int parent, int bend = 0);   // bend: 1 knee (pole in front), -1 elbow (behind), 0 guess
bool rigViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
bool rigKeys(App& app);
void riggingWindow(App& app);
int addFingerAttrCtrl(App& app, int hand, int side, float H);
void rigModeHidden(std::vector<char>& hid);
bool ctrlDrawnOnTop(int i);
bool ctrlDrawnOnTopDefault(int i);
void ctrlBoxLook(int i, const Vec3& half, const Vec3& worldOff);
// Curves (Curves.cpp)
void curvesUpdate(App& app, const std::vector<Mat4>& W);
bool curvePathFrame(int ctrl, Mat4& out);
void curvesApplyIK(App& app, std::vector<Mat4>& W);
void curvesApplyAttach(App& app, std::vector<Mat4>& W);
bool curveViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void curvesPanel(App& app);
void curvesPathProperties(App& app, int ctrl);
void curvesRemapControls(const std::vector<int>& map);
void curvesNodesInserted(int atNode);
void curvesRemoveOwner(App& app, int owner);
void curvesVisit(Archive& ar);
float* curvePathU(int ctrl);
void overlayStrip(const CameraView& cam, int viewportH, std::vector<OverlayVertex>& out, const Vec3& a, const Vec3& b, float px, const float* col);
void inbetweenPanel(App& app);
int handSwitchIK(int ctrl);
void rigLookPolish(App& app, float H);
void ctrlWorldAligned(int i);
void afterRigBuilt(App& app);
void afterAnimationImported(App& app);
bool rigInMulti(int i);
void rigPick(int i);
extern bool g_editShape;
Mat4 shapeMatrix(const RigLook& lk);
void poleFollowsFoot(int ik, int cog);
void ctrlOffsetWorld(int i, const Vec3& w);
void rigMirrorBehavior(int first);
void rigFreezeOffsets(int first);
void rigSetHinges(App& app, int first);
void hingeLimit(int i, Mat4& local);
void rigSelectAllControls();
bool bindSkinToJoint(App& app, int mi, int joint);
int addControl(App& app, int node, int con, int shape, float size, const char* suffix);
extern std::map<int, Mat4> g_ctrlOverride;
bool constraintsApply(App& app, std::vector<Mat4>& W, int drivenKind);
void constraintsPanel(App& app);
void constraintsVisit(Archive& ar);
void drivenKeysApply(App& app);
void drivenKeysPanel(App& app);
void drivenKeysVisit(Archive& ar);
