#pragma once
// Keyframe channels: map "<object>.<attribute>" ids to the values they drive.

// Channels of the selection: (id, label). Nothing selected: the view camera.
struct ChanInfo { std::string id; const char* label; };

Mat4* chanMatrix(App& app, const std::string& obj);
int trsIndex(const std::string& a);
void splitChan(const std::string& id, std::string& obj, std::string& attr);
void matrixTRS(const Mat4& m, float trs[9]);
Mat4 trsMatrix(const float trs[9]);
// With a rotate order (0 xyz .. 5 zyx, see kRotOrderNames)
void matrixTRS(const Mat4& m, float trs[9], int order);
Mat4 trsMatrix(const float trs[9], int order);
extern const char* const kRotOrderNames[6];
int chanRotOrder(const std::string& obj);
float* chanFloat(App& app, const std::string& obj, const std::string& a);
bool chanGet(App& app, const std::string& id, float& v);
std::string selChanObject(const App& app);
std::vector<ChanInfo> objectChannels(const std::string& obj);
std::string chanLabel(const std::string& id);
float unwrapNear(float v, float ref);
void eulerFilter(float rot[3], const float ref[3], int order);   // Maya's Euler filter: the solution nearest ref
double keyFrameTime(const App& app, double t);
void updateKeyRange(App& app);
void setKey(App& app, const std::string& id, double t);
void keyObject(App& app, const std::string& obj, int which /* -1 all, 0 t, 1 r, 2 s */);
bool objectHasKeys(const App& app, const std::string& obj);
void evalKeys(App& app, double t);
void applyMultiDelta(App& app, const Mat4& delta);
void applyGroupDelta(App& app, const Mat4& delta);
void groupsItemRemoved(App& app, int kind, int index);
void toGL(const Mat4& m, float* out);
Mat4 fromGL(const float* in);
