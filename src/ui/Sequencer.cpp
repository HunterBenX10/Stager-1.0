// Sequencer: clip tracks and camera cuts.
#include "StagerApp.h"

// Sequencer: stitch clips on a character's track (like Unreal's Sequencer)
static int g_seqChar = 0;

static int g_seqSel = -1;

// Sequencer view: seconds at the left edge, zoom (pixels per second; 0 = fit the whole track)
static double g_seqView0 = 0, g_seqPxPerSec = 0;

static int g_seqDrag = 0;

static int g_seqDragItem = -1;

static float g_seqDragX = 0;

static double g_seqDragView0 = 0;

static Scene::SeqItem g_seqDragOrig;

static double g_seqDragOrigLen = 0;

// Drop a clip at time t: onto a clip swaps it, on empty track adds one there.
static void seqAddAt(Scene& sc, int clip, double t) {
    Scene::SeqItem it;
    it.clip = clip;
    it.start = std::max(0.0, t);
    it.blend = 0;
    sc.sequence.push_back(it);
    g_seqSel = (int)sc.sequence.size() - 1;
    sc.sequenceOn = true;
}

static void seqSort(Scene& sc) {
    std::vector<int> order(sc.sequence.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.sequence[a].start < sc.sequence[b].start; });
    std::vector<Scene::SeqItem> s2;
    int sel = -1;
    for (size_t k = 0; k < order.size(); k++) { s2.push_back(sc.sequence[order[k]]); if (order[k] == g_seqSel) sel = (int)k; }
    sc.sequence.swap(s2);
    g_seqSel = sel;
}

void sequencerWindow(App& app) {
    if (!app.showSequencer) return;
    if (!ImGui::Begin(IL(IC_PLAY, "Sequencer###sequencer"), &app.showSequencer)) { ImGui::End(); return; }
    const float fs = ImGui::GetFontSize();
    ImGuiIO& io = ImGui::GetIO();
    Scene& root = app.scene;
    if (app.selKind == App::SelExtra && app.selIndex >= 0) g_seqChar = app.selIndex + 1;
    if (app.selKind == App::SelCharacter) g_seqChar = 0;
    if (g_seqChar > (int)root.extras.size() || (g_seqChar > 0 && (!root.extras[g_seqChar - 1].scene || root.extras[g_seqChar - 1].removed))) g_seqChar = 0;
    Scene& sc = g_seqChar == 0 ? root : *root.extras[g_seqChar - 1].scene;
    sc.updateSequence();
    if (g_seqSel >= (int)sc.sequence.size()) g_seqSel = -1;
    bool changed = false;
    const double fps = std::max(1.0, root.fps);
    auto snapFrame = [&](double t) { return std::round(t * fps) / fps; };
    // header: whose track, on / off, length, view
    {
        std::string who = g_seqChar == 0 ? (root.displayName.empty() ? std::string("Character") : root.displayName) : root.extras[g_seqChar - 1].name;
        ImGui::SetNextItemWidth(fs * 11);
        if (ImGui::BeginCombo("##seqchar", who.c_str())) {
            if (ImGui::Selectable(root.displayName.empty() ? "Character" : root.displayName.c_str(), g_seqChar == 0)) { g_seqChar = 0; g_seqSel = -1; }
            for (int k = 0; k < (int)root.extras.size(); k++) {
                if (root.extras[k].removed) continue;
                ImGui::PushID(k);
                if (ImGui::Selectable(root.extras[k].name.c_str(), g_seqChar == k + 1)) { g_seqChar = k + 1; g_seqSel = -1; }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Play the sequence", &sc.sequenceOn)) { changed = true; app.playStart = app.playEnd = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On: this character plays the clips on the track.\nOff: it plays the single clip picked in the Timeline.");
        ImGui::SameLine();
        int lenF = (int)std::lround(std::max(sc.sequenceLength(), sc.sequenceRange) * fps);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Length");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 5.5f);
        if (ImGui::DragInt("##seqlen", &lenF, 1.0f, 1, 100000, "%d f")) { sc.sequenceRange = lenF / fps; changed = true; app.playStart = app.playEnd = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The track's length in frames. Make it longer to leave room,\nor drag the end marker on the track. It never cuts clips off.");
        ImGui::SameLine();
        if (ImGui::Button("Fit")) { g_seqPxPerSec = 0; g_seqView0 = 0; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Show the whole track.\nZoom: Ctrl + mouse wheel. Scroll: mouse wheel or middle-drag.");
        ImGui::SameLine();
        if (ImGui::Button("Import animation...")) { if (g_seqChar == 0) importAnimationDialog(app); else importAnimationForDialog(app, g_seqChar - 1); }
    }
    // clip palette: click to add at the end, or drag onto the track (onto a clip to swap it)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Clips");
        const float right = ImGui::GetWindowContentRegionMax().x + ImGui::GetWindowPos().x;
        for (int c = 0; c < (int)sc.clips.size(); c++) {
            ImGui::PushID(c);
            float w = ImGui::CalcTextSize(sc.clips[c].name.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
            if (ImGui::Button(sc.clips[c].name.c_str())) {
                seqAddAt(sc, c, sc.sequenceLength());
                changed = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Click: add it at the end.\nDrag: drop it anywhere on the track, or onto a clip to swap that clip.");
            if (ImGui::BeginDragDropSource()) {
                ClipPayload pl{ &sc, c };
                ImGui::SetDragDropPayload("STAGER_CLIP", &pl, sizeof(pl));
                ImGui::TextUnformatted(sc.clips[c].name.c_str());
                ImGui::EndDragDropSource();
            }
            ImGui::PopID();
        }
        if (sc.clips.empty()) { ImGui::SameLine(); ImGui::TextDisabled("none yet: import an animation"); }
    }
    // the track
    const double clipsEnd = sc.sequenceLength();
    const double trackEnd = std::max(clipsEnd, sc.sequenceRange);
    const double viewLen = std::max(1.0, trackEnd * 1.15 + 0.5);
    const float rulerH = fs * 1.3f, laneH = fs * 2.6f;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float width = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    if (g_seqPxPerSec <= 0) g_seqView0 = 0;
    const double pps = g_seqPxPerSec > 0 ? g_seqPxPerSec : width / viewLen;
    ImGui::InvisibleButton("##track", ImVec2(width, rulerH + laneH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto xOf = [&](double t) { return p0.x + (float)((t - g_seqView0) * pps); };
    auto tOf = [&](float x) { return g_seqView0 + (x - p0.x) / pps; };
    const float ty = p0.y + rulerH, by = ty + laneH;
    dl->PushClipRect(p0, ImVec2(p0.x + width, by), true);
    dl->AddRectFilled(ImVec2(p0.x, ty), ImVec2(p0.x + width, by), IM_COL32(32, 32, 36, 255), 4);
    // beyond the end: darker
    {
        float xe = xOf(trackEnd);
        if (xe < p0.x + width) dl->AddRectFilled(ImVec2(std::max(p0.x, xe), ty), ImVec2(p0.x + width, by), IM_COL32(20, 20, 22, 255));
    }
    // ruler (frames)
    {
        double f0 = std::max(0.0, std::floor(tOf(p0.x) * fps)), f1 = std::ceil(tOf(p0.x + width) * fps);
        int step = 1;
        while (pps / fps * step < fs * 3.5f) step = step < 5 ? 5 : step * 2;
        for (int f = (int)(f0 / step) * step; f <= (int)f1; f += step) {
            float x = xOf(f / fps);
            dl->AddLine(ImVec2(x, ty - fs * 0.35f), ImVec2(x, ty), IM_COL32(140, 140, 150, 255));
            dl->AddLine(ImVec2(x, ty), ImVec2(x, by), IM_COL32(255, 255, 255, 10));
            char b[16]; snprintf(b, sizeof(b), "%d", f);
            dl->AddText(ImVec2(x + 2, p0.y), IM_COL32(150, 150, 160, 255), b);
        }
    }
    // hover: which clip and which part (edges trim)
    const float edge = std::max(5.0f, fs * 0.4f);
    int hoverItem = -1, hoverPart = 0;
    const ImVec2 mp = io.MousePos;
    if (hovered && mp.y >= ty) {
        for (int i = (int)sc.sequence.size() - 1; i >= 0 && hoverItem < 0; i--) {
            float x0 = xOf(sc.seqItemStart(i)), x1 = xOf(sc.seqItemStart(i) + sc.seqItemLength(i));
            if (mp.x >= x0 - 2 && mp.x <= x1 + 2) {
                hoverItem = i;
                hoverPart = (mp.x - x0 < edge && x1 - x0 > edge * 3) ? 2 : (x1 - mp.x < edge && x1 - x0 > edge * 3) ? 3 : 1;
            }
        }
    }
    const float endX = xOf(trackEnd);
    const bool hoverEnd = hovered && hoverItem < 0 && std::fabs(mp.x - endX) < edge;
    // clips
    static const ImU32 cols[4] = { IM_COL32(70, 120, 200, 255), IM_COL32(200, 120, 60, 255), IM_COL32(80, 160, 110, 255), IM_COL32(160, 90, 180, 255) };
    for (int i = 0; i < (int)sc.sequence.size(); i++) {
        const Scene::SeqItem& it = sc.sequence[i];
        double st = sc.seqItemStart(i), l = sc.seqItemLength(i);
        float x0 = xOf(st), x1 = xOf(st + l);
        ImU32 c = cols[(it.clip < 0 ? 0 : it.clip) % 4];
        dl->AddRectFilled(ImVec2(x0, ty + 3), ImVec2(x1, by - 3), c, 5);
        for (int k = 1; k < it.loops; k++) {
            float xs = xOf(st + l * k / it.loops);
            dl->AddLine(ImVec2(xs, ty + 6), ImVec2(xs, by - 6), IM_COL32(0, 0, 0, 90));
        }
        if (i == hoverItem && hoverPart >= 2) {
            float xe = hoverPart == 2 ? x0 : x1;
            dl->AddRectFilled(ImVec2(xe - 3, ty + 3), ImVec2(xe + 3, by - 3), IM_COL32(255, 255, 255, 120), 2);
        }
        if (i == g_seqSel) dl->AddRect(ImVec2(x0, ty + 2), ImVec2(x1, by - 2), IM_COL32(255, 170, 40, 255), 5, 0, 2.0f);
        std::string name = (it.clip >= 0 && it.clip < (int)sc.clips.size()) ? sc.clips[it.clip].name : "?";
        if (it.loops > 1) name += "  x" + std::to_string(it.loops);
        dl->PushClipRect(ImVec2(x0 + 4, ty), ImVec2(std::max(x0 + 4, x1 - 2), by), true);
        dl->AddText(ImVec2(x0 + 6, ty + laneH * 0.5f - fs * 0.5f), IM_COL32(255, 255, 255, 235), name.c_str());
        dl->PopClipRect();
    }
    // overlaps: they crossfade there
    for (int i = 0; i < (int)sc.sequence.size(); i++)
        for (int j = 0; j < (int)sc.sequence.size(); j++) {
            if (i == j) continue;
            double a0 = sc.seqItemStart(i), a1 = a0 + sc.seqItemLength(i), b0 = sc.seqItemStart(j), b1 = b0 + sc.seqItemLength(j);
            if (!(b0 > a0 || (b0 == a0 && j > i)) || b0 >= a1) continue;
            float x0 = xOf(b0), x1 = xOf(std::min(a1, b1));
            dl->AddRectFilled(ImVec2(x0, ty + 3), ImVec2(x1, by - 3), IM_COL32(255, 255, 255, 45));
            dl->AddLine(ImVec2(x0, by - 4), ImVec2(x1, ty + 4), IM_COL32(255, 255, 255, 150), 1.5f);
            if (x1 - x0 > fs * 2.5f) {
                char b[24]; snprintf(b, sizeof(b), "%d f", (int)std::lround((std::min(a1, b1) - b0) * fps));
                dl->AddText(ImVec2(x0 + 3, by - fs - 3), IM_COL32(255, 255, 255, 200), b);
            }
        }
    if (sc.sequence.empty())
        dl->AddText(ImVec2(p0.x + 10, ty + laneH * 0.5f - fs * 0.5f), IM_COL32(150, 150, 160, 255), "Click a clip above or drag it here: walk, then run, then jump...");
    // the track's end marker (drag to make room)
    dl->AddLine(ImVec2(endX, p0.y), ImVec2(endX, by), hoverEnd || g_seqDrag == 5 ? IM_COL32(255, 255, 255, 230) : IM_COL32(200, 200, 210, 140), 2.0f);
    dl->AddTriangleFilled(ImVec2(endX - 5, p0.y), ImVec2(endX + 5, p0.y), ImVec2(endX, p0.y + 7), IM_COL32(200, 200, 210, 200));
    // playhead
    {
        float x = xOf(app.time);
        dl->AddLine(ImVec2(x, p0.y), ImVec2(x, by), IM_COL32(255, 160, 40, 255), 2.0f);
    }
    // a clip being dragged in: show where it lands
    bool dropOk = false;
    if (const ImGuiPayload* pl = ImGui::GetDragDropPayload()) {
        if (pl->IsDataType("STAGER_CLIP") && hovered) {
            const ClipPayload* cp = (const ClipPayload*)pl->Data;
            dropOk = cp->scene == &sc;
            if (dropOk) {
                if (hoverItem >= 0) {
                    float x0 = xOf(sc.seqItemStart(hoverItem)), x1 = xOf(sc.seqItemStart(hoverItem) + sc.seqItemLength(hoverItem));
                    dl->AddRect(ImVec2(x0, ty + 1), ImVec2(x1, by - 1), IM_COL32(255, 255, 255, 255), 5, 0, 2.5f);
                    dl->AddText(ImVec2(x0 + 6, p0.y), IM_COL32(255, 255, 255, 255), "swap");
                } else {
                    float x = xOf(snapFrame(std::max(0.0, tOf(mp.x))));
                    dl->AddLine(ImVec2(x, ty), ImVec2(x, by), IM_COL32(255, 255, 255, 255), 2.0f);
                }
            }
        }
    }
    dl->PopClipRect();
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_CLIP")) {
            const ClipPayload* cp = (const ClipPayload*)pl->Data;
            if (cp->scene == &sc && cp->clip >= 0 && cp->clip < (int)sc.clips.size()) {
                if (hoverItem >= 0) {
                    Scene::SeqItem& it = sc.sequence[hoverItem];
                    it.clip = cp->clip; it.trimIn = it.trimOut = 0;
                    g_seqSel = hoverItem;
                } else {
                    double t = snapFrame(std::max(0.0, tOf(mp.x)));
                    for (int i = 0; i < (int)sc.sequence.size(); i++) {
                        double e = sc.seqItemStart(i) + sc.seqItemLength(i);
                        if (std::fabs(xOf(e) - mp.x) < fs) t = e;
                    }
                    seqAddAt(sc, cp->clip, t);
                }
                seqSort(sc);
                sc.sequenceOn = true;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }
    // cursors
    if (g_seqDrag == 2 || g_seqDrag == 3 || g_seqDrag == 5 || (g_seqDrag == 0 && ((hoverItem >= 0 && hoverPart >= 2) || hoverEnd))) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    else if (g_seqDrag == 1 || (g_seqDrag == 0 && hoverItem >= 0)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    // zoom and scroll
    if (hovered && io.MouseWheel != 0) {
        if (io.KeyCtrl) {
            double tm = tOf(mp.x);
            double np = std::clamp(pps * std::pow(1.2, io.MouseWheel), 2.0, 4000.0);
            g_seqPxPerSec = np;
            g_seqView0 = std::max(0.0, tm - (mp.x - p0.x) / np);
        } else if (g_seqPxPerSec > 0) {
            g_seqView0 = std::max(0.0, g_seqView0 - io.MouseWheel * width * 0.15 / pps);
        }
    }
    if (hovered && io.MouseWheelH != 0 && g_seqPxPerSec > 0) g_seqView0 = std::max(0.0, g_seqView0 + io.MouseWheelH * width * 0.15 / pps);
    // start a drag
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
        g_seqDrag = 6; g_seqDragX = mp.x; g_seqDragView0 = g_seqView0;
        if (g_seqPxPerSec <= 0) g_seqPxPerSec = pps;
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_seqDragX = mp.x;
        if (hoverItem >= 0 && mp.y >= ty) {
            g_seqDrag = hoverPart;
            g_seqDragItem = hoverItem;
            g_seqSel = hoverItem;
            g_seqDragOrig = sc.sequence[hoverItem];
            g_seqDragOrig.start = sc.seqItemStart(hoverItem);
            g_seqDragOrigLen = sc.seqItemLength(hoverItem);
        } else if (hoverEnd) {
            g_seqDrag = 5;
        } else {
            g_seqDrag = 4;
            if (mp.y >= ty) g_seqSel = -1;
        }
    }
    // dragging
    if (g_seqDrag && (active || ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))) {
        const double dt = (mp.x - g_seqDragX) / pps;
        const bool moved = std::fabs(mp.x - g_seqDragX) > 2;
        if (g_seqDrag == 6) g_seqView0 = std::max(0.0, g_seqDragView0 - dt);
        else if (g_seqDrag == 4) {
            if (!sc.sequence.empty()) {
                if (!sc.sequenceOn) { sc.sequenceOn = true; changed = true; }
                app.time = std::clamp(snapFrame(tOf(mp.x)), 0.0, trackEnd);
                app.playing = false;
            }
        } else if (g_seqDrag == 5) {
            double e = snapFrame(std::max(1.0 / fps, tOf(mp.x)));
            if (std::fabs(e - sc.sequenceRange) > 1e-9) { sc.sequenceRange = e; changed = true; app.playStart = app.playEnd = -1; }
        } else if (moved && g_seqDragItem >= 0 && g_seqDragItem < (int)sc.sequence.size()) {
            Scene::SeqItem& it = sc.sequence[g_seqDragItem];
            const Scene::SeqItem& o = g_seqDragOrig;
            const double full = sc.clipLength(o.clip);
            const double oOut = o.trimOut > 0 ? std::min(o.trimOut, full) : full;
            const double rate = std::max(0.05f, o.speed) / std::max(1, o.loops);
            const double minLen = 1.0 / fps;
            // snapping: to 0, the playhead and other clips' edges (within a few pixels); always to whole frames
            std::vector<double> marks = { 0.0, app.time };
            for (int i = 0; i < (int)sc.sequence.size(); i++) if (i != g_seqDragItem) { marks.push_back(sc.seqItemStart(i)); marks.push_back(sc.seqItemStart(i) + sc.seqItemLength(i)); }
            auto snapEdge = [&](double t, double& best) {
                for (double m : marks) { double d = m - t; if (std::fabs(d * pps) < fs * 0.6f && std::fabs(d) < std::fabs(best)) best = d; }
            };
            const bool noSnap = io.KeyAlt;
            if (g_seqDrag == 1) {
                double s = std::max(0.0, o.start + dt);
                if (!noSnap) {
                    double best = 1e9;
                    snapEdge(s, best); snapEdge(s + g_seqDragOrigLen, best);
                    if (best < 1e8) s += best; else s = snapFrame(s);
                } else s = snapFrame(s);
                it.start = std::max(0.0, s);
            } else if (g_seqDrag == 2) {
                double e = o.start + g_seqDragOrigLen;
                double s = o.start + dt;
                if (!noSnap) { double best = 1e9; snapEdge(s, best); s = best < 1e8 ? s + best : snapFrame(s); } else s = snapFrame(s);
                s = std::clamp(s, std::max(0.0, o.start - o.trimIn / rate), e - minLen);
                it.trimIn = std::clamp(o.trimIn + (s - o.start) * rate, 0.0, oOut - minLen);
                it.start = s;
            } else if (g_seqDrag == 3) {
                double e = o.start + g_seqDragOrigLen + dt;
                if (!noSnap) { double best = 1e9; snapEdge(e, best); e = best < 1e8 ? e + best : snapFrame(e); } else e = snapFrame(e);
                e = std::clamp(e, o.start + minLen, o.start + (full - o.trimIn) / rate);
                double out = o.trimIn + (e - o.start) * rate;
                it.trimOut = out >= full - 1e-6 ? 0.0 : out;
            }
            changed = true;
        }
    }
    if (g_seqDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (g_seqDrag >= 1 && g_seqDrag <= 3) { seqSort(sc); changed = true; }
        g_seqDrag = 0; g_seqDragItem = -1;
    }
    // right-click a clip
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoverItem >= 0) { g_seqSel = hoverItem; ImGui::OpenPopup("##seqitem"); }
    if (ImGui::BeginPopup("##seqitem")) {
        if (g_seqSel >= 0 && g_seqSel < (int)sc.sequence.size()) {
            Scene::SeqItem& it = sc.sequence[g_seqSel];
            if (ImGui::BeginMenu("Change clip")) {
                for (int c = 0; c < (int)sc.clips.size(); c++) {
                    ImGui::PushID(c);
                    if (ImGui::MenuItem(sc.clips[c].name.c_str(), nullptr, it.clip == c)) { it.clip = c; it.trimIn = it.trimOut = 0; changed = true; }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Snap to the clip before")) {
                double e = 0;
                for (int i = 0; i < (int)sc.sequence.size(); i++)
                    if (i != g_seqSel && sc.seqItemStart(i) < sc.seqItemStart(g_seqSel) + 1e-9) e = std::max(e, sc.seqItemStart(i) + sc.seqItemLength(i));
                it.start = e; seqSort(sc); changed = true;
            }
            if (ImGui::MenuItem("Duplicate")) {
                Scene::SeqItem d = it;
                d.start = sc.seqItemStart(g_seqSel) + sc.seqItemLength(g_seqSel);
                sc.sequence.push_back(d);
                g_seqSel = (int)sc.sequence.size() - 1;
                seqSort(sc); changed = true;
            }
            if (ImGui::MenuItem("Reset trim")) { it.trimIn = it.trimOut = 0; changed = true; }
            ImGui::Separator();
            if (ImGui::MenuItem("Remove", "Del")) { sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true; }
        }
        ImGui::EndPopup();
    }
    // Cameras lane (Unreal's Camera Cuts track): which camera we look through, cut by cut
    {
        auto camName = [&](int c) -> std::string {
            if (c >= 1000) return c - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c - 1000].name : std::string("(missing)");
            if (c >= 0) return c < (int)app.userCameras.size() ? app.userCameras[c].name : std::string("(missing)");
            return "Perspective";
        };
        static int cutDrag = -1, cutSel = -1; static float cutGrab = 0; static double cutMenuT = 0;
        if (cutSel >= (int)app.cuts.size()) cutSel = -1;
        const float camH = fs * 1.9f;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Cameras");
        ImGui::SameLine();
        if (ImGui::Checkbox("Use cuts", &app.useCuts)) app.timeJumped = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On: playing / scrubbing switches cameras at each cut.");
        ImGui::SameLine(); ImGui::TextDisabled("right-click the lane: cut to a camera here; drag a cut to move it");
        const ImVec2 c0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##camlane", ImVec2(width, camH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool lh = ImGui::IsItemHovered();
        auto cxOf = [&](double t) { return c0.x + (float)((t - g_seqView0) * pps); };
        auto ctOf = [&](float x) { return g_seqView0 + (x - c0.x) / pps; };
        dl->PushClipRect(c0, ImVec2(c0.x + width, c0.y + camH), true);
        dl->AddRectFilled(c0, ImVec2(c0.x + width, c0.y + camH), IM_COL32(28, 30, 34, 255), 4);
        std::vector<int> order(app.cuts.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return app.cuts[a].frame < app.cuts[b].frame; });
        const double endT = std::max(trackEnd, app.scene.timeEnd());
        int hoverCut = -1;
        static const ImU32 camCols[5] = { IM_COL32(60, 150, 190, 255), IM_COL32(190, 120, 60, 255), IM_COL32(110, 170, 90, 255), IM_COL32(170, 90, 170, 255), IM_COL32(190, 170, 70, 255) };
        for (size_t k = 0; k < order.size(); k++) {
            const App::Cut& c = app.cuts[order[k]];
            const double t0 = c.frame / fps, t1 = k + 1 < order.size() ? app.cuts[order[k + 1]].frame / fps : endT;
            const float x0 = cxOf(t0), x1 = std::max(cxOf(t1), x0 + 4);
            const ImU32 col = camCols[(c.cam + 1 + 5000) % 5];
            dl->AddRectFilled(ImVec2(x0, c0.y + 2), ImVec2(x1 - 1, c0.y + camH - 2), app.useCuts ? col : IM_COL32(70, 72, 80, 255), 4);
            if (order[k] == cutSel) dl->AddRect(ImVec2(x0, c0.y + 1), ImVec2(x1 - 1, c0.y + camH - 1), IM_COL32(255, 170, 40, 255), 4, 0, 2.0f);
            dl->AddLine(ImVec2(x0, c0.y), ImVec2(x0, c0.y + camH), IM_COL32(255, 255, 255, 200), 2.0f);
            dl->PushClipRect(ImVec2(x0 + 3, c0.y), ImVec2(std::max(x0 + 3, x1 - 3), c0.y + camH), true);
            dl->AddText(ImVec2(x0 + 6, c0.y + camH * 0.5f - fs * 0.5f), IM_COL32(255, 255, 255, 235), camName(c.cam).c_str());
            dl->PopClipRect();
            if (lh && io.MousePos.x >= x0 && io.MousePos.x < x1) hoverCut = order[k];
        }
        if (app.cuts.empty()) dl->AddText(ImVec2(c0.x + 8, c0.y + camH * 0.5f - fs * 0.5f), IM_COL32(150, 150, 160, 255), "No cuts: right-click to cut to a camera at that frame");
        { float x = cxOf(app.time); dl->AddLine(ImVec2(x, c0.y), ImVec2(x, c0.y + camH), IM_COL32(255, 160, 40, 255), 2.0f); }
        dl->PopClipRect();
        // drag a cut along (frame steps); click picks it
        if (lh && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoverCut >= 0) { cutSel = cutDrag = hoverCut; cutGrab = io.MousePos.x - cxOf(app.cuts[hoverCut].frame / fps); }
        if (cutDrag >= 0 && cutDrag < (int)app.cuts.size()) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                int f = (int)std::lround(ctOf(io.MousePos.x - cutGrab) * fps);
                f = std::max(0, f);
                if (f != app.cuts[cutDrag].frame) { app.cuts[cutDrag].frame = f; app.timeJumped = true; }
            } else cutDrag = -1;
        }
        if (lh && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { cutMenuT = std::max(0.0, ctOf(io.MousePos.x)); cutSel = hoverCut; ImGui::OpenPopup("##camlanemenu"); }
        if (ImGui::BeginPopup("##camlanemenu")) {
            const int f = (int)std::lround(cutMenuT * fps);
            ImGui::TextDisabled("Frame %d", f);
            auto cutTo = [&](int cam) {
                bool done = false;
                for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = cam; done = true; }
                if (!done) app.cuts.push_back({ f, cam });
                app.useCuts = true; app.timeJumped = true;
            };
            if (ImGui::BeginMenu("Cut to camera here")) {
                if (ImGui::MenuItem("Perspective")) cutTo(-1);
                for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::MenuItem(app.userCameras[k].name.c_str())) cutTo(k); ImGui::PopID(); }
                for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::MenuItem((app.scene.cameras[k].name + " (file)").c_str())) cutTo(1000 + k); ImGui::PopID(); }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("New camera from the view + cut here")) {
                addCameraFromView(app);
                const int k = (int)app.userCameras.size() - 1;
                cutTo(k);
                setViewCam(app, k, false);
                app.useCuts = true;
            }
            if (cutSel >= 0 && cutSel < (int)app.cuts.size()) {
                ImGui::Separator();
                if (ImGui::BeginMenu("Change this shot's camera")) {
                    App::Cut& c = app.cuts[cutSel];
                    if (ImGui::MenuItem("Perspective", nullptr, c.cam == -1)) { c.cam = -1; app.timeJumped = true; }
                    for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::MenuItem(app.userCameras[k].name.c_str(), nullptr, c.cam == k)) { c.cam = k; app.timeJumped = true; } ImGui::PopID(); }
                    for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::MenuItem((app.scene.cameras[k].name + " (file)").c_str(), nullptr, c.cam == 1000 + k)) { c.cam = 1000 + k; app.timeJumped = true; } ImGui::PopID(); }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Go to this cut")) { app.time = app.cuts[cutSel].frame / fps; app.playing = false; app.timeJumped = true; }
                if (ImGui::MenuItem("Delete this cut")) { app.cuts.erase(app.cuts.begin() + cutSel); cutSel = -1; app.timeJumped = true; }
            }
            ImGui::EndPopup();
        }
        if (cutSel >= 0 && lh && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) { app.cuts.erase(app.cuts.begin() + cutSel); cutSel = -1; app.timeJumped = true; }
    }
    if (g_seqSel >= 0 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true;
    }
    // the selected clip's settings
    if (g_seqSel >= 0 && g_seqSel < (int)sc.sequence.size()) {
        Scene::SeqItem& it = sc.sequence[g_seqSel];
        const double clipLen = sc.clipLength(it.clip);
        const int clipFrames = (int)std::lround(clipLen * fps);
        ImGui::Spacing();
        ImGui::SetNextItemWidth(fs * 11);
        if (ImGui::BeginCombo("##seqclip", (it.clip >= 0 && it.clip < (int)sc.clips.size()) ? sc.clips[it.clip].name.c_str() : "?")) {
            for (int c = 0; c < (int)sc.clips.size(); c++) { ImGui::PushID(c); if (ImGui::Selectable(sc.clips[c].name.c_str(), it.clip == c)) { it.clip = c; it.trimIn = it.trimOut = 0; changed = true; } ImGui::PopID(); }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Swap in another animation, in the same place");
        ImGui::SameLine();
        int st = (int)std::lround(sc.seqItemStart(g_seqSel) * fps);
        ImGui::SetNextItemWidth(fs * 5.0f);
        if (ImGui::DragInt("##start", &st, 0.3f, 0, 100000, "at %d")) { it.start = st / fps; changed = true; }
        if (ImGui::IsItemDeactivatedAfterEdit()) seqSort(sc);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The frame it starts on (or drag the clip on the track)");
        ImGui::SameLine();
        int in = (int)std::lround(it.trimIn * fps), out = it.trimOut > 0 ? (int)std::lround(it.trimOut * fps) : clipFrames;
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragInt("##in", &in, 0.3f, 0, std::max(0, out - 1), "in %d")) { it.trimIn = in / fps; changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Trim: the clip's first frame used (or drag the clip's left edge)");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragInt("##out", &out, 0.3f, in + 1, std::max(in + 1, clipFrames), "out %d")) { it.trimOut = out >= clipFrames ? 0.0 : out / fps; changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Trim: the clip's last frame used (or drag the clip's right edge)");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragFloat("##speed", &it.speed, 0.01f, 0.1f, 4.0f, "%.2fx")) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback speed of this clip");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.0f);
        if (ImGui::DragInt("##loops", &it.loops, 0.1f, 1, 50, "x%d")) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Repeat it (a walk cycle 4 times...)");
        ImGui::SameLine();
        if (ImGui::Checkbox("Continue", &it.matchRoot)) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Carry on from where the character is (loops and the clip before),\ninstead of snapping back to where the clip was made.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) { sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true; }
    } else if (!sc.sequence.empty())
        ImGui::TextDisabled("Drag clips to move them, drag their edges to trim. Overlap two clips to blend between them. Right-click a clip for more.");
    if (changed) { app.timeJumped = true; clearSimCache(app); if (g_seqDrag == 0) app.playStart = app.playEnd = -1; }
    ImGui::End();
}
