#pragma once
// Ray picking against meshes, joints, lights and helpers.

extern const char* kMaterialPresets[];

bool rayTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t);
void mouseRay(const CameraView& cam, float nx, float ny, Vec3& o, Vec3& d);
Capsule colliderWorld(const App& app, const App::Collider& c);
bool rayCapsule(const Vec3& o, const Vec3& d, const Capsule& k, float& t);
void meshWorldPoints(App& app, int mi, std::vector<Vec3>& out);
void pick(App& app, const CameraView& cam, float nx, float ny, int& outInstance, int& outMesh);
void assignDroppedMaterial(App& app, int mi, int mat, int index);
void dropPreset(App& app, int mi, int preset, int index);
float sceneRadius(const App& app);
Vec3 yawPitchDir(float yawDeg, float pitchDeg);
void dirYawPitch(const Vec3& d, float& yawDeg, float& pitchDeg);
Vec3 sunHandlePos(const App& app, const Vec3& pointDir);
LightSettings* studioLight(App& app, int i);
int convertStudioLights(App& app);   // a setup's key / fill / rim -> ordinary scene lights
void lightFromGizmo(App& app);
std::string withCommas(unsigned long long v);
size_t sceneVertexCount(const App& app);
bool selectionMatrices(App& app, Mat4*& xform, Mat4& anchor);
extern bool g_lightDragging;
