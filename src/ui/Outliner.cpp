#include <cstring>
#include <set>
// Outliner and Details panels.
#include "StagerApp.h"
#include "LightsPanel.h"
#include "imgui_internal.h"

// Details > Follow a joint: parent a prop to a joint over time, with keys
static void attachPanel(App& app, int mi) {
    Scene& sc = app.scene;
    Mesh& m = sc.meshes[mi];
    subHeading("Follow a joint");
    const int f = frameOf(app, app.time);
    const int active = m.attachKeys.empty() ? -1 : m.attachKeys[attachKeyIndex(m, f)].node;
    auto nodeName = [&](int node) -> std::string {
        if (node < 0) return "Nothing (stays in the world)";
        for (const Joint& j : sc.joints) if (j.node == node) return j.owner > 0 ? j.name + "  (character " + std::to_string(j.owner + 1) + ")" : j.name;
        return node < (int)sc.nodeNames.size() ? sc.nodeNames[node] : std::string("?");
    };
    auto setParent = [&](int node) {
        if (m.attachKeys.empty()) { Mesh::AttachKey k; k.frame = f; k.node = -1; k.offset = m.userXform; m.attachKeys.push_back(k); }
        Mesh::AttachKey& k = attachKeyAt(m, f);
        k.node = node;
        k.offset = inverse(attachParent(app.nodeWorld, node)) * m.userXform;
        m.attachValid = false;
    };
    leftLabel("Joint");
    static char filter[64] = "";
    if (ImGui::BeginCombo("##attachjoint", nodeName(active).c_str(), ImGuiComboFlags_HeightLarge)) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##jf", "Filter, e.g. hand_r", filter, sizeof(filter));
        if (ImGui::Selectable("Nothing (stays in the world)", active < 0)) setParent(-1);
        std::string flt = filter;
        for (char& c : flt) c = (char)std::tolower((unsigned char)c);
        for (const Joint& j : sc.joints) {
            std::string n = j.name;
            for (char& c : n) c = (char)std::tolower((unsigned char)c);
            if (!flt.empty() && n.find(flt) == std::string::npos) continue;
            ImGui::PushID(j.node);
            if (ImGui::Selectable(nodeName(j.node).c_str(), active == j.node)) setParent(j.node);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    g_labelPending = false;
    helpMarker("From this frame on, the object follows the joint (moves and turns with it), keeping where it is now.\n"
               "Pick Nothing at a later frame to let go of it (thrown, dropped). Move or rotate it by hand to\n"
               "set its offset: that's keyed at the current frame, and offsets blend between keys.");
    if (!g_sockets.empty()) {
        leftLabel("Socket");
        if (ImGui::BeginCombo("##attachsocket", "Snap into a socket...")) {
            for (size_t si = 0; si < g_sockets.size(); si++) {
                const Socket& so = g_sockets[si];
                ImGui::PushID((int)si);
                if (ImGui::Selectable((std::string(so.name) + "   (" + nodeName(so.node) + ")").c_str())) {
                    attachToSocket(app, mi, (int)si, f);
                    showToast(app, std::string("In ") + so.name + " from this frame");
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("Sockets are made in the Rigging workspace (Rig Builder > Sockets). The prop's pivot\nsnaps onto the socket and follows it from this frame; pick Nothing above later to let go.");
    }
    if (!m.attachKeys.empty()) {
        if (ImGui::SmallButton("Key here")) { attachKeyAt(m, f); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hold the current offset from this frame (so later changes blend from here).");
        ImGui::SameLine();
        if (active >= 0 && ImGui::SmallButton("Snap onto joint")) {
            Mesh::AttachKey& k = attachKeyAt(m, f);
            Vec3 piv = m.pivot + m.pivotOffset;
            k.offset = translation(piv * -1.0f);
            m.attachValid = false;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put its pivot right on the joint. Then rotate / move it into the grip.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) { m.attachKeys.clear(); m.attachValid = false; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove all keys: it stays where it is now.");
        // the keys
        int del = -1;
        for (int i = 0; i < (int)m.attachKeys.size(); i++) {
            const Mesh::AttachKey& k = m.attachKeys[i];
            ImGui::PushID(i);
            bool here = k.frame == f;
            char lab[160];
            snprintf(lab, sizeof(lab), "%s frame %d: %s", here ? ">" : " ", k.frame, nodeName(k.node).c_str());
            if (ImGui::Selectable(lab, here, 0, ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4, 0))) { app.time = k.frame / app.scene.fps; app.playing = false; app.timeJumped = true; }
            ImGui::SameLine();
            if (m.attachKeys.size() > 1 && ImGui::SmallButton("x")) del = i;
            ImGui::PopID();
        }
        if (del >= 0) { m.attachKeys.erase(m.attachKeys.begin() + del); m.attachValid = false; }
    }
}

static bool g_skyPicked = false;   // the Sky row is picked (Properties shows the sky light)
static bool g_perspPicked = false;   // the Perspective camera row is picked (the timeline shows its keys)
const char* selectionName(const App& app) {
    static std::string n;
    if (app.selKind == App::SelNone && g_skyPicked) return "Sky light";
    switch (app.selKind) {
    case App::SelCharacter: n = app.scene.displayName.empty() ? std::string("Character") : app.scene.displayName; return n.c_str();
    case App::SelExtra: n = app.scene.extras[app.selIndex].name; return n.c_str();
    case App::SelMesh: n = app.scene.meshes[app.selIndex].name; return n.c_str();
    case App::SelSnapshot: n = app.snapshots[app.selIndex].name; return n.c_str();
    case App::SelCollider: n = app.colliders[app.selIndex].name; return n.c_str();
    case App::SelLight: n = app.settings.lights[app.selIndex].name; return n.c_str();
    case App::SelStudioLight:
        if (app.selIndex >= 0 && app.selIndex < 3 && !app.studioLightNames[app.selIndex].empty()) return app.studioLightNames[app.selIndex].c_str();
        return app.selIndex == 0 ? "Key light" : app.selIndex == 1 ? "Fill light" : "Rim light";
    case App::SelCamera: n = app.userCameras[app.selIndex].name; return n.c_str();
    case App::SelClip: n = app.scene.clips[app.selIndex].name; return n.c_str();
    case App::SelGroup: n = app.groups[app.selIndex].name; return n.c_str();
    default: return "Nothing";
    }
}

void selectItem(App& app, App::SelKind k, int i) {
    if (k != App::SelNone && (k != app.selKind || i != app.selIndex)) app.flashTime = ImGui::GetTime();
    // picking something else lets go of a picked rig control (like Maya) - else its gizmo and keys stay in charge
    if (k != App::SelNone) { g_rig.sel = -1; g_rigMulti.clear(); }
    app.selKind = k; app.selIndex = i;
    if (k == App::SelMesh && i >= 0 && i < (int)app.scene.meshes.size() && !app.scene.meshes[i].parts.empty())
        app.selMaterial = app.scene.meshes[i].parts[0].material;
}

static void playClip(App& app, int i) {
    app.scene.selectClip(i);
    app.timeJumped = true;
    app.time = app.scene.timeBegin();
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    app.playing = true;
}

void makeMeshCloth(App& app, int mi) {
    // Paint the mesh automatically: white (simulated) at the bottom, black (pinned) along the top,
    // like a cape or skirt. Then it uses the normal painted-cloth path.
    Mesh& m = app.scene.meshes[mi];
    if (m.vertices.empty()) return;
    float y0 = 1e30f, y1 = -1e30f;
    for (const Vertex& v : m.vertices) { y0 = std::min(y0, v.pos[1]); y1 = std::max(y1, v.pos[1]); }
    int sets = (int)m.colorSetNames.size();
    std::vector<float> colors((size_t)m.vertices.size() * (sets + 1) * 4);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        for (int k = 0; k < sets * 4; k++) colors[v * (sets + 1) * 4 + k] = m.colors[v * sets * 4 + k];
        float t = (y1 - m.vertices[v].pos[1]) / std::max(y1 - y0, 1e-6f);
        float w = std::clamp((t - 0.08f) / 0.4f, 0.0f, 1.0f);
        for (int k = 0; k < 3; k++) colors[v * (sets + 1) * 4 + sets * 4 + k] = w;
        colors[v * (sets + 1) * 4 + sets * 4 + 3] = 1.0f;
    }
    m.colors.swap(colors);
    m.colorSetNames.push_back("cloth (auto)");
    if (!m.baseColors.empty() || !m.baseVertices.empty()) { m.baseColors.clear(); m.baseVertices.clear(); m.subdivLevel = m.subdivApplied = 0; }
    app.physics.setup(app.scene);
    if (mi < (int)app.physics.clothMeshes.size()) {
        app.physics.clothMeshes[mi].enabled = true;
        app.physics.clothMeshes[mi].colorSet = (int)m.colorSetNames.size() - 1;
        app.physics.clothMeshes[mi].maxDistance = std::max(0.5f, (y1 - y0));
    }
    app.physics.settings.enabled = true;
    app.physics.markDirty();
    app.timeJumped = true;
}

void addMenuItems(App& app) {
    // Everything you can put in the scene, by kind
    if (ImGui::BeginMenu("Character")) {
        if (ImGui::MenuItem("Import FBX / OBJ...")) importDialog(app);
        if (ImGui::MenuItem("Add another character (FBX)...")) { std::string p = openFileDialog(app.hwnd); if (!p.empty()) addCharacter(app, p); }
        if (ImGui::MenuItem("Add object / prop (FBX / OBJ)...")) importPropDialog(app);
        ImGui::Separator();
        if (ImGui::MenuItem("Demo: material spheres")) loadDemo(app, false);
        if (ImGui::MenuItem("Demo: cloth on a ball")) loadDemo(app, true);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Shape")) {
        for (const prim::Entry& e : prim::kShapes) {
            if (ImGui::MenuItem(e.label)) addBuiltin(app, e.id);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", e.tip);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Prop")) {
        for (const prim::Entry& e : prim::kProps) {
            if (ImGui::MenuItem(e.label)) addBuiltin(app, e.id);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", e.tip);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Your own (FBX / OBJ)...")) importPropDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Animation")) {
        if (ImGui::MenuItem("Import onto skeleton...")) importAnimationDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Camera")) {
        if (ImGui::MenuItem("From current view")) addCameraFromView(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Clothing")) {
        bool meshSel = app.selKind == App::SelMesh;
        if (ImGui::MenuItem("Make selected mesh cloth", nullptr, false, meshSel)) makeMeshCloth(app, app.selIndex);
        if (ImGui::MenuItem("Paint cloth weights on selected mesh", nullptr, false, meshSel)) startPaint(app, app.selIndex);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Simulates the selected mesh as cloth: pinned along its top, free at the bottom\n(paint a 'cloth' colour set in Maya for full control).");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Light")) {
        if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
        if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
        if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
        if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
        ImGui::Separator();
        if (ImGui::MenuItem("Sky (gradient)", nullptr, !app.settings.hdri)) app.settings.hdri = false;
        if (ImGui::MenuItem("Sky (HDRI image)...")) hdriDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Collider")) {
        if (ImGui::MenuItem("Sphere")) addCollider(app, 0);
        if (ImGui::MenuItem("Capsule")) addCollider(app, 1);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Snapshot of this pose", "Shift+S")) takeSnapshot(app);
}

// Set just before an outlinerRow call: the row becomes a drag source and / or a drop target (reset after the row).
static const char* g_rowDragType = nullptr;
// per-row extras for the next outlinerRow call: a fold arrow (a parent row), a type tag on the right
static bool* g_rowOpen = nullptr;
static const char* g_rowTag = nullptr;

 static const void* g_rowDragData = nullptr;

 static size_t g_rowDragSize = 0;

static const char* g_rowDropType = nullptr;

 static std::vector<uint8_t> g_rowDropped;

// A character's eye: shown while any of its meshes shows; clicking hides / shows them all
static bool g_charVis = true;
static bool* charEye(Scene& sc, int owner) {
    bool any = false, has = false;
    for (const Mesh& m : sc.meshes) if (!m.deleted && !m.prop && std::max(0, m.owner) == owner && m.stage == 0) { has = true; any |= m.visible; }
    g_charVis = any;
    return has ? &g_charVis : nullptr;
}
static void charEyeApply(Scene& sc, int owner, bool* eye, bool before) {
    if (!eye || *eye == before) return;
    for (Mesh& m : sc.meshes) if (!m.deleted && !m.prop && std::max(0, m.owner) == owner && m.stage == 0) m.visible = *eye;
}

static bool outlinerRow(const char* id, int icon, const char* label, bool selected, float indent, bool* visible = nullptr, bool* locked = nullptr,
                        const char* tip = nullptr, bool* rightClicked = nullptr) {
    // searching: a leaf row that doesn't match isn't drawn (folders stay, so what matches inside them shows)
    if (!g_rowOpen && sceneFilterHides(label)) {
        if (rightClicked) *rightClicked = false;
        g_rowDragType = nullptr; g_rowDropType = nullptr; g_rowDropped.clear(); g_rowTag = nullptr;
        return false;
    }
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = ImGui::GetTextLineHeight() + (g_compact ? 3 : 4) * dpi;
    const float iconSz = h - (g_compact ? 3 : 4) * dpi;
    // Compact: rows sit edge to edge, like Toolbag's scene tree (no gap after the row above)
    static ImGuiID s_rowWin = 0; static float s_rowEnd = -1; static int s_rowFrame = -1;
    if (g_compact && s_rowWin == ImGui::GetCurrentWindow()->ID && s_rowFrame == ImGui::GetFrameCount() &&
        std::fabs(ImGui::GetCursorPosY() - (s_rowEnd + ImGui::GetStyle().ItemSpacing.y)) < 0.5f)
        ImGui::SetCursorPosY(s_rowEnd);
    // everything sits one step in from its heading (the headings start at the very left)
    const bool child = indent > 0.5f;
    // top-level rows from the left edge; what's inside them a step in
    indent += child ? kOutlinerStep * dpi : 2 * dpi;
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorPos();
    float right = ImGui::GetContentRegionAvail().x;
    float togglesW = ((visible ? 1 : 0) + (locked ? 1 : 0)) * (iconSz + 6 * dpi);
    // picked rows in the accent blue (headings stay grey), so what's selected never looks like a heading
    ImGui::PushStyleColor(ImGuiCol_Header, kOutlinerSel);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, selected ? kOutlinerSelHover : ImVec4(1, 1, 1, 0.06f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, kOutlinerSelHover);
    bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick,
                                     ImVec2(std::max(10.0f, right - togglesW), h));
    ImGui::PopStyleColor(3);
    if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip);
    if (rightClicked) *rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    if (g_rowDragType && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(g_rowDragType, g_rowDragData, g_rowDragSize);
        ImGui::TextUnformatted(label);
        ImGui::EndDragDropSource();
    }
    g_rowDropped.clear();
    if (g_rowDropType && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(g_rowDropType)) g_rowDropped.assign((const uint8_t*)pl->Data, (const uint8_t*)pl->Data + pl->DataSize);
        ImGui::EndDragDropTarget();
    }
    g_rowDragType = nullptr; g_rowDropType = nullptr;
    bool* openP = g_rowOpen; const char* tag = g_rowTag;
    g_rowOpen = nullptr; g_rowTag = nullptr;
    ImDrawList* rdl = ImGui::GetWindowDrawList();
    const ImVec2 rowScr = ImVec2(ImGui::GetWindowPos().x + p.x - ImGui::GetScrollX(), ImGui::GetWindowPos().y + p.y - ImGui::GetScrollY());
    // a child row: a faint guide from its parent, so what belongs to what reads at a glance
    if (child) {
        const float gx = rowScr.x + indent - 7 * dpi;
        rdl->AddLine(ImVec2(gx, rowScr.y), ImVec2(gx, rowScr.y + h), IM_COL32(120, 120, 130, 90), 1.0f);
        rdl->AddLine(ImVec2(gx, rowScr.y + h * 0.5f), ImVec2(gx + 5 * dpi, rowScr.y + h * 0.5f), IM_COL32(120, 120, 130, 90), 1.0f);
    }
    // a parent row: its fold arrow (click the arrow to fold; the row itself selects)
    float arrowW = 0;
    if (openP) {
        arrowW = ImGui::GetFontSize() * 0.9f;
        const float fs = ImGui::GetFontSize();
        const ImVec2 ac(rowScr.x + indent + arrowW * 0.45f, rowScr.y + h * 0.5f);
        const float ar = fs * 0.2f;
        const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
        if (*openP) rdl->AddTriangleFilled(ImVec2(ac.x - ar, ac.y - ar * 0.6f), ImVec2(ac.x + ar, ac.y - ar * 0.6f), ImVec2(ac.x, ac.y + ar * 0.7f), col);
        else rdl->AddTriangleFilled(ImVec2(ac.x - ar * 0.6f, ac.y - ar), ImVec2(ac.x + ar * 0.7f, ac.y), ImVec2(ac.x - ar * 0.6f, ac.y + ar), col);
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem | ImGuiHoveredFlags_AllowWhenOverlappedByItem) && mp.x >= rowScr.x + indent - 3 * dpi && mp.x < rowScr.x + indent + arrowW && mp.y >= rowScr.y && mp.y < rowScr.y + h) {
            *openP = !*openP; clicked = false;
        }
    }
    ImGui::SetCursorPos(ImVec2(p.x + indent + arrowW, p.y + 2 * dpi));
    iconImage(icon, iconSz);
    ImGui::SameLine(0, 6 * dpi);
    ImGui::SetCursorPosY(p.y + (h - ImGui::GetTextLineHeight()) * 0.5f);
    // parents in full white, what's inside them a step greyer, hidden things greyed out
    if (visible && !*visible) ImGui::TextDisabled("%s", label);
    else if (child) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72f, 0.72f, 0.75f, 1.0f)); ImGui::TextUnformatted(label); ImGui::PopStyleColor(); }
    else ImGui::TextUnformatted(label);
    float x = p.x + right - togglesW;
    if (tag && (std::strcmp(tag, "Viewing") == 0 || std::strcmp(tag, "Cloth") == 0 || std::strcmp(tag, "Reference") == 0)) {
        // only the tags that say something the icon doesn't (the camera you look through, cloth, a reference)
        const ImVec2 ts = ImGui::CalcTextSize(tag);
        const float tx = x - ts.x - 6 * dpi;
        if (tx > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 8 * dpi) {
            ImGui::SetCursorPos(ImVec2(tx, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.55f, 1.0f));
            ImGui::TextUnformatted(tag);
            ImGui::PopStyleColor();
        }
    }
    if (visible) {
        ImGui::SetCursorPos(ImVec2(x, p.y));
        if (iconButton("##vis", *visible ? Icon_eye : Icon_eye_off, false, *visible ? "Hide (H)|Hides it in the viewport and renders. Shift+H shows everything again." : "Show|It's hidden. Click to show it again.", iconSz - 6 * dpi)) *visible = !*visible;
        x += iconSz + 6 * dpi;
    }
    if (locked) {
        ImGui::SetCursorPos(ImVec2(x, p.y));
        if (iconButton("##lock", *locked ? Icon_lock : Icon_unlock, false, *locked ? "Unlock|Locked: it can't be clicked or moved in the viewport. Click to unlock." : "Lock|Stops it being clicked or moved in the viewport, so you can work around it.", iconSz - 6 * dpi)) *locked = !*locked;
    }
    ImGui::SetCursorPos(p);
    ImGui::Dummy(ImVec2(1.0f, h));
    s_rowWin = ImGui::GetCurrentWindow()->ID; s_rowEnd = p.y + h; s_rowFrame = ImGui::GetFrameCount();
    ImGui::PopID();
    return clicked;
}

// A category header that folds its rows (rows stay flush left, no tree indent).
static int g_catDropMesh = -1;
static std::string g_catDropName;
static bool outlinerCategory(const char* name, int icon, int count) {
    // no headings for the things themselves: each character, prop, light, camera is its own row at the top
    // with its type's icon (only Rig controls and Animations keep a heading)
    if (std::strncmp(name, "Rig controls", 12) != 0 && std::strncmp(name, "Animations", 10) != 0) { (void)icon; (void)count; return true; }
    static std::map<std::string, bool> open;
    auto it = open.find(name);
    if (it == open.end()) it = open.emplace(name, true).first;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = ImGui::GetTextLineHeight() + 6 * dpi;
    ImGui::PushID(name);
    ImVec2 p = ImGui::GetCursorPos();
    // headings: a flat band from the very left, darker than a picked row (picked rows are blue)
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.19f, 0.19f, 0.20f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.24f, 0.24f, 0.25f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.24f, 0.24f, 0.25f, 1.0f));
    bool clicked = ImGui::Selectable("##cat", true, ImGuiSelectableFlags_None, ImVec2(0, h));
    ImGui::PopStyleColor(3);
    // a heading takes meshes dropped on it (Objects & set: they become props; Character: the main character)
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_MESH"))
            if (pl->DataSize == sizeof(int)) { std::memcpy(&g_catDropMesh, pl->Data, sizeof(int)); g_catDropName = name; }
        ImGui::EndDragDropTarget();
    }
    {
        // the same arrow as the panels' section headers on the right, at the row's left edge
        const ImVec2 sp = ImGui::GetItemRectMin();
        const float fs = ImGui::GetFontSize();
        const ImVec2 ac(sp.x + 2 * dpi + fs * 0.35f, sp.y + h * 0.5f);
        const float ar = fs * 0.22f;
        const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (it->second) dl->AddTriangleFilled(ImVec2(ac.x - ar, ac.y - ar * 0.6f), ImVec2(ac.x + ar, ac.y - ar * 0.6f), ImVec2(ac.x, ac.y + ar * 0.7f), col);
        else dl->AddTriangleFilled(ImVec2(ac.x - ar * 0.6f, ac.y - ar), ImVec2(ac.x + ar * 0.7f, ac.y), ImVec2(ac.x - ar * 0.6f, ac.y + ar), col);
    }
    ImGui::SetCursorPos(ImVec2(p.x + 2 * dpi + ImGui::GetFontSize() * 0.9f, p.y + 2 * dpi));
    iconImage(icon, h - 4 * dpi);
    ImGui::SameLine(0, 6 * dpi);
    ImGui::SetCursorPosY(p.y + 3 * dpi);
    {
        const char* hash = std::strstr(name, "###");
        if (hash) ImGui::TextUnformatted(name, hash); else ImGui::TextUnformatted(name);
    }
    if (count >= 0) { ImGui::SameLine(); ImGui::TextDisabled("%d", count); }
    ImGui::SetCursorPos(p);
    ImGui::Dummy(ImVec2(1.0f, h));
    ImGui::PopID();
    if (clicked) it->second = !it->second;
    return it->second;
}

static void transformFields(App& app) {
    Mat4* xform = nullptr;
    Mat4 anchor;
    if (!selectionMatrices(app, xform, anchor)) return;
    float m[16], t[3], r[3], sc[3];
    if (app.selKind == App::SelStudioLight) return;
    if (app.selKind == App::SelLight && app.settings.lights[app.selIndex].type == LightDirectional) return;
    toGL(*xform * anchor, m);
    ImGuizmo::DecomposeMatrixToComponents(m, t, r, sc);
    bool changed = false;
    static const float z3[3] = { 0, 0, 0 }, o3[3] = { 1, 1, 1 };
    if (app.selKind == App::SelLight) changed |= lDragFloat3("Position", t, 0.01f, 0, 0, "%.3f");
    else changed |= lDragFloat3R("Position", t, z3, 0.01f, 0, 0, "%.3f");
    if (app.selKind != App::SelLight) {
        changed |= lDragFloat3R("Rotation", r, z3, 0.5f, 0, 0, "%.1f");
        changed |= lDragFloat3R("Scale", sc, o3, 0.01f, 0.001f, 1000.0f, "%.3f");
    }
    if (changed) {
        ImGuizmo::RecomposeMatrixFromComponents(t, r, sc, m);
        Mat4 before = *xform;
        *xform = fromGL(m) * inverse(anchor);
        if (app.selKind == App::SelGroup) applyGroupDelta(app, *xform * inverse(before));
        if (app.selKind == App::SelLight || app.selKind == App::SelStudioLight) lightFromGizmo(app);
    }
    if (app.selKind != App::SelLight && app.selKind != App::SelGroup) {
        if (ImGui::SmallButton("Reset transform")) *xform = Mat4::identity();
    }
}

// Shading normals for one or many meshes (Maya: Soften / Harden Edge; Blender: Shade Smooth / Auto Smooth) -
// smooth-looking without adding geometry, unlike subdivision
static void normalsButtons(App& app, const std::vector<int>& ms) {
    Scene& sc = app.scene;
    if (ms.empty()) return;
    const Mesh& m0 = sc.meshes[ms[0]];
    const int cur = m0.normalAngle < 0 ? 0 : m0.normalAngle >= 179.5f ? 1 : 2;
    leftLabel(ms.size() > 1 ? "Normals (all)" : "Normals");
    const char* nb[3] = { "As imported", "Soft", "Auto" };
    const float w3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    for (int b = 0; b < 3; b++) {
        if (b) ImGui::SameLine();
        const bool on = cur == b;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(nb[b], ImVec2(w3, 0))) for (int k : ms) sc.meshes[k].normalAngle = b == 0 ? -1.0f : b == 1 ? 180.0f : 30.0f;
        if (on) ImGui::PopStyleColor();
    }
    g_labelPending = false;
    helpMarker("Shading only - no new triangles (subdivision adds them).\nAs imported: the file's normals. Soft: smooth everywhere (Maya Soften Edge / Blender Shade Smooth).\nAuto: smooth, but edges sharper than the angle stay hard.");
    if (cur == 2) { float a = m0.normalAngle; if (lSliderFloat("Hard above", &a, 1.0f, 179.0f, "%.0f deg")) for (int k : ms) sc.meshes[k].normalAngle = a; }
}

static void pivotFields(App& app) {
    if (app.selKind != App::SelMesh && app.selKind != App::SelCharacter && app.selKind != App::SelSnapshot &&
        app.selKind != App::SelExtra && app.selKind != App::SelGroup) return;
    leftLabel("Pivot");
    if (ImGui::Checkbox("Edit (D / Insert)", &app.pivotMode)) {}
    ImGui::SameLine();
    if (app.selKind == App::SelMesh && ImGui::SmallButton("Center##pivot")) {
        // Maya: Modify > Center Pivot - the middle of the mesh's bounds
        const Mesh& m = app.scene.meshes[app.selIndex];
        Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        for (const Vertex& v : m.vertices) { lo = Vec3(std::min(lo.x, v.pos[0]), std::min(lo.y, v.pos[1]), std::min(lo.z, v.pos[2])); hi = Vec3(std::max(hi.x, v.pos[0]), std::max(hi.y, v.pos[1]), std::max(hi.z, v.pos[2])); }
        if (!m.vertices.empty()) app.scene.meshes[app.selIndex].pivotOffset = (lo + hi) * 0.5f;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pivot to the middle of the mesh (Maya: Center Pivot)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset##pivot")) {
        if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].pivotOffset = Vec3(0, 0, 0);
        else if (app.selKind == App::SelCharacter) {
            Vec3 bmin, bmax;
            app.scene.computeBounds(app.nodeWorld, bmin, bmax);
            Vec3 c = inverse(app.modelXform).transformPoint((bmin + bmax) * 0.5f);
            app.turntablePivot = Vec3(c.x, app.scene.groundHeight, c.z);
        } else if (app.selKind == App::SelExtra) {
            app.scene.extras[app.selIndex].pivotSet = false;   // back to its feet
        } else if (app.selKind == App::SelGroup) {
            app.groups[app.selIndex].pivotOffset = Vec3(0, 0, 0);   // back to the members' middle
        } else {
            App::Snapshot& sn = app.snapshots[app.selIndex];
            sn.center = (sn.bmin + sn.bmax) * 0.5f; sn.center.y = sn.bmin.y;
        }
    }
    helpMarker("Like Maya's D key: while editing, the gizmo moves the pivot (where the object rotates and scales from) instead of the object.\n"
               "Works on meshes, characters, groups and snapshots. Reset puts it back: a mesh's or group's middle, a character's feet.");
}

static bool multiLightDetails(App& app);
static void detailsPanel(App& app) {
    Scene& sc = app.scene;
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted(selectionName(app));
    if (g_fontBold) ImGui::PopFont();
    if (multiLightDetails(app)) return;
    switch (app.selKind) {
    case App::SelNone:
        if (g_skyPicked) skyLightFields(app);
        else ImGui::TextDisabled("Nothing selected");
        break;
    case App::SelCharacter: {
        transformFields(app);
        pivotFields(app);
        {
            std::vector<int> ms;
            for (int k = 0; k < (int)sc.meshes.size(); k++) if (!sc.meshes[k].deleted && std::max(0, sc.meshes[k].owner) == 0 && !sc.meshes[k].prop) ms.push_back(k);
            normalsButtons(app, ms);
        }
        int level = 0;
        for (const Mesh& m : sc.meshes) level = std::max(level, m.subdivLevel);
        if (lSliderInt("Subdivision (all)", &level, 0, 2)) for (Mesh& m : sc.meshes) m.subdivLevel = level;
        helpMarker("Smooths every mesh (Loop subdivision), like Maya's smooth preview. Each level is 4x the triangles.");
        if (ImGui::SmallButton("Show all meshes")) for (Mesh& m : sc.meshes) if (!m.deleted) m.visible = true;
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove from the scene")) deleteSelectedOne(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Deletes this character (Del): its meshes, skeleton and rig. Props, lights, cameras and the\nother characters stay. Undo (Ctrl+Z) brings it back.");
        break;
    }
    case App::SelExtra: {
        Scene::ExtraChar& e = sc.extras[app.selIndex];
        transformFields(app);
        Scene& sub = *e.scene;
        subHeading("Animation");
        if (!sub.clips.empty()) {
            leftLabel("Clip");
            if (ImGui::BeginCombo("##xclip", sub.currentClip >= 0 ? sub.clips[sub.currentClip].name.c_str() : "(still)")) {
                if (ImGui::Selectable("(still)", sub.currentClip < 0)) sc.selectExtraClip(app.selIndex, -1);
                for (int i = 0; i < (int)sub.clips.size(); i++)
                    if (ImGui::Selectable(sub.clips[i].name.c_str(), sub.currentClip == i)) { sc.selectExtraClip(app.selIndex, i); app.timeJumped = true; }
                ImGui::EndCombo();
            }
            g_labelPending = false;
            helpMarker("Plays on the same timeline as the first character, looping if it's shorter.");
        } else ImGui::TextDisabled("No animation in this file.");
        if (ImGui::SmallButton("Import animation onto this character...")) importAnimationForDialog(app, app.selIndex);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play another FBX's animation (e.g. from Mixamo) on this character's skeleton.");
        if (ImGui::SmallButton("Remove from the scene")) deleteSelectedOne(app);
        break;
    }
    case App::SelMesh: {
        Mesh& m = sc.meshes[app.selIndex];
        lCheckbox("Visible", &m.visible);
        lCheckbox("Locked", &m.locked);
        helpMarker("Locked meshes can't be clicked in the viewport (handy for floors and backgrounds).");
        subHeading("Transform");
        transformFields(app);
        pivotFields(app);
        if (!m.skinned && !sc.joints.empty()) attachPanel(app, app.selIndex);
        // which character this mesh is part of (the Rig builder fits, binds and rigs a character's meshes together)
        {
            subHeading("Character");
            auto charName = [&](int o) -> std::string {
                if (o > 0 && o - 1 < (int)sc.extras.size()) return sc.extras[o - 1].name.empty() ? "Character " + std::to_string(o + 1) : sc.extras[o - 1].name;
                return sc.displayName.empty() ? std::string("Main character") : sc.displayName;
            };
            const std::string none = "None (a prop or set piece)";
            const std::string cur = m.prop ? none : charName(std::max(0, m.owner));
            std::vector<int> targets = { app.selIndex };
            if (app.multiKind == App::GroupMeshes) for (int k : app.multi) if (k != app.selIndex && k >= 0 && k < (int)sc.meshes.size()) targets.push_back(k);
            auto assign = [&](int o, bool prop) {
                int skipped = 0;
                for (int k : targets) {
                    Mesh& t = sc.meshes[k];
                    // a skinned mesh stays with the skeleton it's bound to
                    if (t.skinned && (prop || t.owner != o)) { skipped++; continue; }
                    t.prop = prop; t.owner = prop ? 0 : o; t.role = prop ? 1 : 0;
                }
                if (skipped) showToast(app, std::to_string(skipped) + " skinned mesh(es) left as they are - unbind them first (Rigging Toolkit > Skin weights)");
                else showToast(app, prop ? "Not part of a character" : "Part of " + charName(o));
            };
            leftLabel(targets.size() > 1 ? "Part of (all picked)" : "Part of");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##meshChar", cur.c_str())) {
                if (ImGui::Selectable(charName(0).c_str(), !m.prop && m.owner == 0)) assign(0, false);
                for (int e = 0; e < (int)sc.extras.size(); e++) {
                    if (sc.extras[e].removed) continue;
                    ImGui::PushID(e);
                    if (ImGui::Selectable(charName(e + 1).c_str(), !m.prop && m.owner == e + 1)) assign(e + 1, false);
                    ImGui::PopID();
                }
                if (ImGui::Selectable(none.c_str(), m.prop)) assign(0, true);
                ImGui::EndCombo();
            }
            g_labelPending = false;
            helpMarker("Pick several meshes (Ctrl+click in the Scene list) to put them all in one character: clothes, hair, eyes, armour. The Rig builder fits its guides to them and binds them with the body.");
        }
        subHeading("Mesh settings");
        {
            std::vector<int> ms = { app.selIndex };
            if (app.multiKind == App::GroupMeshes) for (int k : app.multi) if (k != app.selIndex && k >= 0 && k < (int)sc.meshes.size()) ms.push_back(k);
            normalsButtons(app, ms);
        }
        lSliderInt("Subdivision", &m.subdivLevel, 0, 2);
        {
            const char* modes[] = { "Catmull-Clark", "PN triangles", "Flat" };
            lCombo("Smoothing", &m.subdivMode, modes, 3);
            const char* om[] = { "Like the rest", "None", "Its own" };
            lCombo("Outline", &m.outlineMode, om, 3);
            helpMarker("This object's ink line (Visuals > Outlines): the same as everything else, none, or its own colour and width.");
            if (m.outlineMode == 2) {
                lColor3("Line colour", m.outlineColor);
                lSliderFloat("Line width", &m.outlineWidth, 0.0f, 4.0f, "%.2fx");
            }
        }
        helpMarker("Smooth preview, like Maya's 2 / 3 keys or Marmoset's subdivision. Each level is 4x the triangles.");
        lCheckbox("Show back faces", &m.twoSided);
        helpMarker("Draw this mesh from both sides (open meshes, planes, single-sided cloth) even with backface culling on.");
        lCheckbox("Backface culling (scene)", &app.settings.backfaceCulling);
        helpMarker("Hide the back of faces for every mesh (faster). Materials set to Double sided and meshes with\nShow back faces are always drawn from both sides.");
        leftLabel("Triangles");
        ImGui::Text("%zu%s", m.indices.size() / 3, m.skinned ? "  (skinned)" : "");
        subHeading("Materials");
        for (size_t pi = 0; pi < m.parts.size(); pi++) {
            ImGui::PushID((int)pi);
            char label[32];
            snprintf(label, sizeof(label), "Slot %zu", pi + 1);
            leftLabel(label);
            if (ImGui::Selectable(sc.materials[m.parts[pi].material].name.c_str(), app.selMaterial == m.parts[pi].material)) {
                app.selMaterial = m.parts[pi].material;
                ImGui::SetWindowFocus("###materials");
            }
            g_labelPending = false;
            ImGui::PopID();
        }
        if (!m.colorSetNames.empty() || app.physics.clothVertices(app.selIndex)) {
            subHeading("Cloth");
            if (app.selIndex < (int)app.physics.clothMeshes.size()) {
                ClothMeshSettings& cs = app.physics.clothMeshes[app.selIndex];
                if (lCheckbox("Simulate as cloth", &cs.enabled)) app.physics.markDirty();
                if (cs.enabled && lSliderFloat("Max distance", &cs.maxDistance, 0.01f, 5.0f, "%.2f m")) app.physics.markDirty();
            }
            if (ImGui::SmallButton(app.paint.active ? "Painting... (Done)" : "Paint cloth weights")) { if (app.paint.active) endPaint(app); else startPaint(app, app.selIndex); }
            helpMarker("Paint which parts simulate, right in the viewport: white = moves with physics, black = stays on the skin.");
        } else {
            if (ImGui::SmallButton("Make cloth")) makeMeshCloth(app, app.selIndex);
            helpMarker("Simulates this mesh as cloth, pinned along its top. Then paint it, or paint a 'cloth' colour set in Maya.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Paint cloth weights")) startPaint(app, app.selIndex);
            helpMarker("Start from nothing simulated and paint the parts that should move (white).");
        }
        break;
    }
    case App::SelSnapshot: {
        App::Snapshot& sn = app.snapshots[app.selIndex];
        lCheckbox("Visible", &sn.visible);
        transformFields(app);
        pivotFields(app);
        break;
    }
    case App::SelCollider: {
        App::Collider& c = app.colliders[app.selIndex];
        if (c.linkedMesh >= 0) {
            ImGui::TextDisabled("Follows %s", sc.meshes[c.linkedMesh].name.c_str());
            lSliderFloat("Radius", &c.radius, 0.01f, 5.0f, "%.3f");
            lCheckbox("Enabled", &c.enabled);
            break;
        }
        transformFields(app);
        const char* shapes[] = { "Sphere", "Capsule" };
        lCombo("Shape", &c.shape, shapes, 2);
        lSliderFloat("Radius", &c.radius, 0.01f, 5.0f, "%.3f");
        if (c.shape == 1) lSliderFloat("Half length", &c.halfLength, 0.0f, 5.0f, "%.3f");
        lCheckbox("Enabled", &c.enabled);
        helpMarker("Cloth and hair collide with enabled colliders. Move it with the gizmo while the simulation runs.");
        break;
    }
    case App::SelLight: {
        ExtraLight& l = app.settings.lights[app.selIndex];
        lInputText("Name", l.name, sizeof(l.name));
        const char* types[] = { "Sun (directional)", "Spot", "Point", "Area (soft panel)" };
        if (lCombo("Type", &l.type, types, 4) && l.type == LightArea && l.radius < 0.1f) l.radius = 0.5f;
        helpMarker("Sun: parallel light from far away. Spot: a cone. Point: a bulb shining every way.\nArea: a soft panel (like a softbox) shining one way - its Size makes the light and shadows softer.");
        lCheckbox("On", &l.enabled);
        lCheckbox("Follow the model", &l.follow);
        helpMarker("This light moves and turns with the character, even when the others stay put.\nAll lights at once: Lighting > Lights move with.");
        lColor3("Colour", l.color);
        lSliderFloat("Intensity", &l.intensity, 0.0f, l.type == LightDirectional ? 10.0f : 200.0f, "%.2f");
        helpMarker(l.type == LightDirectional ? "Brightness, like the key light." : "Brightness at 1 m. It falls off with distance like a real bulb.");
        if (l.type != LightDirectional) {
            transformFields(app);
            lSliderFloat("Range", &l.range, 0.1f, 100.0f, "%.1f m");
            helpMarker("The light fades to nothing by this distance.");
            lSliderFloat("Size", &l.radius, 0.0f, 5.0f, "%.2f m");
            helpMarker("Size of the bulb. Bigger = softer shadows and highlights (ray traced).");
        } else {
            lSliderFloat("Softness", &l.radius, 0.0f, 60.0f, "%.1f deg");
            helpMarker("Angular size of the light. Bigger = softer shadows (ray traced).");
        }
        if (l.type == LightSpot) {
            lSliderFloat("Cone angle", &l.spotAngle, 5.0f, 170.0f, "%.0f deg");
            lSliderFloat("Cone softness", &l.spotBlend, 0.0f, 1.0f);
        }
        if (l.type != LightOmni) {
            lSliderFloat("Rotation", &l.yaw, -180.0f, 180.0f, "%.0f deg");
            lSliderFloat("Tilt", &l.pitch, -89.0f, 89.0f, "%.0f deg");
            if (ImGui::SmallButton("Aim at character")) aimLight(app, l);
        }
        if (ImGui::SmallButton("Delete light")) deleteLight(app, app.selIndex);
        break;
    }
    case App::SelStudioLight: {
        LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        const char* tips[3] = { "The main light and the only one with real-time shadows.", "Softer light that lifts the dark side.", "Light from behind that outlines the silhouette." };
        lCheckbox("On", &ls[app.selIndex]->enabled);
        lCheckbox("Follow the model", &ls[app.selIndex]->follow);
        helpMarker("Turns with the character (rotating it, the turntable) even when the other lights stay put.\nAll lights at once: Lighting > Lights move with.");
        lightUI(selectionName(app), tips[app.selIndex], *ls[app.selIndex]);
        if (ImGui::SmallButton("Reset to preset")) resetStudioLight(app, app.selIndex);
        helpMarker("Puts this light back to the values of the look preset you last applied (Lights > Presets).");
        break;
    }
    case App::SelCamera: {
        App::UserCamera& c = app.userCameras[app.selIndex];
        char buf[64];
        snprintf(buf, sizeof(buf), "%s", c.name.c_str());
        if (lInputText("Name", buf, sizeof(buf))) c.name = buf;
        lSliderFloat("Lens", &c.orbit.focalLength, 12.0f, 200.0f, "%.0f mm");
        if (ImGui::SmallButton("Look through")) { setActiveOrbit(app); app.orbit = c.orbit; }
        ImGui::SameLine();
        if (ImGui::SmallButton("Set to current view")) c.orbit = app.orbit;
        if (ImGui::SmallButton("Delete camera")) { deleteSelected(app); }
        break;
    }
    case App::SelGroup: {
        // Attributes all the members share: change one value, every member follows.
        App::Group& g = app.groups[app.selIndex];
        char buf[64];
        snprintf(buf, sizeof(buf), "%s", g.name.c_str());
        if (lInputText("Name", buf, sizeof(buf))) g.name = buf;
        leftLabel("Items");
        ImGui::Text("%zu", g.members.size());
        if (g.members.empty()) break;
        transformFields(app);
        if (g.kind == App::GroupMeshes) {
            int first = g.members[0];
            bool vis = sc.meshes[first].visible, lock = sc.meshes[first].locked;
            int level = sc.meshes[first].subdivLevel;
            if (lCheckbox("Visible", &vis)) for (int m : g.members) sc.meshes[m].visible = vis;
            if (lCheckbox("Locked", &lock)) for (int m : g.members) sc.meshes[m].locked = lock;
            normalsButtons(app, g.members);
            if (lSliderInt("Subdivision", &level, 0, 2)) for (int m : g.members) sc.meshes[m].subdivLevel = level;
            leftLabel("Material");
            if (ImGui::BeginCombo("##grpmat", "Set for all...")) {
                for (int mi = 0; mi < (int)sc.materials.size(); mi++) {
                    ImGui::PushID(mi);
                    if (ImGui::Selectable(sc.materials[mi].name.c_str())) for (int m : g.members) for (MeshPart& p : sc.meshes[m].parts) p.material = mi;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            g_labelPending = false;
        } else if (g.kind == App::GroupLights) {
            ExtraLight& f = app.settings.lights[g.members[0]];
            bool on = f.enabled;
            if (lCheckbox("On", &on)) for (int m : g.members) app.settings.lights[m].enabled = on;
            float inten = f.intensity;
            if (lSliderFloat("Intensity", &inten, 0.0f, 200.0f, "%.2f")) {
                float old = f.intensity;
                for (int m : g.members) {
                    ExtraLight& l = app.settings.lights[m];
                    l.intensity = old > 1e-6f ? l.intensity * (inten / old) : inten;
                }
            }
            helpMarker("Scales every light in the group, keeping how bright they are relative to each other.");
            float col[3] = { f.color[0], f.color[1], f.color[2] };
            if (lColor3("Colour", col)) for (int m : g.members) std::memcpy(app.settings.lights[m].color, col, sizeof(col));
            float size = f.radius;
            if (lSliderFloat("Size / softness", &size, 0.0f, 5.0f)) for (int m : g.members) app.settings.lights[m].radius = size;
            if (ImGui::SmallButton("Aim all at character")) for (int m : g.members) aimLight(app, app.settings.lights[m]);
        } else if (g.kind == App::GroupColliders) {
            bool on = app.colliders[g.members[0]].enabled;
            if (lCheckbox("Enabled", &on)) for (int m : g.members) app.colliders[m].enabled = on;
            float r = app.colliders[g.members[0]].radius;
            if (lSliderFloat("Radius", &r, 0.01f, 5.0f, "%.3f")) for (int m : g.members) app.colliders[m].radius = r;
        } else if (g.kind == App::GroupSnapshots) {
            bool vis = app.snapshots[g.members[0]].visible;
            if (lCheckbox("Visible", &vis)) for (int m : g.members) app.snapshots[m].visible = vis;
        } else if (g.kind == App::GroupCameras) {
            float lens = app.userCameras[g.members[0]].orbit.focalLength;
            if (lSliderFloat("Lens", &lens, 12.0f, 200.0f, "%.0f mm")) for (int m : g.members) app.userCameras[m].orbit.focalLength = lens;
        }
        if (ImGui::SmallButton("Ungroup")) { app.groups.erase(app.groups.begin() + app.selIndex); app.selKind = App::SelNone; app.selIndex = -1; }
        break;
    }
    case App::SelClip: {
        const AnimClip& c = sc.clips[app.selIndex];
        leftLabel("Length");
        ImGui::Text("%.2f s  (%d frames)", c.timeEnd - c.timeBegin, (int)std::lround((c.timeEnd - c.timeBegin) * (c.fps > 0 ? c.fps : sc.fps)));
        leftLabel("Source");
        ImGui::TextUnformatted(c.external >= 0 ? "Imported onto this skeleton" : "From the character file");
        if (c.external >= 0 && !app.retargetReport.empty()) { leftLabel("Joints"); ImGui::TextWrapped("%s", app.retargetReport.c_str()); }
        if (ImGui::SmallButton("Play")) playClip(app, app.selIndex);
        ImGui::SameLine();
        if (ImGui::SmallButton("Add to sequence")) {
            sc.updateSequence(); Scene::SeqItem it; it.clip = app.selIndex; it.blend = 0; it.start = sc.sequenceLength();
            sc.sequence.push_back(it); sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete clip")) { deleteSelectedOne(app); break; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this clip from the scene (Del). The file isn't touched.");
        break;
    }
    }
}

bool inMulti(const App& app, int kind, int idx) {
    return app.multiKind == kind && std::find(app.multi.begin(), app.multi.end(), idx) != app.multi.end();
}

static int groupOf(const App& app, int kind, int idx) {
    for (int g = 0; g < (int)app.groups.size(); g++)
        if (app.groups[g].kind == kind && std::find(app.groups[g].members.begin(), app.groups[g].members.end(), idx) != app.groups[g].members.end()) return g;
    return -1;
}

// Click = select; Ctrl+click = add to / remove from the multi-selection (same kind only).
// Renaming characters and lights in place, like meshes: double-click the row or F2
static std::string g_renKey;
static bool g_renFocus = false;
static char g_renBuf[128] = "";
static void startRename(const std::string& key, const std::string& cur) {
    g_renKey = key; g_renFocus = true;
    snprintf(g_renBuf, sizeof(g_renBuf), "%s", cur.c_str());
}
// draws the name box instead of the row while renaming this one (commit gets the new name)
template <class F> static bool renameRow(const std::string& key, float indent, F commit) {
    if (g_renKey.empty() || g_renKey != key) return false;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent + 20 * dpi);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (g_renFocus) { ImGui::SetKeyboardFocusHere(); g_renFocus = false; }
    ImGui::PushID(key.c_str());
    const bool enter = ImGui::InputText("##rowname", g_renBuf, sizeof(g_renBuf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool done = enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) g_renKey.clear();
    else if (done) {
        std::string nm = g_renBuf;
        while (!nm.empty() && nm.back() == ' ') nm.pop_back();
        if (!nm.empty()) commit(nm);
        g_renKey.clear();
    }
    ImGui::PopID();
    return true;
}
static std::string extraKey(int k) { return "xcr" + std::to_string(k); }
static std::string lightKey(int i) { return "xl" + std::to_string(i); }

// Renaming a mesh in place: double-click its row or press F2 (Enter keeps it, Esc cancels)
static int g_renameMesh = -1;
static bool g_renameFocus = false;
static char g_meshNameBuf[128] = "";
static void startMeshRename(App& app, int i) {
    if (i < 0 || i >= (int)app.scene.meshes.size()) return;
    g_renameMesh = i; g_renameFocus = true;
    snprintf(g_meshNameBuf, sizeof(g_meshNameBuf), "%s", app.scene.meshes[i].name.c_str());
}
// draws the name box in the row instead of the row; true while renaming this one
static bool meshRenameRow(App& app, int i, float indent) {
    if (g_renameMesh != i) return false;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent + 20 * dpi);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (g_renameFocus) { ImGui::SetKeyboardFocusHere(); g_renameFocus = false; }
    ImGui::PushID(i);
    const bool enter = ImGui::InputText("##meshname", g_meshNameBuf, sizeof(g_meshNameBuf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool done = enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) g_renameMesh = -1;
    else if (done) {
        std::string nm = g_meshNameBuf;
        while (!nm.empty() && nm.back() == ' ') nm.pop_back();
        if (!nm.empty() && i < (int)app.scene.meshes.size()) app.scene.meshes[i].name = nm;
        g_renameMesh = -1;
    }
    ImGui::PopID();
    return true;
}

static void itemClicked(App& app, int kind, App::SelKind sk, int idx) {
    if (ImGui::GetIO().KeyShift && kind >= 0 && app.selKind == sk && app.selIndex >= 0) {
        // Shift + click: everything between the last clicked item and this one (like Maya's Outliner)
        int a = std::min(app.selIndex, idx), b = std::max(app.selIndex, idx);
        if (app.multiKind != kind) app.multi.clear();
        app.multiKind = kind;
        for (int i = a; i <= b; i++) {
            if (kind == App::GroupMeshes && i < (int)app.scene.meshes.size() && app.scene.meshes[i].deleted) continue;
            if (std::find(app.multi.begin(), app.multi.end(), i) == app.multi.end()) app.multi.push_back(i);
        }
        selectItem(app, sk, idx);
        return;
    }
    if (ImGui::GetIO().KeyCtrl && kind >= 0) {
        if (app.multiKind != kind) {
            app.multi.clear();
            app.multiKind = kind;
            if (app.selKind == sk && app.selIndex >= 0 && app.selIndex != idx) app.multi.push_back(app.selIndex);
        }
        auto it = std::find(app.multi.begin(), app.multi.end(), idx);
        if (it != app.multi.end()) app.multi.erase(it); else app.multi.push_back(idx);
    } else { app.multi.assign(1, idx); app.multiKind = kind; }
    selectItem(app, sk, idx);
}

// Lights: the key / fill / rim and the added lights pick together (Ctrl / Shift + click).
// In the multi-selection the studio lights are -1 (key), -2 (fill), -3 (rim).
static void lightClicked(App& app, int code) {
    auto codeOfSel = [&]() { return app.selKind == App::SelStudioLight ? -1 - app.selIndex : app.selKind == App::SelLight ? app.selIndex : -100; };
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl || io.KeyShift) {
        if (app.multiKind != App::GroupLights) {
            app.multi.clear();
            app.multiKind = App::GroupLights;
            const int cur = codeOfSel();
            if (cur != -100 && cur != code) app.multi.push_back(cur);
        }
        if (io.KeyShift) {
            // everything between: in Outliner order (key, fill, rim, then the added lights)
            auto order = [](int c) { return c < 0 ? -1 - c : 3 + c; };
            const int cur = codeOfSel();
            if (cur != -100) {
                const int a = std::min(order(cur), order(code)), b = std::max(order(cur), order(code));
                for (int o = a; o <= b; o++) {
                    const int c = o < 3 ? -1 - o : o - 3;
                    if (c < 0 && studioLight(app, -1 - c)->removed) continue;
                    if (std::find(app.multi.begin(), app.multi.end(), c) == app.multi.end()) app.multi.push_back(c);
                }
            }
        } else {
            auto it = std::find(app.multi.begin(), app.multi.end(), code);
            if (it != app.multi.end()) app.multi.erase(it); else app.multi.push_back(code);
        }
    } else { app.multi.assign(1, code); app.multiKind = App::GroupLights; }
    if (code < 0) selectItem(app, App::SelStudioLight, -1 - code); else selectItem(app, App::SelLight, code);
}

// Several lights picked: what they share, set on all of them at once
static bool multiLightDetails(App& app) {
    if (app.multiKind != App::GroupLights || app.multi.size() < 2) return false;
    if (app.selKind != App::SelLight && app.selKind != App::SelStudioLight) return false;
    RenderSettings& s = app.settings;
    std::vector<bool*> on, follow; std::vector<float*> inten; std::vector<float*> cols;
    for (int c : app.multi) {
        if (c < 0) { LightSettings* l = studioLight(app, -1 - c); if (!l || l->removed) continue; on.push_back(&l->enabled); follow.push_back(&l->follow); inten.push_back(&l->intensity); cols.push_back(l->color); }
        else if (c < s.lightCount) { ExtraLight& l = s.lights[c]; on.push_back(&l.enabled); follow.push_back(&l.follow); inten.push_back(&l.intensity); cols.push_back(l.color); }
    }
    if (on.empty()) return false;
    ImGui::TextDisabled("%zu lights", on.size());
    auto allOf = [](const std::vector<bool*>& v) { for (bool* b : v) if (!*b) return false; return true; };
    auto anyOf = [](const std::vector<bool*>& v) { for (bool* b : v) if (*b) return true; return false; };
    auto triBox = [&](const char* label, std::vector<bool*>& v) {
        bool all = allOf(v);
        const bool mixed = !all && anyOf(v);
        if (mixed) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
        if (lCheckbox(label, &all)) for (bool* b : v) *b = all;
        if (mixed) ImGui::PopItemFlag();
    };
    triBox("On", on);
    triBox("Follow the model", follow);
    helpMarker("Moves and turns with the character. Off: the lights stay put, like a real studio.");
    // brightness: scaled together, keeping how they compare (back to x1 when let go)
    static float scale = 1.0f, applied = 1.0f;
    if (lSliderFloat("Brightness", &scale, 0.25f, 4.0f, "x %.2f", ImGuiSliderFlags_Logarithmic)) {
        const float k = scale / std::max(1e-4f, applied);
        for (float* f : inten) *f *= k;
        applied = scale;
    }
    if (!ImGui::IsItemActive()) scale = applied = 1.0f;
    float col[3] = { cols[0][0], cols[0][1], cols[0][2] };
    if (lColor3("Colour", col)) for (float* c : cols) { c[0] = col[0]; c[1] = col[1]; c[2] = col[2]; }
    ImGui::TextDisabled("The gizmo moves them together.");
    return true;
}

static void moveToGroup(App& app, int kind, const std::vector<int>& items, int target) {
    for (App::Group& g : app.groups) {
        if (g.kind != kind) continue;
        for (int it : items) g.members.erase(std::remove(g.members.begin(), g.members.end(), it), g.members.end());
    }
    if (target >= 0) for (int it : items) app.groups[target].members.push_back(it);
}

void newGroup(App& app, int kind, const std::vector<int>& items) {
    static const char* names[] = { "Meshes", "Lights", "Colliders", "Snapshots", "Cameras" };
    App::Group g;
    g.kind = kind;
    int n = 1;
    for (const App::Group& o : app.groups) if (o.kind == kind) n++;
    g.name = std::string(names[std::clamp(kind, 0, 4)]) + " group " + std::to_string(n);
    app.groups.push_back(g);
    moveToGroup(app, kind, items, (int)app.groups.size() - 1);
    selectItem(app, App::SelGroup, (int)app.groups.size() - 1);
    app.multi.clear();
}

static int g_ctxKind = -1, g_ctxIndex = -1, g_ctxGroup = -1;

static char g_renameBuf[64] = "";

// Meshes dragged in the Scene list: the dragged one, or every picked mesh if it's one of them
static std::vector<int> draggedMeshes(App& app, int i) {
    if (inMulti(app, App::GroupMeshes, i) && app.multi.size() > 1) return app.multi;
    return { i };
}
// Into a character (owner >= 0) or out to the props (prop): what the "Part of" menu does; skinned meshes stay
// with the skeleton they're bound to
static void moveMeshesTo(App& app, const std::vector<int>& ids, int owner, bool prop) {
    Scene& sc = app.scene;
    int moved = 0, skipped = 0;
    for (int k : ids) {
        if (k < 0 || k >= (int)sc.meshes.size()) continue;
        Mesh& t = sc.meshes[k];
        if (t.skinned && (prop || t.owner != owner)) { skipped++; continue; }
        t.prop = prop; t.owner = prop ? 0 : owner; t.role = prop ? 1 : 0;
        moved++;
    }
    if (skipped) showToast(app, std::to_string(skipped) + " skinned mesh(es) left as they are - unbind them first (Rigging Toolkit > Skin weights)");
    else if (moved) showToast(app, prop ? "Moved to Objects & set" : "Moved into the character");
}
// a mesh row's drag (payload: its index) and the rows that take it
static int g_dragMesh = -1;
static void meshRowDrag(int i) { g_dragMesh = i; g_rowDragType = "STAGER_MESH"; g_rowDragData = &g_dragMesh; g_rowDragSize = sizeof(int); }
static int droppedMesh() { if (g_rowDropped.size() != sizeof(int)) return -1; int m; std::memcpy(&m, g_rowDropped.data(), sizeof(int)); return m; }

// Right-click menu for an item or a group.
static void outlinerContextMenus(App& app) {
    if (ImGui::BeginPopup("##itemctx")) {
        std::vector<int> items;
        if (inMulti(app, g_ctxKind, g_ctxIndex) && app.multi.size() > 1) items = app.multi; else items.assign(1, g_ctxIndex);
        char label[96];
        snprintf(label, sizeof(label), items.size() > 1 ? "New group from %zu selected" : "New group", items.size());
        if (ImGui::MenuItem(label)) newGroup(app, g_ctxKind, items);
        for (int g = 0; g < (int)app.groups.size(); g++) {
            if (app.groups[g].kind != g_ctxKind) continue;
            ImGui::PushID(g);
            std::string t = "Move to \"" + app.groups[g].name + "\"";
            if (ImGui::MenuItem(t.c_str())) moveToGroup(app, g_ctxKind, items, g);
            ImGui::PopID();
        }
        if (groupOf(app, g_ctxKind, g_ctxIndex) >= 0 && ImGui::MenuItem("Remove from group")) moveToGroup(app, g_ctxKind, items, -1);
        if (g_ctxKind == App::GroupMeshes && g_ctxIndex >= 0 && g_ctxIndex < (int)app.scene.meshes.size()) {
            ImGui::Separator();
            if (ImGui::MenuItem(items.size() > 1 ? "Duplicate selected" : "Duplicate", "Ctrl+D")) {
                if (!inMulti(app, App::GroupMeshes, g_ctxIndex)) { app.selKind = App::SelMesh; app.selIndex = g_ctxIndex; app.multi.clear(); }
                duplicateSelected(app);
            }
            if (ImGui::BeginMenu("Move to")) {
                Scene& sc = app.scene;
                if (ImGui::MenuItem(sc.displayName.empty() ? "Main character" : sc.displayName.c_str())) moveMeshesTo(app, items, 0, false);
                for (int e = 0; e < (int)sc.extras.size(); e++) {
                    if (sc.extras[e].removed) continue;
                    ImGui::PushID(e);
                    if (ImGui::MenuItem(sc.extras[e].name.empty() ? ("Character " + std::to_string(e + 2)).c_str() : sc.extras[e].name.c_str())) moveMeshesTo(app, items, e + 1, false);
                    ImGui::PopID();
                }
                if (ImGui::MenuItem("Objects & set (a prop)")) moveMeshesTo(app, items, 0, true);
                ImGui::EndMenu();
            }
            bool isCloth = g_ctxIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[g_ctxIndex].enabled;
            if (!isCloth && ImGui::MenuItem("Convert to cloth")) makeMeshCloth(app, g_ctxIndex);
            { bool mc = isMeshCollider(app, g_ctxIndex); if (!isCloth && ImGui::MenuItem("Cloth collider (this mesh's surface)", nullptr, mc)) setMeshCollider(app, g_ctxIndex, !mc); }
            if (ImGui::BeginMenu("Type")) {
                for (int r = 0; r < 5; r++) if (ImGui::MenuItem(kRoleNames[r], nullptr, app.scene.meshes[g_ctxIndex].role == r)) setMeshRole(app, g_ctxIndex, r);
                ImGui::EndMenu();
            }
            if (isCloth && ImGui::MenuItem("Stop simulating as cloth")) { app.physics.clothMeshes[g_ctxIndex].enabled = false; app.physics.markDirty(); }
            if (ImGui::MenuItem("Paint cloth weights")) startPaint(app, g_ctxIndex);
        }
        ImGui::Separator();
        {
            static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
            snprintf(label, sizeof(label), items.size() > 1 ? "Delete %zu selected" : "Delete", items.size());
            if (g_ctxKind >= 0 && g_ctxKind < 5 && ImGui::MenuItem(label, "Del")) {
                std::sort(items.rbegin(), items.rend());
                for (int i : items) deleteOne(app, kindSel[g_ctxKind], i);
                app.multi.clear();
                app.selKind = App::SelNone; app.selIndex = -1;
            }
        }
        ImGui::Separator();
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##studioctx")) {
        if (LightSettings* sl = studioLight(app, g_ctxStudio)) {
            if (ImGui::MenuItem(sl->enabled ? "Turn off" : "Turn on")) sl->enabled = !sl->enabled;
            if (ImGui::MenuItem("Reset to the preset's values")) resetStudioLight(app, g_ctxStudio);
            if (ImGui::MenuItem("Delete", "Del")) { sl->removed = true; if (app.selKind == App::SelStudioLight && app.selIndex == g_ctxStudio) selectItem(app, App::SelNone, -1); }
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##groupctx")) {
        if (g_ctxGroup >= 0 && g_ctxGroup < (int)app.groups.size()) {
            App::Group& g = app.groups[g_ctxGroup];
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
            if (ImGui::InputText("##rename", g_renameBuf, sizeof(g_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue)) { g.name = g_renameBuf; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Rename")) { g.name = g_renameBuf; ImGui::CloseCurrentPopup(); }
            if (ImGui::MenuItem("Ungroup (keep the items)")) {
                app.groups.erase(app.groups.begin() + g_ctxGroup);
                if (app.selKind == App::SelGroup) { app.selKind = App::SelNone; app.selIndex = -1; }
            }
        }
        ImGui::EndPopup();
    }
}

// Draws the groups of one kind (folders with their members) and then the ungrouped items.
// drawItem(index, indent) draws one row and returns true if it was right-clicked.
static void kindList(App& app, int kind, int count, const std::function<bool(int, float)>& drawItem) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    for (int g = 0; g < (int)app.groups.size(); g++) {
        App::Group& grp = app.groups[g];
        if (grp.kind != kind) continue;
        char id[24];
        snprintf(id, sizeof(id), "grp%d", g);
        std::string label = grp.name + "  (" + std::to_string(grp.members.size()) + ")";
        bool rc = false;
        // a mesh group is also a layer (Maya's display layers): its eye hides / shows every mesh in it, its lock
        // makes them Reference - seen, but a click (or a box) goes through them to the controls
        bool gv = true, gl = true, anyM = false;
        if (kind == App::GroupMeshes)
            for (int mi : grp.members) if (mi >= 0 && mi < (int)app.scene.meshes.size()) { anyM = true; gv = gv && app.scene.meshes[mi].visible; gl = gl && app.scene.meshes[mi].locked; }
        const bool gv0 = gv, gl0 = gl;
        g_rowOpen = &grp.open; g_rowTag = "Group";
        if (kind == App::GroupMeshes) g_rowDropType = "STAGER_MESH";
        if (outlinerRow(id, Icon_folder, label.c_str(), app.selKind == App::SelGroup && app.selIndex == g, 0, anyM ? &gv : nullptr, anyM ? &gl : nullptr,
                        "Group: select it to move and edit all its items together. Double-click to fold. Right-click to rename / ungroup.", &rc)) {
            if (ImGui::IsMouseDoubleClicked(0)) grp.open = !grp.open;
            selectItem(app, App::SelGroup, g);
            app.multi.clear();
        }
        if (kind == App::GroupMeshes && droppedMesh() >= 0) {
            // dropped on a group: into it (and into the character the groups belong to)
            const std::vector<int> ids = draggedMeshes(app, droppedMesh());
            moveMeshesTo(app, ids, 0, false);
            std::vector<int> ok;
            for (int k2 : ids) if (k2 >= 0 && k2 < (int)app.scene.meshes.size() && !app.scene.meshes[k2].prop && app.scene.meshes[k2].owner == 0) ok.push_back(k2);
            moveToGroup(app, kind, ok, g);
        }
        if (gv != gv0) for (int mi : grp.members) if (mi >= 0 && mi < (int)app.scene.meshes.size()) app.scene.meshes[mi].visible = gv;
        if (gl != gl0) { for (int mi : grp.members) if (mi >= 0 && mi < (int)app.scene.meshes.size()) app.scene.meshes[mi].locked = gl; showToast(app, gl ? grp.name + ": reference (can't be clicked)" : grp.name + ": clickable again"); }
        if (rc) { g_ctxGroup = g; snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", grp.name.c_str()); ImGui::OpenPopup("##groupctx"); }
        if (grp.open)
            for (int m : grp.members)
                if (m >= 0 && m < count && drawItem(m, 14 * dpi)) { g_ctxKind = kind; g_ctxIndex = m; ImGui::OpenPopup("##itemctx"); }
    }
    for (int i = 0; i < count; i++) {
        if (groupOf(app, kind, i) >= 0) continue;
        if (drawItem(i, 0)) { g_ctxKind = kind; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
    }
}

// Stage settings pages (Marmoset's Render / Sky / Camera objects): their row under Stage shows the page
// in the Properties below. -1: none (the selected object's properties show instead).
static int g_stagePage = -1;
// Each settings page is its own tab (beside Scene): open it and bring it to the front
void openStagePage(App& app, int page) {
    g_stagePage = page;
    bool* show[4] = { &app.showExport, &app.showLook, &app.showVisuals, &app.showPhysics };
    static const char* ids[4] = { "###render", "###lights", "###visuals", "###physics" };
    *show[std::clamp(page, 0, 3)] = true;
    g_focusTab = ids[std::clamp(page, 0, 3)];
    g_focusTabFrames = 2;
}

void outlinerWindow(App& app) {
    if (!app.showScene) return;
    if (g_focusSceneTab || (g_focusTab && std::strcmp(g_focusTab, "###outliner") == 0)) { ImGui::SetNextWindowFocus(); g_focusSceneTab = false; }
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f * ImGui::GetStyle().FontScaleDpi);
    const bool olOpen = ImGui::Begin(IL(IC_LIST, "Scene###outliner"), &app.showScene);
    if (!olOpen) { ImGui::End(); ImGui::PopStyleVar(); return; }
    struct PopSV { ~PopSV() { ImGui::PopStyleVar(); } } popSV;
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
        if (app.selKind == App::SelMesh) startMeshRename(app, app.selIndex);
        else if (app.selKind == App::SelCharacter) startRename("char", sc.displayName);
        else if (app.selKind == App::SelExtra && app.selIndex >= 0 && app.selIndex < (int)sc.extras.size()) startRename(extraKey(app.selIndex), sc.extras[app.selIndex].name);
        else if (app.selKind == App::SelStudioLight && app.selIndex >= 0 && app.selIndex < 3) {
            static const char* dn[3] = { "Key light", "Fill light", "Rim light" };
            startRename("sl" + std::to_string(app.selIndex), app.studioLightNames[app.selIndex].empty() ? dn[app.selIndex] : app.studioLightNames[app.selIndex]);
        }
        else if (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) startRename(lightKey(app.selIndex), app.settings.lights[app.selIndex].name);
    }
    // a little smaller than the rest, like a tree list (Maya / Marmoset outliners)
    const int fontDepth = GImGui->FontStack.Size;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.9f);

    {
        // icon row: add, import, group
        // drawn (not font glyphs, which sit off centre and got clipped at the top)
        auto icon = [&](const char* id, int kind, const char* tip) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            const float sz = ImGui::GetFrameHeight();
            bool hit = ImGui::Button(id, ImVec2(sz, sz));
            ImGui::PopStyleColor();
            const ImVec2 a0 = ImGui::GetItemRectMin(), a1 = ImGui::GetItemRectMax();
            const ImVec2 c((a0.x + a1.x) * 0.5f, (a0.y + a1.y) * 0.5f);
            const float r = (a1.y - a0.y) * 0.28f, t = std::max(1.2f, 1.4f * dpi);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 col = IM_COL32(215, 215, 215, 255);
            if (kind == 0) { dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, t); dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, t); }
            else if (kind == 1) {
                // a folder: tab on top-left, body below
                const float w = r * 1.15f, h = r * 0.85f;
                dl->AddRect(ImVec2(c.x - w, c.y - h * 0.6f), ImVec2(c.x + w, c.y + h), col, 1.5f * dpi, 0, t);
                dl->AddLine(ImVec2(c.x - w, c.y - h * 0.6f), ImVec2(c.x - w, c.y - h), col, t);
                dl->AddLine(ImVec2(c.x - w, c.y - h), ImVec2(c.x - w * 0.15f, c.y - h), col, t);
                dl->AddLine(ImVec2(c.x - w * 0.15f, c.y - h), ImVec2(c.x + w * 0.1f, c.y - h * 0.6f), col, t);
            } else {
                for (int k = 0; k < 3; k++) { const float y = c.y - r * 0.6f + k * r * 0.6f; dl->AddRect(ImVec2(c.x - r, y - r * 0.22f), ImVec2(c.x + r, y + r * 0.22f), col, 1.0f, 0, t * 0.8f); }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
            ImGui::SameLine(0, 2 * dpi);
            return hit;
        };
        if (icon("##add", 0, "Add a light, camera, prop or collider")) ImGui::OpenPopup("##addpopup");
        if (ImGui::BeginPopup("##addpopup")) { addMenuItems(app); ImGui::EndPopup(); }
        if (icon("##imp", 1, "Import FBX / OBJ")) importDialog(app);
        if (app.multi.size() > 1 && icon("##grp", 2, "Group selected (Ctrl+G)")) newGroup(app, app.multiKind, app.multi);
        // search (Ctrl+F): meshes, joints, controls, lights, cameras... by name
        static char search[96] = "";
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##scenesearch", "Search (Ctrl+F)", search, sizeof(search));
        if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape)) search[0] = 0;
        g_sceneFilter = search;
        while (!g_sceneFilter.empty() && g_sceneFilter.back() == ' ') g_sceneFilter.pop_back();
        for (char& ch : g_sceneFilter) ch = (char)std::tolower((unsigned char)ch);
    }

    float treeH = std::max(140.0f * dpi, ImGui::GetContentRegionAvail().y * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
    ImGui::BeginChild("##tree", ImVec2(0, treeH), ImGuiChildFlags_ResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4 * dpi, 1 * dpi));

    // the main character (gone once it's deleted: its meshes and skeleton are set aside)
    bool mainAlive = false;
    for (const Mesh& m : sc.meshes) if (m.owner == 0 && !m.deleted && !m.prop) { mainAlive = true; break; }
    if (!mainAlive) for (const Joint& j : sc.joints) if (j.owner == 0) { mainAlive = true; break; }
    if (mainAlive) {
        if (outlinerCategory("Character", Icon_character, -1)) {
            std::string charLabel = sc.displayName.empty() ? std::string("Whole character") : sc.displayName;
            bool charRc = false;
            static bool charOpen = true;
            g_rowOpen = &charOpen; g_rowTag = "Character"; g_rowDropType = "STAGER_MESH";
            if (renameRow("char", 0, [&](const std::string& nm) { sc.displayName = nm; })) {}
            else {
                bool* eye = charEye(sc, 0); const bool before = eye ? *eye : true;
                if (outlinerRow("char", Icon_character, charLabel.c_str(), app.selKind == App::SelCharacter, 0, eye, nullptr, "The whole imported file: move, rotate and scale everything together. The eye hides / shows all its meshes. Drop meshes on it to put them in this character. Double-click or F2: rename. Right-click: rename / delete", &charRc)) {
                    selectItem(app, App::SelCharacter, -1);
                    if (ImGui::IsMouseDoubleClicked(0)) startRename("char", sc.displayName);
                }
                charEyeApply(sc, 0, eye, before);
            }
            if (droppedMesh() >= 0) moveMeshesTo(app, draggedMeshes(app, droppedMesh()), 0, false);
            if (charRc) { selectItem(app, App::SelCharacter, -1); ImGui::OpenPopup("##charctx"); }
            if (ImGui::BeginPopup("##charctx")) {
                if (ImGui::MenuItem("Frame", "F")) frameSelected(app);
                if (ImGui::MenuItem("Rename", "F2")) startRename("char", sc.displayName);
                if (ImGui::MenuItem("Delete character", "Del")) deleteSelectedOne(app);
                ImGui::EndPopup();
            }
            if (charOpen) kindList(app, App::GroupMeshes, (int)sc.meshes.size(), [&](int i, float indent) {
                Mesh& m = sc.meshes[i];
                if (m.deleted || m.prop || m.owner > 0) return false;
                bool cloth = app.physics.clothVertices(i) != nullptr;
                char id[32];
                snprintf(id, sizeof(id), "m%d", i);
                std::string label = m.name + (m.subdivLevel > 0 ? "  (smooth " + std::to_string(m.subdivLevel) + ")" : std::string());
                bool rc = false;
                bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
                if (meshRenameRow(app, i, 18 * dpi + indent)) return false;
                g_rowDropType = "STAGER_MAT"; meshRowDrag(i);
                g_rowTag = cloth ? "Cloth" : m.skinned ? "Skinned" : "Mesh";
                if (outlinerRow(id, cloth ? Icon_cloth : Icon_mesh, label.c_str(), sel, 18 * dpi + indent, &m.visible, &m.locked, nullptr, &rc))
                    { itemClicked(app, App::GroupMeshes, App::SelMesh, i); if (ImGui::IsMouseDoubleClicked(0)) startMeshRename(app, i); }
                if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
                return rc;
            });
            if (charOpen && !sc.joints.empty()) {
                static bool showJoints = false;
                char label[64];
                size_t mainJ = 0;
                for (const Joint& jj : sc.joints) if (jj.owner == 0) mainJ++;
                snprintf(label, sizeof(label), "Skeleton  (%zu joints)", mainJ);
                g_rowOpen = &showJoints; g_rowTag = "Joints";
                if (outlinerRow("skel", Icon_skeleton, label, false, 18 * dpi, &app.settings.showJoints, nullptr, "Click to list the joints (the eye shows them in the viewport)"))
                    showJoints = !showJoints;
                // the joints as a hierarchy (Maya's Outliner): indented under their parents, each folds;
                // searching opens the list to what matches
                if (showJoints || !g_sceneFilter.empty()) {
                    static std::set<int> folded;
                    int skipBelow = -1;   // folded joint's depth: deeper joints after it are hidden
                    for (int j = 0; j < (int)sc.joints.size(); j++) {
                        const Joint& jt = sc.joints[j];
                        if (jt.owner != 0) continue;
                        if (skipBelow >= 0 && g_sceneFilter.empty()) { if (jt.depth > skipBelow) continue; skipBelow = -1; }
                        bool hasKids = false;
                        for (int k = j + 1; k < (int)sc.joints.size(); k++) { if (sc.joints[k].owner != 0) continue; hasKids = sc.joints[k].depth > jt.depth; break; }
                        static std::map<int, bool> openOf;
                        bool& op = openOf.emplace(j, true).first->second;
                        if (hasKids && g_sceneFilter.empty()) g_rowOpen = &op;
                        char jid[24]; snprintf(jid, sizeof(jid), "jt%d", j);
                        const float ind = 18 * dpi + kOutlinerStep * dpi * (1 + std::min(jt.depth, 14));
                        if (outlinerRow(jid, Icon_joints, jt.name.c_str(), g_selJoint == j, ind)) {
                            g_selJoint = j;
                            if (ImGui::IsMouseDoubleClicked(0)) frameJoint(app, j);
                        }
                        if (hasKids && !op && g_sceneFilter.empty()) skipBelow = jt.depth;
                        (void)folded;
                    }
                }
            }
        }
    }
    // Characters added to the scene (Import > Add as a character)
    for (int k = 0; k < (int)sc.extras.size(); k++) {
        Scene::ExtraChar& e = sc.extras[k];
        if (e.removed) continue;
        char cat[160];
        snprintf(cat, sizeof(cat), "Character %d###xc%d", k + 2, k);
        if (!outlinerCategory(cat, Icon_character, -1)) continue;
        char id[32];
        snprintf(id, sizeof(id), "xcr%d", k);
        bool xrc = false;
        static std::map<int, bool> xOpen;
        bool& xo = xOpen.emplace(k, true).first->second;
        g_rowOpen = &xo; g_rowTag = "Character"; g_rowDropType = "STAGER_MESH";
        if (renameRow(extraKey(k), 0, [&](const std::string& nm) { e.name = nm; })) {}
        else {
            bool* eye = charEye(sc, k + 1); const bool before = eye ? *eye : true;
            if (outlinerRow(id, Icon_character, e.name.c_str(), app.selKind == App::SelExtra && app.selIndex == k, 0, eye, nullptr, "This character: move it with the gizmo, pick its animation. The eye hides / shows all its meshes. Drop meshes on it to put them in this character. Double-click or F2: rename. Right-click: rename / delete", &xrc)) {
                selectItem(app, App::SelExtra, k);
                if (ImGui::IsMouseDoubleClicked(0)) startRename(extraKey(k), e.name);
            }
            charEyeApply(sc, k + 1, eye, before);
        }
        if (droppedMesh() >= 0) moveMeshesTo(app, draggedMeshes(app, droppedMesh()), k + 1, false);
        if (xrc) { selectItem(app, App::SelExtra, k); ImGui::OpenPopup("##xcharctx"); }
        if (ImGui::BeginPopup("##xcharctx")) {
            if (ImGui::MenuItem("Frame", "F")) frameSelected(app);
            if (ImGui::MenuItem("Rename", "F2")) startRename(extraKey(k), e.name);
            if (ImGui::MenuItem("Delete character", "Del")) deleteSelectedOne(app);
            ImGui::EndPopup();
        }
        for (int i = 0; i < (int)sc.meshes.size() && xo; i++) {
            Mesh& m = sc.meshes[i];
            if (m.owner != k + 1 || m.deleted) continue;
            snprintf(id, sizeof(id), "xm%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
            if (meshRenameRow(app, i, 18 * dpi)) continue;
            g_rowDropType = "STAGER_MAT"; meshRowDrag(i);
            g_rowTag = app.physics.clothVertices(i) ? "Cloth" : m.skinned ? "Skinned" : "Mesh";
            if (outlinerRow(id, app.physics.clothVertices(i) ? Icon_cloth : Icon_mesh, m.name.c_str(), sel, 18 * dpi, &m.visible, &m.locked, nullptr, &rc))
                { itemClicked(app, App::GroupMeshes, App::SelMesh, i); if (ImGui::IsMouseDoubleClicked(0)) startMeshRename(app, i); }
            if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
            if (rc) { g_ctxKind = App::GroupMeshes; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
        }
        if (xo && e.jointCount > 0) {
            char label[64];
            snprintf(label, sizeof(label), "Skeleton  (%d joints)", e.jointCount);
            snprintf(id, sizeof(id), "xs%d", k);
            g_rowTag = "Joints";
            outlinerRow(id, Icon_skeleton, label, false, 18 * dpi, &app.settings.showJoints, nullptr, nullptr);
        }
    }
    if (!g_rig.controls.empty() && outlinerCategory("Rig controls", Icon_joints, (int)g_rig.controls.size())) rigControlsTree(app);
    {
        int props = 0;
        for (const Mesh& m : sc.meshes) if (m.prop && !m.deleted) props++;
        if (props > 0 && outlinerCategory("Objects & set", Icon_mesh, props)) {
            for (int i = 0; i < (int)sc.meshes.size(); i++) {
                Mesh& m = sc.meshes[i];
                if (!m.prop || m.deleted) continue;
                char id[32];
                snprintf(id, sizeof(id), "p%d", i);
                bool rc = false;
                bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
                std::string label = m.name.empty() ? nameOf(m.sourcePath) : m.name;
                if (meshRenameRow(app, i, 0)) continue;
                g_rowDropType = "STAGER_MAT"; meshRowDrag(i);
                g_rowTag = m.locked ? "Reference" : m.skinned ? "Rigged prop" : m.role == 2 ? "Set" : "Prop";
                if (outlinerRow(id, Icon_mesh, label.c_str(), sel, 0, &m.visible, &m.locked, m.sourcePath.c_str(), &rc))
                    { itemClicked(app, App::GroupMeshes, App::SelMesh, i); if (ImGui::IsMouseDoubleClicked(0)) startMeshRename(app, i); }
                if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
                if (rc) { g_ctxKind = App::GroupMeshes; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
            }
        }
    }
    if (g_catDropMesh >= 0) {
        const std::vector<int> ids = draggedMeshes(app, g_catDropMesh);
        if (g_catDropName == "Objects & set") moveMeshesTo(app, ids, 0, true);
        else if (g_catDropName == "Character") moveMeshesTo(app, ids, 0, false);
        g_catDropMesh = -1; g_catDropName.clear();
    }
    if (!sc.clips.empty() && outlinerCategory("Animations", Icon_animation, (int)sc.clips.size())) {
        for (int i = 0; i < (int)sc.clips.size(); i++) {
            char id[32];
            snprintf(id, sizeof(id), "c%d", i);
            std::string label = sc.clips[i].name + (sc.currentClip == i ? "  (playing)" : "");
            bool rc = false;
            ClipPayload cpl{ &sc, i };
            g_rowDragType = "STAGER_CLIP"; g_rowDragData = &cpl; g_rowDragSize = sizeof(cpl);
            if (outlinerRow(id, Icon_animation, label.c_str(), app.selKind == App::SelClip && app.selIndex == i, 0, nullptr, nullptr, "Click to play. Right-click: delete, add to the sequence.", &rc)) {
                selectItem(app, App::SelClip, i);
                if (sc.currentClip != i) playClip(app, i);
            }
            if (rc) { selectItem(app, App::SelClip, i); ImGui::OpenPopup("##clipctx"); }
        }
        if (ImGui::BeginPopup("##clipctx")) {
            if (app.selKind == App::SelClip && app.selIndex >= 0 && app.selIndex < (int)sc.clips.size()) {
                if (ImGui::MenuItem("Play")) playClip(app, app.selIndex);
                if (ImGui::MenuItem("Add to sequence")) {
                    sc.updateSequence(); Scene::SeqItem it; it.clip = app.selIndex; it.blend = 0; it.start = sc.sequenceLength();
                    sc.sequence.push_back(it); sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Delete clip", "Del")) deleteSelectedOne(app);
            }
            ImGui::EndPopup();
        }
    }
    if (outlinerCategory("Cameras", Icon_camera, (int)(1 + sc.cameras.size() + app.userCameras.size()))) {
        // the camera you're looking through has a lock: locked, the view can't be orbited, panned, zoomed or framed
        const bool perspOn = app.activeCamera < 0 && app.viewCam < 0;
        g_rowTag = perspOn ? "Viewing" : nullptr;
        // picked (the timeline and Graph editor show its keys): a rig control picked before lets go, else its keys win
        if (app.selKind != App::SelNone || g_rig.sel >= 0 || g_skyPicked) g_perspPicked = false;
        if (outlinerRow("orbit", Icon_camera, "Perspective camera", g_perspPicked, 0, nullptr, perspOn ? &app.cameraLocked : nullptr, "Click to look through it and pick it (its keys show on the timeline). The lock keeps the view from moving.")) {
            setActiveOrbit(app); app.multi.clear(); g_rig.sel = -1; g_rigMulti.clear(); g_skyPicked = false;
            selectItem(app, App::SelNone, -1); g_perspPicked = true;
        }
        for (int i = 0; i < (int)sc.cameras.size(); i++) {
            char id[32];
            snprintf(id, sizeof(id), "fc%d", i);
            g_rowTag = app.activeCamera == i ? "Viewing" : "From file";
            if (outlinerRow(id, Icon_camera, sc.cameras[i].name.c_str(), false, 0, nullptr, app.activeCamera == i ? &app.cameraLocked : nullptr, "Click to look through it")) { g_rig.sel = -1; g_rigMulti.clear(); pickFileCamera(app, i); }
        }
        kindList(app, App::GroupCameras, (int)app.userCameras.size(), [&](int i, float indent) {
            char id[32];
            snprintf(id, sizeof(id), "uc%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelCamera && app.selIndex == i) || inMulti(app, App::GroupCameras, i);
            const bool viewing = app.viewCam == i && app.activeCamera < 0;
            g_rowTag = viewing ? "Viewing" : nullptr;
            if (outlinerRow(id, Icon_camera, app.userCameras[i].name.c_str(), sel, indent, nullptr, viewing ? &app.cameraLocked : nullptr, "Click to look through this saved view. The lock keeps the view from moving.", &rc)) {
                g_rig.sel = -1; g_rigMulti.clear();   // else a picked rig control's keys would stay on the timeline
                itemClicked(app, App::GroupCameras, App::SelCamera, i);
                setViewCam(app, i);
            }
            return rc;
        });
    }
    {
        int clothCount = 0;
        for (size_t i = 0; i < sc.meshes.size(); i++) if (app.physics.clothVertices((int)i)) clothCount++;
        if (clothCount > 0 && outlinerCategory("Clothing", Icon_cloth, clothCount)) {
            for (size_t i = 0; i < sc.meshes.size(); i++) {
                if (!app.physics.clothVertices((int)i)) continue;
                char id[32];
                snprintf(id, sizeof(id), "cl%zu", i);
                if (outlinerRow(id, Icon_cloth, sc.meshes[i].name.c_str(), app.selKind == App::SelMesh && app.selIndex == (int)i, 0, &sc.meshes[i].visible))
                    selectItem(app, App::SelMesh, (int)i);
            }
        }
    }
    if (outlinerCategory("Lights", Icon_light, (app.settings.key.removed ? 0 : 1) + (app.settings.fill.removed ? 0 : 1) + (app.settings.rim.removed ? 0 : 1) + app.settings.lightCount + 1)) {
        const char* names[3] = { "Key light", "Fill light", "Rim light" };
        for (int i = 0; i < 3; i++) {
            char id[16];
            snprintf(id, sizeof(id), "sl%d", i);
            LightSettings* sl = studioLight(app, i);
            if (sl->removed) continue;
            bool rc = false;
            const bool ssel = (app.selKind == App::SelStudioLight && app.selIndex == i) || inMulti(app, App::GroupLights, -1 - i);
            const std::string skey = "sl" + std::to_string(i);
            const char* shown = app.studioLightNames[i].empty() ? names[i] : app.studioLightNames[i].c_str();
            if (renameRow(skey, 0, [&](const std::string& nm) { app.studioLightNames[i] = nm; })) continue;
            g_rowTag = "Studio";
            if (outlinerRow(id, Icon_sun, shown, ssel, 0, &sl->enabled, nullptr,
                            "Part of the look preset - edit it freely; the preset button puts it back. Double-click or F2: rename", &rc)) {
                lightClicked(app, -1 - i);
                if (ImGui::IsMouseDoubleClicked(0) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) startRename(skey, shown);
            }
            if (rc) { g_ctxStudio = i; ImGui::OpenPopup("##studioctx"); }
        }
        kindList(app, App::GroupLights, app.settings.lightCount, [&](int i, float indent) {
            ExtraLight& l = app.settings.lights[i];
            char id[16];
            snprintf(id, sizeof(id), "xl%d", i);
            int icon = lightIcon(l.type);
            bool rc = false;
            bool sel = (app.selKind == App::SelLight && app.selIndex == i) || inMulti(app, App::GroupLights, i);
            static const char* lt[4] = { "Sun", "Spot", "Point", "Area" };
            g_rowTag = l.type >= 0 && l.type < 4 ? lt[l.type] : nullptr;
            if (renameRow(lightKey(i), indent, [&](const std::string& nm) { snprintf(l.name, sizeof(l.name), "%s", nm.c_str()); })) return false;
            if (outlinerRow(id, icon, l.name, sel, indent, &l.enabled, nullptr, "Double-click or F2: rename", &rc)) {
                lightClicked(app, i);
                if (ImGui::IsMouseDoubleClicked(0) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) startRename(lightKey(i), l.name);
            }
            return rc;
        });
        // just "Sky" (or the name you give it); the HDRI's file name is in the tooltip, or on the row if you
        // switch on "Show sky file name" (right-click)
        static bool s_skyFile = false;
        std::string sky = !app.skyName.empty() ? app.skyName : std::string("Sky");
        if (s_skyFile) sky += app.settings.hdri ? std::string("  (") + app.settings.hdriName + ")" : std::string("  (gradient)");
        const std::string skyTip = std::string("Sky light: ") + (app.settings.hdri ? std::string(app.settings.hdriName) : std::string("gradient")) +
                                   "\nIts settings show in Properties below. Double-click or F2: rename. Right-click: options";
        if (app.selKind != App::SelNone) g_skyPicked = false;
        bool skyRc = false;
        if (renameRow("sky", 0, [&](const std::string& nm) { app.skyName = nm; })) {}
        else if (outlinerRow("sky", Icon_sky, sky.c_str(), g_skyPicked && app.selKind == App::SelNone, 0, &app.settings.skyLighting, nullptr, skyTip.c_str(), &skyRc)) {
            selectItem(app, App::SelNone, -1); app.multi.clear(); g_skyPicked = true; g_perspPicked = false;
            if (ImGui::IsMouseDoubleClicked(0)) startRename("sky", sky);
        }
        if (skyRc) ImGui::OpenPopup("##skyctx");
        if (ImGui::BeginPopup("##skyctx")) {
            if (ImGui::MenuItem("Rename")) startRename("sky", app.skyName.empty() ? std::string("Sky") : app.skyName);
            ImGui::MenuItem("Show sky file name", nullptr, &s_skyFile);
            ImGui::EndPopup();
        }
    }
    if (!app.colliders.empty() && outlinerCategory("Colliders", Icon_collider, (int)app.colliders.size())) {
        kindList(app, App::GroupColliders, (int)app.colliders.size(), [&](int i, float indent) {
            App::Collider& c = app.colliders[i];
            char id[16];
            snprintf(id, sizeof(id), "co%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelCollider && app.selIndex == i) || inMulti(app, App::GroupColliders, i);
            if (outlinerRow(id, Icon_collider, c.name.c_str(), sel, indent, &c.enabled, nullptr, nullptr, &rc)) {
                if (c.linkedMesh >= 0) selectItem(app, App::SelMesh, c.linkedMesh); else itemClicked(app, App::GroupColliders, App::SelCollider, i);
            }
            return rc;
        });
    }
    if (!app.snapshots.empty() && outlinerCategory("Snapshots", Icon_snapshot, (int)app.snapshots.size())) {
        kindList(app, App::GroupSnapshots, (int)app.snapshots.size(), [&](int i, float indent) {
            char id[16];
            snprintf(id, sizeof(id), "sn%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelSnapshot && app.selIndex == i) || inMulti(app, App::GroupSnapshots, i);
            if (outlinerRow(id, Icon_snapshot, app.snapshots[i].name.c_str(), sel, indent, &app.snapshots[i].visible, nullptr, nullptr, &rc))
                itemClicked(app, App::GroupSnapshots, App::SelSnapshot, i);
            return rc;
        });
    }
    outlinerContextMenus(app);
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // Properties of the selection
    if ((app.selKind != App::SelNone || g_skyPicked) && beginSection("Properties")) {
        detailsPanel(app);
        endSection();
    } else if (app.selKind == App::SelNone && g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size() && beginSection("Properties")) {
        rigControlProperties(app);
        endSection();
    }
    if (!sc.warnings.empty() && beginSection("Warnings", false)) {
        if (ImGui::SmallButton("Copy warnings")) {
            std::string all; for (const std::string& w : sc.warnings) all += "- " + w + "\n";
            ImGui::SetClipboardText(all.c_str());
            showToast(app, "Warnings copied");
        }
        for (const std::string& w : sc.warnings) ImGui::TextWrapped("- %s", w.c_str());
        endSection();
    }
    // before End: ImGui checks the font stack per window (and anything a panel inside left pushed goes too)
    while (GImGui->FontStack.Size > fontDepth) ImGui::PopFont();
    ImGui::End();
}
