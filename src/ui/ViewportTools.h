#pragma once
// Ray tracing toggle, smooth preview, vertex snapping.

void setRayTraced(App& app, bool on);
void rayTracingPopup(App& app);
void syncSubdivision(App& app);
void forEachPosedMesh(App& app, const std::function<void(int inst, int mesh, const std::vector<Vec3>& pos)>& fn);
void restPositions(App& app, int mi, std::vector<Vec3>& pos);
