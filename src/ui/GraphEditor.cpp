bool tangentIcon(const char* id, int type, const char* tip);
// Graph Editor: keyed attributes as editable curves.
#include "StagerApp.h"

static double g_gT0 = 0, g_gT1 = 5;

static float g_gV0 = -1, g_gV1 = 1;

static bool g_gNeedFrame = true;

static std::string g_gObj;

static std::set<std::string> g_gHidden;

static bool g_gAll = false;

static int g_gDrag = 0;

static ImVec2 g_gDragStart;

static double g_gDragT0, g_gDragT1;

 static float g_gDragV0, g_gDragV1;

static std::string g_gTanCurve;

 static int g_gTanKey = -1;

 static int g_gTanSide = 1;

static std::vector<std::pair<std::string, std::vector<Key>>> g_gOrig;

static ImU32 chanColor(const std::string& id, int i) {
    std::string o, a; splitChan(id, o, a);
    if (!a.empty() && (a.back() == 'x' || a == "r") && a != "focus") return IM_COL32(230, 80, 80, 255);
    if (!a.empty() && (a.back() == 'y' || a == "g") && a != "yaw") return IM_COL32(110, 210, 90, 255);
    if (!a.empty() && (a.back() == 'z' || a == "b")) return IM_COL32(90, 150, 250, 255);
    static const ImU32 c[6] = { IM_COL32(240, 200, 80, 255), IM_COL32(80, 220, 220, 255), IM_COL32(230, 120, 230, 255), IM_COL32(250, 150, 70, 255), IM_COL32(170, 170, 250, 255), IM_COL32(200, 200, 200, 255) };
    return c[i % 6];
}

// key clipboard (Maya: copy / paste keys). Times are kept relative to the first copied key.
static std::vector<std::pair<std::string, std::vector<Key>>> g_keyClip;

int copyKeys(App& app, bool selectedOnly, const std::string& obj, double atTime, bool cut) {
    g_keyClip.clear();
    double t0 = 1e30;
    const double eps = 0.5 / std::max(1.0, app.scene.fps);
    for (auto& kv : app.curves) {
        if (!selectedOnly && kv.first.compare(0, obj.size() + 1, obj + ".") != 0) continue;
        std::vector<Key> ks;
        for (const Key& k : kv.second.keys) if (selectedOnly ? k.selected != 0 : std::fabs(k.t - atTime) < eps) { ks.push_back(k); t0 = std::min(t0, k.t); }
        if (!ks.empty()) g_keyClip.push_back({ kv.first, ks });
    }
    int n = 0;
    for (auto& c : g_keyClip) for (Key& k : c.second) { k.t -= t0; n++; }
    if (cut && n) {
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            auto& ks = it->second.keys;
            ks.erase(std::remove_if(ks.begin(), ks.end(), [&](const Key& k) { return selectedOnly ? k.selected != 0 : (it->first.compare(0, obj.size() + 1, obj + ".") == 0 && std::fabs(k.t - atTime) < eps); }), ks.end());
            it->second.update();
            if (ks.empty()) it = app.curves.erase(it); else ++it;
        }
    }
    return n;
}

// pasted at `at` (replacing keys there); onto `obj` when given (the same attributes of another object), else where they came from
int pasteKeys(App& app, double at, const std::string& obj) {
    if (g_keyClip.empty()) return 0;
    const double eps = 0.5 / std::max(1.0, app.scene.fps);
    // one source object onto the selection: retarget
    std::string srcObj; bool oneObj = true;
    for (auto& c : g_keyClip) { std::string o, a; splitChan(c.first, o, a); if (srcObj.empty()) srcObj = o; else if (o != srcObj) oneObj = false; }
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) k.selected = 0;
    int n = 0;
    for (auto& c : g_keyClip) {
        std::string id = c.first;
        if (oneObj && !obj.empty() && srcObj != obj) { std::string o, a; splitChan(id, o, a); id = obj + "." + a; }
        Curve& cv = app.curves[id];
        for (Key k : c.second) {
            k.t = keyFrameTime(app, at + k.t);
            k.selected = 1;
            int e = cv.find(k.t, eps);
            if (e >= 0) cv.keys[e] = k; else cv.keys.push_back(k);
            n++;
        }
        cv.sort(); cv.update();
    }
    g_keyDirty = true; updateKeyRange(app); app.timeJumped = true;
    return n;
}

void graphEditorWindow(App& app) {
    g_graphFocused = false;
    if (!app.showGraph) return;
    ImGui::SetNextWindowSize(ImVec2(900, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(IL(IC_PLAY, "Graph Editor###graph"), &app.showGraph)) { ImGui::End(); return; }
    g_graphFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const float fs = ImGui::GetFontSize();
    ImGuiIO& io = ImGui::GetIO();
    const double fps = std::max(1.0, app.scene.fps);
    const std::string obj = selChanObject(app);
    // several rig controls picked (box select, Ctrl+A...): every one's curves, like Maya's Graph Editor
    std::vector<std::string> objs;
    if (obj.compare(0, 5, "ctrl:") == 0 && g_rigMulti.size() > 1) {
        objs.push_back(obj);
        for (int m : g_rigMulti) {
            const std::string o = "ctrl:" + std::to_string(m);
            if (std::find(objs.begin(), objs.end(), o) == objs.end()) objs.push_back(o);
        }
    } else objs.push_back(obj);
    std::string objKey; for (const std::string& o : objs) objKey += o + ";";
    if (objKey != g_gObj) { g_gObj = objKey; g_gNeedFrame = true; }
    bool changed = false;
    // which curves
    std::vector<std::string> ids;
    if (g_gAll) { for (auto& kv : app.curves) if (!kv.second.keys.empty()) ids.push_back(kv.first); }
    else for (const std::string& o : objs) for (const ChanInfo& c : objectChannels(o)) ids.push_back(c.id);
    // toolbar
    auto forSel = [&](auto fn) { for (auto& kv : app.curves) { bool any = false; for (Key& k : kv.second.keys) if (k.selected) { fn(k); any = true; } if (any) { kv.second.sort(); kv.second.update(); changed = true; } } };
    // toolbar: tangent icons | weighted | frame | all keyed | the selected key's frame and value
    {
        struct T { uint8_t t; const char* tip; } tans[] = {
            { TanAuto, "Auto" }, { TanFree, "Spline" }, { TanLinear, "Linear" }, { TanFlat, "Flat" }, { TanStep, "Stepped" } };
        for (int i = 0; i < 5; i++) {
            char id[16]; snprintf(id, sizeof(id), "##gtan%d", i);
            if (tangentIcon(id, tans[i].t, tans[i].tip)) forSel([&](Key& k) { k.tangent = tans[i].t; });
            ImGui::SameLine();
        }
    }
    auto toggle = [&](const char* label, bool on, const char* tip) {
        ImGui::PushStyleColor(ImGuiCol_Button, on ? ImGui::GetStyle().Colors[ImGuiCol_SliderGrab] : ImVec4(0, 0, 0, 0));
        bool hit = ImGui::Button(label, ImVec2(std::max(ImGui::GetFrameHeight(), ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2), 0));
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
        ImGui::SameLine();
        return hit;
    };
    {
        bool anyW = false, anyN = false, anySel = false;
        for (auto& kv : app.curves) for (const Key& k : kv.second.keys) if (k.selected) { anySel = true; (kv.second.weighted ? anyW : anyN) = true; break; }
        if (!anySel) for (auto& kv : app.curves) (kv.second.weighted ? anyW : anyN) = true;
        const bool w = anyW && !anyN;
        ImGui::SameLine(0, fs * 0.5f);
        if (toggle("W##weighted", w, "Weighted tangents")) {
            for (auto& kv : app.curves) {
                bool has = !anySel;
                for (const Key& k : kv.second.keys) has |= k.selected != 0;
                if (has) { kv.second.weighted = !w; changed = true; }
            }
        }
    }
    if (toggle("\xEE\x9D\x80##gframe", false, "Frame all (F)")) g_gNeedFrame = true;   // full-screen glyph
    if (toggle(IC_LIST "##gall", g_gAll, "Every keyed attribute in the scene")) g_gAll = !g_gAll;
    // the selected key's numbers
    Key* one = nullptr; Curve* oneCurve = nullptr; int nSel = 0;
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) if (k.selected) { one = &k; oneCurve = &kv.second; nSel++; }
    if (nSel == 1) {
        ImGui::SameLine(0, fs * 0.5f);
        int f = (int)std::lround(one->t * fps);
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragInt("##kf", &f, 0.2f, 0, 0, "F %d")) { one->t = f / fps; oneCurve->sort(); oneCurve->update(); changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Frame");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 6);
        if (ImGui::DragFloat("##kv", &one->v, 0.01f, 0, 0, "V %.3f")) { oneCurve->update(); changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Value");
    }
    ImGui::NewLine();
    // channel list (left)
    const float listW = fs * 17;
    ImGui::BeginChild("##chans", ImVec2(listW, 0), ImGuiChildFlags_Borders);
    {
        if (!g_gAll) {
            if (objs.size() <= 1) ImGui::TextDisabled("%s", obj == "cam" ? "Camera" : obj.empty() ? "-" : selectionName(app));
            const double tk = keyFrameTime(app, app.time);
            std::string lastObj;
            for (size_t i = 0; i < ids.size(); i++) {
                const std::string& id = ids[i];
                if (objs.size() > 1) {
                    // a heading per control
                    std::string o0, a0; splitChan(id, o0, a0);
                    if (o0 != lastObj) {
                        lastObj = o0;
                        const int ci = std::atoi(o0.c_str() + 5);
                        ImGui::TextDisabled("%s", ci >= 0 && ci < (int)g_rig.controls.size() ? g_rig.controls[ci].name : o0.c_str());
                    }
                }
                ImGui::PushID(id.c_str());
                auto it = app.curves.find(id);
                const bool keyed = it != app.curves.end() && !it->second.keys.empty();
                const bool here = keyed && it->second.find(tk) >= 0;
                // key diamond: set / remove the key at this frame
                ImVec2 p = ImGui::GetCursorScreenPos();
                const float d = fs * 0.36f;
                if (ImGui::InvisibleButton("##k", ImVec2(fs * 1.1f, ImGui::GetFrameHeight()))) {
                    if (here) { it->second.keys.erase(it->second.keys.begin() + it->second.find(tk)); it->second.update(); if (it->second.keys.empty()) app.curves.erase(it); updateKeyRange(app); }
                    else setKey(app, id, app.time);
                    changed = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip(here ? "Remove the key at this frame" : "Key this at this frame");
                ImVec2 c(p.x + fs * 0.55f, p.y + ImGui::GetFrameHeight() * 0.5f);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImU32 col = here ? IM_COL32(230, 60, 60, 255) : keyed ? IM_COL32(230, 150, 60, 255) : IM_COL32(120, 120, 130, 255);
                if (here || keyed) dl->AddQuadFilled(ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y), col);
                else dl->AddQuad(ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y), col);
                ImGui::SameLine(0, 2);
                bool vis = !g_gHidden.count(id);
                ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::ColorConvertU32ToFloat4(chanColor(id, (int)i)));
                if (ImGui::Checkbox("##v", &vis)) { if (vis) g_gHidden.erase(id); else g_gHidden.insert(id); }
                ImGui::PopStyleColor();
                ImGui::SameLine();
                std::string o, a; splitChan(id, o, a);
                float v = 0;
                chanGet(app, id, v);
                // the name on the left, the value field on the right
                const std::string name = objectChannels(o).empty() ? a : chanLabel(id);
                const float nameW = fs * 6.8f, x0 = ImGui::GetCursorPosX();
                ImGui::AlignTextToFramePadding();
                ImGui::PushStyleColor(ImGuiCol_Text, kLabelText);
                ImGui::TextUnformatted(name.c_str());
                ImGui::PopStyleColor();
                ImGui::SameLine(x0 + nameW);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::DragFloat("##val", &v, trsIndex(a) >= 3 && trsIndex(a) < 6 ? 0.5f : 0.01f, 0, 0, "%.3f")) {
                    Mat4* m = trsIndex(a) >= 0 ? chanMatrix(app, o) : nullptr;
                    if (m) { const int ro = chanRotOrder(o); float trs[9]; matrixTRS(*m, trs, ro); trs[trsIndex(a)] = v; *m = trsMatrix(trs, ro); }
                    else if (float* fp = chanFloat(app, o, a)) *fp = v;
                    app.timeJumped = true;
                    if (keyed && app.autoKey) setKey(app, id, app.time);
                }
                ImGui::PopID();
            }
        } else {
            for (size_t i = 0; i < ids.size(); i++) {
                bool vis = !g_gHidden.count(ids[i]);
                ImGui::PushID(ids[i].c_str());
                ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::ColorConvertU32ToFloat4(chanColor(ids[i], (int)i)));
                if (ImGui::Checkbox(ids[i].c_str(), &vis)) { if (vis) g_gHidden.erase(ids[i]); else g_gHidden.insert(ids[i]); }
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    // the graph
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::GetContentRegionAvail();
    sz.x = std::max(sz.x, 100.0f); sz.y = std::max(sz.y, 80.0f);
    ImGui::InvisibleButton("##graph", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    g_graphHovered = hovered;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
    const float rulerH = fs * 1.2f;
    std::vector<std::pair<std::string, Curve*>> shown;
    for (size_t i = 0; i < ids.size(); i++) {
        auto it = app.curves.find(ids[i]);
        if (it != app.curves.end() && !it->second.keys.empty() && !g_gHidden.count(ids[i])) shown.push_back({ ids[i], &it->second });
    }
    // framing
    if ((g_gNeedFrame || (hovered && ImGui::IsKeyPressed(ImGuiKey_F, false)) || (hovered && ImGui::IsKeyPressed(ImGuiKey_A, false))) && !shown.empty()) {
        double t0 = 1e30, t1 = -1e30; float v0 = 1e30f, v1 = -1e30f;
        bool selOnly = ImGui::IsKeyPressed(ImGuiKey_F, false) && nSel > 0;
        for (auto& sc : shown) {
            for (const Key& k : sc.second->keys) if (!selOnly || k.selected) { t0 = std::min(t0, k.t); t1 = std::max(t1, k.t); }
            for (double t = sc.second->keys.front().t; t <= sc.second->keys.back().t + 1e-9; t += 1.0 / fps) { float v = sc.second->eval(t); v0 = std::min(v0, v); v1 = std::max(v1, v); }
        }
        if (t1 - t0 < 1.0 / fps) { t0 -= 1; t1 += 1; }
        if (v1 - v0 < 1e-3f) { v0 -= 1; v1 += 1; }
        const double pt = (t1 - t0) * 0.08; const float pv = (v1 - v0) * 0.12f;
        g_gT0 = t0 - pt; g_gT1 = t1 + pt; g_gV0 = v0 - pv; g_gV1 = v1 + pv;
        g_gNeedFrame = false;
    } else if (g_gNeedFrame && shown.empty()) { g_gT0 = app.scene.timeBegin(); g_gT1 = std::max(g_gT0 + 1, app.scene.timeEnd()); g_gV0 = -1; g_gV1 = 1; }
    const float gy0 = p0.y + rulerH, gy1 = p1.y;
    auto X = [&](double t) { return p0.x + (float)((t - g_gT0) / (g_gT1 - g_gT0) * sz.x); };
    auto Y = [&](float v) { return gy1 - (v - g_gV0) / (g_gV1 - g_gV0) * (gy1 - gy0); };
    auto T = [&](float x) { return g_gT0 + (x - p0.x) / sz.x * (g_gT1 - g_gT0); };
    auto V = [&](float y) { return g_gV0 + (gy1 - y) / (gy1 - gy0) * (g_gV1 - g_gV0); };
    dl->PushClipRect(p0, p1, true);
    dl->AddRectFilled(p0, p1, IM_COL32(38, 38, 42, 255));
    dl->AddRectFilled(p0, ImVec2(p1.x, gy0), IM_COL32(30, 30, 34, 255));
    {
        double pxPerFrame = sz.x / ((g_gT1 - g_gT0) * fps);
        int step = 1;
        while (pxPerFrame * step < fs * 3.0f) step = step < 5 ? 5 : step * 2;
        for (int f = (int)std::floor(g_gT0 * fps / step) * step; f <= (int)std::ceil(g_gT1 * fps); f += step) {
            float x = X(f / fps);
            dl->AddLine(ImVec2(x, gy0), ImVec2(x, gy1), IM_COL32(255, 255, 255, 14));
            char b[16]; snprintf(b, sizeof(b), "%d", f);
            dl->AddText(ImVec2(x + 2, p0.y), IM_COL32(150, 150, 160, 255), b);
        }
        float range = g_gV1 - g_gV0;
        float vs = std::pow(10.0f, std::floor(std::log10(std::max(1e-6f, range / 4))));
        if (range / vs > 16) vs *= 5; else if (range / vs > 8) vs *= 2;
        for (float v = std::floor(g_gV0 / vs) * vs; v <= g_gV1; v += vs) {
            float y = Y(v);
            dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), std::fabs(v) < vs * 0.01f ? IM_COL32(255, 255, 255, 40) : IM_COL32(255, 255, 255, 14));
            char b[24]; snprintf(b, sizeof(b), "%g", std::fabs(v) < vs * 0.01f ? 0.0f : v);
            dl->AddText(ImVec2(p0.x + 3, y - fs), IM_COL32(130, 130, 140, 255), b);
        }
        // the clip / timeline range
        float xa = X(app.scene.timeBegin()), xb = X(app.scene.timeEnd());
        dl->AddRectFilled(ImVec2(p0.x, gy0), ImVec2(xa, gy1), IM_COL32(0, 0, 0, 40));
        dl->AddRectFilled(ImVec2(xb, gy0), ImVec2(p1.x, gy1), IM_COL32(0, 0, 0, 40));
    }
    // curves and keys
    struct Hit { Curve* c; int k; int part; };
    Hit hit{ nullptr, -1, 0 };
    float hitD = fs * 0.55f;
    const ImVec2 mp = io.MousePos;
    const float handlePx = fs * 3.0f;
    auto handlePos = [&](const Curve& c, int ki, int side) {
        const Key& k = c.keys[ki];
        float sx = (float)(sz.x / (g_gT1 - g_gT0)), sy = (gy1 - gy0) / (g_gV1 - g_gV0);
        float slope = side < 0 ? k.inSlope : k.outSlope;
        if (c.weighted) {
            int nb = ki + side;
            double h = (nb >= 0 && nb < (int)c.keys.size()) ? std::fabs(c.keys[nb].t - k.t) : 1.0 / fps * 6;
            double w = side < 0 ? inW(k, h) : outW(k, h);
            return ImVec2(X(k.t + side * w), Y(k.v + side * slope * (float)w));
        }
        float dx = sx, dy = -slope * sy;
        float l = std::sqrt(dx * dx + dy * dy);
        return ImVec2(X(k.t) + side * dx / l * handlePx, Y(k.v) + side * dy / l * handlePx);
    };
    for (size_t ci = 0; ci < shown.size(); ci++) {
        Curve& c = *shown[ci].second;
        const ImU32 col = chanColor(shown[ci].first, (int)ci);
        std::vector<ImVec2> pts;
        for (float x = p0.x; x <= p1.x + 2; x += 2) pts.push_back(ImVec2(x, Y(c.eval(T(x)))));
        dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.6f);
        for (int k = 0; k < (int)c.keys.size(); k++) {
            const Key& key = c.keys[k];
            ImVec2 kp(X(key.t), Y(key.v));
            if (key.selected && key.tangent != TanStep && key.tangent != TanLinear) {
                for (int side : { -1, 1 }) {
                    ImVec2 h = handlePos(c, k, side);
                    dl->AddLine(kp, h, IM_COL32(200, 200, 210, 160));
                    dl->AddCircleFilled(h, 3.5f, IM_COL32(220, 220, 90, 255));
                    float d = std::hypot(mp.x - h.x, mp.y - h.y);
                    if (hovered && d < hitD) { hitD = d; hit = { &c, k, side }; }
                }
            }
            const float r = 3.5f;
            dl->AddRectFilled(ImVec2(kp.x - r, kp.y - r), ImVec2(kp.x + r, kp.y + r), key.selected ? IM_COL32(255, 230, 60, 255) : IM_COL32(20, 20, 20, 255));
            dl->AddRect(ImVec2(kp.x - r, kp.y - r), ImVec2(kp.x + r, kp.y + r), key.selected ? IM_COL32(255, 230, 60, 255) : col);
            float d = std::hypot(mp.x - kp.x, mp.y - kp.y);
            if (hovered && d < hitD) { hitD = d; hit = { &c, k, 0 }; }
        }
    }
    if (shown.empty())
        dl->AddText(ImVec2(p0.x + 12, gy0 + 10), IM_COL32(150, 150, 160, 255), "No keys to show. Key the selection with S (or the Key button), then change the frame and key again.");
    // playhead
    { float x = X(app.time); dl->AddLine(ImVec2(x, p0.y), ImVec2(x, gy1), IM_COL32(255, 160, 40, 220), 1.5f); }
    // mouse
    if (hovered && io.MouseWheel != 0) {
        float z = std::pow(1.15f, -io.MouseWheel);
        double tm = T(mp.x); float vm = (float)V(mp.y);
        if (!io.KeyCtrl) { g_gT0 = tm + (g_gT0 - tm) * z; g_gT1 = tm + (g_gT1 - tm) * z; }
        if (!io.KeyShift) { g_gV0 = vm + (g_gV0 - vm) * z; g_gV1 = vm + (g_gV1 - vm) * z; }
    }
    bool anyKeySel = false;
    for (auto& kv : app.curves) { for (const Key& k : kv.second.keys) if (k.selected) { anyKeySel = true; break; } if (anyKeySel) break; }
    if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Middle) && anyKeySel && mp.y >= gy0) {
        // Maya: middle-drag anywhere moves the selected keys (Shift: only along one axis)
        g_gDrag = 1; g_gDragStart = mp;
        g_gOrig.clear();
        for (auto& kv : app.curves) g_gOrig.push_back({ kv.first, kv.second.keys });
    } else if (hovered && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        g_gDrag = 6; g_gDragStart = mp; g_gDragT0 = g_gT0; g_gDragV0 = g_gV0; g_gDragT1 = g_gT1; g_gDragV1 = g_gV1;
    } else if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) {
        g_gDrag = 3; g_gDragStart = mp; g_gDragT0 = g_gT0; g_gDragV0 = g_gV0;
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_gDragStart = mp;
        if (mp.y < gy0) g_gDrag = 5;
        else if (hit.c && hit.part != 0) {
            g_gDrag = 4; g_gTanKey = hit.k; g_gTanSide = hit.part;
            for (auto& kv : app.curves) if (&kv.second == hit.c) g_gTanCurve = kv.first;
        } else if (hit.c) {
            Key& k = hit.c->keys[hit.k];
            if (io.KeyCtrl) k.selected = !k.selected;
            else {
                if (!k.selected && !io.KeyShift) for (auto& kv : app.curves) for (Key& q : kv.second.keys) q.selected = 0;
                k.selected = 1;
            }
            g_gDrag = 1;
            g_gOrig.clear();
            for (auto& kv : app.curves) g_gOrig.push_back({ kv.first, kv.second.keys });
        } else {
            if (!io.KeyShift && !io.KeyCtrl) for (auto& kv : app.curves) for (Key& q : kv.second.keys) q.selected = 0;
            g_gDrag = 2;
        }
    }
    if (g_gDrag && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
        const float dx = mp.x - g_gDragStart.x, dy = mp.y - g_gDragStart.y;
        if (g_gDrag == 6) {
            const double tc = g_gDragT0 + (g_gDragStart.x - p0.x) / sz.x * (g_gDragT1 - g_gDragT0);
            const float vc = g_gDragV0 + (gy1 - g_gDragStart.y) / (gy1 - gy0) * (g_gDragV1 - g_gDragV0);
            const float zt = std::exp(-dx * 0.006f), zv = std::exp(dy * 0.006f);
            const bool onlyT = io.KeyShift && std::fabs(dx) > std::fabs(dy), onlyV = io.KeyShift && !onlyT;
            if (!onlyV) { g_gT0 = tc + (g_gDragT0 - tc) * zt; g_gT1 = tc + (g_gDragT1 - tc) * zt; }
            if (!onlyT) { g_gV0 = vc + (g_gDragV0 - vc) * zv; g_gV1 = vc + (g_gDragV1 - vc) * zv; }
        } else if (g_gDrag == 3) {
            double dt = -dx / sz.x * (g_gT1 - g_gT0); float dv = dy / (gy1 - gy0) * (g_gV1 - g_gV0);
            double w = g_gT1 - g_gT0; float h = g_gV1 - g_gV0;
            g_gT0 = g_gDragT0 + dt; g_gT1 = g_gT0 + w; g_gV0 = g_gDragV0 + dv; g_gV1 = g_gV0 + h;
        } else if (g_gDrag == 5) {
            app.time = std::max(0.0, std::round(T(mp.x) * fps) / fps); app.playing = false;
        } else if (g_gDrag == 1 && (std::fabs(dx) > 2 || std::fabs(dy) > 2)) {
            // move the selected keys: whole frames in time, free in value (Shift: one axis, whichever moved most)
            double dt = std::round((dx / sz.x * (g_gT1 - g_gT0)) * fps) / fps;
            float dv = -dy / (gy1 - gy0) * (g_gV1 - g_gV0);
            if (io.KeyShift) { if (std::fabs(dx) > std::fabs(dy)) dv = 0; else dt = 0; }
            for (auto& o : g_gOrig) {
                auto it = app.curves.find(o.first);
                if (it == app.curves.end() || it->second.keys.size() != o.second.size()) continue;
                bool any = false;
                for (size_t k = 0; k < o.second.size(); k++) {
                    Key q = o.second[k];
                    if (q.selected) { q.t = std::max(0.0, q.t + dt); q.v += dv; any = true; }
                    it->second.keys[k] = q;
                }
                if (any) { it->second.sort(); it->second.update(); }
            }
            changed = true;
        } else if (g_gDrag == 4) {
            auto it = app.curves.find(g_gTanCurve);
            if (it != app.curves.end() && g_gTanKey >= 0 && g_gTanKey < (int)it->second.keys.size()) {
                Key& k = it->second.keys[g_gTanKey];
                float hx = (mp.x - X(k.t)) * g_gTanSide, hy = (mp.y - Y(k.v)) * g_gTanSide;
                if (hx > 1.0f) {
                    float sx = (float)(sz.x / (g_gT1 - g_gT0)), sy = (gy1 - gy0) / (g_gV1 - g_gV0);
                    float slope = (-hy / sy) / (hx / sx);
                    k.tangent = TanFree; k.inSlope = k.outSlope = slope;
                    if (it->second.weighted) {
                        if (!io.KeyAlt) { float w = hx / sx; if (g_gTanSide < 0) k.inWeight = w; else k.outWeight = w; }
                    }
                    it->second.update();
                    changed = true;
                }
            }
        }
    }
    if (g_gDrag == 2) {
        ImVec2 a(std::min(g_gDragStart.x, mp.x), std::min(g_gDragStart.y, mp.y)), b(std::max(g_gDragStart.x, mp.x), std::max(g_gDragStart.y, mp.y));
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 25));
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 120));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            for (auto& sc : shown) for (Key& k : sc.second->keys) { float x = X(k.t), y = Y(k.v); if (x >= a.x && x <= b.x && y >= a.y && y <= b.y) k.selected = io.KeyCtrl ? !k.selected : 1; }
        }
    }
    if (g_gDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        if (g_gDrag == 1) {
            for (auto& kv : app.curves) {
                auto& ks = kv.second.keys;
                for (size_t i = 0; i + 1 < ks.size();) {
                    if (std::fabs(ks[i].t - ks[i + 1].t) < 1e-6) ks.erase(ks.begin() + (ks[i].selected ? i + 1 : i));
                    else i++;
                }
                kv.second.update();
            }
        }
        g_gDrag = 0; g_gOrig.clear();
    }
    dl->PopClipRect();
    if (g_graphFocused && !io.WantTextInput && io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false))) {
        const bool cut = ImGui::IsKeyPressed(ImGuiKey_X, false);
        int n = copyKeys(app, true, obj, app.time, cut);
        if (cut && n) changed = true;
        showToast(app, n ? (std::to_string(n) + (cut ? " keys cut" : " keys copied")) : std::string("Select keys to copy"));
    }
    if (g_graphFocused && !io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        int n = pasteKeys(app, keyFrameTime(app, app.time), g_gAll ? std::string() : obj);
        showToast(app, n ? (std::to_string(n) + " keys pasted at the current frame") : std::string("Nothing copied"));
    }
    if (g_graphFocused && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            auto& ks = it->second.keys;
            ks.erase(std::remove_if(ks.begin(), ks.end(), [](const Key& k) { return k.selected; }), ks.end());
            it->second.update();
            if (ks.empty()) it = app.curves.erase(it); else ++it;
        }
        changed = true;
    }
    if (changed) { g_keyDirty = true; updateKeyRange(app); app.timeJumped = true; }
    ImGui::End();
}
