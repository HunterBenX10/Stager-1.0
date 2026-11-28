#pragma once
// Collider drawing / picking, ragdoll controls and viewport cameras.

// Live: the ragdoll simulates in real time from the pose it started in (Unreal's Simulate), Ctrl+drag pulls it
struct RagdollLive { bool on = false; std::vector<Vec3> P, prev; int grab = -1; Vec3 target; float depth = 0; };
inline RagdollLive g_rl;
// drawing the colliders as soft capsules, and picking them
struct ViewCap { Vec3 a, b; float r; int kind; int index; float depth; bool off; };

void ragdollApply(App& app, double time, std::vector<Mat4>& W);
bool physicsOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void physicsEditPanel(App& app);
void cameraOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam);
