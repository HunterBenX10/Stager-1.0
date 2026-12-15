// Lights, colliders and other objects added to the scene.
#include "StagerApp.h"

// Outliner

// Lights (look)

// Materials
// Normal map convention from the image (or its name); sets the material's flip. Returns 0 / 1, or -1 if unclear.
int detectNormalMap(App& app, Material& m, int tex, bool detail) {
    if (tex < 0 || tex >= (int)app.scene.textures.size()) return -1;
    const int c = detectNormalConvention(app.scene.textures[tex]);
    if (c < 0) return -1;
    if (detail) m.detailFlipY = c == 1;
    else { m.normalConvention = c; m.normalFlipY = c == 1; m.normalFlip &= ~1; }
    return c;
}

// One map, Marmoset-style: thumbnail, on / off, the file (click to pick), channel + invert for
// single-value maps, remove. offBit: its bit in Material::texOff / texInvert.
void mapSlot(App& app, Material& m, const char* label, int& t, int offBit, bool srgb, bool oneValue, uint8_t* channel, const char* tip, bool normalMap) {
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::PushID(label);
    const bool has = t >= 0 && t < (int)sc.textures.size();
    const float fh = ImGui::GetFrameHeight();
    const float th = fh * 2 + ImGui::GetStyle().ItemSpacing.y;
    // thumbnail (click: pick / replace; hover: a big preview)
    ImVec2 p0 = ImGui::GetCursorPos();
    bool pick = false;
    if (has && app.renderer.textureSRV(t)) {
        ImGui::Image((ImTextureID)(intptr_t)app.renderer.textureSRV(t), ImVec2(th, th));
        pick |= ImGui::IsItemClicked();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::BeginTooltip()) {
            ImGui::Image((ImTextureID)(intptr_t)app.renderer.textureSRV(t), ImVec2(200 * dpi, 200 * dpi));
            ImGui::TextDisabled("%s  %dx%d", sc.textures[t].name.c_str(), sc.textures[t].width, sc.textures[t].height);
            ImGui::EndTooltip();
        }
    } else {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(sp, ImVec2(sp.x + th, sp.y + th), IM_COL32(32, 32, 34, 255), 3.0f);
        dl->AddRect(sp, ImVec2(sp.x + th, sp.y + th), IM_COL32(85, 85, 90, 255), 3.0f);
        const float c = th * 0.5f, k = th * 0.16f;
        dl->AddLine(ImVec2(sp.x + c - k, sp.y + c), ImVec2(sp.x + c + k, sp.y + c), IM_COL32(120, 120, 125, 255), 1.5f);
        dl->AddLine(ImVec2(sp.x + c, sp.y + c - k), ImVec2(sp.x + c, sp.y + c + k), IM_COL32(120, 120, 125, 255), 1.5f);
        pick |= ImGui::InvisibleButton("##thumb", ImVec2(th, th));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
    }
    ImGui::SameLine();
    ImGui::BeginGroup();
    // row 1: on / off, "Label: file"
    bool on = !(m.texOff & (1u << offBit));
    if (has) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2 * dpi, 2 * dpi));
        if (ImGui::Checkbox("##on", &on)) { if (on) m.texOff &= ~(1u << offBit); else m.texOff |= 1u << offBit; }
        ImGui::PopStyleVar();
        ImGui::SameLine(0, 4 * dpi);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, kLabelText);
    ImGui::Text("%s:", label);
    ImGui::PopStyleColor();
    ImGui::SameLine(0, 4 * dpi);
    {
        std::string name = has ? sc.textures[t].name : std::string("none");
        const float room = ImGui::GetContentRegionAvail().x;
        if (ImGui::CalcTextSize(name.c_str()).x > room) { while (name.size() > 3 && ImGui::CalcTextSize((name + "..").c_str()).x > room) name.pop_back(); name += ".."; }
        ImGui::PushStyleColor(ImGuiCol_Text, (!has || !on) ? ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] : ImVec4(0.92f, 0.92f, 0.92f, 1));
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopStyleColor();
        if (has && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sc.textures[t].path.empty() ? sc.textures[t].name.c_str() : sc.textures[t].path.c_str());
    }
    // row 2: icons (load, clear) then, for single-value maps, channel + invert on the right
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    if (ImGui::Button("\xEE\xA3\xA5##load", ImVec2(fh, 0))) pick = true;   // open-file glyph
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Load or pick an image");
    if (has) {
        ImGui::SameLine(0, 2 * dpi);
        if (ImGui::Button("\xEE\x9C\x91##clear", ImVec2(fh, 0))) t = -1;   // cancel glyph
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Remove");
    }
    ImGui::PopStyleColor();
    if (t >= 0 && oneValue && channel) {
        static const char* ch[] = { "R", "G", "B", "A" };
        static const ImVec4 chCol[] = { ImVec4(0.95f, 0.40f, 0.40f, 1), ImVec4(0.45f, 0.85f, 0.45f, 1), ImVec4(0.45f, 0.62f, 1.0f, 1), ImVec4(0.85f, 0.85f, 0.85f, 1) };
        const float invW = ImGui::GetFrameHeight() + ImGui::CalcTextSize("Invert").x + ImGui::GetStyle().ItemInnerSpacing.x;
        const float chW = fh * 1.7f;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 6 * dpi, ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - chW - invW - 10 * dpi));
        const int cur = *channel & 3;
        ImGui::SetNextItemWidth(chW);
        ImGui::PushStyleColor(ImGuiCol_Text, chCol[cur]);
        if (ImGui::BeginCombo("##chan", ch[cur], ImGuiComboFlags_HeightSmall)) {
            for (int k = 0; k < 4; k++) {
                ImGui::PushStyleColor(ImGuiCol_Text, chCol[k]);
                if (ImGui::Selectable(ch[k], cur == k)) *channel = (uint8_t)k;
                ImGui::PopStyleColor();
            }
            ImGui::EndCombo();
        }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Channel");
        ImGui::SameLine();
        bool inv = (m.texInvert >> offBit) & 1u;
        if (ImGui::Checkbox("Invert", &inv)) { if (inv) m.texInvert |= 1u << offBit; else m.texInvert &= ~(1u << offBit); }
    }
    ImGui::EndGroup();
    (void)p0;
    if (pick) ImGui::OpenPopup("##texpick");
    if (ImGui::BeginPopup("##texpick")) {
        int chosen = -1;
        if (ImGui::MenuItem("Load an image...")) {
            std::string p = openImageDialog(app.hwnd);
            if (!p.empty()) {
                std::string err;
                int idx = sc.addTextureFromFile(p, srgb, err);
                if (idx < 0) app.message = err; else { chosen = idx; app.renderer.uploadNewTextures(sc); }
            }
        }
        if (!sc.textures.empty()) {
            ImGui::Separator();
            for (int i = 0; i < (int)sc.textures.size(); i++) {
                ImGui::PushID(i);
                if (ImGui::MenuItem(sc.textures[i].name.c_str(), nullptr, t == i)) chosen = i;
                ImGui::PopID();
            }
        }
        if (chosen >= 0) {
            t = chosen;
            m.useTexture = true;
            m.texOff &= ~(1u << offBit);
            if (sc.textures[chosen].udimCols > 0 && m.texMode == 0) {
                m.texMode = 1;
                showToast(app, "UDIM set: " + std::to_string(sc.textures[chosen].udimCols) + " x " + std::to_string(sc.textures[chosen].udimRows) + " tiles");
            }
            if (normalMap) {
                const int c = detectNormalMap(app, m, chosen, offBit == TexExtraDetail);
                showToast(app, c == 1 ? "Normal map: DirectX (Y-) - read from the map" : c == 0 ? "Normal map: OpenGL (Y+) - read from the map"
                                      : "Normal map: couldn't tell OpenGL from DirectX - check the Convention");
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    g_labelPending = false;
}

void textureSlot(App& app, Material& m, const char* label, int slot, bool srgb, const char* tip) {
    int& t = slot == TexBase ? m.texture : m.tex[slot];
    const bool oneValue = slot == TexRoughness || slot == TexMetallic || slot == TexAO || slot == TexOpacity || slot == TexTranslucency || slot == TexSheen;
    const int before = t;
    mapSlot(app, m, label, t, slot, srgb, oneValue, &m.texChannel[slot], tip, slot == TexNormal);
    if (slot == TexBase && t != before) m.tex[TexBase] = t;
}

// Timeline
// Icons (3D-looking, from assets/make_icons.py)
static void iconUV(int id, ImVec2& a, ImVec2& b) {
    int c = id % kIconCols, r = id / kIconCols;
    a = ImVec2((float)c / kIconCols, (float)r / kIconRows);
    b = ImVec2((float)(c + 1) / kIconCols, (float)(r + 1) / kIconRows);
}

void iconImage(int id, float size) {
    if (!g_iconTex) { ImGui::Dummy(ImVec2(size, size)); return; }
    ImVec2 a, b;
    iconUV(id, a, b);
    ImGui::Image((ImTextureID)(intptr_t)g_iconTex, ImVec2(size, size), a, b);
}

// Viewport icons: lights, colliders and saved cameras get the same icon as in the Outliner
// (click it to select), and whatever you select flashes its icon for a moment.
int lightIcon(int t) { return t == LightSpot ? Icon_spot : t == LightOmni ? Icon_omni : t == LightArea ? Icon_area : Icon_sun; }

static int selectionIcon(const App& app) {
    switch (app.selKind) {
    case App::SelCharacter: case App::SelExtra: return Icon_character;
    case App::SelMesh: return app.physics.clothVertices(app.selIndex) ? Icon_cloth : Icon_mesh;
    case App::SelSnapshot: return Icon_snapshot;
    case App::SelCollider: return Icon_collider;
    case App::SelLight: { int t = app.settings.lights[app.selIndex].type; return lightIcon(t); }
    case App::SelStudioLight: return Icon_sun;
    case App::SelCamera: return Icon_camera;
    case App::SelGroup: return Icon_folder;
    default: return -1;
    }
}

bool sceneIcons(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick) {
    if (!g_iconTex || !app.showIcons) return false;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    Mat4 vp = cam.proj * cam.view;
    auto toScreen = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return out.x > origin.x - 50 && out.y > origin.y - 50 && out.x < origin.x + app.viewportW + 50 && out.y < origin.y + app.viewportH + 50;
    };
    struct Item { Vec3 p; int icon; App::SelKind kind; int index; float alpha; };
    std::vector<Item> items;
    for (int i = 0; i < app.settings.lightCount; i++) {
        const ExtraLight& l = app.settings.lights[i];
        Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
        items.push_back({ p, lightIcon(l.type), App::SelLight, i, l.enabled ? 0.95f : 0.4f });
    }
    {
        const LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        for (int i = 0; i < 3; i++) {
            if (ls[i]->intensity <= 0.0f || ls[i]->removed) continue;
            items.push_back({ sunHandlePos(app, yawPitchDir(ls[i]->yaw, ls[i]->pitch) * -1.0f), Icon_sun, App::SelStudioLight, i, 0.45f });
        }
    }
    for (int i = 0; i < (int)app.colliders.size(); i++)
        if (app.colliders[i].enabled && app.colliders[i].linkedMesh < 0) {
            Capsule c = colliderWorld(app, app.colliders[i]);
            items.push_back({ (c.a + c.b) * 0.5f, Icon_collider, App::SelCollider, i, 0.6f });
        }
    for (int i = 0; i < (int)app.userCameras.size(); i++) {
        // the camera you're looking through sits at your eye: its icon would land anywhere (or everywhere) on
        // screen and take your clicks - it isn't drawn
        if (i == app.viewCam && app.activeCamera < 0) continue;
        const OrbitCamera& o = app.userCameras[i].orbit;
        float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
        Vec3 p = o.target + Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)) * o.distance;
        items.push_back({ p, Icon_camera, App::SelCamera, i, 0.8f });
    }
    const float sz = 22.0f * dpi;
    ImGuiIO& io = ImGui::GetIO();
    int hot = -1;
    std::vector<ImVec2> sp(items.size());
    std::vector<char> on(items.size(), 0);
    for (size_t k = 0; k < items.size(); k++) {
        on[k] = toScreen(items[k].p, sp[k]);
        if (on[k] && allowClick && std::fabs(io.MousePos.x - sp[k].x) < sz * 0.6f && std::fabs(io.MousePos.y - sp[k].y) < sz * 0.6f) hot = (int)k;
    }
    for (size_t k = 0; k < items.size(); k++) {
        if (!on[k]) continue;
        const Item& it = items[k];
        bool sel = app.selKind == it.kind && app.selIndex == it.index;
        float a = sel || (int)k == hot ? 1.0f : it.alpha;
        float r = sz * 0.5f;
        dl->AddCircleFilled(sp[k], r + 3 * dpi, IM_COL32(20, 20, 22, (int)(150 * a)));
        if (sel) dl->AddCircle(sp[k], r + 3 * dpi, IM_COL32(255, 160, 40, 255), 0, 2.0f);
        else if ((int)k == hot) dl->AddCircle(sp[k], r + 3 * dpi, IM_COL32(255, 255, 255, 200), 0, 1.5f);
        ImVec2 uv0, uv1;
        iconUV(it.icon, uv0, uv1);
        dl->AddImage((ImTextureID)(intptr_t)g_iconTex, ImVec2(sp[k].x - r, sp[k].y - r), ImVec2(sp[k].x + r, sp[k].y + r), uv0, uv1, IM_COL32(255, 255, 255, (int)(255 * a)));
    }
    // The flash: the selected thing's icon pops up where it is and fades out
    double t = ImGui::GetTime() - app.flashTime;
    if (t >= 0 && t < 1.6) {
        int icon = selectionIcon(app);
        Mat4* x = nullptr; Mat4 anchor;
        ImVec2 p;
        if (icon >= 0 && selectionMatrices(app, x, anchor) && toScreen((*x * anchor).translation(), p)) {
            float k = (float)(t / 1.6), a = 1.0f - k * k;
            float r = (26.0f + 10.0f * (float)std::min(t * 4.0, 1.0)) * dpi;
            dl->AddCircleFilled(p, r + 4 * dpi, IM_COL32(20, 20, 22, (int)(160 * a)));
            dl->AddCircle(p, r + 4 * dpi, IM_COL32(255, 160, 40, (int)(230 * a)), 0, 2.0f);
            ImVec2 uv0, uv1;
            iconUV(icon, uv0, uv1);
            dl->AddImage((ImTextureID)(intptr_t)g_iconTex, ImVec2(p.x - r * 0.75f, p.y - r * 0.75f), ImVec2(p.x + r * 0.75f, p.y + r * 0.75f), uv0, uv1, IM_COL32(255, 255, 255, (int)(255 * a)));
        }
    }
    if (hot >= 0) {
        ImGui::SetTooltip("%s", items[hot].kind == App::SelLight ? app.settings.lights[items[hot].index].name :
                                items[hot].kind == App::SelStudioLight ? (items[hot].index >= 0 && items[hot].index < 3 && !app.studioLightNames[items[hot].index].empty() ? app.studioLightNames[items[hot].index].c_str() : items[hot].index == 0 ? "Key light" : items[hot].index == 1 ? "Fill light" : "Rim light") :
                                items[hot].kind == App::SelCollider ? app.colliders[items[hot].index].name.c_str() :
                                app.userCameras[items[hot].index].name.c_str());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
            app.multi.clear();
            selectItem(app, items[hot].kind, items[hot].index);
            return true;
        }
    }
    return hot >= 0;
}

bool iconButton(const char* id, int icon, bool on, const char* tip, float size) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (size <= 0) size = 24 * dpi;
    const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_SliderGrab];
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(accent.x, accent.y, accent.z, 0.55f) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? ImVec4(accent.x, accent.y, accent.z, 0.8f) : ImVec4(1, 1, 1, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(accent.x, accent.y, accent.z, 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3 * dpi, 3 * dpi));
    bool clicked;
    if (g_iconTex) {
        ImVec2 a, b;
        iconUV(icon, a, b);
        clicked = ImGui::ImageButton(id, (ImTextureID)(intptr_t)g_iconTex, ImVec2(size, size), a, b);
    } else clicked = ImGui::Button(id, ImVec2(size + 6 * dpi, size + 6 * dpi));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    iconTip(tip);
    return clicked;
}

void toolbarSeparator() {
    ImGui::SameLine();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetFrameHeight() + 6 * ImGui::GetStyle().FontScaleDpi;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + 3, p.y + 4), ImVec2(p.x + 3, p.y + h - 4), IM_COL32(255, 255, 255, 40), 1.0f);
    ImGui::Dummy(ImVec2(8, h));
    ImGui::SameLine();
}

// Lights you add, the sky / HDRI
void aimLight(App& app, ExtraLight& l) {
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    Vec3 d = c - Vec3(l.pos[0], l.pos[1], l.pos[2]);
    if (length(d) < 1e-5f) return;
    d = normalize(d);
    l.yaw = std::atan2(d.x, d.z) * 180.0f / kPi;
    l.pitch = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / kPi;
}

void addLight(App& app, int type) {
    RenderSettings& s = app.settings;
    if (s.lightCount >= kMaxExtraLights) { app.message = "You can add up to 8 lights."; return; }
    ExtraLight l;
    l.type = type;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float r = sceneRadius(app);
    Vec3 off = type == LightSpot ? Vec3(-r * 0.9f, r * 1.1f, r * 1.2f) : Vec3(r * 1.0f, r * 0.6f, r * 1.0f);
    Vec3 p = c + off;
    l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
    float dist = length(off);
    l.range = r * 8.0f;
    l.radius = type == LightDirectional ? 3.0f : type == LightArea ? r * 0.35f : r * 0.04f;
    l.intensity = type == LightDirectional ? 1.5f : 2.5f * dist * dist;
    if (type == LightSpot) l.color[2] = 0.92f;
    aimLight(app, l);
    const char* base = type == LightDirectional ? "Sun" : type == LightSpot ? "Spot" : type == LightArea ? "Area" : "Point";
    int n = 1;
    for (int i = 0; i < s.lightCount; i++) if (s.lights[i].type == type) n++;
    snprintf(l.name, sizeof(l.name), "%s %d", base, n);
    s.lights[s.lightCount++] = l;
    app.selKind = App::SelLight;
    app.selIndex = s.lightCount - 1;
    app.gizmoOp = 0;
}

void deleteLight(App& app, int i) {
    RenderSettings& s = app.settings;
    if (i < 0 || i >= s.lightCount) return;
    for (int k = i; k + 1 < s.lightCount; k++) s.lights[k] = s.lights[k + 1];
    s.lightCount--;
    groupsItemRemoved(app, App::GroupLights, i);
    if (app.selKind == App::SelLight) { app.selKind = App::SelNone; app.selIndex = -1; }
}

bool loadHdri(App& app, const std::string& path) {
    int w = 0, h = 0, n = 0;
    float* data = stbi_loadf(path.c_str(), &w, &h, &n, 3);
    if (!data) { app.message = "Could not read that HDRI. Use an equirectangular .hdr file (2:1, like the ones on Poly Haven)."; return false; }
    app.renderer.setEnvironment(data, w, h);
    stbi_image_free(data);
    app.envPath = path;
    app.settings.hdri = true;
    app.settings.hdriBackground = true;
    snprintf(app.settings.hdriName, sizeof(app.settings.hdriName), "%s", stemName(path).c_str());
    return true;
}

void hdriDialog(App& app) {
    std::string p = openFileDialog(app.hwnd, L"HDR images (*.hdr)\0*.hdr\0All files\0*.*\0");
    if (!p.empty()) loadHdri(app, p);
}

// Wire markers for added lights (drawn like the collider lines).
void lightLines(const App& app, std::vector<Vec3>& out) {
    const RenderSettings& s = app.settings;
    float r = sceneRadius(app) * 0.05f;
    for (int i = 0; i < s.lightCount; i++) {
        const ExtraLight& l = s.lights[i];
        if (!l.enabled) continue;
        float yaw = l.yaw * kPi / 180.0f, pitch = l.pitch * kPi / 180.0f;
        Vec3 d = normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
        Vec3 p(l.pos[0], l.pos[1], l.pos[2]);
        if (l.type == LightDirectional) {
            Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
            p = c - d * sceneRadius(app) * 1.3f;
        }
        const Vec3 ax[3] = { Vec3(r, 0, 0), Vec3(0, r, 0), Vec3(0, 0, r) };
        for (const Vec3& a : ax) { out.push_back(p - a); out.push_back(p + a); }
        if (l.type == LightOmni) continue;
        float len = sceneRadius(app) * 0.4f;
        out.push_back(p); out.push_back(p + d * len);
        if (l.type == LightSpot) {
            Vec3 side = std::fabs(d.y) < 0.9f ? normalize(cross(d, Vec3(0, 1, 0))) : normalize(cross(d, Vec3(1, 0, 0)));
            Vec3 up = cross(side, d);
            float rad = len * std::tan(std::clamp(l.spotAngle, 1.0f, 170.0f) * 0.5f * kPi / 180.0f);
            Vec3 c = p + d * len;
            for (int k = 0; k < 16; k++) {
                float a0 = 2 * kPi * k / 16, a1 = 2 * kPi * (k + 1) / 16;
                out.push_back(c + (side * std::cos(a0) + up * std::sin(a0)) * rad);
                out.push_back(c + (side * std::cos(a1) + up * std::sin(a1)) * rad);
                if (k % 4 == 0) { out.push_back(p); out.push_back(c + (side * std::cos(a0) + up * std::sin(a0)) * rad); }
            }
        }
    }
    // The selected studio light: an arrow coming in towards the character
    if (app.selKind == App::SelStudioLight && app.selIndex >= 0 && app.selIndex < 3) {
        const LightSettings* ls[3] = { &s.key, &s.fill, &s.rim };
        Vec3 d = yawPitchDir(ls[app.selIndex]->yaw, ls[app.selIndex]->pitch) * -1.0f;
        Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
        Vec3 p = c - d * sceneRadius(app) * 1.3f;
        const Vec3 ax[3] = { Vec3(r, 0, 0), Vec3(0, r, 0), Vec3(0, 0, r) };
        for (const Vec3& a : ax) { out.push_back(p - a); out.push_back(p + a); }
        out.push_back(p); out.push_back(p + d * sceneRadius(app) * 0.4f);
    }
}
