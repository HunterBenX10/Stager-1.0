#pragma once
// Timeline, range slider, key toolbar and camera shake.

int playStartFrame(const App& app);
int playEndFrame(const App& app);
float dockMinSize(ImGuiDockNode* n, int axis);
void timelineWindow(App& app);
