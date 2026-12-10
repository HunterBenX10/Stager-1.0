#pragma once
// Rig controls, constraints, IK and skin binding.

inline std::vector<Mat4> g_ctrlWorld;
inline float g_ctrlThick = 1.0f;

bool bindSkin(App& app, int mi);
void unbindSkin(App& app, int mi);
Mat4 rotBetween(Vec3 a, Vec3 b);
Mat4 orthoNormal(Mat4 m);
Mat4 ctrlParentWorld(int i);
void rigControlWorlds();
void nodeOrder(const Scene& sc);
void setNodeWorld(const Scene& sc, std::vector<Mat4>& W, int node, const Mat4& nw);
void rigApply(App& app, std::vector<Mat4>& W);
void sideColor(int side, float* c);
int addControl(App& app, int node, int con, int shape, float size, const char* suffix = "ctrl");
int addLocator(const char* name, const Vec3& pos, int shape, float size, const float* col, int parent);
int addIK(App& app, int upper, int lower, int end, float size, int parent);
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
