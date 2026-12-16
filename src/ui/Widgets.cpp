#include <cmath>
// Shared widgets: labelled rows, sections, icons, eyedropper, workspaces.
#include "StagerApp.h"
#include "../app/Picking.h"

// "icon  text", or just "text" without the icon font. Ring buffer: ImGui copies labels right away.
const char* IL(const char* icon, const char* text) {
    static std::string ring[24];
    static int k = 0;
    std::string& s = ring[k++ % 24];
    s = g_icons ? std::string(icon) + "  " + text : std::string(text);
    return s.c_str();
}

static const char* chevron() { return g_icons ? " " IC_CHEVRON : " v"; }

bool g_compact = true;   // Compact layout (Preferences): Toolbag-style dense panels
static float g_themeDpi = 1.0f;
void reapplyTheme() { applyTheme(g_themeDpi); }

// Neutral off-grey theme in the spirit of Blender.
void applyTheme(float dpi) {
    g_themeDpi = dpi;
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 4; st.ChildRounding = 4; st.FrameRounding = 4; st.PopupRounding = 4;
    st.ScrollbarRounding = 6; st.GrabRounding = 4; st.TabRounding = 4;
    st.WindowBorderSize = 1; st.ChildBorderSize = 0; st.FrameBorderSize = 0; st.PopupBorderSize = 1; st.TabBorderSize = 0;
    if (g_compact) {
        st.WindowPadding = ImVec2(5, 5); st.FramePadding = ImVec2(5, 1);
        st.ItemSpacing = ImVec2(5, 2); st.ItemInnerSpacing = ImVec2(4, 3);
    } else {
        st.WindowPadding = ImVec2(8, 8); st.FramePadding = ImVec2(7, 2);
        st.ItemSpacing = ImVec2(7, 5); st.ItemInnerSpacing = ImVec2(5, 4);
    }
    st.IndentSpacing = 8; st.ScrollbarSize = 12; st.GrabMinSize = 10;
    st.WindowMinSize = ImVec2(280, 90);
    st.DockingSeparatorSize = 2;
    st.SeparatorTextBorderSize = 1;
    st.SeparatorTextPadding = ImVec2(0, 4);
    st.WindowMenuButtonPosition = ImGuiDir_None;
    st.WindowTitleAlign = ImVec2(0, 0.5f);

    applyThemeColors(g_theme);

    st.ScaleAllSizes(dpi);
    st.FontScaleDpi = dpi;
}

// Colour themes (View > Theme). Each is a handful of base colours; the rest is derived from them.
void applyThemeColors(int theme) {
    struct Th { int win, frame, menu, header, tab, border, accent, accentHi, text; };
    static const Th th[kThemeCount] = {
        { 0x303030, 0x484848, 0x232323, 0x3d3d3d, 0x232323, 0x1a1a1a, 0x4772b3, 0x5680c2, 0xececec },   // Studio Grey (Blender-like)
        { 0x262626, 0x3a3a3a, 0x1b1b1b, 0x333333, 0x1b1b1b, 0x121212, 0xc98a32, 0xdc9c45, 0xe6e6e6 },   // Charcoal (Marmoset-like)
        { 0x22252b, 0x353a45, 0x191b20, 0x2d313a, 0x191b20, 0x111317, 0x3d8bfd, 0x5c9dff, 0xe3e7ef },   // Midnight
        { 0x2e2b28, 0x47423d, 0x211f1d, 0x3a3632, 0x211f1d, 0x161412, 0xd9823b, 0xe8954f, 0xeee8e2 },   // Warm Graphite
    };
    const Th& t = th[std::clamp(theme, 0, kThemeCount - 1)];
    auto g = [](int hex, float a = 1.0f) {
        return ImVec4(((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a);
    };
    auto shade = [](ImVec4 c, float k) { return ImVec4(std::min(1.0f, c.x * k), std::min(1.0f, c.y * k), std::min(1.0f, c.z * k), c.w); };
    const ImVec4 win = g(t.win), frame = g(t.frame), accent = g(t.accent), accentHi = g(t.accentHi);
    ImVec4* c = ImGui::GetStyle().Colors;
    c[ImGuiCol_Text] = g(t.text);                c[ImGuiCol_TextDisabled] = shade(g(t.text), 0.58f);
    c[ImGuiCol_WindowBg] = win;                  c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(shade(win, 0.66f).x, shade(win, 0.66f).y, shade(win, 0.66f).z, 0.98f);
    c[ImGuiCol_Border] = g(t.border);            c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = frame;                 c[ImGuiCol_FrameBgHovered] = shade(frame, 1.18f);
    c[ImGuiCol_FrameBgActive] = shade(frame, 1.32f);
    c[ImGuiCol_TitleBg] = g(t.menu);             c[ImGuiCol_TitleBgActive] = g(t.menu); c[ImGuiCol_TitleBgCollapsed] = g(t.menu);
    c[ImGuiCol_MenuBarBg] = g(t.menu);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = shade(frame, 1.25f); c[ImGuiCol_ScrollbarGrabHovered] = shade(frame, 1.45f); c[ImGuiCol_ScrollbarGrabActive] = shade(frame, 1.65f);
    c[ImGuiCol_CheckMark] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_SliderGrab] = accent;             c[ImGuiCol_SliderGrabActive] = accentHi;
    c[ImGuiCol_Button] = shade(frame, 1.08f);    c[ImGuiCol_ButtonHovered] = shade(frame, 1.32f);
    c[ImGuiCol_ButtonActive] = accent;
    c[ImGuiCol_Header] = g(t.header);            c[ImGuiCol_HeaderHovered] = shade(g(t.header), 1.18f); c[ImGuiCol_HeaderActive] = accent;
    c[ImGuiCol_Separator] = shade(g(t.header), 0.95f); c[ImGuiCol_SeparatorHovered] = accent; c[ImGuiCol_SeparatorActive] = accentHi;
    c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0); c[ImGuiCol_ResizeGripHovered] = accent;  c[ImGuiCol_ResizeGripActive] = accentHi;
    c[ImGuiCol_Tab] = g(t.tab);                  c[ImGuiCol_TabHovered] = g(t.header);
    c[ImGuiCol_TabSelected] = win;               c[ImGuiCol_TabSelectedOverline] = g(0xff9f1c);
    c[ImGuiCol_TabDimmed] = g(t.tab);            c[ImGuiCol_TabDimmedSelected] = win;
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_DockingPreview] = ImVec4(accent.x, accent.y, accent.z, 0.5f); c[ImGuiCol_DockingEmptyBg] = shade(win, 0.6f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.5f); c[ImGuiCol_NavCursor] = accent;
    c[ImGuiCol_PlotHistogram] = accent;          c[ImGuiCol_PlotLines] = accent;
    kLabelText = shade(g(t.text), 0.74f);
    kSectionHeader = shade(g(t.header), 1.07f);
    kSectionHeaderHover = shade(g(t.header), 1.18f);
    kSectionBody = shade(win, 0.82f);
}

// Workspace layouts, Marmoset-style: the Scene (tree + Properties) on the left, the viewport in the
// middle, one job-specific column on the right. Render, Lighting, Viewport and Physics settings are
// pages of the Scene's Properties (click their row under Stage), so they don't need panels of their own.
void buildDefaultLayout(ImGuiID dock) {
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
    const int w = g_workspace;
    const bool animate = w == 2, model = w == 1, texture = w == 3, rig = w == 7, sim = w == 6, stage = w == 0, render = w == 4, shade = w == 5;
    ImGuiID center = dock;
    // Stage: lots of room - the viewport, the Scene on the right (the other panels as tabs behind it)
    ImGuiID left = stage ? 0 : ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, (model || texture) ? 0.17f : 0.19f, nullptr, &center);
    ImGuiID right = animate || texture ? 0 : ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.205f, nullptr, &center);
    // the bottom strip only when there's something to put in it (Stage: an animated scene)
    const bool wantBottom = g_layoutWantsTimeline || animate;
    ImGuiID bottom = 0;
    if (wantBottom) {
        if (animate) bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.36f, nullptr, &center);
        else {
            // just tall enough for the timeline's rows: the ruler (Stage), plus keys and tangents (Rig)
            const ImGuiStyle& st = ImGui::GetStyle();
            const float fs = ImGui::GetFontSize();
            const float rows = fs * 1.9f + (rig ? ImGui::GetFrameHeight() + st.ItemSpacing.y : 0.0f);
            const float h = rows + st.WindowPadding.y * 2 + ImGui::GetFrameHeight() + 6.0f;   // + its tab
            const float total = ImGui::GetMainViewport()->WorkSize.y;
            bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, std::clamp(h / std::max(1.0f, total), 0.05f, 0.3f), nullptr, &center);
        }
    }
    // left: the Scene. Right: the job's panel first (Materials / Modeling / Rigging), then Lighting and Render as tabs
    ImGui::DockBuilderDockWindow("###outliner", left ? left : right);
    if (model) { ImGui::DockBuilderDockWindow("###modeling", right); ImGui::DockBuilderDockWindow("###materials", right); }
    else if (rig) ImGui::DockBuilderDockWindow("###rigging", right);
    else if (sim) ImGui::DockBuilderDockWindow("###physics", right);
    else if (render) ImGui::DockBuilderDockWindow("###render", right);
    else if (right) ImGui::DockBuilderDockWindow("###materials", right);
    for (const char* id : { "###lights", "###camera", "###render", "###physics", "###visuals" }) ImGui::DockBuilderDockWindow(id, right ? right : left);
    if (texture) {
        ImGuiID uv = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.50f, nullptr, &center);
        ImGui::DockBuilderDockWindow("###uveditor", uv);
    }
    if (animate) {
        ImGuiID below = ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Down, 0.70f, nullptr, &bottom);
        ImGui::DockBuilderDockWindow("###timeline", bottom);
        ImGui::DockBuilderDockWindow("###graph", below);
        ImGui::DockBuilderDockWindow("###sequencer", below);
    } else if (bottom) {
        ImGui::DockBuilderDockWindow("###timeline", bottom);
        ImGui::DockBuilderDockWindow("###sequencer", bottom);
        ImGui::DockBuilderDockWindow("###graph", bottom);
    }
    ImGui::DockBuilderDockWindow("###viewport", center);
    ImGui::DockBuilderFinish(dock);
    g_focusSceneTab = true;   // Scene is the tab that shows
    g_focusTab = model ? "###modeling" : rig ? "###rigging" : sim ? "###physics" : render ? "###render" : shade ? "###materials" : stage ? "###outliner" : right ? "###materials" : nullptr;
    g_focusTabFrames = 4;   // and the job's panel on the right
}

// Each workspace shows only the panels for that job (Window menu brings any back).
// Older layouts (Rendering, Lighting, Physics) fold into Stage / Animate.
void setWorkspace(App& app, int w) {
    setWorkspacePanels(app, w);
    app.resetLayout = true;
}

void setWorkspacePanels(App& app, int w) {
    g_workspace = w;
    const bool animated = !app.scene.clips.empty() || !app.curves.empty();
    app.showScene = true;
    app.showTimeline = w == 2 || w == 0 || w == 7 || w == 6 || w == 4;   // Stage too (room to key); simulations play on it; renders of a range
    (void)animated;
    g_layoutWantsTimeline = app.showTimeline;
    // each step shows only its panels (the Window menu brings any back)
    app.showLook = w == 0 || w == 5 || w == 4;          // Lighting: stage, shade, render
    app.showCamera = w == 0 || w == 2 || w == 4;        // Camera: stage, animate, render
    app.showExport = w == 4;                            // Render: the render step
    app.showPhysics = w == 6;                           // Simulate: physics, cloth and colliders have their own step
    if (w == 6) app.physics.settings.showColliders = true;
    app.showVisuals = false;
    app.showSequencer = app.showGraph = w == 2;
    app.showModeling = w == 1;
    app.showRigging = w == 7;
    app.showUV = w == 3;
    app.showMaterials = w == 0 || w == 1 || w == 5;
    if (w == 7) app.settings.showJoints = true;
}

// Layout helpers: labels in a left column, values in a right column, help on hover.
static ImVec2 g_labelMin, g_labelMax;

float labelWidth() {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    return std::clamp(ImGui::GetContentRegionAvail().x * 0.40f, 78.0f * dpi, 150.0f * dpi);
}

// Draws "label" in the left column and puts the cursor at the value column (full width).
void leftLabel(const char* label) {
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float w = labelWidth();
    const float x0 = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 q(p.x + w - 6.0f, p.y + ImGui::GetFrameHeight());
    ImGui::PushClipRect(p, q, true);
    ImGui::PushStyleColor(ImGuiCol_Text, kLabelText);
    ImGui::TextUnformatted(label, end);
    ImGui::PopStyleColor();
    ImGui::PopClipRect();
    g_labelMin = p; g_labelMax = q; g_labelPending = true;
    ImGui::SameLine(x0 + w);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

static const char* hiddenId(const char* label) {
    static char buf[4][160];
    static int k = 0;
    char* b = buf[k++ & 3];
    snprintf(b, 160, "##%s", label);
    return b;
}

// Help text on hover (over the widget or its label) instead of "(?)" markers.
void helpMarker(const char* text) {
    bool hover = ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled);
    if (!hover && g_labelPending) {
        float iy = ImGui::GetItemRectMin().y;
        if (iy >= g_labelMin.y - 2 && iy <= g_labelMax.y && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(g_labelMin, g_labelMax))
            hover = true;
    }
    g_labelPending = false;
    if (hover && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

bool lSliderFloat(const char* l, float* v, float a, float b, const char* fmt, ImGuiSliderFlags fl) { leftLabel(l); return ImGui::SliderFloat(hiddenId(l), v, a, b, fmt, fl); }

bool lSliderInt(const char* l, int* v, int a, int b, const char* fmt) { leftLabel(l); return ImGui::SliderInt(hiddenId(l), v, a, b, fmt); }

bool lCombo(const char* l, int* v, const char* const items[], int n) { leftLabel(l); return ImGui::Combo(hiddenId(l), v, items, n); }

bool lBeginCombo(const char* l, const char* preview) { leftLabel(l); return ImGui::BeginCombo(hiddenId(l), preview); }

bool lDragFloat3(const char* l, float* v, float speed, float a, float b, const char* fmt) { leftLabel(l); return ImGui::DragFloat3(hiddenId(l), v, speed, a, b, fmt); }

// A small circular arrow; the space is kept even while it's hidden so the field beside it doesn't jump
bool resetArrow(const char* id, bool show) {
    const float h = ImGui::GetFrameHeight();
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    if (!show) { ImGui::Dummy(ImVec2(h, h)); return false; }
    ImGui::PushID(id);
    const bool hit = ImGui::InvisibleButton("##reset", ImVec2(h, h));
    ImGui::PopID();
    const bool hov = ImGui::IsItemHovered();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = hov ? IM_COL32(255, 214, 90, 255) : IM_COL32(200, 170, 80, 230);
    if (hov) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 25), 3.0f);
    const float r = h * 0.26f;
    dl->PathArcTo(c, r, 3.14159f * 0.15f, 3.14159f * 1.65f, 14);
    dl->PathStroke(col, 0, 1.6f);
    // the arrow head at the arc's start, pointing back round
    const float t = 3.14159f * 0.15f;
    const ImVec2 tip(c.x + std::cos(t) * r, c.y + std::sin(t) * r);
    dl->AddTriangleFilled(ImVec2(tip.x + r * 0.55f, tip.y - r * 0.15f), ImVec2(tip.x - r * 0.45f, tip.y - r * 0.35f), ImVec2(tip.x + r * 0.05f, tip.y + r * 0.6f), col);
    if (hov) ImGui::SetTooltip("Reset to default");
    return hit;
}

bool lSliderFloatR(const char* l, float* v, float def, float a, float b, const char* fmt, ImGuiSliderFlags fl) {
    leftLabel(l);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
    bool ch = ImGui::SliderFloat(hiddenId(l), v, a, b, fmt, fl);
    if (resetArrow(l, std::fabs(*v - def) > 1e-5f)) { *v = def; ch = true; }
    return ch;
}

bool lDragFloat3R(const char* l, float* v, const float* def, float speed, float a, float b, const char* fmt) {
    leftLabel(l);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
    bool ch = ImGui::DragFloat3(hiddenId(l), v, speed, a, b, fmt);
    const bool diff = std::fabs(v[0] - def[0]) + std::fabs(v[1] - def[1]) + std::fabs(v[2] - def[2]) > 1e-5f;
    if (resetArrow(l, diff)) { v[0] = def[0]; v[1] = def[1]; v[2] = def[2]; ch = true; }
    return ch;
}

bool lInputText(const char* l, char* buf, size_t n) { leftLabel(l); return ImGui::InputText(hiddenId(l), buf, n); }

bool lInputInt(const char* l, int* v) { leftLabel(l); return ImGui::InputInt(hiddenId(l), v); }

bool lInputInt2(const char* l, int* v) { leftLabel(l); return ImGui::InputInt2(hiddenId(l), v); }

// Checkboxes sit in the value column with their text on the right (like Blender).
bool lCheckbox(const char* l, bool* v) {
    g_labelPending = false;
    return ImGui::Checkbox(l, v);
}

bool eyedropperActive() { return g_eye.active || g_eye.linger > 0; }

void cancelEyedropper() { g_eye.active = false; g_eye.target = nullptr; g_eye.presetToCustom = nullptr; }

// Small square button with a pipette drawn on it.
static bool eyedropButton(const char* id, float* col, int* presetToCustom) {
    const float h = ImGui::GetFrameHeight();
    bool on = g_eye.active && g_eye.target == col;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    bool clicked = ImGui::Button(id, ImVec2(h, h));
    if (on) ImGui::PopStyleColor();
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float s = (b.x - a.x);
    ImU32 ink = IM_COL32(230, 230, 230, 255);
    ImVec2 tip(a.x + s * 0.24f, b.y - s * 0.24f), top(a.x + s * 0.66f, a.y + s * 0.34f);
    dl->AddLine(tip, top, ink, 2.0f);
    dl->AddCircleFilled(ImVec2(a.x + s * 0.72f, a.y + s * 0.28f), s * 0.13f, ink);
    dl->AddLine(ImVec2(a.x + s * 0.55f, a.y + s * 0.30f), ImVec2(a.x + s * 0.70f, a.y + s * 0.45f), ink, 2.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Eyedropper: click, then click any pixel on the screen.\nEsc or right-click cancels.");
    if (clicked) {
        if (on) cancelEyedropper();
        else { g_eye.active = true; g_eye.target = col; g_eye.presetToCustom = presetToCustom; g_eye.waitRelease = true; }
    }
    return clicked;
}

bool lColor3(const char* l, float* col, int* presetToCustom) {
    leftLabel(l);
    ImGui::PushID(l);
    bool changed = ImGui::ColorEdit3("##c", col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    ImVec2 colorMin = ImGui::GetItemRectMin(), colorMax = ImGui::GetItemRectMax();
    ImGui::SameLine(0, 4);
    eyedropButton("##eye", col, presetToCustom);
    ImGui::PopID();
    (void)colorMin; (void)colorMax;
    ImGui::SameLine(0, 0);
    ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));
    return changed;
}

void eyedropperUpdate() {
    if (g_eye.linger > 0) g_eye.linger--;
    if (!g_eye.active && g_eye.linger == 0) return;
    // Swallow clicks on the app while picking.
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##eyedropper", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::InvisibleButton("##eat", vp->Size);
    ImGui::End();
    if (!g_eye.active) return;

    POINT pt;
    GetCursorPos(&pt);
    HDC dc = GetDC(nullptr);
    COLORREF c = GetPixel(dc, pt.x, pt.y);
    ReleaseDC(nullptr, dc);
    if (c != CLR_INVALID) { g_eye.color[0] = GetRValue(c) / 255.0f; g_eye.color[1] = GetGValue(c) / 255.0f; g_eye.color[2] = GetBValue(c) / 255.0f; }

    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    ImVec2 m = ImGui::GetIO().MousePos;
    float dpi = ImGui::GetStyle().FontScaleDpi;
    ImVec2 a(m.x + 18 * dpi, m.y + 18 * dpi), b(a.x + 34 * dpi, a.y + 34 * dpi);
    fg->AddRectFilled(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), IM_COL32(20, 20, 20, 255), 4);
    fg->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(g_eye.color[0], g_eye.color[1], g_eye.color[2], 1)), 3);
    fg->AddText(ImVec2(b.x + 8 * dpi, a.y + 8 * dpi), IM_COL32(255, 255, 255, 230), "Click to pick  -  Esc cancels");

    bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (g_eye.waitRelease) { if (!down) g_eye.waitRelease = false; }
    else if (down) {
        if (g_eye.target) for (int i = 0; i < 3; i++) g_eye.target[i] = g_eye.color[i];
        if (g_eye.presetToCustom) *g_eye.presetToCustom = 4;
        cancelEyedropper();
        g_eye.linger = 3;
    }
    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) { cancelEyedropper(); g_eye.linger = 3; }
}

// Sections: a regular-grey header, its contents on darker grey.
bool beginSection(const char* label, bool defaultOpen) {
    ImGui::PushStyleColor(ImGuiCol_Header, kSectionHeader);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kSectionHeaderHover);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, kSectionHeaderHover);
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    bool open = ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    if (g_fontBold) ImGui::PopFont();
    ImGui::PopStyleColor(3);
    if (open) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
        ImGui::BeginChild(ImGui::GetID((std::string(label) + "##body").c_str()), ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    }
    return open;
}

void endSection() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

bool subFold(const char* text, bool defaultOpen) {
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.20f, 0.20f, 0.21f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.25f, 0.25f, 0.26f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.25f, 0.25f, 0.26f, 1.0f));
    const bool open = ImGui::TreeNodeEx(text, ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen | (defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0));
    ImGui::PopStyleColor(3);
    if (g_fontBold) ImGui::PopFont();
    return open;
}

void subHeading(const char* text) {
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::SeparatorText(text);
    if (g_fontBold) ImGui::PopFont();
}

void lightUI(const char* name, const char* tip, LightSettings& l) {
    ImGui::PushID(name);
    subHeading(name);
    helpMarker(tip);
    lSliderFloat("Intensity", &l.intensity, 0.0f, 10.0f, "%.2f");
    helpMarker("How bright the light is. 0 turns it off.");
    lSliderFloat("Rotation", &l.yaw, -180.0f, 180.0f, "%.0f deg");
    helpMarker("Where the light sits around the model (0 = in front).");
    lSliderFloat("Height", &l.pitch, -10.0f, 89.0f, "%.0f deg");
    helpMarker("0 = level with the model, 89 = straight overhead.");
    lColor3("Colour", l.color);
    lSliderFloat("Softness", &l.softness, 0.0f, 60.0f, "%.1f deg");
    helpMarker("Size of the light. Bigger = softer shadows (the key light's real-time shadow too; every light when ray traced).");
    ImGui::PopID();
}

// Tooltip for an icon / tool button: "Name|What it does in detail". Hover shows the name straight
// away; holding Ctrl shows the detail too.
void iconTip(const char* tip) {
    if (!tip || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) return;
    const char* bar = std::strchr(tip, '|');
    std::string name = bar ? std::string(tip, bar - tip) : std::string(tip);
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(name.c_str());
    if (bar && bar[1]) {
        if (ImGui::GetIO().KeyCtrl) {
            ImGui::Separator();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
            ImGui::TextDisabled("%s", bar + 1);
            ImGui::PopTextWrapPos();
        } else ImGui::TextDisabled("Hold Ctrl for details");
    }
    ImGui::EndTooltip();
}

// A small pill button; highlighted when "on".
bool toolButton(const char* label, bool on, const char* tip) {
    const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_SliderGrab];
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(accent.x, accent.y, accent.z, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.16f, 0.16f, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.30f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.88f, 0.89f, 0.91f, 1));
    }
    bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(3);
    iconTip(tip);
    return clicked;
}

// Pill button that opens a dropdown underneath it.
bool toolDropdown(const char* label, const char* popupId, const char* tip) {
    std::string text = std::string(label) + chevron();
    bool open = ImGui::IsPopupOpen(popupId);
    if (toolButton(text.c_str(), open, tip)) ImGui::OpenPopup(popupId);
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::SetNextWindowPos(ImVec2(a.x, b.y + 4));
    return ImGui::BeginPopup(popupId);
}

void setActiveOrbit(App& app) { setViewCam(app, -1); }

void pickFileCamera(App& app, int i) {
    setViewCam(app, -1);
    app.activeCamera = (i >= 0 && i < (int)app.scene.cameras.size()) ? i : -1;
}

void frameJoint(App& app, int j) {
    if (j < 0 || j >= (int)app.scene.joints.size()) return;
    setActiveOrbit(app);
    app.orbit.target = app.nodeWorld[app.scene.joints[j].node].translation();
}

void addCollider(App& app, int shape) {
    App::Collider c;
    c.shape = shape;
    float r = sceneRadius(app);
    c.radius = r * (shape == 0 ? 0.18f : 0.10f);
    c.halfLength = r * 0.25f;
    Vec3 p = (app.boundsMin + app.boundsMax) * 0.5f;
    p.x += r * 0.6f;
    c.xform = translation(p);
    int n = 1;
    for (const App::Collider& o : app.colliders) if (o.shape == shape) n++;
    c.name = std::string(shape == 0 ? "Sphere collider " : "Capsule collider ") + std::to_string(n);
    app.colliders.push_back(c);
    app.selKind = App::SelCollider;
    app.selIndex = (int)app.colliders.size() - 1;
    app.gizmoOp = 0;
}

void addCameraFromView(App& app) {
    App::UserCamera c;
    if (app.activeCamera >= 0) {
        CameraView cv = buildCamera(app, (float)app.viewportW / app.viewportH);
        Vec3 back(cv.view.m[2][0], cv.view.m[2][1], cv.view.m[2][2]);
        c.orbit = app.orbit;
        c.orbit.distance = std::max(0.1f, length(cv.position - (app.boundsMin + app.boundsMax) * 0.5f));
        c.orbit.target = cv.position - back * c.orbit.distance;
        c.orbit.yaw = std::atan2(back.x, back.z) * 180.0f / kPi;
        c.orbit.pitch = std::asin(std::clamp(back.y, -1.0f, 1.0f)) * 180.0f / kPi;
    } else c.orbit = app.orbit;
    c.name = "Camera " + std::to_string(app.userCameras.size() + 1);
    app.userCameras.push_back(c);
}

// Deletes one item. Meshes are only flagged (they're part of the loaded file), so Undo brings them back.
void deleteOne(App& app, App::SelKind kind, int idx) {
    App::SelKind sk = app.selKind; int si = app.selIndex;
    if (kind == App::SelMesh) {
        if (idx < 0 || idx >= (int)app.scene.meshes.size()) return;
        Mesh& m = app.scene.meshes[idx];
        m.deleted = true; m.visible = false;
        if (idx < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[idx].enabled) { app.physics.clothMeshes[idx].enabled = false; }
        app.physics.markDirty();
        for (App::Group& g : app.groups)
            if (g.kind == App::GroupMeshes) g.members.erase(std::remove(g.members.begin(), g.members.end(), idx), g.members.end());
        return;
    }
    app.selKind = kind; app.selIndex = idx;
    deleteSelectedOne(app);
    app.selKind = sk; app.selIndex = si;
}

void duplicateSelected(App& app) {
    Scene& sc = app.scene;
    std::vector<int> items;
    if (app.selKind == App::SelMesh && app.selIndex >= 0) items.push_back(app.selIndex);
    if (app.multiKind == App::GroupMeshes) for (int k : app.multi) if (std::find(items.begin(), items.end(), k) == items.end()) items.push_back(k);
    if (app.selKind == App::SelGroup && app.selIndex >= 0 && app.selIndex < (int)app.groups.size() && app.groups[app.selIndex].kind == App::GroupMeshes)
        for (int k : app.groups[app.selIndex].members) items.push_back(k);
    if (items.empty()) { showToast(app, "Pick one or more meshes to duplicate (Ctrl+D)"); return; }
    std::vector<int> copies;
    for (int i : items) {
        const int c = sc.duplicateMesh(i);
        if (c < 0) continue;
        copies.push_back(c);
        for (App::Group& g : app.groups) if (g.kind == App::GroupMeshes && std::find(g.members.begin(), g.members.end(), i) != g.members.end()) { g.members.push_back(c); break; }
    }
    if (copies.empty()) return;
    meshesChanged(app);
    app.selKind = App::SelMesh; app.selIndex = copies.front();
    app.multi = copies; app.multiKind = App::GroupMeshes;
    showToast(app, copies.size() == 1 ? "Duplicated: " + sc.meshes[copies.front()].name : "Duplicated " + std::to_string(copies.size()) + " meshes");
}

void deleteSelected(App& app) {
    // Several picked in the Outliner (Ctrl / Shift + click): delete them all, highest index first
    static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
    if (app.multi.size() > 1 && app.multiKind >= 0 && app.multiKind < 5 && kindSel[app.multiKind] == app.selKind) {
        std::vector<int> items = app.multi;
        std::sort(items.rbegin(), items.rend());
        for (int i : items) deleteOne(app, app.selKind, i);
    } else if (app.selKind == App::SelMesh) deleteOne(app, App::SelMesh, app.selIndex);
    else { deleteSelectedOne(app); app.multi.clear(); return; }
    app.multi.clear();
    app.selKind = App::SelNone; app.selIndex = -1;
}

void deleteSelectedOne(App& app) {
    if (app.selKind == App::SelStudioLight) {
        static const int dummy = 0; (void)dummy;
        LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        if (app.selIndex >= 0 && app.selIndex < 3) ls[app.selIndex]->removed = true;
        app.selKind = App::SelNone; app.selIndex = -1;
        return;
    }
    if (app.selKind == App::SelSnapshot && app.selIndex >= 0 && app.selIndex < (int)app.snapshots.size()) {
        app.snapshots.erase(app.snapshots.begin() + app.selIndex);
        groupsItemRemoved(app, App::GroupSnapshots, app.selIndex);
    } else if (app.selKind == App::SelCollider && app.selIndex >= 0 && app.selIndex < (int)app.colliders.size()) {
        app.colliders.erase(app.colliders.begin() + app.selIndex);
        groupsItemRemoved(app, App::GroupColliders, app.selIndex);
    } else if (app.selKind == App::SelLight) { deleteLight(app, app.selIndex); return; }
    else if (app.selKind == App::SelCamera && app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size()) {
        const int gone = app.selIndex;
        pushView(app);
        app.userCameras.erase(app.userCameras.begin() + gone);
        groupsItemRemoved(app, App::GroupCameras, gone);
        // its keys go, the later cameras' keys move down one; cuts to it go, later ones shift
        std::map<std::string, Curve> moved;
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            std::string o, a; splitChan(it->first, o, a);
            if (o.rfind("ucam:", 0) == 0) {
                int i = atoi(o.c_str() + 5);
                if (i > gone) moved["ucam:" + std::to_string(i - 1) + "." + a] = std::move(it->second);
                if (i >= gone) { it = app.curves.erase(it); continue; }
            }
            ++it;
        }
        for (auto& kv : moved) app.curves[kv.first] = std::move(kv.second);
        app.cuts.erase(std::remove_if(app.cuts.begin(), app.cuts.end(), [&](const App::Cut& c) { return c.cam == gone; }), app.cuts.end());
        for (App::Cut& c : app.cuts) if (c.cam > gone && c.cam < 1000) c.cam--;
        if (app.viewCam == gone) app.viewCam = -1; else if (app.viewCam > gone) app.viewCam--;
        g_pulledCam = -2; g_keyDirty = true;
        pullView(app);
    } else if (app.selKind == App::SelGroup && app.selIndex >= 0 && app.selIndex < (int)app.groups.size()) {
        app.groups.erase(app.groups.begin() + app.selIndex);
    } else if (app.selKind == App::SelClip && app.selIndex >= 0 && app.selIndex < (int)app.scene.clips.size()) {
        Scene::Op op; op.type = 5; op.path = "clip:" + app.scene.clips[app.selIndex].name; op.target = 0;
        app.scene.removeClip(app.selIndex);
        app.scene.ops.push_back(op);
        app.timeJumped = true;
    } else if (app.selKind == App::SelExtra && app.selIndex >= 0 && app.selIndex < (int)app.scene.extras.size()) {
        rbRemoveCharacter(app, app.selIndex + 1);
    } else if (app.selKind == App::SelCharacter) {
        rbRemoveCharacter(app, 0);
    } else return;
    app.selKind = App::SelNone; app.selIndex = -1;
}

// Lighting setups only change lights, sky and background - the renderer (real-time / ray traced /
// stylized) and the toon look are chosen separately and stay as they are.
void applyPreset(App& app, int which) {
    g_lastPreset = which;
    RenderSettings& s = app.settings;
    const RenderSettings keep = s;
    switch (which) {
    case 0: presetStudio(s); break;
    case 1: presetDramatic(s); break;
    case 2: presetSoft(s); break;
    case 3: presetAnime(s); break;
    case 4: presetReel(s); break;
    }
    s.mode = keep.mode; s.rayTraced = keep.rayTraced; s.clay = keep.clay; s.textures = keep.textures;
    s.wireframe = keep.wireframe; s.outline = keep.outline; s.outlineWidth = keep.outlineWidth;
    s.outlineEverywhere = keep.outlineEverywhere; s.outlineWobble = keep.outlineWobble; s.outlineWobbleScale = keep.outlineWobbleScale; s.outlineDepthThin = keep.outlineDepthThin;
    std::memcpy(s.toonRimColor, keep.toonRimColor, sizeof(s.toonRimColor)); s.rimSoftness = keep.rimSoftness;
    s.toonTwoTone = keep.toonTwoTone; std::memcpy(s.toonDeepTint, keep.toonDeepTint, sizeof(s.toonDeepTint)); s.toonDeepStart = keep.toonDeepStart;
    s.toonCastDeep = keep.toonCastDeep; s.toonColorBleed = keep.toonColorBleed;
    s.filter = keep.filter; s.filterStrength = keep.filterStrength; s.filterSize = keep.filterSize; s.filterLevels = keep.filterLevels;
    s.bloom = keep.bloom; s.bloomThreshold = keep.bloomThreshold; s.paperGrain = keep.paperGrain; s.inkTint = keep.inkTint;
    std::memcpy(s.filterTint, keep.filterTint, sizeof(s.filterTint));
    s.smear = keep.smear; s.smearStrength = keep.smearStrength; s.smearLength = keep.smearLength; s.smearThreshold = keep.smearThreshold;
    s.smearJagged = keep.smearJagged; s.smearDensity = keep.smearDensity;
    std::memcpy(s.toonShadowTint, keep.toonShadowTint, sizeof(s.toonShadowTint)); std::memcpy(s.outlineColor, keep.outlineColor, sizeof(s.outlineColor));
    s.toonBands = keep.toonBands; s.toonSoftness = keep.toonSoftness; s.toonSpecSoftness = keep.toonSpecSoftness; s.rimWidth = keep.rimWidth;
    s.skyLighting = keep.skyLighting; s.lightsFollowModel = keep.lightsFollowModel; s.lightsFollowCamera = keep.lightsFollowCamera;
    // Lighting setups change only the lights: the background, floor and its shadow stay as they are
    std::memcpy(s.bgTop, keep.bgTop, sizeof(s.bgTop)); std::memcpy(s.bgBottom, keep.bgBottom, sizeof(s.bgBottom));
    s.vignette = keep.vignette; s.bgPreset = keep.bgPreset; s.hdriBackground = keep.hdriBackground;
    std::memcpy(s.floorColor, keep.floorColor, sizeof(s.floorColor));
    s.floorStyle = keep.floorStyle; s.floorLines = keep.floorLines; s.floorPool = keep.floorPool; s.floorTile = keep.floorTile;
    s.floorFog = keep.floorFog; s.atmosphere = keep.atmosphere; s.floorMatch = keep.floorMatch;
    s.groundShadow = keep.groundShadow; s.groundShadowOpacity = keep.groundShadowOpacity; s.grid = keep.grid;
    // a setup is a starting point: its lights become ordinary scene lights you can move, aim, size, retype, delete
    convertStudioLights(app);
}

// One studio light back to the last preset's values (the rest of the look is left alone)
void resetStudioLight(App& app, int i) {
    RenderSettings keep = app.settings;
    applyPreset(app, g_lastPreset);
    LightSettings fresh = i == 0 ? app.settings.key : i == 1 ? app.settings.fill : app.settings.rim;
    app.settings = keep;
    (i == 0 ? app.settings.key : i == 1 ? app.settings.fill : app.settings.rim) = fresh;
}

// a gear (eight teeth, a ring and a hole) centred exactly on c - font glyphs sit off centre in their boxes
void drawGear(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    for (int k = 0; k < 8; k++) {
        const float ang = k * 3.14159265f / 4.0f, ca = std::cos(ang), sa = std::sin(ang);
        const float w = r * 0.26f, r0 = r * 0.70f, r1 = r * 1.06f;
        const ImVec2 q[4] = { ImVec2(c.x + ca * r0 - sa * w, c.y + sa * r0 + ca * w), ImVec2(c.x + ca * r1 - sa * w, c.y + sa * r1 + ca * w),
                              ImVec2(c.x + ca * r1 + sa * w, c.y + sa * r1 - ca * w), ImVec2(c.x + ca * r0 + sa * w, c.y + sa * r0 - ca * w) };
        dl->AddConvexPolyFilled(q, 4, col);
    }
    dl->AddCircle(c, r * 0.62f, col, 24, r * 0.34f);
}

// Outlines as the person sees them: on in the Stylized renderer, or in every renderer when asked for
bool outlinesShown(const RenderSettings& s) { return s.outline && (s.mode == 1 || s.outlineEverywhere); }
void setOutlines(RenderSettings& s, bool on) { s.outline = on; if (s.mode != 1 && on) s.outlineEverywhere = true; }

// Hold B and move the mouse sideways (a button held or not): the brush grows / shrinks (Maya's B + drag).
// The brush stays where it was when B went down, so it's easy to judge.
static ImVec2 g_brushAnchor;
static bool g_brushHeld = false;
bool brushResizeDrag(float& radius, float lo, float hi) {
    if (!ImGui::IsKeyDown(ImGuiKey_B) || ImGui::GetIO().WantTextInput) { g_brushHeld = false; return false; }
    if (!g_brushHeld) { g_brushHeld = true; g_brushAnchor = ImGui::GetIO().MousePos; }
    radius = std::clamp(radius * std::exp(ImGui::GetIO().MouseDelta.x * 0.01f), lo, hi);
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    return true;
}
// where the brush is drawn while B resizes it (else the mouse)
ImVec2 brushCursorPos() { return g_brushHeld && ImGui::IsKeyDown(ImGuiKey_B) ? g_brushAnchor : ImGui::GetIO().MousePos; }
