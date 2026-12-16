#pragma once
// Shared widgets: labelled rows, sections, icons, eyedropper, workspaces.

// Panel colours
// Panel colours: set by the theme (applyThemeColors)
inline ImVec4 kLabelText(0.72f, 0.72f, 0.72f, 1.0f);
inline ImVec4 kSectionHeader(0.255f, 0.255f, 0.255f, 1.0f);
inline ImVec4 kSectionHeaderHover(0.30f, 0.30f, 0.30f, 1.0f);
inline ImVec4 kSectionBody(0.155f, 0.155f, 0.155f, 1.0f);
inline int g_theme = 0;
inline const char* const kThemeNames[] = { "Studio Grey", "Charcoal", "Midnight", "Warm Graphite" };
inline constexpr int kThemeCount = 4;
void applyThemeColors(int theme);

// UI
// Small icons from the Segoe icon font that ships with Windows 10 (Segoe MDL2 Assets)
// and Windows 11 (Segoe Fluent Icons). If neither is found, labels show without icons.
#define IC_FOLDER "\xEE\xA2\xB7"
#define IC_EDIT "\xEE\x9C\x8F"
#define IC_ADD "\xEE\x9C\x90"
#define IC_VIEW "\xEE\xA2\x90"
#define IC_HELP "\xEE\xA2\x97"
#define IC_LIST "\xEE\xA3\xBD"
#define IC_LIGHT "\xEE\x9C\x86"
#define IC_COLOR "\xEE\x9E\x90"
#define IC_BOLT "\xEE\xA5\x85"
#define IC_CAMERA "\xEE\x9C\xA2"
#define IC_PLAY "\xEE\x9D\xA8"
#define IC_PAUSE "\xEE\x9D\xA9"
#define IC_EYE "\xEE\x9E\xB3"
#define IC_PICTURE "\xEE\xA2\xB9"
#define IC_UNDO "\xEE\x9E\xA7"
#define IC_REDO "\xEE\x9E\xA6"
#define IC_DELETE "\xEE\x9D\x8D"
#define IC_SETTINGS "\xEE\x9C\x93"
#define IC_VIDEO "\xEE\x9C\x94"
#define IC_PEOPLE "\xEE\x9C\x96"
#define IC_LAYERS "\xEE\xA0\x9E"
#define IC_CHEVRON "\xEE\x9C\x8D"
inline int g_ctxStudio = 0;
inline int g_deleteMaterial = -1;
inline bool g_showSplash = true;                // the start-up splash (Help > Splash screen)
inline bool g_layoutWantsTimeline = false;   // the layout being built has a bottom strip for the timeline
inline bool g_focusSceneTab = false;
inline const char* g_focusTab = nullptr;       // (kept a few frames: a tab that appears later would take the front otherwise)
inline int g_focusTabFrames = 0;
// a settings tab to bring to the front
inline int g_lastPreset = 0;   // the lighting setup last applied
inline bool g_overlayGizmoBusy = false;
// Workspaces (tabs at the top left, like Marmoset): panel layouts for different jobs.
// Indices are kept from older versions (saved settings); Rendering / Lighting / Physics (4-6) now fold
// into Stage and Animate, whose settings are pages of the Scene panel.
inline const char* kWorkspaces[] = { "Stage", "Model", "Animate", "UV", "Render", "Shade", "Simulate", "Rig" };
inline const int kWorkspaceCount = 8;
// listed in pipeline order
inline const int kWorkspaceOrder[kWorkspaceCount] = { 0, 1, 3, 5, 7, 2, 6, 4 };   // the steps, in order: import & stage, model, UV, shade, rig, animate, simulate, render
inline bool g_labelPending = false;
// Eyedropper: pick a colour from anywhere on the screen.
struct Eyedropper {
    bool active = false;
    float* target = nullptr;
    int* presetToCustom = nullptr;   // background colours: switch the preset to "Custom"
    bool waitRelease = true;
    int linger = 0;                  // keep swallowing clicks for a couple of frames after picking
    float color[3] = { 0, 0, 0 };
};
inline Eyedropper g_eye;
inline const char* kFilterNames[] = { "None", "Painterly (Kuwahara)", "Halftone", "Posterize", "Ink & paper", "Comic dots" };
inline const char* kPresetNames[] = { "Studio", "Dramatic", "Soft", "Anime", "Reel" };
inline const int kPresetCount = 5;
inline const char* kPresetTips[] = {
    "Neutral grey studio with three-point lighting.",
    "Dark, contrasty: strong key and rim, very little fill.",
    "Bright and soft: low contrast, soft shadows.",
    "Flat, bright anime lighting on a sky-coloured background (pairs well with the Stylized renderer).",
    "Game-animation reel: a lit grid floor in a navy studio."
};

const char* IL(const char* icon, const char* text);
void applyTheme(float dpi);
void reapplyTheme();          // after switching Compact layout
extern bool g_compact;       // Compact layout: smaller type, tight rows (Preferences > Interface)
void buildDefaultLayout(ImGuiID dock);
void setWorkspace(App& app, int w);
void setWorkspacePanels(App& app, int w);   // which panels show, without rebuilding the layout
float labelWidth();
void leftLabel(const char* label);
void helpMarker(const char* text);
bool lSliderFloat(const char* l, float* v, float a, float b, const char* fmt = "%.2f", ImGuiSliderFlags fl = 0);
bool lSliderInt(const char* l, int* v, int a, int b, const char* fmt = "%d");
bool lCombo(const char* l, int* v, const char* const items[], int n);
bool lBeginCombo(const char* l, const char* preview);
bool lDragFloat3(const char* l, float* v, float speed, float a, float b, const char* fmt);
// The same with a reset arrow on the right (Unreal: Reset to Default) - shown while the value isn't its default
bool resetArrow(const char* id, bool show);
bool lSliderFloatR(const char* l, float* v, float def, float a, float b, const char* fmt = "%.2f", ImGuiSliderFlags fl = 0);
bool lDragFloat3R(const char* l, float* v, const float* def, float speed, float a, float b, const char* fmt);
bool lInputText(const char* l, char* buf, size_t n);
bool lInputInt(const char* l, int* v);
bool lInputInt2(const char* l, int* v);
bool lCheckbox(const char* l, bool* v);
bool eyedropperActive();
void cancelEyedropper();
bool lColor3(const char* l, float* col, int* presetToCustom = nullptr);
void eyedropperUpdate();
bool beginSection(const char* label, bool defaultOpen = true);
void endSection();
void subHeading(const char* text);
// a sub-section that folds (arrow + bold title, a flat band): true while open; remembers its state
bool subFold(const char* text, bool defaultOpen);
void lightUI(const char* name, const char* tip, LightSettings& l);
void iconTip(const char* tip);
bool toolDropdown(const char* label, const char* popupId, const char* tip);
bool toolButton(const char* label, bool on, const char* tip);
void setActiveOrbit(App& app);
void pickFileCamera(App& app, int i);
void frameJoint(App& app, int j);
void addCollider(App& app, int shape);
void addCameraFromView(App& app);
void deleteOne(App& app, App::SelKind kind, int idx);
void deleteSelected(App& app);
// Ctrl+D: copies of the picked meshes, in place (Maya), each in the same character / group; the copies get picked
void duplicateSelected(App& app);
void deleteSelectedOne(App& app);
void applyPreset(App& app, int which);
void resetStudioLight(App& app, int i);
void drawGear(ImDrawList* dl, ImVec2 c, float r, ImU32 col);
bool outlinesShown(const RenderSettings& s);
void setOutlines(RenderSettings& s, bool on);
bool brushResizeDrag(float& radius, float lo, float hi);
ImVec2 brushCursorPos();
int timelineLastFrame(const App& app);

// Annotate (Epic Pen style ink over the window)
bool annotateOn();
void annotateToggle();
void annotateClear();
bool annotateHasInk();
struct App;
void annotateFrame(App& app);
