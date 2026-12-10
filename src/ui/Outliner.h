#pragma once
// Outliner and Details panels.

// Outliner + Details
inline int g_selJoint = -1;
// the Scene panel's look: rows one step in from their headings; picked rows in the accent blue
inline constexpr float kOutlinerStep = 14.0f;
inline const ImVec4 kOutlinerSel(0.20f, 0.36f, 0.58f, 1.0f), kOutlinerSelHover(0.25f, 0.43f, 0.68f, 1.0f);
// the Scene panel's search (lower case): rows whose names don't hold it hide
inline std::string g_sceneFilter;
inline bool sceneFilterHides(const char* name) {
    if (g_sceneFilter.empty() || !name) return false;
    std::string n = name; for (char& ch : n) ch = (char)std::tolower((unsigned char)ch);
    return n.find(g_sceneFilter) == std::string::npos;
}
// One outliner row: icon + name, with optional eye / lock toggles on the right.
struct ClipPayload { const Scene* scene; int clip; };   // drag a clip (Outliner, Sequencer palette)

const char* selectionName(const App& app);
void selectItem(App& app, App::SelKind k, int i);
void makeMeshCloth(App& app, int mi);
void addMenuItems(App& app);
bool inMulti(const App& app, int kind, int idx);
void newGroup(App& app, int kind, const std::vector<int>& items);
void outlinerWindow(App& app);
// Shows a Stage settings page in the Scene panel's Properties: 0 Render, 1 Lighting & sky, 2 Viewport, 3 Physics
void openStagePage(App& app, int page);
