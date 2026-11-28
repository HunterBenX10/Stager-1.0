#pragma once
// Outliner and Details panels.

// Outliner + Details
inline int g_selJoint = -1;
// One outliner row: icon + name, with optional eye / lock toggles on the right.
struct ClipPayload { const Scene* scene; int clip; };   // drag a clip (Outliner, Sequencer palette)

const char* selectionName(const App& app);
void selectItem(App& app, App::SelKind k, int i);
void makeMeshCloth(App& app, int mi);
void addMenuItems(App& app);
bool inMulti(const App& app, int kind, int idx);
void newGroup(App& app, int kind, const std::vector<int>& items);
void outlinerWindow(App& app);
