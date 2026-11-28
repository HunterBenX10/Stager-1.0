#pragma once
// Marking menu, cloth weight and skin weight painting.

// Marking menu (Maya): hold the right mouse button over an object, flick or move onto an item,
// let go to run it. Compass items around the mouse, a list of tools under the south item.
// A quick right-click (no hold) opens the full context menu instead.
struct MarkingMenu { bool open = false; ImVec2 at; double t0 = 0; };

void markingMenuPress(App& app, ImVec2 at);
void markingMenu(App& app);
int smearSet(const Mesh& m);
float paintWeight(App& app, int mi, size_t v);
void setPaintWeight(App& app, int mi, size_t v, float w);
void startPaint(App& app, int mi, int target = 0);
void endPaint(App& app);
bool paintViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void componentOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam);
void paintPanel(App& app, ImVec2 origin);
bool nearestVertex(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mouse, int excludeInst, int excludeMesh, Vec3& out);
