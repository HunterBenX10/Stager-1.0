#pragma once
// Viewport camera: lens, framing and the per-frame camera build.

inline bool g_graphHovered = false;   // the Graph Editor has F / A of its own

float fovFromFocal(float mm);
CameraView buildCamera(App& app, float aspect);
void frameCamera(App& app);
void frameBox(App& app, Vec3 mn, Vec3 mx);
