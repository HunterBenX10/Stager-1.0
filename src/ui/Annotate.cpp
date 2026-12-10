// Annotate (like Epic Pen): draw over the whole window with the mouse or a pen tablet - notes on a pose,
// arcs to hit, spacing marks for a review. The ink lives on the screen, over every panel, until cleared.
// Ctrl+Shift+D (or View > Annotate) turns the pen on / off; while it's on the app underneath doesn't take
// clicks. Ctrl+Z takes the last stroke back, C clears, Esc puts the pen down (the ink stays).
#include "StagerApp.h"
#include "imgui_internal.h"

namespace {
struct Stroke { std::vector<ImVec2> pts; ImU32 col; float width; };
std::vector<Stroke> g_strokes;
bool g_penOn = false;
int g_penCol = 0;
float g_penWidth = 4.0f;
bool g_drawing = false;
const ImU32 kCols[6] = { IM_COL32(255, 60, 60, 255), IM_COL32(255, 210, 40, 255), IM_COL32(60, 220, 90, 255),
                         IM_COL32(60, 170, 255, 255), IM_COL32(255, 255, 255, 255), IM_COL32(20, 20, 20, 255) };
}

bool annotateOn() { return g_penOn; }
void annotateToggle() { g_penOn = !g_penOn; g_drawing = false; }
void annotateClear() { g_strokes.clear(); g_drawing = false; }
bool annotateHasInk() { return !g_strokes.empty(); }

static void drawStroke(ImDrawList* dl, const Stroke& s) {
    if (s.pts.empty()) return;
    if (s.pts.size() == 1) { dl->AddCircleFilled(s.pts[0], s.width * 0.5f, s.col); return; }
    dl->AddPolyline(s.pts.data(), (int)s.pts.size(), s.col, ImDrawFlags_None, s.width);
    // round ends and joints
    dl->AddCircleFilled(s.pts.front(), s.width * 0.5f, s.col);
    dl->AddCircleFilled(s.pts.back(), s.width * 0.5f, s.col);
}

void annotateFrame(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_D, false)) annotateToggle();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    if (g_penOn) {
        // a clear window over everything that takes the mouse, so the pen doesn't click the app underneath
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::SetNextWindowBgAlpha(0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##annotate", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBackground);
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        ImGui::SetCursorScreenPos(vp->Pos);
        ImGui::InvisibleButton("##ink", vp->Size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool active = ImGui::IsItemActive();
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            g_strokes.push_back({ { io.MousePos }, kCols[g_penCol], g_penWidth * dpi });
            g_drawing = true;
        }
        if (g_drawing && active && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !g_strokes.empty()) {
            Stroke& s = g_strokes.back();
            const ImVec2 l = s.pts.back();
            if (std::hypot(io.MousePos.x - l.x, io.MousePos.y - l.y) > 1.5f * dpi) s.pts.push_back(io.MousePos);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_drawing = false;
        // right-click: take the last stroke back
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !g_strokes.empty()) g_strokes.pop_back();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, true) && !g_strokes.empty()) g_strokes.pop_back();
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) annotateClear();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) g_penOn = false;
        for (int k = 0; k < 6; k++) if (!io.KeyCtrl && ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + k), false)) g_penCol = k;
        if (io.MouseWheel != 0) g_penWidth = std::clamp(g_penWidth * std::pow(1.15f, io.MouseWheel), 1.0f, 40.0f);
        ImGui::End();
        ImGui::PopStyleVar(2);
    }
    // the ink, over everything
    ImDrawList* fg = ImGui::GetForegroundDrawList(vp);
    for (const Stroke& s : g_strokes) drawStroke(fg, s);
    if (!g_penOn) return;
    // the pen's tip
    fg->AddCircle(io.MousePos, g_penWidth * dpi * 0.5f + 1.5f * dpi, kCols[g_penCol], 0, 1.5f * dpi);
    // a small palette at the top centre
    const float h = 30 * dpi, sw = 22 * dpi, gap = 6 * dpi;
    const char* help = "Pen: draw  |  1-6 colour  |  wheel size  |  right-click / Ctrl+Z undo  |  C clear  |  Esc done (ink stays)";
    const float tw = ImGui::CalcTextSize(help).x;
    const float W = 6 * (sw + gap) + gap + tw + 16 * dpi;
    const ImVec2 p0(vp->Pos.x + (vp->Size.x - W) * 0.5f, vp->Pos.y + 64 * dpi);
    fg->AddRectFilled(p0, ImVec2(p0.x + W, p0.y + h), IM_COL32(30, 30, 34, 230), 6 * dpi);
    for (int k = 0; k < 6; k++) {
        const ImVec2 a(p0.x + gap + k * (sw + gap), p0.y + (h - sw) * 0.5f);
        fg->AddRectFilled(a, ImVec2(a.x + sw, a.y + sw), kCols[k], 4 * dpi);
        if (k == g_penCol) fg->AddRect(ImVec2(a.x - 2 * dpi, a.y - 2 * dpi), ImVec2(a.x + sw + 2 * dpi, a.y + sw + 2 * dpi), IM_COL32(255, 255, 255, 255), 5 * dpi, 0, 2 * dpi);
    }
    fg->AddText(ImVec2(p0.x + gap + 6 * (sw + gap) + 8 * dpi, p0.y + (h - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(220, 220, 225, 255), help);
    (void)app;
}
