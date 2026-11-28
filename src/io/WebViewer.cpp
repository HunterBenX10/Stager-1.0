// Single-file WebGL viewer export.
#include "StagerApp.h"

// Web viewer export: one .html file that shows the character in any browser (WebGL 2) - orbit,
// play / scrub the current clip, turntable, wireframe. Bone matrices are baked per frame, so it
// plays exactly what Stager plays (retargeted animation included).
static std::string base64(const uint8_t* d, size_t n) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        o += T[(v >> 18) & 63]; o += T[(v >> 12) & 63];
        o += i + 1 < n ? T[(v >> 6) & 63] : '=';
        o += i + 2 < n ? T[v & 63] : '=';
    }
    return o;
}

static std::string jsonStr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '<') o += "\\u003c";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}

static std::string htmlEsc(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c; }
    return o;
}

// A texture as a data: URI (JPEG for colour without alpha, PNG otherwise), at most 2048 px.
static std::string textureDataUri(const TextureData& t, bool lossless) {
    int w = t.width, h = t.height;
    std::vector<uint8_t> px(t.rgba);
    while (w > 2048 || h > 2048) {
        int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        std::vector<uint8_t> o((size_t)nw * nh * 4);
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) for (int c = 0; c < 4; c++) {
            int sum = 0;
            for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++)
                sum += px[((size_t)std::min(h - 1, y * 2 + dy) * w + std::min(w - 1, x * 2 + dx)) * 4 + c];
            o[((size_t)y * nw + x) * 4 + c] = (uint8_t)(sum / 4);
        }
        px.swap(o); w = nw; h = nh;
    }
    std::vector<uint8_t> out;
    auto sink = [](void* ctx, void* data, int size) { auto* v = (std::vector<uint8_t>*)ctx; v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size); };
    bool jpg = !lossless && !t.hasAlpha;
    if (jpg) stbi_write_jpg_to_func(sink, &out, w, h, 4, px.data(), 90);
    else stbi_write_png_to_func(sink, &out, w, h, 4, px.data(), w * 4);
    return std::string(jpg ? "data:image/jpeg;base64," : "data:image/png;base64,") + base64(out.data(), out.size());
}

static bool exportWebViewer(App& app, const std::string& path, std::string& error) {
    Scene& sc = app.scene;
    const RenderSettings& s = app.settings;
    // Frames: the playing clip (up to 900 frames), or the current pose
    bool anim = sc.currentClip >= 0 || (sc.sequenceOn && !sc.sequence.empty());
    for (const Scene::ExtraChar& e : sc.extras) if (!e.removed && e.scene && e.scene->currentClip >= 0) anim = true;
    const double fps = sc.fps > 0 ? sc.fps : 30.0;
    const int first = anim ? frameOf(app, sc.timeBegin()) : 0;
    const int last = anim ? std::max(first, frameOf(app, sc.timeEnd())) : 0;
    const int F = std::min(900, last - first + 1);
    std::vector<std::vector<Mat4>> poses(F);
    for (int f = 0; f < F; f++) {
        if (anim || !sc.extras.empty()) {
            sc.evaluate((first + f) / fps, poses[f]);
            for (size_t i = 0; i < poses[f].size() && (int)i < sc.mainNodeCount(); i++) poses[f][i] = app.modelXform * poses[f][i];
        }
        else poses[f] = app.nodeWorld;
    }
    std::vector<uint8_t> bin;
    auto put = [&](const void* d, size_t n) { size_t o = bin.size(); bin.insert(bin.end(), (const uint8_t*)d, (const uint8_t*)d + n); while (bin.size() % 4) bin.push_back(0); return o; };
    // textures actually used
    std::map<int, int> texMap;
    std::vector<std::string> texUris;
    auto useTex = [&](int t, bool lossless) {
        if (t < 0 || t >= (int)sc.textures.size() || sc.textures[t].rgba.empty()) return -1;
        auto it = texMap.find(t);
        if (it != texMap.end()) return it->second;
        int id = (int)texUris.size();
        texUris.push_back(textureDataUri(sc.textures[t], lossless));
        texMap[t] = id;
        return id;
    };
    std::string mats = "[";
    for (size_t i = 0; i < sc.materials.size(); i++) {
        const Material& m = sc.materials[i];
        int tex = m.useTexture ? useTex(m.texture, false) : -1;
        // every other slot, the same ones Stager's shader reads (data maps stay lossless)
        int slot[6] = { -1, -1, -1, -1, -1, -1 };
        const int ids[6] = { TexNormal, TexORM, TexRoughness, TexMetallic, TexAO, TexEmissive };
        if (m.useTexture) for (int k = 0; k < 6; k++) slot[k] = useTex(m.tex[ids[k]], k != 5);
        int opac = (m.useTexture && m.alphaCutout) ? useTex(m.tex[TexOpacity], true) : -1;
        const bool cut = m.alphaCutout || m.shading == 2;
        char b[1600];
        snprintf(b, sizeof(b), "%s{\"name\":%s,\"color\":[%g,%g,%g,%g],\"rough\":%g,\"metal\":%g,\"spec\":%g,\"normalStrength\":%g,\"cutout\":%s,\"alphaThreshold\":%g,"
                 "\"emissive\":[%g,%g,%g],\"emissiveStrength\":%g,\"sheen\":%g,\"sheenColor\":[%g,%g,%g],\"coat\":%g,\"doubleSided\":%s,\"tex\":%d,\"nrm\":%d,"
                 "\"orm\":%d,\"roughTex\":%d,\"metalTex\":%d,\"aoTex\":%d,\"emisTex\":%d,\"opacTex\":%d,\"flipY\":%s,\"aoStrength\":%g,\"opacity\":%g}",
                 i ? "," : "", jsonStr(m.name).c_str(), m.baseColor[0], m.baseColor[1], m.baseColor[2], m.baseColor[3], m.roughness, m.metallic, m.specular, m.normalStrength,
                 cut ? "true" : "false", m.alphaThreshold, m.emissive[0], m.emissive[1], m.emissive[2], m.emissiveStrength,
                 m.sheen, m.sheenColor[0], m.sheenColor[1], m.sheenColor[2], m.coat, (m.doubleSided || m.shading != 0) ? "true" : "false", tex, slot[0],
                 slot[1], slot[2], slot[3], slot[4], slot[5], opac, m.normalFlipY ? "true" : "false", m.aoStrength, std::clamp(m.opacity, 0.0f, 1.0f));
        mats += b;
    }
    mats += "]";
    std::string meshes = "[";
    int meshCount = 0;
    size_t totalVerts = 0;
    for (size_t mi = 0; mi < sc.meshes.size(); mi++) {
        const Mesh& m = sc.meshes[mi];
        if (m.deleted || !m.visible || m.vertices.empty() || m.indices.empty()) continue;
        const size_t n = m.vertices.size();
        const int copies = m.skinned ? 1 : std::max<int>(1, (int)m.instanceNodes.size());
        for (int inst = 0; inst < copies; inst++) {
            std::vector<float> pos(n * 3), nrm(n * 3), uv(n * 2), wts(n * 4), tan(n * 4);
            std::vector<uint16_t> bones(n * 4);
            for (size_t v = 0; v < n; v++) {
                const Vertex& x = m.vertices[v];
                for (int k = 0; k < 3; k++) { pos[v * 3 + k] = x.pos[k]; nrm[v * 3 + k] = x.nrm[k]; }
                uv[v * 2] = x.uv[0]; uv[v * 2 + 1] = x.uv[1];
                for (int k = 0; k < 4; k++) {
                    tan[v * 4 + k] = x.tan[k];
                    bones[v * 4 + k] = m.skinned ? x.bones[k] : 0;
                    wts[v * 4 + k] = m.skinned ? x.weights[k] : (k == 0 ? 1.0f : 0.0f);
                }
            }
            const int nb = m.skinned ? (int)m.boneNodes.size() : 1;
            std::vector<float> pal((size_t)F * nb * 12);
            for (int f = 0; f < F; f++)
                for (int b = 0; b < nb; b++) {
                    Mat4 mm = m.skinned ? m.userXform * poses[f][m.boneNodes[b]] * m.geometryToBone[b]
                                        : (m.attachKeys.empty() ? m.userXform : attachXform(m, poses[f], (double)(first + f))) *
                                              (m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(poses[f], m, inst));
                    float* d = &pal[((size_t)f * nb + b) * 12];
                    for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) d[r * 4 + c] = mm.m[r][c];
                }
            size_t oPos = put(pos.data(), pos.size() * 4), oN = put(nrm.data(), nrm.size() * 4), oUv = put(uv.data(), uv.size() * 4);
            size_t oB = put(bones.data(), bones.size() * 2), oW = put(wts.data(), wts.size() * 4), oT = put(tan.data(), tan.size() * 4);
            size_t oI = put(m.indices.data(), m.indices.size() * 4);
            size_t oWire = m.wireIndices.empty() ? 0 : put(m.wireIndices.data(), m.wireIndices.size() * 4);
            size_t oPal = put(pal.data(), pal.size() * 4);
            std::string parts = "[";
            for (size_t p = 0; p < m.parts.size(); p++) {
                char b[96];
                snprintf(b, sizeof(b), "%s{\"start\":%u,\"count\":%u,\"mat\":%d}", p ? "," : "", m.parts[p].indexStart, m.parts[p].indexCount, m.parts[p].material);
                parts += b;
            }
            parts += "]";
            char b[640];
            snprintf(b, sizeof(b), "%s{\"name\":%s,\"vcount\":%zu,\"pos\":%zu,\"nrm\":%zu,\"uv\":%zu,\"bones\":%zu,\"weights\":%zu,\"tan\":%zu,"
                     "\"idx\":%zu,\"icount\":%zu,\"wire\":%zu,\"wcount\":%zu,\"nbones\":%d,\"pal\":%zu,\"outline\":%s,\"parts\":",
                     meshCount ? "," : "", jsonStr(m.name).c_str(), n, oPos, oN, oUv, oB, oW, oT, oI, m.indices.size(), oWire, m.wireIndices.size(),
                     nb, oPal, m.outlineMode == 1 ? "false" : "true");
            meshes += b + parts + "}";
            meshCount++;
            totalVerts += n;
        }
    }
    meshes += "]";
    if (meshCount == 0) { error = "There's nothing visible to export."; return false; }
    // lights: direction towards the light, colour, intensity
    const RenderSettings ls = lightsForModel(app, app.settings, 0.0f);
    const float camYaw = ls.lightsFollowCamera ? app.orbit.yaw : 0.0f;
    auto lightJson = [&](const LightSettings& l) {
        Vec3 d = yawPitchDir(l.yaw + camYaw, l.pitch);
        char b[256];
        snprintf(b, sizeof(b), "{\"dir\":[%g,%g,%g],\"col\":[%g,%g,%g],\"intensity\":%g}", d.x, d.y, d.z, l.color[0], l.color[1], l.color[2],
                 (l.enabled && !l.removed) ? l.intensity : 0.0f);
        return std::string(b);
    };
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    const float radius = sceneRadius(app);
    const OrbitCamera& o = app.orbit;
    std::string bgTop, bgBot;
    {
        char b[256];
        snprintf(b, sizeof(b), "[%g,%g,%g]", s.bgTop[0], s.bgTop[1], s.bgTop[2]); bgTop = b;
        snprintf(b, sizeof(b), "[%g,%g,%g]", s.bgBottom[0], s.bgBottom[1], s.bgBottom[2]); bgBot = b;
    }
    char hdr[2048];
    snprintf(hdr, sizeof(hdr),
             "{\"version\":1,\"frames\":%d,\"fps\":%g,\"firstFrame\":%d,\"center\":[%g,%g,%g],\"radius\":%g,\"groundY\":%g,"
             "\"camera\":{\"target\":[%g,%g,%g],\"distance\":%g,\"yaw\":%g,\"pitch\":%g,\"fov\":%g},"
             "\"sky\":[%g,%g,%g],\"ground\":[%g,%g,%g],\"ambient\":%g,\"exposure\":%g,\"bgTop\":%s,\"bgBottom\":%s,\"vignette\":%g,"
             "\"shadowOpacity\":%g,\"toon\":%s,\"toonShadow\":[%g,%g,%g],\"toonSoft\":%g,\"lightsFollowCamera\":%s,"
             "\"outline\":{\"on\":%s,\"width\":%g,\"color\":[%g,%g,%g]},",
             F, fps, first, c.x, c.y, c.z, radius, sc.groundHeight,
             o.target.x, o.target.y, o.target.z, o.distance, o.yaw, o.pitch, fovFromFocal(o.focalLength),
             s.skyColor[0], s.skyColor[1], s.skyColor[2], s.groundColor[0], s.groundColor[1], s.groundColor[2], s.skyLighting ? s.ambient : 0.0f,
             s.exposure, bgTop.c_str(), bgBot.c_str(), s.vignette, s.groundShadow ? s.groundShadowOpacity : 0.0f,
             s.mode == 1 ? "true" : "false", s.toonShadowTint[0], s.toonShadowTint[1], s.toonShadowTint[2], std::max(0.01f, s.toonSoftness),
             s.lightsFollowCamera ? "true" : "false",
             (s.outline && (s.mode == 1 || s.outlineEverywhere)) ? "true" : "false", s.outlineWidth, s.outlineColor[0], s.outlineColor[1], s.outlineColor[2]);
    std::string json = std::string(hdr) + "\"lights\":{\"key\":" + lightJson(ls.key) + ",\"fill\":" + lightJson(ls.fill) + ",\"rim\":" + lightJson(ls.rim) +
                       "},\"materials\":" + mats + ",\"meshes\":" + meshes + "}";
    std::string texJson = "[";
    for (size_t i = 0; i < texUris.size(); i++) texJson += (i ? "," : "") + jsonStr(texUris[i]);
    texJson += "]";
    std::string title = app.scenePath.empty() ? (sc.displayName.empty() ? std::string("Stager scene") : sc.displayName) : stemName(nameOf(app.scenePath));
    std::string html(loadResource(IDR_WEB_VIEWER));
    auto replaceAll = [&](const std::string& from, const std::string& to) {
        for (size_t p = html.find(from); p != std::string::npos; p = html.find(from, p + to.size())) html.replace(p, from.size(), to);
    };
    replaceAll("__TITLE__", htmlEsc(title));
    replaceAll("__SCENE_JSON__", json);
    replaceAll("__TEXTURES__", texJson);
    replaceAll("__SCENE_BIN__", base64(bin.data(), bin.size()));
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fwrite(html.data(), 1, html.size(), f);
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing failed (disk full?).";
    (void)totalVerts;
    return ok;
}

void exportWebViewerDialog(App& app) {
    std::string base = app.scenePath.empty() ? stemName(app.scene.displayName) : stemName(nameOf(app.scenePath));
    std::string p = saveFileDialog(app.hwnd, L"Web page (*.html)\0*.html\0", L"html", base + ".html");
    if (p.empty()) return;
    std::string err;
    if (!exportWebViewer(app, p, err)) { app.message = "Could not export the web viewer:\n\n" + err; return; }
    long long bytes = 0;
    { FILE* f = _wfopen(toWide(p).c_str(), L"rb"); if (f) { fseek(f, 0, SEEK_END); bytes = ftell(f); fclose(f); } }
    app.message = "Exported the web viewer (" + std::to_string(bytes / (1024 * 1024)) + " MB):\n" + p +
                  "\n\nOpen it in any browser - drag to orbit, play / scrub the animation, turntable.\n"
                  "Put it on your portfolio site or send the file. Real-time look: lights, materials, toon and outlines;\n"
                  "ray tracing, look filters and cloth simulation stay in Stager.";
    ShellExecuteW(nullptr, L"open", toWide(p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void addToScene(App& app, const std::string& p) {
    std::string err;
    int n = app.scene.appendProps(p, err);
    if (n == 0) { app.message = "Could not add that file:\n\n" + err; return; }
    meshesChanged(app);
    selectItem(app, App::SelMesh, (int)app.scene.meshes.size() - n);
    addRecent(p);
}

// Add > Shape / Prop: a generated object, set down on the floor beside the character
void addBuiltin(App& app, const char* id) {
    std::string err;
    const int before = (int)app.scene.meshes.size();
    bool hadSomething = false;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted && m.visible) hadSomething = true;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    int n = app.scene.appendProps(std::string("builtin:") + id, err);
    if (n == 0) { app.message = "Could not add that:\n\n" + err; return; }
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (int i = before; i < (int)app.scene.meshes.size(); i++) {
        const Mesh& m = app.scene.meshes[i];
        for (size_t k = 0; k < m.geometryToNode.size(); k++)
            for (const Vertex& v : m.vertices) { Vec3 q = m.geometryToNode[k].transformPoint(Vec3(v.pos[0], v.pos[1], v.pos[2])); mn = vmin(mn, q); mx = vmax(mx, q); }
    }
    const bool plane = std::string(id) == "plane";
    Vec3 to(0, app.scene.groundHeight - mn.y, 0);
    if (hadSomething && !plane) to.x = bmax.x + 0.15f - mn.x, to.z = (bmin.z + bmax.z) * 0.5f - (mn.z + mx.z) * 0.5f;
    if (plane) to.y += 0.001f;
    if (std::string(id) == "backdrop" && hadSomething) to = Vec3((bmin.x + bmax.x) * 0.5f, app.scene.groundHeight, (bmin.z + bmax.z) * 0.5f);
    for (int i = before; i < (int)app.scene.meshes.size(); i++) app.scene.meshes[i].userXform = translation(to);
    meshesChanged(app);
    selectItem(app, App::SelMesh, before);
}
