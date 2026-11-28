// Timeline, range slider, key toolbar and camera shake.
#include "StagerApp.h"

// Playback range (Maya's range slider): frames the timeline plays / loops, inside the clip
int playStartFrame(const App& app) {
    int first = frameOf(app, app.scene.timeBegin()), last = frameOf(app, app.scene.timeEnd());
    return app.playStart < 0 ? first : std::clamp(app.playStart, first, last);
}

int playEndFrame(const App& app) {
    const int last = frameOf(app, app.scene.timeEnd());
    return app.playEnd < 0 ? last : std::clamp(app.playEnd, playStartFrame(app), last);
}

// Change the scene frame rate; keeps the current moment and range (in seconds)
static bool g_keepFrames = false;

static void setSceneFps(App& app, double fps) {
    Scene& sc = app.scene;
    const double old = sc.fps;
    const double frameNow = app.time * old;
    // Keep frame numbers: frame 24 stays frame 24, so the motion plays faster / slower (Maya's
    // "keep keys at current frames"). Keep timing: same speed, more or fewer frames per second.
    sc.timeScale = (g_keepFrames && fps > 0) ? fps / sc.nativeFps() : 1.0;
    double ps = app.playStart >= 0 ? app.playStart / old : -1, pe = app.playEnd >= 0 ? app.playEnd / old : -1;
    sc.fpsOverride = fps;
    if (sc.currentClip >= 0) sc.selectClip(sc.currentClip);
    else sc.fps = fps > 0 ? fps : sc.fps;
    const double nf = sc.fps;
    if (g_keepFrames) {
        app.time = frameNow / nf;
    } else {
        app.playStart = ps >= 0 ? (int)std::lround(ps * nf) : -1;
        app.playEnd = pe >= 0 ? (int)std::lround(pe * nf) : -1;
        app.exportStart = (int)std::lround(app.exportStart / old * nf);
        app.exportEnd = (int)std::lround(app.exportEnd / old * nf);
    }
    clearSimCache(app);
    app.timeJumped = true;
}

// The time slider: a ruler with a tick per frame (fewer when zoomed out), numbers, the current
// frame marker, the playback range and cached simulation frames. Click or drag to scrub.
static bool timeRuler(App& app, int first, int last, int& frame, float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##ruler", ImVec2(width, height));
    const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    ImVec2 p1(p0.x + width, p0.y + height);
    const float pad = ImGui::GetFontSize() * 0.6f;
    const float x0 = p0.x + pad, x1 = p1.x - pad;
    const int span = std::max(1, last - first);
    auto xOf = [&](double f) { return x0 + (float)((f - first) / span) * (x1 - x0); };
    dl->AddRectFilled(p0, p1, IM_COL32(38, 38, 40, 255), 3.0f);
    // playback range shaded lighter
    int rs = playStartFrame(app), re = playEndFrame(app);
    dl->AddRectFilled(ImVec2(xOf(rs - 0.5) < x0 ? x0 : xOf(rs - 0.5), p0.y), ImVec2(std::min(x1, xOf(re + 0.5)), p1.y), IM_COL32(52, 52, 56, 255));
    // tick spacing: at least ~7 px apart; numbers at least ~44 px apart
    const float pxPerFrame = (x1 - x0) / span;
    static const int steps[] = { 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 5000 };
    int tick = 1, label = 1;
    for (int st : steps) { tick = st; if (st * pxPerFrame >= 7.0f) break; }
    for (int st : steps) { label = st; if (st * pxPerFrame >= 44.0f && st % tick == 0) break; }
    ImU32 tc = IM_COL32(120, 120, 126, 255), lc = IM_COL32(175, 175, 180, 255);
    int startTick = (int)std::ceil(first / (double)tick) * tick;
    for (int f = startTick; f <= last; f += tick) {
        float x = xOf(f);
        bool major = f % label == 0;
        dl->AddLine(ImVec2(x, p1.y - (major ? height * 0.45f : height * 0.22f)), ImVec2(x, p1.y), major ? lc : tc, 1.0f);
        if (major) {
            char buf[16]; snprintf(buf, sizeof(buf), "%d", f);
            dl->AddText(ImVec2(x + 3, p0.y + 1), lc, buf);
        }
    }
    // cached simulation frames
    for (auto& kv : app.simCache.frames) {
        if (kv.first < first || kv.first > last) continue;
        dl->AddRectFilled(ImVec2(std::max(x0, xOf(kv.first - 0.5)), p1.y - 3), ImVec2(std::min(x1, xOf(kv.first + 0.5)), p1.y), IM_COL32(90, 200, 110, 220));
    }
    // keys of the selected object (Follow a joint): red ticks, like Maya's
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size())
        for (const Mesh::AttachKey& k : app.scene.meshes[app.selIndex].attachKeys) {
            if (k.frame < first || k.frame > last) continue;
            float kx = xOf(k.frame);
            dl->AddRectFilled(ImVec2(kx - std::max(1.0f, pxPerFrame * 0.2f), p0.y + height * 0.35f), ImVec2(kx + std::max(1.0f, pxPerFrame * 0.2f), p1.y), IM_COL32(230, 60, 60, 230));
        }
    {
        const std::string obj = selChanObject(app) + ".";
        std::set<int> frames;
        for (auto& kv : app.curves)
            if (kv.first.compare(0, obj.size(), obj) == 0) for (const Key& k : kv.second.keys) frames.insert((int)std::lround(k.t * app.scene.fps));
        for (int f : frames) {
            if (f < first || f > last) continue;
            float kx = xOf(f);
            dl->AddRectFilled(ImVec2(kx - std::max(1.0f, pxPerFrame * 0.2f), p0.y + height * 0.35f), ImVec2(kx + std::max(1.0f, pxPerFrame * 0.2f), p1.y), IM_COL32(230, 60, 60, 230));
        }
    }
    // camera cuts: a cyan marker with the camera's name at each cut
    if (!app.cuts.empty()) {
        const ImU32 cc = app.useCuts ? IM_COL32(80, 200, 230, 255) : IM_COL32(80, 120, 140, 200);
        for (const App::Cut& c : app.cuts) {
            if (c.frame < first || c.frame > last) continue;
            float x = xOf(c.frame);
            dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), cc, 2.0f);
            dl->AddTriangleFilled(ImVec2(x, p0.y), ImVec2(x + 7, p0.y), ImVec2(x, p0.y + 7), cc);
            std::string nm = c.cam >= 1000 ? (c.cam - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c.cam - 1000].name : std::string("?"))
                           : c.cam >= 0 ? (c.cam < (int)app.userCameras.size() ? app.userCameras[c.cam].name : std::string("?")) : std::string("Persp");
            dl->AddText(ImVec2(x + 4, p0.y + height * 0.42f), cc, nm.c_str());
        }
    }
    // current frame: a block one frame wide (like Maya) with its number
    const ImU32 cur = IM_COL32(255, 160, 40, 255);
    float cx = xOf(frame);
    float hw = std::max(1.5f, pxPerFrame * 0.5f);
    dl->AddRectFilled(ImVec2(cx - hw, p0.y), ImVec2(cx + hw, p1.y), IM_COL32(255, 160, 40, 110));
    dl->AddLine(ImVec2(cx, p0.y), ImVec2(cx, p1.y), cur, 2.0f);
    {
        char buf[16]; snprintf(buf, sizeof(buf), "%d", frame);
        ImVec2 ts = ImGui::CalcTextSize(buf);
        float bx = std::clamp(cx + 4, p0.x, p1.x - ts.x - 6);
        dl->AddRectFilled(ImVec2(bx, p1.y - ts.y - 2), ImVec2(bx + ts.x + 6, p1.y), cur, 2.0f);
        dl->AddText(ImVec2(bx + 3, p1.y - ts.y - 1), IM_COL32(20, 20, 20, 255), buf);
    }
    if (hovered && !active) {
        int hf = (int)std::lround(first + (ImGui::GetIO().MousePos.x - x0) / (x1 - x0) * span);
        ImGui::SetTooltip("Frame %d  (%.2f s)%s", std::clamp(hf, first, last), std::clamp(hf, first, last) / app.scene.fps,
                          app.simCache.frames.count(hf) ? "\nCached simulation" : "");
    }
    if (active) {
        int nf = (int)std::lround(first + (ImGui::GetIO().MousePos.x - x0) / (x1 - x0) * span);
        nf = std::clamp(nf, first, last);
        if (nf != frame) { frame = nf; return true; }
        return ImGui::IsItemActivated();
    }
    return false;
}

// The range slider: drag the ends (or the middle) to set which frames play
static void rangeBar(App& app, int first, int last, float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##range", ImVec2(width, height));
    static int dragMode = 0, grabFrame = 0, grabS = 0, grabE = 0;
    const float pad = 6.0f, x0 = p0.x + pad, x1 = p0.x + width - pad;
    const int span = std::max(1, last - first);
    auto xOf = [&](double f) { return x0 + (float)((f - first) / span) * (x1 - x0); };
    auto fAt = [&](float x) { return std::clamp((int)std::lround(first + (x - x0) / (x1 - x0) * span), first, last); };
    int s = playStartFrame(app), e = playEndFrame(app);
    float xs = xOf(s), xe = xOf(e);
    ImVec2 m = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        dragMode = std::fabs(m.x - xs) < 7 ? 1 : std::fabs(m.x - xe) < 7 ? 2 : (m.x > xs && m.x < xe) ? 3 : 0;
        grabFrame = fAt(m.x); grabS = s; grabE = e;
    }
    if (ImGui::IsItemActive() && dragMode) {
        int f = fAt(m.x);
        if (dragMode == 1) app.playStart = std::min(f, e);
        else if (dragMode == 2) app.playEnd = std::max(f, s);
        else {
            int d = std::clamp(f - grabFrame, first - grabS, last - grabE);
            app.playStart = grabS + d; app.playEnd = grabE + d;
        }
    }
    if (!ImGui::IsItemActive()) dragMode = 0;
    float cy = p0.y + height * 0.5f;
    dl->AddRectFilled(ImVec2(x0, cy - 3), ImVec2(x1, cy + 3), IM_COL32(45, 45, 48, 255), 3.0f);
    dl->AddRectFilled(ImVec2(xs, p0.y + 2), ImVec2(xe, p0.y + height - 2), IM_COL32(95, 95, 102, 255), 4.0f);
    dl->AddRectFilled(ImVec2(xs - 3, p0.y + 1), ImVec2(xs + 3, p0.y + height - 1), IM_COL32(200, 200, 205, 255), 2.0f);
    dl->AddRectFilled(ImVec2(xe - 3, p0.y + 1), ImVec2(xe + 3, p0.y + height - 1), IM_COL32(200, 200, 205, 255), 2.0f);
    float cx = xOf(frameOf(app, app.time));
    dl->AddLine(ImVec2(cx, p0.y), ImVec2(cx, p0.y + height), IM_COL32(255, 160, 40, 200), 1.0f);
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
        ImGui::SetTooltip("Playback range %d - %d\nDrag the ends to change it, the middle to slide it. Double-click: whole clip.", s, e);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { app.playStart = app.playEnd = -1; }
}

// Small curve pictures for the tangent types (Maya's key icons)
static bool tangentIcon(const char* id, int type, const char* tip) {
    const float s = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, ImVec2(s * 1.25f, s));
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + s * 1.25f, p.y + s), hov ? IM_COL32(80, 82, 90, 255) : IM_COL32(52, 54, 60, 255), 3.0f);
    const float x0 = p.x + 4, x1 = p.x + s * 1.25f - 4, y0 = p.y + s - 5, y1 = p.y + 5;
    std::vector<ImVec2> pts;
    for (int k = 0; k <= 16; k++) {
        float t = k / 16.0f, v;
        switch (type) {
        case TanLinear: v = t; break;
        case TanStep: v = t < 0.999f ? 0.0f : 1.0f; break;
        case TanFlat: v = t * t * (3 - 2 * t); break;
        case TanFree: v = t < 0.5f ? 2 * t * t * 1.1f : 1 - 2 * (1 - t) * (1 - t) * 0.9f; break;
        default: v = 0.5f - 0.5f * std::cos(t * 3.14159265f) * 0.92f + t * 0.04f; break;
        }
        pts.push_back(ImVec2(x0 + (x1 - x0) * t, y0 + (y1 - y0) * v));
    }
    if (type == TanStep) { pts = { ImVec2(x0, y0), ImVec2(x1 - 1, y0), ImVec2(x1 - 1, y1), ImVec2(x1, y1) }; }
    dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(120, 200, 255, 255), 0, 1.8f);
    dl->AddRectFilled(ImVec2(x0 - 2, y0 - 2), ImVec2(x0 + 2, y0 + 2), IM_COL32(240, 240, 240, 255));
    dl->AddRectFilled(ImVec2(x1 - 2, y1 - 2), ImVec2(x1 + 2, y1 + 2), IM_COL32(240, 240, 240, 255));
    if (hov) ImGui::SetTooltip("%s", tip);
    return pressed;
}

// Sets the tangent type: on the Graph Editor's selected keys, else on the selection's keys at this frame
static void setTangents(App& app, uint8_t type) {
    bool any = false;
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) if (k.selected) { k.tangent = type; any = true; }
    if (!any) {
        const std::string obj = selChanObject(app) + ".";
        const double t = keyFrameTime(app, app.time);
        for (auto& kv : app.curves) if (kv.first.compare(0, obj.size(), obj) == 0) { int i = kv.second.find(t); if (i >= 0) { kv.second.keys[i].tangent = type; any = true; } }
    }
    for (auto& kv : app.curves) kv.second.update();
    g_keyDirty = true; app.timeJumped = true;
    showToast(app, any ? "Tangents set" : "No key here (select keys in the Graph Editor, or go to a key)");
}

static void keyToolbar(App& app) {
    if (ImGui::Button("Key")) keyObject(app, selChanObject(app), -1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Key the selection at this frame (S).\nNothing selected: keys the camera. Shift+W / E / R: only move / turn / scale.\n, and . jump to the previous / next key.");
    ImGui::SameLine();
    {
        const bool on = app.autoKey;
        if (on) { ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.16f, 0.14f, 1)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.22f, 0.2f, 1)); }
        if (ImGui::Button("Auto key")) app.autoKey = !app.autoKey;
        if (on) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On (red): changing something that already has keys keys it at the current frame.\nOff: a change holds until you go to another frame.");
    }
    ImGui::SameLine(0, ImGui::GetFontSize());
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Tangents");
    struct T { uint8_t t; const char* tip; } tans[] = {
        { TanAuto, "Auto: smooth, never overshoots" }, { TanFree, "Spline: smooth, keeps the handles you drag" },
        { TanLinear, "Linear: straight lines" }, { TanFlat, "Flat: eases in and out" }, { TanStep, "Stepped: holds until the next key (blocking)" } };
    for (int i = 0; i < 5; i++) {
        ImGui::SameLine();
        char id[16]; snprintf(id, sizeof(id), "##tan%d", i);
        if (tangentIcon(id, tans[i].t, tans[i].tip)) setTangents(app, tans[i].t);
    }
    ImGui::SameLine(0, ImGui::GetFontSize());
    if (ImGui::Button(app.showGraph ? "Graph Editor (open)" : "Graph Editor")) app.showGraph = !app.showGraph;
    ImGui::SameLine();
    if (ImGui::Button(app.cuts.empty() ? "Camera cuts" : app.useCuts ? "Camera cuts (on)" : "Camera cuts (off)")) ImGui::OpenPopup("##cuts");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Switch between cameras over the shot (Unreal's Camera Cuts track): from frame X look through camera Y.");
    if (ImGui::BeginPopup("##cuts")) {
        const double fps = std::max(1.0, app.scene.fps);
        const int f = frameOf(app, app.time);
        auto camName = [&](int c) -> std::string {
            if (c >= 1000) return c - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c - 1000].name + " (file)" : std::string("(missing)");
            if (c >= 0) return c < (int)app.userCameras.size() ? app.userCameras[c].name : std::string("(missing)");
            return "Perspective";
        };
        const int current = app.activeCamera >= 0 ? 1000 + app.activeCamera : app.viewCam;
        if (ImGui::Checkbox("Use camera cuts", &app.useCuts)) app.timeJumped = true;
        ImGui::SameLine(); helpMarker("On: playing / scrubbing switches cameras at each cut. Picking a camera by hand turns this off.\nSave views as cameras (Persp menu > Save current view as camera), look through one,\nmove it and key it (S) - each camera has its own keys.");
        ImGui::Separator();
        if (!ImGui::IsAnyItemActive()) std::sort(app.cuts.begin(), app.cuts.end(), [](const App::Cut& a, const App::Cut& b) { return a.frame < b.frame; });
        int remove = -1;
        for (int i = 0; i < (int)app.cuts.size(); i++) {
            App::Cut& c = app.cuts[i];
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
            ImGui::InputInt("##f", &c.frame);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
            if (ImGui::BeginCombo("##c", camName(c.cam).c_str())) {
                if (ImGui::Selectable("Perspective", c.cam == -1)) c.cam = -1;
                for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::Selectable(app.userCameras[k].name.c_str(), c.cam == k)) c.cam = k; ImGui::PopID(); }
                for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::Selectable((app.scene.cameras[k].name + " (file)").c_str(), c.cam == 1000 + k)) c.cam = 1000 + k; ImGui::PopID(); }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Go")) { app.time = c.frame / fps; app.playing = false; app.timeJumped = true; }
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) remove = i;
            ImGui::PopID();
        }
        if (remove >= 0) { app.cuts.erase(app.cuts.begin() + remove); app.timeJumped = true; }
        if (app.cuts.empty()) ImGui::TextDisabled("No cuts yet.");
        ImGui::Separator();
        if (ImGui::Button(("Cut to " + camName(current) + " at frame " + std::to_string(f)).c_str(), ImVec2(-FLT_MIN, 0))) {
            bool done = false;
            for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = current; done = true; }
            if (!done) app.cuts.push_back({ f, current });
            app.useCuts = true; app.timeJumped = true;
            showToast(app, "Cut keyed: frame " + std::to_string(f) + " -> " + camName(current));
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("From this frame, look through the camera you're looking through now.");
        if (ImGui::Button("New camera from this view + cut here", ImVec2(-FLT_MIN, 0))) {
            addCameraFromView(app);
            const int k = (int)app.userCameras.size() - 1;
            setViewCam(app, k, false);
            bool done = false;
            for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = k; done = true; }
            if (!done) app.cuts.push_back({ f, k });
            app.useCuts = true; app.timeJumped = true;
            showToast(app, app.userCameras[k].name + " - looking through it; move it and key it (S)");
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Camera shake")) ImGui::OpenPopup("##shake");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Key a handheld wobble or an impact on the camera (the 'Shake' channel in the Graph Editor).");
    if (ImGui::BeginPopup("##shake")) {
        const double t = app.time, fps = std::max(1.0, app.scene.fps);
        const int f = frameOf(app, t);
        auto keyAt = [&](int frame, float v, uint8_t tan) { app.curves["cam.shake"].setKey(frame / fps, v, tan); };
        auto done = [&](const char* msg) { g_keyDirty = true; updateKeyRange(app); app.timeJumped = true; showToast(app, msg); };
        ImGui::TextDisabled("Camera shake  (frame %d)", f);
        ImGui::Separator();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        ImGui::InputInt("Hit length (frames)", &app.shakeHitFrames);
        app.shakeHitFrames = std::clamp(app.shakeHitFrames, 2, 240);
        if (ImGui::Button("Impact here", ImVec2(-FLT_MIN, 0))) {
            keyAt(f - 1, 0.0f, TanLinear); keyAt(f, 1.0f, TanLinear);
            keyAt(f + std::max(1, app.shakeHitFrames / 4), 0.45f, TanAuto); keyAt(f + app.shakeHitFrames, 0.0f, TanFlat);
            done("Impact keyed - a jolt that dies away");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A hit, explosion, landing: full shake on this frame, gone after the hit length.");
        if (ImGui::Button("Start handheld here", ImVec2(-FLT_MIN, 0))) { keyAt(f, 0.35f, TanFlat); done("Handheld keyed from here (key Stop to end it)"); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A gentle, constant handheld wobble from this frame on.");
        if (ImGui::Button("Ramp up to here", ImVec2(-FLT_MIN, 0))) { keyAt(std::max(0, f - app.shakeHitFrames), 0.0f, TanFlat); keyAt(f, 1.0f, TanFlat); done("Shake builds up to this frame"); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rumble growing over the hit length, up to full on this frame (an earthquake, something coming).");
        if (ImGui::Button("Stop here", ImVec2(-FLT_MIN, 0))) { keyAt(f, 0.0f, TanFlat); done("Shake stops here"); }
        if (ImGui::Button("Remove all shake", ImVec2(-FLT_MIN, 0))) { app.curves.erase("cam.shake"); app.camShake = 0; done("Camera shake removed"); }
        ImGui::Separator();
        ImGui::TextDisabled("Feel (for all of it)");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Amount", &app.shakeAmount, 0.0f, 8.0f, "%.1f deg");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Speed", &app.shakeSpeed, 0.5f, 30.0f, "%.1f /s");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Roughness", &app.shakeRough, 0.0f, 1.0f);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Roll", &app.shakeRoll, 0.0f, 1.5f);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Position jolt", &app.shakeMove, 0.0f, 20.0f, "%.1f cm");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        if (ImGui::SliderFloat("Shake now", &app.camShake, 0.0f, 2.0f)) { if (app.autoKey) setKey(app, "cam.shake", app.time); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Shake value on this frame (Key / Auto key keep it).");
        ImGui::EndPopup();
    }
}

// Docked panels that must show all their rows: the splitters stop there (imgui.cpp asks this)
static float g_timelineMinH = 0;

float dockMinSize(ImGuiDockNode* n, int axis) {
    if (!n) return 0;
    if (n->IsSplitNode()) {
        float a = dockMinSize(n->ChildNodes[0], axis), b = dockMinSize(n->ChildNodes[1], axis);
        return n->SplitAxis == axis ? a + b : std::max(a, b);
    }
    if (axis != ImGuiAxis_Y) return 0;
    for (ImGuiWindow* w : n->Windows) if (w && std::strstr(w->Name, "###timeline")) return g_timelineMinH;
    return 0;
}

void timelineWindow(App& app) {
    if (!app.showTimeline) return;
    {
        ImGuiWindowClass wc;
        wc.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_AutoHideTabBar;
        ImGui::SetNextWindowClass(&wc);
    }
    if (!ImGui::Begin(IL(IC_PLAY, "Timeline###timeline"), &app.showTimeline)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    const bool hasAnim = sc.currentClip >= 0;
    const int first = frameOf(app, sc.timeBegin()), last = std::max(first, frameOf(app, sc.timeEnd()));
    const double frameTime = 1.0 / sc.fps;
    const float fs = ImGui::GetFontSize();
    const double timeBefore = app.time;
    const int rs = playStartFrame(app), re = playEndFrame(app);

    // Row 0: keys (like Maya's tangent buttons, above the time slider)
    keyToolbar(app);
    // Row 1 (Maya's Time Slider): frame bar | current frame | playback buttons
    int frame = frameOf(app, app.time);
    const float fieldW = fs * 4.0f, buttonsW = fs * 1.45f * 5 + 40.0f * ImGui::GetStyle().FontScaleDpi;
    const float rulerH = fs * 2.2f;
    const float row1Y = ImGui::GetCursorPosY();
    if (timeRuler(app, first, last, frame, std::max(100.0f, ImGui::GetContentRegionAvail().x - fieldW - buttonsW - ImGui::GetStyle().ItemSpacing.x * 2), rulerH)) {
        app.time = frame * frameTime;
        app.playing = false;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(row1Y + (rulerH - ImGui::GetFrameHeight()) * 0.5f);
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::InputInt("##curframe", &frame, 0, 0)) { app.time = std::clamp(frame, first, last) * frameTime; app.playing = false; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Current frame (type a number)");
    ImGui::SameLine();
    // playback buttons, Maya order, drawn like the toolbar icons (play is green)
    {
        ImGui::SetCursorPosY(row1Y + (rulerH - fs * 1.45f - 6) * 0.5f);
        const float isz = fs * 1.45f;
        auto ib = [&](const char* id, int icon, const char* tip) { bool r = iconButton(id, icon, false, tip, isz); ImGui::SameLine(0, 1); return r; };
        if (ib("##tostart", Icon_to_start, "Go to start|Home")) { app.time = rs * frameTime; app.playing = false; }
        if (ib("##stepback", Icon_step_back, "Step back one frame|Left arrow")) { app.time = std::max((double)rs, (double)frameOf(app, app.time) - 1) * frameTime; app.playing = false; }
        if (ib("##play", app.playing ? Icon_pause : Icon_play, app.playing ? "Pause|Space" : "Play|Space")) app.playing = !app.playing;
        if (ib("##stepfwd", Icon_step_forward, "Step forward one frame|Right arrow")) { app.time = std::min((double)re, (double)frameOf(app, app.time) + 1) * frameTime; app.playing = false; }
        if (iconButton("##toend", Icon_to_end, false, "Go to end|End", isz)) { app.time = re * frameTime; app.playing = false; }
    }
    ImGui::SetCursorPosY(row1Y + rulerH + ImGui::GetStyle().ItemSpacing.y);

    // Row 2 (Maya's Range Slider): range start | range bar | range end | fps | loop / speed
    ImGui::SetNextItemWidth(fs * 3.6f);
    int ps = rs, pe = re;
    if (ImGui::InputInt("##pstart", &ps, 0, 0)) app.playStart = std::clamp(ps, first, re);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback start frame");
    ImGui::SameLine();
    const float controlsW = fs * 17.0f;
    float barW = std::max(fs * 8, ImGui::GetContentRegionAvail().x - controlsW - fs * 4.0f);
    rangeBar(app, first, last, barW, ImGui::GetFrameHeight());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 3.6f);
    if (ImGui::InputInt("##pend", &pe, 0, 0)) app.playEnd = std::clamp(pe, rs, last);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback end frame");
    ImGui::SameLine();
    {
        static const double rates[] = { 12, 15, 24, 25, 30, 48, 50, 60, 120 };
        char cur[32]; snprintf(cur, sizeof(cur), "%g fps", sc.fps);
        ImGui::SetNextItemWidth(fs * 5.2f);
        if (ImGui::BeginCombo("##fps", cur)) {
            char file[48]; snprintf(file, sizeof(file), "From the file");
            if (ImGui::Selectable(file, sc.fpsOverride <= 0)) setSceneFps(app, 0);
            for (double r : rates) {
                char b[16]; snprintf(b, sizeof(b), "%g fps", r);
                if (ImGui::Selectable(b, sc.fpsOverride == r)) setSceneFps(app, r);
            }
            ImGui::Separator();
            ImGui::TextDisabled("When changing the rate:");
            if (ImGui::RadioButton("Keep timing (same speed)", !g_keepFrames)) g_keepFrames = false;
            if (ImGui::RadioButton("Keep frame numbers (re-time)", g_keepFrames)) g_keepFrames = true;
            ImGui::TextDisabled("Re-time: frame 24 stays frame 24, so the motion\nspeeds up or slows down (Maya's keep keys).");
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Scene frame rate: playback, frame numbers and renders. Playback steps whole frames,\nso 12 fps looks like 12 fps (anime 'on twos' at 24 = 12). Turn on smooth playback in Preferences.");
    }
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &app.loop);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 4.5f);
    ImGui::SliderFloat("##speed", &app.speed, 0.1f, 2.0f, "%.2fx");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback speed");

    // Row 3: clip, turntable, import
    if (!sc.clips.empty()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kLabelText, "Clip");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 14);
        char seqLabel[64];
        snprintf(seqLabel, sizeof(seqLabel), "Sequence (%zu clips)", sc.sequence.size());
        const char* clipLabel = (sc.sequenceOn && !sc.sequence.empty()) ? seqLabel : hasAnim ? sc.clips[sc.currentClip].name.c_str() : "(none)";
        if (ImGui::BeginCombo("##clip", clipLabel)) {
            if (!sc.sequence.empty() && ImGui::Selectable(seqLabel, sc.sequenceOn)) { sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true; app.playStart = app.playEnd = -1; }
            for (int i = 0; i < (int)sc.clips.size(); i++)
                if (ImGui::Selectable(sc.clips[i].name.c_str(), !sc.sequenceOn && sc.currentClip == i)) {
                    sc.sequenceOn = false;
                    sc.selectClip(i);
                    app.timeJumped = true;
                    app.playStart = app.playEnd = -1;
                    app.time = sc.timeBegin();
                    app.exportStart = frameOf(app, sc.timeBegin());
                    app.exportEnd = frameOf(app, sc.timeEnd());
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%d frames, %.2f s", last - first + 1, (last - first) / sc.fps);
        ImGui::SameLine();
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("No animation in this file."); ImGui::SameLine();
    }
    ImGui::Checkbox("Turntable", &app.turntable); ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 6);
    ImGui::SliderFloat("##spin", &app.turntableSpeed, -120.0f, 120.0f, "%.0f deg/s");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset spin")) app.turntableAngle = 0;
    ImGui::SameLine();
    if (ImGui::SmallButton("Import animation...")) importAnimationDialog(app);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play another FBX's animation on this skeleton (joints matched by name, like Unreal).");
    if (app.time != timeBefore) app.timeJumped = true;
    g_timelineMinH = ImGui::GetCursorPosY() + ImGui::GetStyle().WindowPadding.y;
    ImGui::End();
}
