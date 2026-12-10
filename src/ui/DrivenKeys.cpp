// Set Driven Key (Maya's): one channel drives others through a curve of key pairs - a trigger's turn slides
// the slide back, a Fist attribute curls the fingers, a foot's roll tilts a heel helper. Pick the driver
// and its channel, the driven and its channels, set both, Key; change the driver, pose the driven, Key again.
// Between keys the driven follows linearly; past the ends it holds. Channels are remembered by the
// object's name (a control's name survives rebuilds); a driven channel that also has animation keys isn't
// allowed (it would fight them), like Maya.
#include "StagerApp.h"
#include "UndoState.h"

// stored ids: "ctrl:<index>.attr" is kept as "ctrlname:<name>.attr"
static std::string storeId(const std::string& id) {
    std::string obj, a; splitChan(id, obj, a);
    if (obj.rfind("ctrl:", 0) == 0) {
        const int i = std::atoi(obj.c_str() + 5);
        if (i >= 0 && i < (int)g_rig.controls.size()) return std::string("ctrlname:") + g_rig.controls[i].name + "." + a;
    }
    return id;
}
static std::string liveId(const char* stored) {
    std::string id = stored, obj, a; splitChan(id, obj, a);
    if (obj.rfind("ctrlname:", 0) == 0) {
        const std::string nm = obj.substr(9);
        for (int i = 0; i < (int)g_rig.controls.size(); i++) if (nm == g_rig.controls[i].name) return "ctrl:" + std::to_string(i) + "." + a;
        return "";
    }
    return id;
}
static std::string prettyId(const char* stored) {
    std::string s = stored;
    if (s.rfind("ctrlname:", 0) == 0) s = s.substr(9);
    return s;
}

static bool chanWrite(App& app, const std::string& id, float v) {
    std::string obj, a; splitChan(id, obj, a);
    const int k = trsIndex(a);
    if (k >= 0) {
        Mat4* m = chanMatrix(app, obj);
        if (!m) return false;
        const int ro = chanRotOrder(obj);
        float trs[9]; matrixTRS(*m, trs, ro);
        if (std::fabs(trs[k] - v) < 1e-7f) return true;
        trs[k] = v;
        *m = trsMatrix(trs, ro);
        g_keyAppliedM[obj] = *m;   // what the curves see as "set by the rig", not an edit to auto-key
    } else {
        float* f = chanFloat(app, obj, a);
        if (!f) return false;
        *f = v;
        g_keyApplied[id] = v;
    }
    return true;
}

static float sdkEval(const RigSDK& s, float x) {
    if (s.n <= 0) return 0.0f;
    if (x <= s.dv[0]) return s.v[0];
    for (int k = 0; k + 1 < s.n; k++)
        if (x <= s.dv[k + 1]) { const float t = (x - s.dv[k]) / std::max(1e-9f, s.dv[k + 1] - s.dv[k]); return s.v[k] + (s.v[k + 1] - s.v[k]) * t; }
    return s.v[s.n - 1];
}

void drivenKeysApply(App& app) {
    for (const RigSDK& s : g_sdks) {
        if (!s.on || s.n == 0) continue;
        const std::string d = liveId(s.driver), t = liveId(s.driven);
        if (d.empty() || t.empty()) continue;
        float x;
        if (!chanGet(app, d, x)) continue;
        chanWrite(app, t, sdkEval(s, x));
    }
}

// ---- making them ----
static std::string g_drvObj, g_dnObj;
static int g_drvChan = 0;
static std::set<std::string> g_dnChans;

static std::string objLabel(const std::string& obj) {
    if (obj.rfind("ctrl:", 0) == 0) { const int i = std::atoi(obj.c_str() + 5); if (i >= 0 && i < (int)g_rig.controls.size()) return g_rig.controls[i].name; }
    return obj.empty() ? std::string("(nothing)") : obj;
}

void drivenKeysPanel(App& app) {
    if (!beginSection("Set Driven Key", false)) return;
    ImGui::TextWrapped("One channel drives others (Maya's Set Driven Key). Load the driver and the driven from the selection, set them, Key; move the driver, pose the driven, Key again.");
    // driver
    leftLabel("Driver");
    ImGui::TextUnformatted(objLabel(g_drvObj).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Load selected##drv")) { g_drvObj = selChanObject(app); g_drvChan = 0; }
    std::vector<ChanInfo> dch = g_drvObj.empty() ? std::vector<ChanInfo>() : objectChannels(g_drvObj);
    if (!dch.empty()) {
        g_drvChan = std::clamp(g_drvChan, 0, (int)dch.size() - 1);
        leftLabel("Driver channel");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##drvch", dch[g_drvChan].label)) {
            for (int k = 0; k < (int)dch.size(); k++) if (ImGui::Selectable(dch[k].label, k == g_drvChan)) g_drvChan = k;
            ImGui::EndCombo();
        }
        g_labelPending = false;
        float v; if (chanGet(app, dch[g_drvChan].id, v)) { ImGui::SameLine(); ImGui::TextDisabled("%.3f", v); }
    }
    // driven
    leftLabel("Driven");
    ImGui::TextUnformatted(objLabel(g_dnObj).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Load selected##dn")) { g_dnObj = selChanObject(app); g_dnChans.clear(); }
    if (!g_dnObj.empty()) {
        for (const ChanInfo& c : objectChannels(g_dnObj)) {
            bool on = g_dnChans.count(c.id) > 0;
            float v = 0; chanGet(app, c.id, v);
            char lab[96]; snprintf(lab, sizeof(lab), "%s  (%.3f)##%s", c.label, v, c.id.c_str());
            if (ImGui::Checkbox(lab, &on)) { if (on) g_dnChans.insert(c.id); else g_dnChans.erase(c.id); }
        }
    }
    const bool ready = !dch.empty() && !g_dnChans.empty();
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Key", ImVec2(-FLT_MIN, 0)) && ready) {
        const std::string drv = dch[g_drvChan].id;
        float x = 0; chanGet(app, drv, x);
        int made = 0;
        std::string refused;
        for (const std::string& dn : g_dnChans) {
            if (dn == drv) continue;
            auto cv = app.curves.find(dn);
            if (cv != app.curves.end() && !cv->second.keys.empty()) { refused += "\n- " + dn; continue; }
            float y = 0; if (!chanGet(app, dn, y)) continue;
            const std::string sd = storeId(drv), st = storeId(dn);
            RigSDK* s = nullptr;
            for (RigSDK& q : g_sdks) if (sd == q.driver && st == q.driven) { s = &q; break; }
            if (!s) { RigSDK n; snprintf(n.driver, sizeof(n.driver), "%s", sd.c_str()); snprintf(n.driven, sizeof(n.driven), "%s", st.c_str()); g_sdks.push_back(n); s = &g_sdks.back(); }
            // a key at this driver value: replaces one there, else goes in order
            int at = -1;
            for (int k = 0; k < s->n; k++) if (std::fabs(s->dv[k] - x) < 1e-4f) at = k;
            if (at < 0 && s->n < 12) {
                at = s->n++;
                while (at > 0 && s->dv[at - 1] > x) { s->dv[at] = s->dv[at - 1]; s->v[at] = s->v[at - 1]; at--; }
            }
            if (at >= 0) { s->dv[at] = x; s->v[at] = y; made++; }
        }
        if (!refused.empty()) app.message = "These channels have animation keys, so a driven key would fight them (delete their keys first):" + refused;
        if (made) showToast(app, "Driven key at " + std::to_string(x).substr(0, 6) + " on " + std::to_string(made) + " channel(s)");
    }
    ImGui::EndDisabled();
    if (!g_sdks.empty()) {
        subHeading("Driven keys");
        int remove = -1;
        for (int i = 0; i < (int)g_sdks.size(); i++) {
            RigSDK& s = g_sdks[i];
            ImGui::PushID(i);
            bool on = s.on != 0;
            if (ImGui::Checkbox("##on", &on)) { s.on = on ? 1 : 0; app.timeJumped = true; }
            ImGui::SameLine();
            const bool open = ImGui::TreeNode("##s", "%s  ->  %s  (%d keys)", prettyId(s.driver).c_str(), prettyId(s.driven).c_str(), s.n);
            ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight());
            if (ImGui::SmallButton("x")) remove = i;
            if (open) {
                for (int k = 0; k < s.n; k++) ImGui::BulletText("driver %.3f  ->  %.3f", s.dv[k], s.v[k]);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (remove >= 0) g_sdks.erase(g_sdks.begin() + remove);
    }
    endSection();
}

void drivenKeysVisit(Archive& ar) {
    uint32_t tag = ar.load ? 0u : 0x4B445253u;   // "SRDK"
    ar.pod(tag);
    if (ar.load && tag != 0x4B445253u) { ar.pos -= sizeof(tag); g_sdks.clear(); return; }
    uint32_t n = (uint32_t)g_sdks.size(); ar.pod(n);
    if (ar.load) { if (n > 100000) n = 0; g_sdks.assign(n, RigSDK()); }
    for (uint32_t k = 0; k < n; k++) ar.pod(g_sdks[k]);
}
