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
