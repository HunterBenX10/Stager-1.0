#pragma once
// Viewport: drawing, navigation, selection and the transform gizmo.

extern const char* kRoleNames[];

int shadingMode(const RenderSettings& s);
void setShadingMode(RenderSettings& s, int m);
void setSmoothPreview(App& app, int level);
bool isMeshCollider(const App& app, int mi);
void setMeshCollider(App& app, int mi, bool on);
void viewportWindow(App& app);
void frameSelected(App& app);
// Maya's free rotate: drag inside the rotate gizmo (off the rings) to turn `world` freely around its
// centre (trackball). busy: the mouse is over / dragging it. Returns true when it turned this frame.
bool freeRotate(App& app, ImDrawList* dl, const CameraView& cam, ImVec2 origin, Mat4& world, int id, bool hovered, bool ringBusy, bool& busy);
bool freeRotateCore(App& app, const CameraView& cam, ImVec2 origin, const Mat4& world);
