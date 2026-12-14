// Scene.cpp - FBX/OBJ loading with ufbx, animation baking, demo scene.
#include "Scene.h"
#include "Primitives.h"
#include <unordered_map>
#include "ufbx.h"
#include "stb_image.h"
#include "../io/ImageLoad.h"

#include <cstring>
#include <map>
#include <set>
#include <cctype>

int g_maxTextureSize = 2048;

static Mat4 toMat4(const ufbx_matrix& u) {
    Mat4 r = Mat4::identity();
    for (int c = 0; c < 4; c++) {
        r.m[0][c] = (float)u.cols[c].x;
        r.m[1][c] = (float)u.cols[c].y;
        r.m[2][c] = (float)u.cols[c].z;
    }
    return r;
}

static std::string toStd(const ufbx_string& s) { return std::string(s.data, s.length); }

static std::string dirOf(const std::string& p) {
    size_t i = p.find_last_of("/\\");
    return i == std::string::npos ? std::string() : p.substr(0, i + 1);
}
static std::string fileOf(const std::string& p) {
    size_t i = p.find_last_of("/\\");
    return i == std::string::npos ? p : p.substr(i + 1);
}
// Does this take actually move anything (a node with a key that changes)? Maya / Mixamo files
// often carry an extra empty "Take 001" / "Default animation" - those aren't clips.
// Also returns the keys' time range (used when the take itself has no range).
static bool stackMoves(const ufbx_anim_stack* st, double& keyBegin, double& keyEnd) {
    bool moves = false;
    keyBegin = 1e30; keyEnd = -1e30;
    for (size_t l = 0; l < st->layers.count; l++) {
        const ufbx_anim_layer* layer = st->layers.data[l];
        for (size_t k = 0; k < layer->anim_props.count; k++) {
            const ufbx_anim_prop& ap = layer->anim_props.data[k];
            if (!ap.element || ap.element->type != UFBX_ELEMENT_NODE || !ap.anim_value) continue;
            for (int c = 0; c < 3; c++) {
                const ufbx_anim_curve* cv = ap.anim_value->curves[c];
                if (!cv || cv->keyframes.count == 0) continue;
                keyBegin = std::min(keyBegin, cv->min_time); keyEnd = std::max(keyEnd, cv->max_time);
                if (cv->keyframes.count >= 2 && cv->max_value - cv->min_value > 1e-6) moves = true;
            }
        }
    }
    return moves;
}
static std::string stemOf(const std::string& p) {
    std::string f = fileOf(p);
    size_t i = f.find_last_of('.');
    return i == std::string::npos ? f : f.substr(0, i);
}

// Left/right from common rig naming: L_arm, arm_L, l_arm, LeftArm (Mixamo), left_leg...
static int sideFromName(std::string n) {
    size_t colon = n.find_last_of(':');
    if (colon != std::string::npos) n = n.substr(colon + 1);
    std::string low = n;
    for (char& c : low) c = (char)std::tolower((unsigned char)c);
    auto starts = [&](const char* p) { return low.rfind(p, 0) == 0; };
    auto ends = [&](const char* p) { size_t l = std::strlen(p); return low.size() >= l && low.compare(low.size() - l, l, p) == 0; };
    auto has = [&](const char* p) { return low.find(p) != std::string::npos; };
    if (starts("l_") || starts("lf_") || starts("left") || ends("_l") || ends(".l") || has("_l_") || has("left")) return 1;
    if (starts("r_") || starts("rt_") || starts("right") || ends("_r") || ends(".r") || has("_r_") || has("right")) return 2;
    return 0;
}

// Per-vertex tangents from UVs (accumulated per triangle, then Gram-Schmidt), for normal maps.
static void computeTangents(std::vector<Vertex>& v, const std::vector<uint32_t>& idx) {
    std::vector<Vec3> t(v.size(), Vec3(0, 0, 0)), b(v.size(), Vec3(0, 0, 0));
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const Vertex &a = v[idx[i]], &c1 = v[idx[i + 1]], &c2 = v[idx[i + 2]];
        Vec3 p0(a.pos[0], a.pos[1], a.pos[2]), p1(c1.pos[0], c1.pos[1], c1.pos[2]), p2(c2.pos[0], c2.pos[1], c2.pos[2]);
        Vec3 e1 = p1 - p0, e2 = p2 - p0;
        float du1 = c1.uv[0] - a.uv[0], dv1 = c1.uv[1] - a.uv[1], du2 = c2.uv[0] - a.uv[0], dv2 = c2.uv[1] - a.uv[1];
        float det = du1 * dv2 - du2 * dv1;
        if (std::fabs(det) < 1e-12f) continue;
        float r = 1.0f / det;
        Vec3 sdir = (e1 * dv2 - e2 * dv1) * r, tdir = (e2 * du1 - e1 * du2) * r;
        for (int k = 0; k < 3; k++) { t[idx[i + k]] += sdir; b[idx[i + k]] += tdir; }
    }
    for (size_t i = 0; i < v.size(); i++) {
        Vec3 n(v[i].nrm[0], v[i].nrm[1], v[i].nrm[2]);
        Vec3 tt = t[i] - n * dot(n, t[i]);
        if (length(tt) < 1e-8f) {
            tt = std::fabs(n.y) < 0.9f ? cross(n, Vec3(0, 1, 0)) : cross(n, Vec3(1, 0, 0));
        }
        tt = normalize(tt);
        v[i].tan[0] = tt.x; v[i].tan[1] = tt.y; v[i].tan[2] = tt.z;
        v[i].tan[3] = dot(cross(n, tt), b[i]) < 0.0f ? -1.0f : 1.0f;
    }
}

void meshComputeTangents(std::vector<Vertex>& v, const std::vector<uint32_t>& idx) { computeTangents(v, idx); }

Scene::~Scene() { clear(); }

void Scene::clear() {
    if (m_fbx) { ufbx_free_scene(m_fbx); m_fbx = nullptr; }
    path.clear();
    displayName = "Empty";
    meshes.clear(); materials.clear(); textures.clear();
    cameras.clear(); lights.clear(); joints.clear(); clips.clear(); nodeNames.clear(); nodeParents.clear(); warnings.clear();
    demoColliders.clear();
    ops.clear();
    fpsOverride = 0;
    m_restWorld.clear(); m_restLocal.clear(); m_external.clear(); m_cache.clear(); m_boundsNodes.clear();
    extras.clear(); m_mainNodes = m_mainJoints = -1;
    sequence.clear(); sequenceOn = false; m_seqCache.clear(); m_seqOffset.clear(); m_seqKey = 0; m_seqCacheKey = 0;
    m_cacheFrames = 0; m_cacheT0 = m_cacheT1 = 0;
    fps = 30.0; m_fileFps = 30.0; currentClip = -1; groundHeight = 0; totalTriangles = 0; totalBones = 0;
    m_meshRadius = 1.0f;
}

// Textures
static void downscaleHalf(TextureData& t) {
    int nw = std::max(1, t.width / 2), nh = std::max(1, t.height / 2);
    std::vector<uint8_t> out((size_t)nw * nh * 4);
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++)
            for (int c = 0; c < 4; c++) {
                int sx = std::min(x * 2, t.width - 1), sy = std::min(y * 2, t.height - 1);
                int sx1 = std::min(sx + 1, t.width - 1), sy1 = std::min(sy + 1, t.height - 1);
                int s = t.rgba[((size_t)sy * t.width + sx) * 4 + c] + t.rgba[((size_t)sy * t.width + sx1) * 4 + c] +
                        t.rgba[((size_t)sy1 * t.width + sx) * 4 + c] + t.rgba[((size_t)sy1 * t.width + sx1) * 4 + c];
                out[((size_t)y * nw + x) * 4 + c] = (uint8_t)(s / 4);
            }
    t.rgba.swap(out); t.width = nw; t.height = nh;
}

static bool finishTexture(TextureData& t, unsigned char* pixels, int w, int h) {
    if (!pixels) return false;
    t.width = w; t.height = h;
    t.rgba.assign(pixels, pixels + (size_t)w * h * 4);
    stbi_image_free(pixels);
    t.hasAlpha = false;
    for (size_t i = 3; i < t.rgba.size(); i += 4) if (t.rgba[i] < 250) { t.hasAlpha = true; break; }
    while (std::max(t.width, t.height) > g_maxTextureSize) downscaleHalf(t);
    return true;
}

// UDIM sets: name.1001.png, name.1002.png ... (or <UDIM> in the name) -> one atlas, tiles in a grid
static bool udimSplit(const std::string& path, std::string& pre, std::string& post) {
    std::string f = path;
    size_t u = f.find("<UDIM>");
    if (u != std::string::npos) { pre = f.substr(0, u); post = f.substr(u + 6); return true; }
    size_t slash = f.find_last_of("/\\");
    for (size_t i = (slash == std::string::npos ? 0 : slash + 1); i + 4 <= f.size(); i++) {
        if (f[i] == '1' && std::isdigit((unsigned char)f[i + 1]) && std::isdigit((unsigned char)f[i + 2]) && std::isdigit((unsigned char)f[i + 3]) &&
            (i == 0 || f[i - 1] == '.' || f[i - 1] == '_') && (i + 4 == f.size() || f[i + 4] == '.' || f[i + 4] == '_')) {
            pre = f.substr(0, i); post = f.substr(i + 4); return true;
        }
    }
    return false;
}
static bool loadUdimSet(const std::string& path, TextureData& t) {
    std::string pre, post;
    if (!udimSplit(path, pre, post)) return false;
    struct Tile { int k; int w, h; unsigned char* px; };
    std::vector<Tile> tiles;
    for (int k = 0; k < 100; k++) {
        std::string p = pre + std::to_string(1001 + k) + post;
        int w = 0, h = 0, n = 0;
        unsigned char* px = loadImageRGBA(p, &w, &h); (void)n;
        if (px) tiles.push_back({ k, w, h, px });
    }
    if (tiles.size() < 2) { for (Tile& tl : tiles) stbi_image_free(tl.px); return false; }
    int cols = 0, rows = 0, tw = 1 << 30, th = 1 << 30;
    for (const Tile& tl : tiles) { cols = std::max(cols, tl.k % 10 + 1); rows = std::max(rows, tl.k / 10 + 1); tw = std::min(tw, tl.w); th = std::min(th, tl.h); }
    // keep the atlas within the texture limit (tiles shrink if needed)
    while ((cols * tw > g_maxTextureSize * 2 || rows * th > g_maxTextureSize * 2) && tw > 64 && th > 64) { tw /= 2; th /= 2; }
    const int W = cols * tw, H = rows * th;
    t.width = W; t.height = H; t.udimCols = cols; t.udimRows = rows;
    t.rgba.assign((size_t)W * H * 4, 128);
    for (size_t i = 3; i < t.rgba.size(); i += 4) t.rgba[i] = 255;
    for (Tile& tl : tiles) {
        const int tx = tl.k % 10, ty = tl.k / 10;
        const int ox = tx * tw, oy = (rows - 1 - ty) * th;
        for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
            const int sx = x * tl.w / tw, sy = y * tl.h / th;
            std::memcpy(&t.rgba[((size_t)(oy + y) * W + ox + x) * 4], &tl.px[((size_t)sy * tl.w + sx) * 4], 4);
        }
        stbi_image_free(tl.px);
    }
    t.hasAlpha = false;
    for (size_t i = 3; i < t.rgba.size(); i += 4) if (t.rgba[i] < 250) { t.hasAlpha = true; break; }
    return true;
}
bool Scene::udimVertices(int mi, std::vector<Vertex>& out) const {
    if (mi < 0 || mi >= (int)meshes.size()) return false;
    const Mesh& m = meshes[mi];
    int cols = 0, rows = 0;
    for (const MeshPart& p : m.parts) {
        if (p.material < 0 || p.material >= (int)materials.size()) continue;
        const Material& mt = materials[p.material];
        for (int s = 0; s < TexSlotCount; s++) {
            const int ti = s == 0 ? mt.texture : mt.tex[s];
            if (ti >= 0 && ti < (int)textures.size() && textures[ti].udimCols > 0) { cols = textures[ti].udimCols; rows = textures[ti].udimRows; break; }
        }
        if (cols) break;
    }
    if (!cols) return false;
    out = m.vertices;
    for (Vertex& v : out) {
        const float u = v.uv[0], vm = 1.0f - v.uv[1];
        const int tx = std::clamp((int)std::floor(u), 0, cols - 1), ty = std::clamp((int)std::floor(vm), 0, rows - 1);
        const float fu = std::clamp(u - tx, 0.0f, 1.0f), fv = std::clamp(vm - ty, 0.0f, 1.0f);
        v.uv[0] = (tx + fu) / cols;
        v.uv[1] = 1.0f - (ty + fv) / rows;
    }
    return true;
}

int Scene::addTextureFromFile(const std::string& filePath, bool srgb, std::string& error) {
    for (size_t i = 0; i < textures.size(); i++)
        if (textures[i].path == filePath && textures[i].srgb == srgb) return (int)i;
    int w = 0, h = 0, n = 0;
    unsigned char* px = loadImageRGBA(filePath, &w, &h); (void)n;
    TextureData t;
    t.name = fileOf(filePath);
    t.path = filePath;
    t.srgb = srgb;
    if (loadUdimSet(filePath, t)) { if (px) stbi_image_free(px); }
    else if (!finishTexture(t, px, w, h)) { error = "Could not read " + filePath + " (PNG, JPG, TGA, BMP, PSD, TIFF or DDS)."; return -1; }
    textures.push_back(std::move(t));
    ops.push_back({ 0, filePath, srgb });
    return (int)textures.size() - 1;
}

void Scene::makeEmpty() {
    clear();
    displayName = "Untitled";
}

// Returns index into scene.textures or -1. Caches by ufbx texture file index.
static int loadTexture(Scene& scene, const ufbx_scene* fbx, const ufbx_texture* tex,
                       const std::string& baseDir, std::map<uint32_t, int>& fileCache, bool srgb = true) {
    if (!tex) return -1;
    // Layered textures: use the first layer.
    if (tex->type == UFBX_TEXTURE_LAYERED && tex->layers.count > 0) tex = tex->layers.data[0].texture;
    if (!tex || !tex->has_file) return -1;
    auto it = fileCache.find(tex->file_index);
    if (it != fileCache.end()) return it->second;

    const ufbx_texture_file& file = fbx->texture_files.data[tex->file_index];
    TextureData t;
    t.srgb = srgb;
    std::string original = toStd(file.filename);
    if (original.empty()) original = toStd(file.relative_filename);
    if (original.empty()) original = toStd(file.absolute_filename);
    t.name = fileOf(original);
    int w = 0, h = 0, n = 0;
    bool ok = false;

    if (file.content.size > 0) {
        unsigned char* px = loadImageRGBAFromMemory(file.content.data, file.content.size, &w, &h);
        ok = finishTexture(t, px, w, h);
    }
    if (!ok) {
        std::string base = fileOf(original);
        std::string stem = stemOf(original);
        std::vector<std::string> tries = {
            toStd(file.filename), toStd(file.absolute_filename),
            baseDir + toStd(file.relative_filename), baseDir + base,
            baseDir + "textures/" + base, baseDir + "Textures/" + base,
            baseDir + "sourceimages/" + base, baseDir + "../sourceimages/" + base,
        };
        // also the same name as PNG / JPG / TGA / TIFF (an FBX often names a .psd or .exr that isn't there)
        for (const char* ext : { ".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff" }) {
            tries.push_back(baseDir + stem + ext);
            tries.push_back(baseDir + "textures/" + stem + ext);
            tries.push_back(baseDir + "sourceimages/" + stem + ext);
            tries.push_back(baseDir + "../sourceimages/" + stem + ext);
        }
        for (const std::string& p : tries) {
            if (p.empty() || p == baseDir) continue;
            if (loadUdimSet(p, t)) { ok = true; t.path = p; break; }
            unsigned char* px = loadImageRGBA(p, &w, &h);
            if (finishTexture(t, px, w, h)) { ok = true; t.path = p; break; }
        }
    }
    int index = -1;
    if (ok) {
        index = (int)scene.textures.size();
        scene.textures.push_back(std::move(t));
    } else {
        scene.warnings.push_back("Texture not found or unsupported: " + original +
                                 " (put PNG/JPG/TGA/TIFF next to the FBX or in a 'textures' folder)");
    }
    fileCache[tex->file_index] = index;
    return index;
}

// Loading
// One set of load options for characters AND animation files, so both end up in the same units/axes.
static ufbx_load_opts stageLoadOptions() {
    ufbx_load_opts opts = {};
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.target_camera_axes = ufbx_axes_right_handed_y_up;
    opts.target_light_axes = ufbx_axes_right_handed_y_up;
    opts.generate_missing_normals = true;
    return opts;
}

// Props: static objects from another file, added next to the character
int Scene::appendCharacter(const std::string& filePath, std::string& error) {
    auto sub = std::make_unique<Scene>();
    if (!sub->loadFile(filePath, error)) return 0;
    if (sub->meshes.empty()) { error = "That file has no meshes."; return 0; }
    if (m_mainNodes < 0) { m_mainNodes = nodeCount(); m_mainJoints = (int)joints.size(); }
    const int k = (int)extras.size();
    ExtraChar e;
    e.path = filePath; e.name = sub->displayName;
    e.nodeOffset = nodeCount(); e.nodeCount = sub->nodeCount();
    e.jointOffset = (int)joints.size(); e.jointCount = (int)sub->joints.size();
    const int matOff = (int)materials.size(), texOff = (int)textures.size();
    for (TextureData& t : sub->textures) textures.push_back(std::move(t));
    sub->textures.clear();
    for (Material m : sub->materials) {
        if (m.texture >= 0) m.texture += texOff;
        for (int& t : m.tex) if (t >= 0) t += texOff;
        materials.push_back(m);
    }
    for (int i = 0; i < e.nodeCount; i++) {
        nodeNames.push_back(sub->nodeNames[i]);
        int p = sub->nodeParents[i];
        nodeParents.push_back(p >= 0 ? p + e.nodeOffset : -1);
        m_restWorld.push_back(sub->m_restWorld[i]);
        m_restLocal.push_back(sub->m_restLocal[i]);
    }
    for (Joint j : sub->joints) {
        j.node += e.nodeOffset;
        if (j.parent >= 0) j.parent += e.jointOffset;
        j.owner = k + 1;
        joints.push_back(j);
    }
    for (Mesh& m : sub->meshes) {
        for (int& b : m.boneNodes) b += e.nodeOffset;
        for (int& n : m.instanceNodes) if (n >= 0) n += e.nodeOffset;
        for (MeshPart& p : m.parts) p.material += matOff;
        for (MeshPart& p : m.baseParts) p.material += matOff;
        m.owner = k + 1;
        m.sourcePath = filePath;
        meshes.push_back(std::move(m));
    }
    sub->meshes.clear();
    totalTriangles = 0;
    for (const Mesh& m : meshes) totalTriangles += (int)(m.indices.size() / 3);
    totalBones += sub->totalBones;
    e.scene = std::move(sub);
    extras.push_back(std::move(e));
    ops.push_back({ 3, filePath, true, k });
    return 1;
}
int Scene::importAnimationFor(int k, const std::string& filePath, std::string& error, int& jointsMatched, int& jointsTotal) {
    if (k < 0 || k >= (int)extras.size() || !extras[k].scene) { error = "No such character."; return 0; }
    Scene& sub = *extras[k].scene;
    int n = sub.importAnimation(filePath, error, jointsMatched, jointsTotal);
    if (n > 0) {
        sub.selectClip((int)sub.clips.size() - 1);
        ops.push_back({ 4, filePath, true, k });
    }
    return n;
}
void Scene::removeClip(int c) {
    if (c < 0 || c >= (int)clips.size()) return;
    const int cur = currentClip;
    clips.erase(clips.begin() + c);
    for (auto it = sequence.begin(); it != sequence.end();) {
        if (it->clip == c) it = sequence.erase(it);
        else { if (it->clip > c) it->clip--; ++it; }
    }
    m_seqCache.clear(); m_seqKey = 0; m_seqCacheKey = 0;
    if (cur == c) selectClip(clips.empty() ? -1 : 0);
    else if (cur > c) currentClip = cur - 1;
    if (sequence.empty()) sequenceOn = false;
}
void Scene::selectExtraClip(int k, int clip) {
    if (k < 0 || k >= (int)extras.size() || !extras[k].scene) return;
    extras[k].scene->selectClip(clip);
}

std::map<std::string, std::string>& Scene::memFiles() { static std::map<std::string, std::string> m; return m; }

int Scene::duplicateMesh(int i) {
    if (i < 0 || i >= (int)meshes.size() || meshes[i].deleted) return -1;
    Mesh c = meshes[i];
    c.name = (c.name.empty() ? std::string("mesh") : c.name) + " copy";
    meshes.push_back(std::move(c));
    totalTriangles += (int)(meshes.back().indices.size() / 3);
    ops.push_back({ 6, "dup:", true, i });
    return (int)meshes.size() - 1;
}

int Scene::appendProps(const std::string& filePath, std::string& error) {
    Scene tmp;
    if (filePath.rfind("mem:", 0) == 0) {
        auto it = memFiles().find(filePath);
        if (it == memFiles().end()) { error = "Missing mesh data: " + filePath; return 0; }
        if (!tmp.loadObjText(filePath, it->second, "", error)) return 0;
    } else
    if (filePath.rfind("builtin:", 0) == 0) {
        std::string obj, mtl;
        if (!prim::build(filePath.substr(8), obj, mtl)) { error = "Unknown built-in shape: " + filePath; return 0; }
        if (!tmp.loadObjText(filePath, obj, mtl, error)) return 0;
        const std::string id = filePath.substr(8);
        for (Mesh& m : tmp.meshes) {
            m.name = prim::labelOf(id);
            m.stage = id == "backdrop" ? 1 : (id == "mirrorball" || id == "greyball") ? 2 : 0;
        }
    } else
    if (!tmp.loadFile(filePath, error)) return 0;
    if (tmp.meshes.empty()) { error = "That file has no meshes."; return 0; }
    const int texOff = (int)textures.size();
    for (TextureData& t : tmp.textures) textures.push_back(std::move(t));
    // Only the materials the meshes actually use (a library .mtl can list many)
    std::vector<int> matMap(tmp.materials.size(), -1);
    for (const Mesh& m : tmp.meshes) for (const MeshPart& part : m.parts)
        if (part.material >= 0 && part.material < (int)tmp.materials.size() && matMap[part.material] < 0) {
            Material mt = tmp.materials[part.material];
            if (mt.texture >= 0) mt.texture += texOff;
            for (int& t : mt.tex) if (t >= 0) t += texOff;
            matMap[part.material] = (int)materials.size();
            materials.push_back(mt);
        }
    std::vector<Mat4> W;
    tmp.evaluate(tmp.timeBegin(), W);
    int added = 0;
    for (Mesh& src : tmp.meshes) {
        Mesh p = std::move(src);
        if (p.skinned) {
            // Freeze the skin in its pose: bake the vertices into world space
            std::vector<Mat4> pal(p.boneNodes.size());
            for (size_t b = 0; b < p.boneNodes.size(); b++) pal[b] = W[p.boneNodes[b]] * p.geometryToBone[b];
            for (Vertex& v : p.vertices) {
                Vec3 pos(v.pos[0], v.pos[1], v.pos[2]), n(v.nrm[0], v.nrm[1], v.nrm[2]), t(v.tan[0], v.tan[1], v.tan[2]);
                Vec3 rp(0, 0, 0), rn(0, 0, 0), rt(0, 0, 0);
                for (int k = 0; k < 4; k++) {
                    if (v.weights[k] <= 0 || v.bones[k] >= pal.size()) continue;
                    const Mat4& m = pal[v.bones[k]];
                    rp += m.transformPoint(pos) * v.weights[k];
                    rn += (m.transformPoint(n) - m.transformPoint(Vec3(0, 0, 0))) * v.weights[k];
                    rt += (m.transformPoint(t) - m.transformPoint(Vec3(0, 0, 0))) * v.weights[k];
                }
                v.pos[0] = rp.x; v.pos[1] = rp.y; v.pos[2] = rp.z;
                rn = normalize(rn); rt = normalize(rt);
                v.nrm[0] = rn.x; v.nrm[1] = rn.y; v.nrm[2] = rn.z;
                v.tan[0] = rt.x; v.tan[1] = rt.y; v.tan[2] = rt.z;
            }
            p.skinned = false;
            p.localMin = Vec3(1e30f, 1e30f, 1e30f); p.localMax = Vec3(-1e30f, -1e30f, -1e30f);
            for (const Vertex& v : p.vertices) { Vec3 q(v.pos[0], v.pos[1], v.pos[2]); p.localMin = vmin(p.localMin, q); p.localMax = vmax(p.localMax, q); }
            p.boneNodes.clear(); p.geometryToBone.clear();
            p.instanceNodes = { -1 };
            p.geometryToNode = { Mat4::identity() };
        } else {
            for (size_t i = 0; i < p.instanceNodes.size(); i++) {
                p.geometryToNode[i] = instanceWorld(W, p, i);
                p.instanceNodes[i] = -1;
            }
        }
        for (Vertex& v : p.vertices) { v.bones[0] = v.bones[1] = v.bones[2] = v.bones[3] = 0; v.weights[0] = 1; v.weights[1] = v.weights[2] = v.weights[3] = 0; }
        for (MeshPart& part : p.parts) part.material = (part.material >= 0 && part.material < (int)matMap.size() && matMap[part.material] >= 0) ? matMap[part.material] : 0;
        p.baseVertices.clear(); p.baseIndices.clear(); p.baseParts.clear(); p.baseColors.clear(); p.baseControlPoint.clear(); p.baseWireIndices.clear();
        p.subdivLevel = p.subdivApplied = 0;
        p.prop = true;
        p.sourcePath = filePath;
        // Centre of the prop (for the gizmo / pivot)
        Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        for (size_t i = 0; i < p.geometryToNode.size(); i++)
            for (const Vertex& v : p.vertices) { Vec3 q = p.geometryToNode[i].transformPoint(Vec3(v.pos[0], v.pos[1], v.pos[2])); mn = vmin(mn, q); mx = vmax(mx, q); }
        if (!p.vertices.empty()) p.pivot = (mn + mx) * 0.5f;
        meshes.push_back(std::move(p));
        added++;
    }
    totalTriangles = 0;
    for (const Mesh& m : meshes) totalTriangles += (int)(m.indices.size() / 3);
    if (added > 0) ops.push_back({ 2, filePath, true });
    return added;
}

// A mesh exported without UVs gets a cylindrical projection around its own centre
// (u around, v up: tips at the bottom, roots at the top), so textures and the stylized hair
// shader (which reads its strands from the UVs) still have something to work with.
static void generateMissingUVs(Mesh& m) {
    if (m.vertices.empty()) return;
    float u0 = 1e30f, u1 = -1e30f, v0 = 1e30f, v1 = -1e30f;
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (const Vertex& v : m.vertices) {
        u0 = std::min(u0, v.uv[0]); u1 = std::max(u1, v.uv[0]); v0 = std::min(v0, v.uv[1]); v1 = std::max(v1, v.uv[1]);
        Vec3 p(v.pos[0], v.pos[1], v.pos[2]); mn = vmin(mn, p); mx = vmax(mx, p);
    }
    if (u1 - u0 > 1e-5f || v1 - v0 > 1e-5f) return;
    const Vec3 c = (mn + mx) * 0.5f;
    const float h = std::max(mx.y - mn.y, 1e-6f);
    for (Vertex& v : m.vertices) {
        v.uv[0] = std::atan2(v.pos[0] - c.x, v.pos[2] - c.z) / 6.2831853f + 0.5f;
        v.uv[1] = (v.pos[1] - mn.y) / h;
    }
    m.autoUVs = true;
}

static const std::string* g_memObj = nullptr;
static const std::string* g_memMtl = nullptr;
bool Scene::loadObjText(const std::string& name, const std::string& obj, const std::string& mtl, std::string& error) {
    g_memObj = &obj; g_memMtl = &mtl;
    bool ok = loadFile(name, error);
    g_memObj = g_memMtl = nullptr;
    return ok;
}
bool Scene::loadFile(const std::string& filePath, std::string& error) {
    clear();

    ufbx_load_opts opts = stageLoadOptions();

    ufbx_error err;
    if (g_memObj) {
        opts.file_format = UFBX_FILE_FORMAT_OBJ;
        opts.obj_merge_objects = true;
        opts.obj_merge_groups = true;
        opts.obj_mtl_data.data = g_memMtl->data();
        opts.obj_mtl_data.size = g_memMtl->size();
        m_fbx = ufbx_load_memory(g_memObj->data(), g_memObj->size(), &opts, &err);
    } else
    m_fbx = ufbx_load_file(filePath.c_str(), &opts, &err);
    if (!m_fbx) {
        char buf[1024];
        ufbx_format_error(buf, sizeof(buf), &err);
        error = buf;
        clear();
        return false;
    }
    path = filePath;
    displayName = fileOf(filePath);
    std::string baseDir = dirOf(filePath);
    fps = m_fbx->settings.frames_per_second > 0 ? m_fbx->settings.frames_per_second : 30.0;
    m_fileFps = fps;

    // Nodes
    for (size_t i = 0; i < m_fbx->nodes.count; i++) {
        const ufbx_node* node = m_fbx->nodes.data[i];
        nodeNames.push_back(node->is_root ? std::string("<root>") : toStd(node->name));
        nodeParents.push_back(node->parent ? (int)node->parent->typed_id : -1);
        m_restWorld.push_back(toMat4(node->node_to_world));
        m_restLocal.push_back(toMat4(node->node_to_parent));
    }

    // Materials (same order as ufbx's typed ids) + one fallback.
    std::map<uint32_t, int> fileCache;
    for (size_t i = 0; i < m_fbx->materials.count; i++) {
        const ufbx_material* fm = m_fbx->materials.data[i];
        Material m;
        m.name = toStd(fm->name);
        ufbx_vec4 c = fm->pbr.base_color.has_value ? fm->pbr.base_color.value_vec4
                                                   : ufbx_vec4{ fm->fbx.diffuse_color.value_vec3.x, fm->fbx.diffuse_color.value_vec3.y, fm->fbx.diffuse_color.value_vec3.z, 1.0 };
        float factor = fm->pbr.base_factor.has_value ? (float)fm->pbr.base_factor.value_real : 1.0f;
        if (factor <= 0.0f) factor = 1.0f;
        m.baseColor[0] = std::min(1.0f, (float)c.x * factor);
        m.baseColor[1] = std::min(1.0f, (float)c.y * factor);
        m.baseColor[2] = std::min(1.0f, (float)c.z * factor);
        m.baseColor[3] = 1.0f;
        // plain white with nothing on it (a material never coloured) reads as glare: a soft light grey instead
        if (m.baseColor[0] > 0.97f && m.baseColor[1] > 0.97f && m.baseColor[2] > 0.97f && !fm->pbr.base_color.texture && !fm->fbx.diffuse_color.texture)
            m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 0.78f;
        if (fm->pbr.roughness.has_value) m.roughness = std::clamp((float)fm->pbr.roughness.value_real, 0.04f, 1.0f);
        if (fm->pbr.metalness.has_value) m.metallic = std::clamp((float)fm->pbr.metalness.value_real, 0.0f, 1.0f);
        const ufbx_texture* tex = fm->pbr.base_color.texture ? fm->pbr.base_color.texture : fm->fbx.diffuse_color.texture;
        m.texture = loadTexture(*this, m_fbx, tex, baseDir, fileCache);
        m.tex[TexBase] = m.texture;
        // Other PBR maps exported with the FBX (Maya Standard Surface / aiStandardSurface / Stingray PBS).
        m.tex[TexNormal] = loadTexture(*this, m_fbx, fm->pbr.normal_map.texture ? fm->pbr.normal_map.texture : fm->fbx.normal_map.texture, baseDir, fileCache, false);
        m.tex[TexRoughness] = loadTexture(*this, m_fbx, fm->pbr.roughness.texture, baseDir, fileCache, false);
        m.tex[TexMetallic] = loadTexture(*this, m_fbx, fm->pbr.metalness.texture, baseDir, fileCache, false);
        m.tex[TexAO] = loadTexture(*this, m_fbx, fm->pbr.ambient_occlusion.texture, baseDir, fileCache, false);
        m.tex[TexEmissive] = loadTexture(*this, m_fbx, fm->pbr.emission_color.texture, baseDir, fileCache, true);
        if (m.tex[TexEmissive] >= 0) m.emissiveStrength = 1.0f;
        m.tex[TexOpacity] = loadTexture(*this, m_fbx, fm->pbr.opacity.texture ? fm->pbr.opacity.texture : fm->fbx.transparency_color.texture, baseDir, fileCache, false);
        if (m.tex[TexOpacity] >= 0) m.alphaCutout = true;
        if (fm->pbr.emission_factor.has_value && fm->pbr.emission_color.has_value && fm->pbr.emission_factor.value_real > 0) {
            ufbx_vec4 e = fm->pbr.emission_color.value_vec4;
            if (e.x + e.y + e.z > 0.01) {
                m.emissive[0] = (float)e.x; m.emissive[1] = (float)e.y; m.emissive[2] = (float)e.z;
                m.emissiveStrength = (float)fm->pbr.emission_factor.value_real;
            }
        }
        if (fm->pbr.coat_factor.has_value) m.coat = std::clamp((float)fm->pbr.coat_factor.value_real, 0.0f, 1.0f);
        if (fm->pbr.coat_roughness.has_value) m.coatRoughness = std::clamp((float)fm->pbr.coat_roughness.value_real, 0.02f, 1.0f);
        if (fm->pbr.subsurface_factor.has_value) m.subsurface = std::clamp((float)fm->pbr.subsurface_factor.value_real, 0.0f, 1.0f);
        if (fm->pbr.subsurface_color.has_value) {
            ufbx_vec4 c = fm->pbr.subsurface_color.value_vec4;
            m.subsurfaceColor[0] = (float)c.x; m.subsurfaceColor[1] = (float)c.y; m.subsurfaceColor[2] = (float)c.z;
        }
        if (m.texture >= 0) {
            // A texture usually replaces the colour, so don't tint it with Maya's default grey.
            m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f;
            if (textures[m.texture].hasAlpha) m.alphaCutout = true;
        }
        {
            std::string low = m.name;
            for (char& c : low) c = (char)std::tolower((unsigned char)c);
            bool hairName = low.find("hair") != std::string::npos || low.find("brow") != std::string::npos ||
                            low.find("lash") != std::string::npos || low.find("fur") != std::string::npos;
            if (hairName && m.alphaCutout) m.shading = 1;
        }
        materials.push_back(m);
    }
    const int fallbackMaterial = (int)materials.size();
    { Material d; d.name = "Default"; materials.push_back(d); }

    // Meshes
    std::set<int> boundsNodes;
    std::vector<uint32_t> triIndices;
    Vec3 bindMin(1e30f, 1e30f, 1e30f), bindMax(-1e30f, -1e30f, -1e30f);

    for (size_t mi = 0; mi < m_fbx->meshes.count; mi++) {
        const ufbx_mesh* fmesh = m_fbx->meshes.data[mi];
        if (fmesh->num_triangles == 0 || fmesh->instances.count == 0) continue;

        Mesh mesh;
        mesh.name = toStd(fmesh->name);
        if (mesh.name.empty()) mesh.name = toStd(fmesh->instances.data[0]->name);
        const ufbx_skin_deformer* skin = fmesh->skin_deformers.count > 0 ? fmesh->skin_deformers.data[0] : nullptr;
        const ufbx_node* firstInstance = fmesh->instances.data[0];

        uint16_t unweightedBone = 0;
        if (skin) {
            mesh.skinned = true;
            for (size_t ci = 0; ci < skin->clusters.count; ci++) {
                const ufbx_skin_cluster* cl = skin->clusters.data[ci];
                int node = cl->bone_node ? (int)cl->bone_node->typed_id : (int)firstInstance->typed_id;
                mesh.boneNodes.push_back(node);
                mesh.geometryToBone.push_back(toMat4(cl->geometry_to_bone));
                boundsNodes.insert(node);
            }
            // Extra "bone" that just follows the mesh node, for vertices with no weights.
            unweightedBone = (uint16_t)mesh.boneNodes.size();
            mesh.boneNodes.push_back((int)firstInstance->typed_id);
            mesh.geometryToBone.push_back(toMat4(firstInstance->geometry_to_node));
            totalBones += (int)skin->clusters.count;
            if (mesh.boneNodes.size() > 65535) { warnings.push_back(mesh.name + ": too many bones"); continue; }
        } else {
            for (size_t ii = 0; ii < fmesh->instances.count; ii++) {
                const ufbx_node* inst = fmesh->instances.data[ii];
                mesh.instanceNodes.push_back((int)inst->typed_id);
                mesh.geometryToNode.push_back(toMat4(inst->geometry_to_node));
                boundsNodes.insert((int)inst->typed_id);
            }
        }

        triIndices.resize(fmesh->max_face_triangles * 3);
        std::vector<Vertex> corners;
        corners.reserve(fmesh->num_triangles * 3);
        const size_t numSets = std::min<size_t>(fmesh->color_sets.count, 4);
        for (size_t c = 0; c < numSets; c++) {
            std::string nm = toStd(fmesh->color_sets.data[c].name);
            mesh.colorSetNames.push_back(nm.empty() ? "colorSet" + std::to_string(c + 1) : nm);
        }
        std::vector<uint32_t> cornerCP;
        std::vector<float> cornerColors;
        std::vector<uint32_t> wireCorners;
        std::vector<uint32_t> faceCornerList, faceSizesTmp, faceTriTmp;
        Vec3 lmin(1e30f, 1e30f, 1e30f), lmax(-1e30f, -1e30f, -1e30f);

        auto emitPart = [&](const ufbx_uint32_list* faceList, int materialIndex) {
            MeshPart part;
            part.indexStart = (uint32_t)corners.size();
            part.material = materialIndex;
            size_t faceCount = faceList ? faceList->count : fmesh->faces.count;
            for (size_t fi = 0; fi < faceCount; fi++) {
                ufbx_face face = fmesh->faces.data[faceList ? faceList->data[fi] : fi];
                uint32_t nt = ufbx_triangulate_face(triIndices.data(), triIndices.size(), fmesh, face);
                {
                    const uint32_t c0 = (uint32_t)corners.size();
                    std::vector<uint32_t> cornerOfFaceVert(face.num_indices, UINT32_MAX);
                    for (uint32_t k = 0; k < nt * 3; k++) {
                        uint32_t fv = triIndices[k] - face.index_begin;
                        if (fv < face.num_indices && cornerOfFaceVert[fv] == UINT32_MAX) cornerOfFaceVert[fv] = c0 + k;
                    }
                    bool whole = nt > 0;
                    for (uint32_t e = 0; e < face.num_indices && nt > 0; e++) {
                        uint32_t a = cornerOfFaceVert[e], b = cornerOfFaceVert[(e + 1) % face.num_indices];
                        if (a != UINT32_MAX && b != UINT32_MAX) { wireCorners.push_back(a); wireCorners.push_back(b); }
                        else whole = false;
                    }
                    if (whole) {
                        faceSizesTmp.push_back(face.num_indices);
                        faceTriTmp.push_back(c0 / 3);
                        for (uint32_t e = 0; e < face.num_indices; e++) faceCornerList.push_back(cornerOfFaceVert[e]);
                    }
                }
                for (uint32_t k = 0; k < nt * 3; k++) {
                    uint32_t ix = triIndices[k];
                    Vertex v;
                    std::memset(&v, 0, sizeof(v));
                    ufbx_vec3 p = ufbx_get_vertex_vec3(&fmesh->vertex_position, ix);
                    v.pos[0] = (float)p.x; v.pos[1] = (float)p.y; v.pos[2] = (float)p.z;
                    lmin = vmin(lmin, Vec3(v.pos[0], v.pos[1], v.pos[2]));
                    lmax = vmax(lmax, Vec3(v.pos[0], v.pos[1], v.pos[2]));
                    if (fmesh->vertex_normal.exists) {
                        ufbx_vec3 n = ufbx_get_vertex_vec3(&fmesh->vertex_normal, ix);
                        v.nrm[0] = (float)n.x; v.nrm[1] = (float)n.y; v.nrm[2] = (float)n.z;
                    } else v.nrm[1] = 1.0f;
                    if (fmesh->vertex_uv.exists) {
                        ufbx_vec2 uv = ufbx_get_vertex_vec2(&fmesh->vertex_uv, ix);
                        v.uv[0] = (float)uv.x; v.uv[1] = 1.0f - (float)uv.y;
                    }
                    if (skin) {
                        uint32_t cp = fmesh->vertex_indices.data[ix];
                        const ufbx_skin_vertex& sv = skin->vertices.data[cp];
                        // Keep the 4 strongest influences.
                        uint16_t bi[4] = { 0, 0, 0, 0 }; float bw[4] = { 0, 0, 0, 0 };
                        for (uint32_t wi = 0; wi < sv.num_weights; wi++) {
                            const ufbx_skin_weight& w = skin->weights.data[sv.weight_begin + wi];
                            float wt = (float)w.weight;
                            for (int s = 0; s < 4; s++) {
                                if (wt > bw[s]) {
                                    for (int t = 3; t > s; t--) { bw[t] = bw[t - 1]; bi[t] = bi[t - 1]; }
                                    bw[s] = wt; bi[s] = (uint16_t)w.cluster_index; break;
                                }
                            }
                        }
                        float sum = bw[0] + bw[1] + bw[2] + bw[3];
                        if (sum < 1e-6f) { bi[0] = unweightedBone; bw[0] = 1.0f; sum = 1.0f; }
                        for (int s = 0; s < 4; s++) { v.bones[s] = bi[s]; v.weights[s] = bw[s] / sum; }
                    } else {
                        v.weights[0] = 1.0f;
                    }
                    corners.push_back(v);
                    cornerCP.push_back(fmesh->vertex_indices.data[ix]);
                    for (size_t c = 0; c < numSets; c++) {
                        ufbx_vec4 col = ufbx_get_vertex_vec4(&fmesh->color_sets.data[c].vertex_color, ix);
                        cornerColors.push_back((float)col.x); cornerColors.push_back((float)col.y);
                        cornerColors.push_back((float)col.z); cornerColors.push_back((float)col.w);
                    }
                }
            }
            part.indexCount = (uint32_t)corners.size() - part.indexStart;
            if (part.indexCount > 0) mesh.parts.push_back(part);
        };

        if (fmesh->material_parts.count > 0) {
            for (size_t pi = 0; pi < fmesh->material_parts.count; pi++) {
                const ufbx_mesh_part& mp = fmesh->material_parts.data[pi];
                int mat = fallbackMaterial;
                if (pi < fmesh->materials.count && fmesh->materials.data[pi])
                    mat = (int)fmesh->materials.data[pi]->typed_id;
                emitPart(&mp.face_indices, mat);
            }
        } else {
            emitPart(nullptr, fallbackMaterial);
        }
        if (corners.empty()) continue;

        // Weld identical corners into shared vertices (much less GPU work).
        mesh.indices.resize(corners.size());
        // The control point and colours ride along so they stay matched to their vertex.
        ufbx_vertex_stream streams[3] = {
            { corners.data(), corners.size(), sizeof(Vertex) },
            { cornerCP.data(), cornerCP.size(), sizeof(uint32_t) },
            { cornerColors.data(), corners.size(), sizeof(float) * 4 * std::max<size_t>(numSets, 1) },
        };
        ufbx_error genErr;
        size_t unique = ufbx_generate_indices(streams, numSets > 0 ? 3 : 2, mesh.indices.data(), mesh.indices.size(), nullptr, &genErr);
        if (unique == 0) {
            for (size_t i = 0; i < mesh.indices.size(); i++) mesh.indices[i] = (uint32_t)i;
            unique = corners.size();
        }
        if (!faceSizesTmp.empty()) {
            mesh.faceSizes = faceSizesTmp;
            mesh.faceFirstTri = faceTriTmp;
            mesh.faceVerts.resize(faceCornerList.size());
            for (size_t k = 0; k < faceCornerList.size(); k++) mesh.faceVerts[k] = mesh.indices[faceCornerList[k]];
        }
        {
            std::set<uint64_t> seen;
            for (size_t e = 0; e + 1 < wireCorners.size(); e += 2) {
                uint32_t a = mesh.indices[wireCorners[e]], b = mesh.indices[wireCorners[e + 1]];
                if (a == b) continue;
                uint64_t k = a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
                if (!seen.insert(k).second) continue;
                mesh.wireIndices.push_back(a); mesh.wireIndices.push_back(b);
            }
        }
        corners.resize(unique);
        computeTangents(corners, mesh.indices);
        cornerCP.resize(unique);
        cornerColors.resize(unique * 4 * numSets);
        mesh.controlPoint = std::move(cornerCP);
        mesh.colors = std::move(cornerColors);
        mesh.vertices = std::move(corners);
        mesh.localMin = lmin; mesh.localMax = lmax;
        totalTriangles += (int)(mesh.indices.size() / 3);

        // Bind-pose world bounds.
        Mat4 g = toMat4(firstInstance->geometry_to_world);
        Vec3 mmin(1e30f, 1e30f, 1e30f), mmax(-1e30f, -1e30f, -1e30f);
        for (int c = 0; c < 8; c++) {
            Vec3 p((c & 1) ? lmax.x : lmin.x, (c & 2) ? lmax.y : lmin.y, (c & 4) ? lmax.z : lmin.z);
            p = g.transformPoint(p);
            mmin = vmin(mmin, p); mmax = vmax(mmax, p);
        }
        bindMin = vmin(bindMin, mmin); bindMax = vmax(bindMax, mmax);
        mesh.pivot = (mmin + mmax) * 0.5f;
        generateMissingUVs(mesh);
        meshes.push_back(std::move(mesh));
    }

    // Joints: FBX LimbNodes (Maya joints) plus anything a skin is bound to.
    {
        std::vector<int> jointOfNode(m_fbx->nodes.count, -1);
        for (size_t i = 0; i < m_fbx->nodes.count; i++) {
            const ufbx_node* node = m_fbx->nodes.data[i];
            if (node->is_root) continue;
            if (node->bone || (boundsNodes.count((int)i) && !node->mesh)) {
                jointOfNode[i] = (int)joints.size();
                Joint j;
                j.name = toStd(node->name);
                j.node = (int)i;
                j.side = sideFromName(j.name);
                j.depth = (int)node->node_depth;
                joints.push_back(j);
            }
        }
        for (Joint& j : joints) {
            const ufbx_node* p = m_fbx->nodes.data[j.node]->parent;
            while (p && jointOfNode[p->typed_id] < 0) p = p->parent;
            j.parent = p ? jointOfNode[p->typed_id] : -1;
            boundsNodes.insert(j.node);
        }
    }

    if (meshes.empty()) {
        if (!joints.empty()) {
            bindMin = Vec3(1e30f, 1e30f, 1e30f); bindMax = Vec3(-1e30f, -1e30f, -1e30f);
            for (const Joint& j : joints) {
                Vec3 p = m_restWorld[j.node].translation();
                bindMin = vmin(bindMin, p); bindMax = vmax(bindMax, p);
            }
        } else {
            warnings.push_back("No meshes or joints found in this file.");
            bindMin = Vec3(-1, 0, -1); bindMax = Vec3(1, 2, 1);
        }
    }
    groundHeight = bindMin.y;
    m_meshRadius = std::max(0.01f, length(bindMax - bindMin) * 0.5f);
    m_boundsNodes.assign(boundsNodes.begin(), boundsNodes.end());

    // Cameras
    for (size_t i = 0; i < m_fbx->cameras.count; i++) {
        const ufbx_camera* cam = m_fbx->cameras.data[i];
        if (cam->instances.count == 0) continue;
        CameraInfo ci;
        ci.node = (int)cam->instances.data[0]->typed_id;
        ci.name = toStd(cam->instances.data[0]->name);
        if (cam->projection_mode == UFBX_PROJECTION_MODE_PERSPECTIVE && cam->field_of_view_deg.y > 1.0)
            ci.fovYDegrees = (float)cam->field_of_view_deg.y;
        ci.nearZ = cam->near_plane > 0 ? (float)cam->near_plane : 0.1f;
        ci.farZ = cam->far_plane > ci.nearZ ? (float)cam->far_plane : 1000.0f;
        // Skip Maya's default ortho cameras (top/front/side).
        if (cam->projection_mode != UFBX_PROJECTION_MODE_PERSPECTIVE) continue;
        cameras.push_back(ci);
    }

    // Lights (a Maya / Blender scene)
    for (size_t i = 0; i < m_fbx->lights.count; i++) {
        const ufbx_light* l = m_fbx->lights.data[i];
        if (l->instances.count == 0) continue;
        LightInfo li;
        li.node = (int)l->instances.data[0]->typed_id;
        li.name = toStd(l->instances.data[0]->name);
        li.type = l->type == UFBX_LIGHT_DIRECTIONAL ? 1 : l->type == UFBX_LIGHT_SPOT ? 2 : l->type == UFBX_LIGHT_AREA ? 3 : 0;
        li.color[0] = (float)l->color.x; li.color[1] = (float)l->color.y; li.color[2] = (float)l->color.z;
        li.intensity = (float)l->intensity;
        li.outerAngle = l->outer_angle > 0 ? (float)l->outer_angle : 45.0f;
        li.localDir = Vec3((float)l->local_direction.x, (float)l->local_direction.y, (float)l->local_direction.z);
        if (length(li.localDir) < 1e-6f) li.localDir = Vec3(0, 0, -1);
        lights.push_back(li);
    }

    // Animation clips: only takes that move something (empty extra takes are skipped)
    int emptyTakes = 0;
    for (size_t i = 0; i < m_fbx->anim_stacks.count; i++) {
        const ufbx_anim_stack* st = m_fbx->anim_stacks.data[i];
        double kb, ke;
        if (!stackMoves(st, kb, ke)) { emptyTakes++; continue; }
        AnimClip c;
        c.name = toStd(st->name);
        if (c.name.empty()) c.name = "Take " + std::to_string(i + 1);
        c.timeBegin = st->time_begin;
        c.timeEnd = st->time_end;
        if (c.timeEnd - c.timeBegin < 1e-4 && ke > kb) { c.timeBegin = kb; c.timeEnd = ke; }
        c.stack = (int)i;
        clips.push_back(c);
    }
    if (clips.empty() && emptyTakes > 0)
        warnings.push_back("This file has animation takes, but no keys on its joints. If it was animated with a rig in Maya,\n"
                           "turn on Export > Animation > Bake Animation (it bakes the controls onto the joints).");
    selectClip(clips.empty() ? -1 : 0);
    return true;
}

// Animation
void Scene::selectClip(int clipIndex) {
    m_cache.clear();
    m_cacheFrames = 0;
    currentClip = -1;
    if (clipIndex < 0 || clipIndex >= (int)clips.size() || (!m_fbx && clips[clipIndex].external < 0)) {
        m_cacheT0 = m_cacheT1 = 0;
        return;
    }
    if (clips[clipIndex].external >= 0) { selectExternal(clipIndex); return; }
    fps = fpsOverride > 0 ? fpsOverride : m_fileFps;
    // sampled at the scene rate (re-timed: at the rate that lands on the original frames)
    const double rate = fps / std::max(1e-6, timeScale);
    m_cacheFps = rate;
    const ufbx_anim_stack* st = m_fbx->anim_stacks.data[clips[clipIndex].stack >= 0 ? clips[clipIndex].stack : clipIndex];
    double t0 = clips[clipIndex].timeBegin, t1 = clips[clipIndex].timeEnd;
    if (t1 <= t0) t1 = t0;
    int frames = (int)std::floor((t1 - t0) * rate + 0.5) + 1;
    const int nodes = mainNodeCount();
    // Keep the cache under ~256 MB.
    const int maxFrames = std::max(2, (int)(4000000 / std::max(1, nodes)));
    if (frames > maxFrames) {
        frames = maxFrames;
        warnings.push_back("Animation is very long; only the first " + std::to_string(maxFrames) + " frames are loaded.");
        t1 = t0 + (frames - 1) / rate;
    }

    m_cache.resize((size_t)frames * nodes);
    for (int f = 0; f < frames; f++) {
        double t = std::min(t1, t0 + f / rate);
        ufbx_error err;
        ufbx_scene* ev = ufbx_evaluate_scene(m_fbx, st->anim, t, nullptr, &err);
        Mat4* dst = &m_cache[(size_t)f * nodes];
        const int fbxN = std::min(nodes, fbxNodeCount());
        if (ev) {
            for (int n = 0; n < fbxN; n++) dst[n] = toMat4(ev->nodes.data[n]->node_to_world);
            ufbx_free_scene(ev);
        } else {
            for (int n = 0; n < fbxN; n++) dst[n] = m_restWorld[n];
        }
        // joints added in Stager (Rig Builder) aren't in the file: they follow their parents
        for (int n = fbxN; n < nodes; n++) { const int p = nodeParents[n]; dst[n] = p >= 0 && p < n ? dst[p] * m_restLocal[n] : m_restWorld[n]; }
    }
    m_cacheFrames = frames;
    m_cacheT0 = t0;
    m_cacheT1 = t1;
    currentClip = clipIndex;
}

int Scene::fbxNodeCount() const { return m_fbx ? (int)m_fbx->nodes.count : 0; }

int Scene::nodeOwner(int node) const {
    if (node < 0 || node >= nodeCount()) return -1;
    for (int k = 0; k < (int)extras.size(); k++)
        if (node >= extras[k].nodeOffset && node < extras[k].nodeOffset + extras[k].nodeCount) return k + 1;
    return node < mainNodeCount() ? 0 : -1;
}

int Scene::addJointNode(const std::string& name, int parentNode, const Mat4& world, int owner) {
    lastInsertedNode = lastInsertedJoint = -1;
    // scenes built in code (demo, new stage) may lack local rest matrices: keep both lists in step
    while (m_restLocal.size() < m_restWorld.size()) {
        const size_t n = m_restLocal.size();
        const int p = n < nodeParents.size() ? nodeParents[n] : -1;
        m_restLocal.push_back(p >= 0 ? inverse(m_restWorld[p]) * m_restWorld[n] : m_restWorld[n]);
    }
    ExtraChar* ex = nullptr;
    if (owner > 0) {
        if (owner - 1 >= (int)extras.size() || !extras[owner - 1].scene) return -1;
        ex = &extras[owner - 1];
    }
    // the new node goes at the end of its character's nodes, its joint at the end of its joints
    const int at = ex ? ex->nodeOffset + ex->nodeCount : mainNodeCount();
    const int jat = ex ? ex->jointOffset + ex->jointCount : (m_mainJoints >= 0 ? m_mainJoints : (int)joints.size());
    if (parentNode >= at || (ex && parentNode < ex->nodeOffset)) parentNode = -1;
    const Mat4 local = parentNode >= 0 ? inverse(m_restWorld[parentNode]) * world : world;
    // an added character's own scene plays its clips: it gets the joint too (same place in its list)
    if (ex && ex->scene->addJointNode(name, parentNode >= 0 ? parentNode - ex->nodeOffset : -1, world, 0) < 0) return -1;
    // the main pose cache holds the main nodes: one more column, following its parent
    const int oldMain = mainNodeCount();
    if (!ex && m_cacheFrames > 0 && m_cache.size() == (size_t)m_cacheFrames * oldMain) {
        std::vector<Mat4> c((size_t)m_cacheFrames * (oldMain + 1));
        for (int f = 0; f < m_cacheFrames; f++) {
            std::copy(m_cache.begin() + (size_t)f * oldMain, m_cache.begin() + (size_t)(f + 1) * oldMain, c.begin() + (size_t)f * (oldMain + 1));
            c[(size_t)f * (oldMain + 1) + oldMain] = parentNode >= 0 ? c[(size_t)f * (oldMain + 1) + parentNode] * local : world;
        }
        m_cache.swap(c);
    }
    // everything at or after the new node / joint moves up one
    auto shN = [&](int& n) { if (n >= at) n++; };
    for (int& p : nodeParents) shN(p);
    nodeNames.insert(nodeNames.begin() + at, name);
    nodeParents.insert(nodeParents.begin() + at, parentNode);
    m_restWorld.insert(m_restWorld.begin() + at, world);
    m_restLocal.insert(m_restLocal.begin() + at, local);
    for (Joint& j : joints) { shN(j.node); if (j.parent >= jat) j.parent++; }
    Joint j;
    j.name = name; j.node = at; j.side = sideFromName(name); j.owner = owner;
    j.parent = -1;
    for (int k = 0; k < (int)joints.size(); k++) if (joints[k].node == parentNode && parentNode >= 0) { j.parent = k; break; }
    j.depth = j.parent >= 0 ? joints[j.parent].depth + 1 : 0;
    joints.insert(joints.begin() + jat, j);
    for (Mesh& m : meshes) {
        for (int& b : m.boneNodes) shN(b);
        for (int& n : m.instanceNodes) if (n >= 0) shN(n);
        for (Mesh::AttachKey& k : m.attachKeys) if (k.node >= 0) shN(k.node);
    }
    for (CameraInfo& c : cameras) if (c.node >= 0) shN(c.node);
    for (LightInfo& l : lights) if (l.node >= 0) shN(l.node);
    for (ExternalClip& e : m_external) for (int& n : e.nodes) shN(n);
    for (int& n : m_boundsNodes) shN(n);
    if (m_rootNode >= 0) shN(m_rootNode);
    for (ExtraChar& e : extras) {
        if (&e == ex) { e.nodeCount++; e.jointCount++; continue; }
        if (e.nodeOffset >= at) e.nodeOffset++;
        if (e.jointOffset >= jat) e.jointOffset++;
    }
    if (!ex) { if (m_mainNodes >= 0) m_mainNodes++; if (m_mainJoints >= 0) m_mainJoints++; }
    m_seqCache.clear(); m_seqCacheKey = 0; m_seqKey = 0;
    totalBones++;
    lastInsertedNode = at; lastInsertedJoint = jat;
    return jat;
}

double Scene::nativeFps() const {
    if (currentClip >= 0 && currentClip < (int)clips.size() && clips[currentClip].external >= 0 && clips[currentClip].fps > 0) return clips[currentClip].fps;
    return m_fileFps > 0 ? m_fileFps : 30.0;
}
double Scene::timeBegin() const { return (sequenceOn && !sequence.empty()) ? 0.0 : m_cacheT0; }
double Scene::timeEnd() const {
    double e;
    if (sequenceOn && !sequence.empty()) e = std::max(1e-3, std::max(sequenceLength(), sequenceRange));
    else if (m_cacheFrames > 0 || extras.empty()) e = m_cacheT0 + (m_cacheT1 - m_cacheT0) / std::max(1e-6, timeScale);
    else {
        e = m_cacheT1;
        for (const ExtraChar& x : extras) if (x.scene && !x.removed) e = std::max(e, m_cacheT0 + x.scene->timeEnd() - x.scene->timeBegin());
    }
    return std::max(e, keyRange);
}
int Scene::frameCount() const { return std::max(1, m_cacheFrames); }

// Sequencer
// Blend two world matrices without squashing: lerp, then rebuild the rotation's axes
static Mat4 blendXform(const Mat4& a, const Mat4& b, float t) {
    Mat4 m = lerp(a, b, t);
    Vec3 x(m.m[0][0], m.m[1][0], m.m[2][0]), y(m.m[0][1], m.m[1][1], m.m[2][1]), z0(m.m[0][2], m.m[1][2], m.m[2][2]);
    float sx = length(x), sy = length(y), sz = length(z0);
    x = normalize(x); Vec3 z = normalize(cross(x, y)); y = cross(z, x);
    for (int r = 0; r < 3; r++) { m.m[r][0] = (&x.x)[r] * sx; m.m[r][1] = (&y.x)[r] * sy; m.m[r][2] = (&z.x)[r] * sz; }
    return m;
}
double Scene::clipLength(int c) const {
    if (c < 0 || c >= (int)clips.size()) return 0;
    auto it = m_seqCache.find(c);
    if (it != m_seqCache.end()) return std::max(0.0, it->second.t1 - it->second.t0);
    return std::max(0.0, clips[c].timeEnd - clips[c].timeBegin);
}
double Scene::seqItemLength(int i) const {
    const SeqItem& it = sequence[i];
    double full = clipLength(it.clip);
    double out = it.trimOut > 0 ? std::min(it.trimOut, full) : full;
    double in = std::clamp(it.trimIn, 0.0, out);
    return (out - in) / std::max(0.05f, it.speed) * std::max(1, it.loops);
}
double Scene::seqItemStart(int i) const { return std::max(0.0, sequence[i].start); }
double Scene::sequenceLength() const {
    double e = 0;
    for (int i = 0; i < (int)sequence.size(); i++) e = std::max(e, seqItemStart(i) + seqItemLength(i));
    return e;
}
void Scene::sortSequence() {
    std::stable_sort(sequence.begin(), sequence.end(), [](const SeqItem& a, const SeqItem& b) { return a.start < b.start; });
}
void Scene::evalCache(const PoseCache& c, double t, Mat4* out, int nodes) const {
    if (c.frames <= 0) { for (int n = 0; n < nodes; n++) out[n] = m_restWorld[n]; return; }
    double f = std::clamp((t - c.t0) * c.fps, 0.0, (double)(c.frames - 1));
    int f0 = (int)std::floor(f), f1 = std::min(f0 + 1, c.frames - 1);
    float w = (float)(f - f0);
    const Mat4* a = &c.m[(size_t)f0 * nodes];
    const Mat4* b = &c.m[(size_t)f1 * nodes];
    for (int n = 0; n < nodes; n++) out[n] = (w < 1e-4f || f0 == f1) ? a[n] : lerp(a[n], b[n], w);
}
// One item's pose at track time t: its clip (trimmed, sped up, looped), carried along so loops
// and the clips before it don't snap back to where the clip was authored
void Scene::seqItemPose(int i, double t, Mat4* out, int nodes) const {
    const SeqItem& it = sequence[i];
    auto c = m_seqCache.find(it.clip);
    if (c == m_seqCache.end()) { for (int n = 0; n < nodes; n++) out[n] = m_restWorld[n]; return; }
    double full = clipLength(it.clip), in = it.trimIn, outT = it.trimOut > 0 ? std::min(it.trimOut, full) : full;
    double span = std::max(1e-4, outT - in);
    double local = std::max(0.0, t - seqItemStart(i)) * it.speed;
    const int loops = std::max(1, it.loops);
    int pass = std::min(loops - 1, (int)std::floor(local / span));
    double lt = local >= span * loops ? outT : in + (local - pass * span);
    evalCache(c->second, c->second.t0 + lt, out, nodes);
    Vec3 o = (i < (int)m_seqOffset.size() ? m_seqOffset[i] : Vec3(0, 0, 0));
    if (it.matchRoot && i < (int)m_seqLoopDelta.size()) o = o + m_seqLoopDelta[i] * (float)pass;
    if (o.x != 0 || o.z != 0) for (int n = 0; n < nodes; n++) { out[n].m[0][3] += o.x; out[n].m[2][3] += o.z; }
}
void Scene::updateSequence() {
    for (ExtraChar& e : extras) if (e.scene) e.scene->updateSequence();
    if (sequence.empty()) return;
    // items without a place yet (older scenes, or just added): one after another, overlapping by their blend
    for (size_t i = 0; i < sequence.size(); i++)
        if (sequence[i].start < 0) {
            double t = 0;
            if (i > 0) t = std::max(0.0, seqItemStart((int)i - 1) + seqItemLength((int)i - 1) - std::min(sequence[i].blend, seqItemLength((int)i) * 0.5));
            sequence[i].start = t;
        }
    if (!sequenceOn) return;
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    for (const SeqItem& it : sequence) { mix(&it.clip, sizeof it.clip); mix(&it.start, sizeof it.start); mix(&it.trimIn, sizeof(double) * 3); mix(&it.speed, sizeof it.speed); mix(&it.loops, sizeof it.loops); mix(&it.matchRoot, 1); }
    {
        uint64_t c = 1469598103934665603ull;
        auto mx = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { c ^= b[i]; c *= 1099511628211ull; } };
        mx(&fpsOverride, sizeof fpsOverride); mx(&timeScale, sizeof timeScale);
        size_t nc = clips.size(); mx(&nc, sizeof nc);
        if (c != m_seqCacheKey) { m_seqCache.clear(); m_seqCacheKey = c; }
        mix(&c, sizeof c);
    }
    if (h == m_seqKey && m_seqOffset.size() == sequence.size()) return;
    m_seqKey = h;
    const int nodes = mainNodeCount();
    // bake every clip the track uses (the same cache the timeline uses for one clip)
    const int saved = currentClip;
    for (const SeqItem& it : sequence) {
        if (it.clip < 0 || it.clip >= (int)clips.size() || m_seqCache.count(it.clip)) continue;
        selectClip(it.clip);
        PoseCache pc;
        pc.m = std::move(m_cache); pc.frames = m_cacheFrames; pc.t0 = m_cacheT0; pc.t1 = m_cacheT1; pc.fps = m_cacheFps;
        m_seqCache[it.clip] = std::move(pc);
    }
    selectClip(saved);
    // the root that carries over from clip to clip: the hips (else the first joint)
    m_rootNode = -1;
    for (const Joint& j : joints) {
        if (j.owner != 0) continue;
        std::string n = j.name;
        for (char& c : n) c = (char)std::tolower((unsigned char)c);
        if (n.find("hips") != std::string::npos || n.find("pelvis") != std::string::npos) { m_rootNode = j.node; break; }
    }
    if (m_rootNode < 0) for (const Joint& j : joints) if (j.owner == 0) { m_rootNode = j.node; break; }
    // how far one pass of each clip travels (for loops), then the carry-over between clips
    m_seqOffset.assign(sequence.size(), Vec3(0, 0, 0));
    m_seqLoopDelta.assign(sequence.size(), Vec3(0, 0, 0));
    std::vector<Mat4> a(nodes), b(nodes);
    if (m_rootNode >= 0 && m_rootNode < nodes)
        for (size_t i = 0; i < sequence.size(); i++) {
            const SeqItem& it = sequence[i];
            auto c = m_seqCache.find(it.clip);
            if (c == m_seqCache.end()) continue;
            double full = clipLength(it.clip), outT = it.trimOut > 0 ? std::min(it.trimOut, full) : full;
            evalCache(c->second, c->second.t0 + it.trimIn, a.data(), nodes);
            evalCache(c->second, c->second.t0 + outT, b.data(), nodes);
            Vec3 d = b[m_rootNode].translation() - a[m_rootNode].translation();
            m_seqLoopDelta[i] = Vec3(d.x, 0, d.z);
        }
    std::vector<int> order(sequence.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return sequence[x].start < sequence[y].start; });
    for (size_t oi = 1; oi < order.size(); oi++) {
        const int i = order[oi], pi = order[oi - 1];
        if (!sequence[i].matchRoot || m_rootNode < 0 || m_rootNode >= nodes) continue;
        const double start = seqItemStart(i);
        seqItemPose(pi, start, a.data(), nodes);
        m_seqOffset[i] = Vec3(0, 0, 0);
        seqItemPose(i, start, b.data(), nodes);
        Vec3 pa = a[m_rootNode].translation(), pb = b[m_rootNode].translation();
        m_seqOffset[i] = Vec3(pa.x - pb.x, 0, pa.z - pb.z);
    }
}

void Scene::evaluate(double timeSeconds, std::vector<Mat4>& nodeWorld) const {
    const int nodes = mainNodeCount();
    nodeWorld.resize(nodeCount());
    if (sequenceOn && !sequence.empty() && !m_seqCache.empty() && m_seqOffset.size() == sequence.size()) {
        // Sequencer: the item playing here, crossfaded with the next one over its blend
        thread_local std::vector<Mat4> A, B;
        A.resize(nodes); B.resize(nodes);
        auto itemPose = [&](int i, double t, Mat4* out) { seqItemPose(i, t, out, nodes); };
        // what's playing here: up to the two latest-starting clips that cover this time; in a gap,
        // the last clip that ended holds its final pose; before everything, the first clip's start
        int top = -1, second = -1, lastEnded = -1, first = -1;
        for (int i = 0; i < (int)sequence.size(); i++) {
            double st = seqItemStart(i), en = st + seqItemLength(i);
            if (first < 0 || st < seqItemStart(first)) first = i;
            if (timeSeconds >= st && timeSeconds < en) {
                if (top < 0 || st >= seqItemStart(top)) { second = top; top = i; }
                else if (second < 0 || st >= seqItemStart(second)) second = i;
            } else if (en <= timeSeconds && (lastEnded < 0 || en >= seqItemStart(lastEnded) + seqItemLength(lastEnded))) lastEnded = i;
        }
        if (top < 0) top = lastEnded >= 0 ? lastEnded : first;
        itemPose(top, timeSeconds, A.data());
        if (second >= 0) {
            double st = seqItemStart(top);
            double ovEnd = std::min(seqItemStart(second) + seqItemLength(second), st + seqItemLength(top));
            double bl = std::max(1e-4, ovEnd - st);
            float w = (float)std::clamp((timeSeconds - st) / bl, 0.0, 1.0);
            w = w * w * (3.0f - 2.0f * w);
            itemPose(second, timeSeconds, B.data());
            for (int n = 0; n < nodes; n++) A[n] = blendXform(B[n], A[n], w);
        }
        for (int n = 0; n < nodes; n++) nodeWorld[n] = A[n];
        if (!extras.empty()) {
            thread_local std::vector<Mat4> sub;
            for (const ExtraChar& e : extras) {
                if (!e.scene) continue;
                double tt = e.scene->timeBegin();
                const double len = e.scene->timeEnd() - tt;
                if (len > 1e-6) tt += std::fmod(std::max(0.0, timeSeconds), len + 1.0 / std::max(1.0, e.scene->fps));
                e.scene->evaluate(tt, sub);
                for (int i = 0; i < e.nodeCount && i < (int)sub.size(); i++) nodeWorld[e.nodeOffset + i] = e.xform * sub[i];
            }
        }
        return;
    }
    // Added characters: each plays its own clip, looping, on the same clock
    if (!extras.empty()) {
        thread_local std::vector<Mat4> sub;
        for (const ExtraChar& e : extras) {
            if (!e.scene) continue;
            double tt = e.scene->timeBegin();
            const double len = e.scene->timeEnd() - tt;
            if (len > 1e-6) tt += std::fmod(std::max(0.0, timeSeconds - timeBegin()), len + 1.0 / std::max(1.0, e.scene->fps));
            e.scene->evaluate(tt, sub);
            for (int i = 0; i < e.nodeCount && i < (int)sub.size(); i++) nodeWorld[e.nodeOffset + i] = e.xform * sub[i];
        }
    }
    if (m_cacheFrames <= 0) {
        for (int n = 0; n < nodes; n++) nodeWorld[n] = m_restWorld[n];
        return;
    }
    double f = (timeSeconds - m_cacheT0) * timeScale * m_cacheFps;
    f = std::clamp(f, 0.0, (double)(m_cacheFrames - 1));
    int f0 = (int)std::floor(f);
    int f1 = std::min(f0 + 1, m_cacheFrames - 1);
    float t = (float)(f - f0);
    const Mat4* a = &m_cache[(size_t)f0 * nodes];
    const Mat4* b = &m_cache[(size_t)f1 * nodes];
    if (t < 1e-4f || f0 == f1) {
        for (int n = 0; n < nodes; n++) nodeWorld[n] = a[n];
    } else {
        // Between baked frames: linear blend (fine for sub-frame playback).
        for (int n = 0; n < nodes; n++) nodeWorld[n] = lerp(a[n], b[n], t);
    }
}

void Scene::computeBounds(const std::vector<Mat4>& nodeWorld, Vec3& outMin, Vec3& outMax) const {
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    bool any = false, anySkinned = false;
    for (const Mesh& m : meshes) {
        if (!m.visible || m.deleted || m.stage) continue;
        if (m.skinned) {
            anySkinned = true;
            // The skin itself, not just the joints (hair and the top of the head reach past the head
            // joint - shadows were cut off there): each bone's box of the vertices it mostly moves.
            if (m.boneBoxMin.size() != m.boneNodes.size()) {
                m.boneBoxMin.assign(m.boneNodes.size(), Vec3(1e30f, 1e30f, 1e30f));
                m.boneBoxMax.assign(m.boneNodes.size(), Vec3(-1e30f, -1e30f, -1e30f));
                for (const Vertex& v : m.vertices) {
                    int best = 0;
                    for (int k = 1; k < 4; k++) if (v.weights[k] > v.weights[best]) best = k;
                    int b = v.bones[best];
                    if (b < 0 || b >= (int)m.boneNodes.size()) continue;
                    Vec3 p(v.pos[0], v.pos[1], v.pos[2]);
                    m.boneBoxMin[b] = vmin(m.boneBoxMin[b], p); m.boneBoxMax[b] = vmax(m.boneBoxMax[b], p);
                }
            }
            for (size_t b = 0; b < m.boneNodes.size(); b++) {
                Vec3 p = m.userXform.transformPoint(nodeWorld[m.boneNodes[b]].translation());
                mn = vmin(mn, p); mx = vmax(mx, p); any = true;
                if (m.boneBoxMin[b].x > m.boneBoxMax[b].x || b >= m.geometryToBone.size()) continue;
                Mat4 g = m.userXform * nodeWorld[m.boneNodes[b]] * m.geometryToBone[b];
                for (int c = 0; c < 8; c++) {
                    Vec3 q((c & 1) ? m.boneBoxMax[b].x : m.boneBoxMin[b].x, (c & 2) ? m.boneBoxMax[b].y : m.boneBoxMin[b].y, (c & 4) ? m.boneBoxMax[b].z : m.boneBoxMin[b].z);
                    q = g.transformPoint(q);
                    mn = vmin(mn, q); mx = vmax(mx, q);
                }
            }
        } else {
            for (size_t i = 0; i < m.instanceNodes.size(); i++) {
                Mat4 g = m.userXform * instanceWorld(nodeWorld, m, i);
                for (int c = 0; c < 8; c++) {
                    Vec3 p((c & 1) ? m.localMax.x : m.localMin.x, (c & 2) ? m.localMax.y : m.localMin.y, (c & 4) ? m.localMax.z : m.localMin.z);
                    p = g.transformPoint(p);
                    mn = vmin(mn, p); mx = vmax(mx, p); any = true;
                }
            }
        }
    }
    for (const Joint& j : joints) {
        Vec3 p = nodeWorld[j.node].translation();
        mn = vmin(mn, p); mx = vmax(mx, p); any = true;
    }
    if (!any) { mn = Vec3(-1, 0, -1); mx = Vec3(1, 2, 1); }
    if (anySkinned || (meshes.empty() && !joints.empty())) {
        // Skin sits outside the bones a little.
        float pad = m_meshRadius * 0.12f;
        mn = mn - Vec3(pad, pad, pad); mx = mx + Vec3(pad, pad, pad);
    }
    outMin = mn; outMax = mx;
}

// Demo scene: three spheres (plastic, gold, rough white).
static void makeSphere(Mesh& mesh, float radius, int segU, int segV) {
    for (int y = 0; y <= segV; y++) {
        float v = (float)y / segV;
        float theta = v * kPi;
        for (int x = 0; x <= segU; x++) {
            float u = (float)x / segU;
            float phi = u * 2.0f * kPi;
            Vertex vert;
            std::memset(&vert, 0, sizeof(vert));
            Vec3 n(std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi));
            vert.pos[0] = n.x * radius; vert.pos[1] = n.y * radius + radius; vert.pos[2] = n.z * radius;
            vert.nrm[0] = n.x; vert.nrm[1] = n.y; vert.nrm[2] = n.z;
            vert.uv[0] = u; vert.uv[1] = v;
            vert.weights[0] = 1.0f;
            mesh.vertices.push_back(vert);
        }
    }
    auto addTri = [&](uint32_t a, uint32_t b, uint32_t c) {
        // Make sure the triangle faces outwards (counter-clockwise from outside).
        const Vertex& A = mesh.vertices[a]; const Vertex& B = mesh.vertices[b]; const Vertex& C = mesh.vertices[c];
        Vec3 pa(A.pos[0], A.pos[1], A.pos[2]), pb(B.pos[0], B.pos[1], B.pos[2]), pc(C.pos[0], C.pos[1], C.pos[2]);
        Vec3 n(A.nrm[0] + B.nrm[0] + C.nrm[0], A.nrm[1] + B.nrm[1] + C.nrm[1], A.nrm[2] + B.nrm[2] + C.nrm[2]);
        Vec3 fn = cross(pb - pa, pc - pa);
        if (length(fn) < 1e-12f) return;
        if (dot(fn, n) < 0) std::swap(b, c);
        mesh.indices.push_back(a); mesh.indices.push_back(b); mesh.indices.push_back(c);
    };
    for (int y = 0; y < segV; y++)
        for (int x = 0; x < segU; x++) {
            uint32_t i0 = y * (segU + 1) + x, i1 = i0 + 1, i2 = i0 + (segU + 1), i3 = i2 + 1;
            addTri(i0, i2, i1);
            addTri(i1, i2, i3);
        }
    mesh.localMin = Vec3(-radius, 0, -radius);
    mesh.localMax = Vec3(radius, radius * 2, radius);
    computeTangents(mesh.vertices, mesh.indices);
}

void Scene::makeDefault(bool single) {
    clear();
    displayName = single ? "Stage" : "Demo spheres";
    struct Demo { const char* name; float color[3]; float rough; float metal; float x; };
    const Demo demos[3] = {
        { "Red plastic", { 0.80f, 0.12f, 0.10f }, 0.35f, 0.0f, -1.3f },
        { "Gold metal",  { 1.00f, 0.78f, 0.34f }, 0.25f, 1.0f,  0.0f },
        { "White clay",  { 0.85f, 0.85f, 0.82f }, 0.85f, 0.0f,  1.3f },
    };
    for (int i = single ? 2 : 0; i < 3; i++) {
        const int slot = (int)materials.size();
        Material m;
        m.name = single ? "Default" : demos[i].name;
        m.baseColor[0] = demos[i].color[0]; m.baseColor[1] = demos[i].color[1]; m.baseColor[2] = demos[i].color[2];
        m.roughness = demos[i].rough; m.metallic = demos[i].metal;
        materials.push_back(m);

        Mat4 world = Mat4::identity();
        world.m[0][3] = single ? 0.0f : demos[i].x;
        nodeNames.push_back(single ? "Ball" : demos[i].name);
        nodeParents.push_back(-1);
        m_restWorld.push_back(world);

        Mesh mesh;
        mesh.name = single ? std::string("Ball") : std::string("Sphere - ") + demos[i].name;
        makeSphere(mesh, 0.5f, 64, 40);
        for (uint32_t v = 0; v < (uint32_t)mesh.vertices.size(); v++) mesh.controlPoint.push_back(v);
        mesh.parts.push_back({ 0, (uint32_t)mesh.indices.size(), slot });
        mesh.instanceNodes.push_back(slot);
        mesh.geometryToNode.push_back(Mat4::identity());
        totalTriangles += (int)mesh.indices.size() / 3;
        generateMissingUVs(mesh);
        meshes.push_back(std::move(mesh));
    }
    groundHeight = 0.0f;
    m_meshRadius = 2.0f;
}

// Cloth demo: a 2 m sheet held at its two back corners, dropping onto a sphere.
// The "cloth" colour set is what you'd paint in Maya: white = simulate, black = pinned.
void Scene::makeClothDemo() {
    clear();
    displayName = "Cloth demo";
    Material red;   red.name = "Ball";  red.baseColor[0] = 0.80f; red.baseColor[1] = 0.15f; red.baseColor[2] = 0.12f; red.roughness = 0.35f;
    Material cloth; cloth.name = "Cloth"; cloth.baseColor[0] = 0.85f; cloth.baseColor[1] = 0.82f; cloth.baseColor[2] = 0.75f;
    cloth.roughness = 0.8f; cloth.doubleSided = true;
    materials.push_back(red);
    materials.push_back(cloth);

    nodeNames = { "Ball", "Cloth" };
    nodeParents = { -1, -1 };
    m_restWorld = { Mat4::identity(), Mat4::identity() };

    Mesh ball;
    ball.name = "Ball";
    makeSphere(ball, 0.45f, 48, 32);
    for (Vertex& v : ball.vertices) v.pos[1] += 0.1f;
    for (uint32_t v = 0; v < (uint32_t)ball.vertices.size(); v++) ball.controlPoint.push_back(v);
    ball.parts.push_back({ 0, (uint32_t)ball.indices.size(), 0 });
    ball.instanceNodes.push_back(0);
    ball.geometryToNode.push_back(Mat4::identity());
    ball.localMin = Vec3(-0.45f, 0.1f, -0.45f); ball.localMax = Vec3(0.45f, 1.0f, 0.45f);
    demoColliders.push_back({ Vec3(0, 0.55f, 0), 0.45f });

    Mesh sheet;
    sheet.name = "Cloth sheet";
    const int N = 40;
    const float size = 2.0f, height = 1.35f;
    sheet.colorSetNames.push_back("cloth");
    for (int z = 0; z <= N; z++)
        for (int x = 0; x <= N; x++) {
            Vertex v;
            std::memset(&v, 0, sizeof(v));
            v.pos[0] = (x / (float)N - 0.5f) * size;
            v.pos[1] = height;
            v.pos[2] = (z / (float)N - 0.5f) * size;
            v.nrm[1] = 1.0f;
            v.uv[0] = x / (float)N; v.uv[1] = z / (float)N;
            v.weights[0] = 1.0f;
            sheet.vertices.push_back(v);
            sheet.controlPoint.push_back((uint32_t)sheet.controlPoint.size());
            bool pinned = (z == 0 && (x <= 1 || x >= N - 1));
            float w = pinned ? 0.0f : 1.0f;
            sheet.colors.insert(sheet.colors.end(), { w, w, w, 1.0f });
        }
    for (int z = 0; z < N; z++)
        for (int x = 0; x < N; x++) {
            uint32_t i0 = z * (N + 1) + x, i1 = i0 + 1, i2 = i0 + (N + 1), i3 = i2 + 1;
            // counter-clockwise seen from above (+Y)
            sheet.indices.insert(sheet.indices.end(), { i0, i2, i1, i1, i2, i3 });
        }
    computeTangents(sheet.vertices, sheet.indices);
    sheet.parts.push_back({ 0, (uint32_t)sheet.indices.size(), 1 });
    sheet.instanceNodes.push_back(1);
    sheet.geometryToNode.push_back(Mat4::identity());
    sheet.localMin = Vec3(-1, height, -1); sheet.localMax = Vec3(1, height, 1);

    totalTriangles = (int)(ball.indices.size() + sheet.indices.size()) / 3;
    meshes.push_back(std::move(ball));
    meshes.push_back(std::move(sheet));
    groundHeight = 0.0f;
    m_meshRadius = 1.5f;
}

// Animation import + humanoid retargeting
// Joint names differ between rigs (Mixamo "mixamorig:LeftUpLeg", Unreal "thigh_l",
// HumanIK "Character1_LeftUpLeg", Advanced Skeleton "Hip_L"...). Each name is reduced to a
// canonical humanoid key ("thigh_l", "index2_r", "spine"...), and joints are matched on that.
static std::string baseJointName(std::string n) {
    size_t colon = n.find_last_of(':');
    if (colon != std::string::npos) n = n.substr(colon + 1);
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n;
}

static std::vector<std::string> nameTokens(const std::string& raw) {
    std::string n = raw;
    size_t colon = n.find_last_of(':');
    if (colon != std::string::npos) n = n.substr(colon + 1);
    std::string spaced;
    for (size_t i = 0; i < n.size(); i++) {
        char c = n[i];
        if (i > 0) {
            char p = n[i - 1];
            bool lowerToUpper = std::islower((unsigned char)p) && std::isupper((unsigned char)c);
            bool letterToDigit = std::isalpha((unsigned char)p) && std::isdigit((unsigned char)c);
            bool digitToLetter = std::isdigit((unsigned char)p) && std::isalpha((unsigned char)c);
            if (lowerToUpper || letterToDigit || digitToLetter) spaced += ' ';
        }
        spaced += std::isalnum((unsigned char)c) ? (char)std::tolower((unsigned char)c) : ' ';
    }
    std::vector<std::string> t;
    std::string cur;
    for (char c : spaced + " ") {
        if (c == ' ') { if (!cur.empty()) t.push_back(cur); cur.clear(); }
        else cur += c;
    }
    // Drop rig prefixes like mixamorig, Character1, DEF-, Bip01, jnt...
    static const std::set<std::string> prefixes = { "mixamorig", "character", "def", "org", "mch", "bip", "bip01",
        "b", "jnt", "bn", "bind", "j", "joint", "skel", "sk", "rig", "bone", "drv", "jj" };
    std::vector<std::string> out;
    bool lastDropped = false;
    for (size_t i = 0; i < t.size(); i++) {
        if (prefixes.count(t[i]) && i + 1 < t.size()) { lastDropped = true; continue; }
        if (lastDropped && std::isdigit((unsigned char)t[i][0]) && out.empty()) { lastDropped = false; continue; }
        lastDropped = false;
        out.push_back(t[i]);
    }
    return out;
}

// Returns a canonical key, "spine"/"neck" for chain joints, or "" if not a main humanoid bone.
static std::string canonicalJoint(const std::string& name, bool shoulderIsUpperArm) {
    std::vector<std::string> t = nameTokens(name);
    std::set<std::string> w;
    std::string side;
    int number = -1;
    for (const std::string& x : t) {
        if (x == "l" || x == "left" || x == "lf" || x == "lft") side = "l";
        else if (x == "r" || x == "right" || x == "rt" || x == "rgt") side = "r";
        else if (x == "m" || x == "c" || x == "mid" || x == "center" || x == "ctr") {}
        else if (std::isdigit((unsigned char)x[0])) { if (number < 0) number = std::atoi(x.c_str()); }
        else if (x == "proximal") { if (number < 0) number = 1; }
        else if (x == "intermediate") { if (number < 0) number = 2; }
        else if (x == "distal") { if (number < 0) number = 3; }
        else w.insert(x);
    }
    // Thumb metacarpal (Unreal-style thumb_meta -> thumb_01 -> thumb_02): it's the thumb's first bone
    if (w.count("thumb") && (w.count("meta") || w.count("metacarpal")) && !side.empty()) return "thumb0_" + side;
    for (const char* bad : { "end", "nub", "tip", "twist", "roll", "helper", "ik", "fk", "pole", "ctrl", "ctl", "corrective",
                             "aux", "top", "metacarpal", "meta", "eye", "jaw", "tongue", "teeth", "weapon", "prop", "attach",
                             "cor", "corr", "correct", "jiggle", "bulge", "fix", "socket", "pec", "delt", "trap", "lat", "breast",
                             "lid", "eyelid", "brow", "lip", "cheek" })
        if (w.count(bad)) return "";
    auto has = [&](const char* x) { return w.count(x) > 0; };
    auto limb = [&](const char* key) { return side.empty() ? std::string() : std::string(key) + "_" + side; };

    const char* fingers[][2] = { { "thumb", "thumb" }, { "index", "index" }, { "middle", "middle" }, { "ring", "ring" },
                                 { "pinky", "pinky" }, { "little", "pinky" } };
    for (auto& f : fingers)
        if (has(f[0])) {
            if (number < 1 || number > 3 || side.empty()) return "";
            return std::string(f[1]) + std::to_string(number) + "_" + side;
        }
    if (has("upleg") || has("thigh") || has("upperleg") || (has("up") && has("leg"))) return limb("thigh");
    if (has("calf") || has("lowerleg") || has("knee") || has("shin") || (has("lower") && has("leg")) || (has("leg") && !has("up"))) return limb("calf");
    if (has("foot") || has("ankle")) return limb("foot");
    if (has("toe") || has("toes") || has("toebase") || has("ball")) return limb("toe");
    if (has("forearm") || has("lowerarm") || has("elbow") || (has("fore") && has("arm")) || (has("lower") && has("arm"))) return limb("forearm");
    if (has("upperarm") || (has("upper") && has("arm")) || has("arm")) return limb("upperarm");
    if (has("shoulder")) return limb(shoulderIsUpperArm ? "upperarm" : "clavicle");
    if (has("clavicle") || has("collar") || has("scapula")) return limb("clavicle");
    if (has("hand") || has("wrist")) return limb("hand");
    if (has("hip") && !side.empty()) return limb("thigh");
    if (has("hips") || has("pelvis") || has("cog")) return "hips";
    if (has("root") && side.empty() && shoulderIsUpperArm) return "hips";
    if (has("spine") || has("chest") || has("torso") || has("upperchest")) return "spine";
    if (has("neck")) return "neck";
    if (has("head")) return "head";
    return "";
}

std::string canonicalJointName(const std::string& name) { return canonicalJoint(name, false); }

static ufbx_matrix toUfbx(const Mat4& m) {
    ufbx_matrix u;
    for (int c = 0; c < 4; c++) { u.cols[c].x = m.m[0][c]; u.cols[c].y = m.m[1][c]; u.cols[c].z = m.m[2][c]; }
    return u;
}
static ufbx_quat rotationOf(const ufbx_matrix& m) { return ufbx_quat_normalize(ufbx_matrix_to_transform(&m).rotation); }
static ufbx_quat qinv(ufbx_quat q) { return { -q.x, -q.y, -q.z, q.w }; }

int Scene::importAnimation(const std::string& filePath, std::string& error, int& jointsMatched, int& jointsTotal) {
    // Only the main character's joints: added characters' joints are set aside meanwhile
    struct StashExtraJoints {
        std::vector<Joint>& j; std::vector<Joint> keep;
        StashExtraJoints(std::vector<Joint>& js, int mainCount) : j(js) {
            if (mainCount >= 0 && mainCount < (int)js.size()) { keep.assign(js.begin() + mainCount, js.end()); js.resize(mainCount); }
        }
        ~StashExtraJoints() { j.insert(j.end(), keep.begin(), keep.end()); }
    } stash(joints, m_mainJoints);
    jointsMatched = 0;
    jointsTotal = 0;
    for (const Joint& j : joints) if (j.owner >= 0) jointsTotal++;
    if (jointsTotal == 0) { error = "The loaded file has no skeleton to put an animation on."; return 0; }
    // joints built in Stager (Rig Builder) aren't in the file: their rest comes from the scene
    const int fbxN = fbxNodeCount();
    auto restXf = [&](int n) -> ufbx_transform {
        if (n < fbxN) return m_fbx->nodes.data[n]->local_transform;
        ufbx_matrix m = toUfbx(m_restLocal[n]);
        return ufbx_matrix_to_transform(&m);
    };

    ufbx_load_opts opts = stageLoadOptions();
    ufbx_error err;
    ufbx_scene* src = ufbx_load_file(filePath.c_str(), &opts, &err);
    if (!src) { char buf[1024]; ufbx_format_error(buf, sizeof(buf), &err); error = buf; return 0; }
    if (src->anim_stacks.count == 0) { ufbx_free_scene(src); error = "That file has no animation."; return 0; }
    {
        bool any = false;
        double kb, ke;
        for (size_t si = 0; si < src->anim_stacks.count; si++) any |= stackMoves(src->anim_stacks.data[si], kb, ke);
        if (!any) {
            ufbx_free_scene(src);
            error = "That file has animation takes, but no keys on its joints - so there's nothing to play.\n\n"
                    "From Maya: select the skeleton (and mesh), File > Export Selection > FBX, and under\n"
                    "Animation turn on \"Bake Animation\" (start / end = your range). That bakes what the rig\n"
                    "controls do onto the joints. Also keep \"Animation\" checked and Deformed Models on.";
            return 0;
        }
    }

    // 1) Match joints: exact name first, then canonical humanoid keys.
    auto usesShoulderAsArm = [](const std::vector<std::string>& names) {
        for (const std::string& n : names) {
            std::vector<std::string> t = nameTokens(n);
            for (const std::string& x : t) if (x == "scapula" || x == "elbow") return true;
        }
        return false;
    };
    std::vector<std::string> srcNames;
    std::vector<int> srcNodeOfName;
    // Only real skeleton joints take part (not HumanIK control rigs, meshes, cameras...).
    bool srcHasBones = false;
    for (size_t i = 0; i < src->nodes.count; i++) if (src->nodes.data[i]->bone) { srcHasBones = true; break; }
    for (size_t i = 0; i < src->nodes.count; i++) {
        const ufbx_node* nd = src->nodes.data[i];
        if (nd->is_root || (srcHasBones && !nd->bone)) continue;
        srcNames.push_back(toStd(nd->name)); srcNodeOfName.push_back((int)i);
    }
    std::vector<std::string> dstNames;
    for (const Joint& j : joints) dstNames.push_back(j.name);
    bool srcAS = usesShoulderAsArm(srcNames), dstAS = usesShoulderAsArm(dstNames);

    std::map<std::string, int> srcExact, srcKey;
    std::vector<std::pair<int, int>> srcSpine, srcNeck;
    for (size_t k = 0; k < srcNames.size(); k++) {
        int node = srcNodeOfName[k];
        srcExact[baseJointName(srcNames[k])] = node;
        std::string key = canonicalJoint(srcNames[k], srcAS);
        int depth = (int)src->nodes.data[node]->node_depth;
        if (key == "spine") srcSpine.push_back({ depth, node });
        else if (key == "neck") srcNeck.push_back({ depth, node });
        else if (!key.empty() && (!srcKey.count(key) || src->nodes.data[srcKey[key]]->node_depth > (uint32_t)depth)) srcKey[key] = node;
    }
    std::sort(srcSpine.begin(), srcSpine.end());
    std::sort(srcNeck.begin(), srcNeck.end());

    std::vector<int> mapSrc(joints.size(), -1);
    std::vector<std::string> mapKey(joints.size());
    std::vector<std::pair<int, int>> dstSpine, dstNeck;
    for (size_t j = 0; j < joints.size(); j++) {
        if (joints[j].owner < 0) continue;   // a skeleton set aside (Rig Builder) takes no part
        std::string key = canonicalJoint(joints[j].name, dstAS);
        mapKey[j] = key;
        if (key == "spine") dstSpine.push_back({ joints[j].depth, (int)j });
        else if (key == "neck") dstNeck.push_back({ joints[j].depth, (int)j });
        auto ex = srcExact.find(baseJointName(joints[j].name));
        if (ex != srcExact.end()) mapSrc[j] = ex->second;
        else if (!key.empty() && key != "spine" && key != "neck" && srcKey.count(key)) mapSrc[j] = srcKey[key];
    }
    std::sort(dstSpine.begin(), dstSpine.end());
    std::sort(dstNeck.begin(), dstNeck.end());
    auto mapChain = [&](const std::vector<std::pair<int, int>>& dst, const std::vector<std::pair<int, int>>& srcc) {
        if (dst.empty() || srcc.empty()) return;
        for (size_t i = 0; i < dst.size(); i++) {
            if (mapSrc[dst[i].second] >= 0) continue;
            size_t si = dst.size() == 1 ? 0 : (size_t)std::lround((double)i * (srcc.size() - 1) / (dst.size() - 1));
            mapSrc[dst[i].second] = srcc[si].second;
        }
    };
    // Chains with different joint counts (Unreal spine_01..05 vs Mixamo Spine, Spine1, Spine2): each
    // source joint drives one of ours, spread evenly; the joints in between hold their bind pose.
    auto mapChainSpread = [&](const std::vector<std::pair<int, int>>& dst, const std::vector<std::pair<int, int>>& srcc) {
        if (dst.empty() || srcc.empty()) return;
        std::vector<int> free;
        for (auto& d : dst) if (mapSrc[d.second] < 0) free.push_back(d.second);
        if (free.empty()) return;
        if (free.size() <= srcc.size()) { for (size_t i = 0; i < free.size(); i++) mapSrc[free[i]] = srcc[i].second; return; }
        for (size_t k = 0; k < srcc.size(); k++) {
            size_t di = srcc.size() == 1 ? 0 : (size_t)std::lround((double)k * (free.size() - 1) / (srcc.size() - 1));
            mapSrc[free[di]] = srcc[k].second;
        }
    };
    mapChainSpread(dstSpine, srcSpine);
    mapChainSpread(dstNeck, srcNeck);
    (void)mapChain;
    // Thumbs: if we have a thumb metacarpal and no 3rd thumb bone, our thumb runs meta, 01, 02 =
    // the source's Thumb1, 2, 3
    for (const char* sd : { "l", "r" }) {
        int j0 = -1, j1 = -1, j2 = -1, j3 = -1;
        for (size_t j = 0; j < joints.size(); j++) {
            const std::string& k = mapKey[j];
            if (k == std::string("thumb0_") + sd) j0 = (int)j;
            else if (k == std::string("thumb1_") + sd) j1 = (int)j;
            else if (k == std::string("thumb2_") + sd) j2 = (int)j;
            else if (k == std::string("thumb3_") + sd) j3 = (int)j;
        }
        if (j0 < 0 || j3 >= 0) continue;
        auto src = [&](int n) { auto it = srcKey.find("thumb" + std::to_string(n) + "_" + sd); return it == srcKey.end() ? -1 : it->second; };
        mapSrc[j0] = src(1);
        if (j1 >= 0) mapSrc[j1] = src(2);
        if (j2 >= 0) mapSrc[j2] = src(3);
    }
    // Every source joint drives at most one of ours. When several claim it (Root and Pelvis both
    // "hips", a helper parented under its bone) keep the right one: for the hips the deepest, else the top one.
    {
        std::map<int, std::vector<int>> users;
        for (size_t j = 0; j < joints.size(); j++) if (mapSrc[j] >= 0) users[mapSrc[j]].push_back((int)j);
        for (auto& kv : users) {
            if (kv.second.size() < 2) continue;
            bool exactWin = false;
            for (int j : kv.second)
                if (baseJointName(joints[j].name) == baseJointName(toStd(src->nodes.data[kv.first]->name))) { exactWin = true; for (int o : kv.second) if (o != j) mapSrc[o] = -1; break; }
            if (exactWin) continue;
            int keep = kv.second[0];
            bool hips = mapKey[keep] == "hips";
            for (int j : kv.second) {
                if (hips ? joints[j].depth > joints[keep].depth : joints[j].depth < joints[keep].depth) keep = j;
            }
            for (int j : kv.second) if (j != keep) mapSrc[j] = -1;
        }
    }
    for (int m : mapSrc) if (m >= 0) jointsMatched++;
    if (jointsMatched == 0) {
        ufbx_free_scene(src);
        error = "No joints could be matched. Stager recognises Mixamo, Unreal, HumanIK, Advanced Skeleton and most\n"
                "left/right naming (e.g. upperarm_l, LeftArm, Arm_L). Check the joint names in both files.";
        return 0;
    }

    // 2) Rest poses. Ours: the bind pose from the skin (exact), else the file's default pose.
    const int nodes = mainNodeCount();
    std::vector<int> jointOfNode(nodes, -1);
    for (size_t j = 0; j < joints.size(); j++) jointOfNode[joints[j].node] = (int)j;
    std::vector<Mat4> bindWorld(m_restWorld);
    std::vector<char> hasBind(nodes, 0);
    for (size_t i = 0; m_fbx && i < m_fbx->skin_clusters.count; i++) {
        const ufbx_skin_cluster* cl = m_fbx->skin_clusters.data[i];
        if (!cl->bone_node) continue;
        bindWorld[cl->bone_node->typed_id] = toMat4(cl->bind_to_world);
        hasBind[cl->bone_node->typed_id] = 1;
    }
    std::vector<int> order(nodes);
    for (int n = 0; n < nodes; n++) order[n] = n;
    std::vector<int> depth(nodes, 0);
    for (int n = 0; n < nodes; n++) for (int p = nodeParents[n]; p >= 0; p = nodeParents[p]) depth[n]++;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[a] < depth[b]; });
    for (size_t i = 0; m_fbx && i < m_fbx->poses.count; i++) {
        const ufbx_pose* ps = m_fbx->poses.data[i];
        if (!ps->is_bind_pose) continue;
        for (size_t b = 0; b < ps->bone_poses.count; b++) {
            const ufbx_bone_pose& bp = ps->bone_poses.data[b];
            if (!bp.bone_node || hasBind[bp.bone_node->typed_id]) continue;
            bindWorld[bp.bone_node->typed_id] = toMat4(bp.bone_to_world);
            hasBind[bp.bone_node->typed_id] = 1;
        }
    }
    for (int n : order) {
        int p = nodeParents[n];
        if (!hasBind[n] && p >= 0) bindWorld[n] = bindWorld[p] * (inverse(m_restWorld[p]) * m_restWorld[n]);
    }

    std::vector<ufbx_quat> restLocalQ(nodes), rootWorldQ(nodes);
    for (int n = 0; n < nodes; n++) {
        // Unmatched joints (twist / corrective helpers) hold their bind pose relative to their parent
        int p = nodeParents[n];
        if (jointOfNode[n] >= 0 && p >= 0) restLocalQ[n] = rotationOf(toUfbx(inverse(bindWorld[p]) * bindWorld[n]));
        else restLocalQ[n] = ufbx_quat_normalize(restXf(n).rotation);
        rootWorldQ[n] = rotationOf(toUfbx(m_restWorld[n]));
    }

    // Source rest pose, built the same way: skin bind pose where it exists, else the default pose.
    std::vector<ufbx_matrix> srcBind(src->nodes.count);
    std::vector<char> srcHasBind(src->nodes.count, 0);
    for (size_t i = 0; i < src->nodes.count; i++) srcBind[i] = src->nodes.data[i]->node_to_world;
    for (size_t i = 0; i < src->skin_clusters.count; i++) {
        const ufbx_skin_cluster* cl = src->skin_clusters.data[i];
        if (!cl->bone_node) continue;
        srcBind[cl->bone_node->typed_id] = cl->bind_to_world;
        srcHasBind[cl->bone_node->typed_id] = 1;
    }
    for (size_t i = 0; i < src->poses.count; i++) {
        const ufbx_pose* ps = src->poses.data[i];
        if (!ps->is_bind_pose) continue;
        for (size_t b = 0; b < ps->bone_poses.count; b++) {
            const ufbx_bone_pose& bp = ps->bone_poses.data[b];
            if (!bp.bone_node || srcHasBind[bp.bone_node->typed_id]) continue;
            srcBind[bp.bone_node->typed_id] = bp.bone_to_world;
            srcHasBind[bp.bone_node->typed_id] = 1;
        }
    }
    {
        std::vector<size_t> so(src->nodes.count);
        for (size_t i = 0; i < so.size(); i++) so[i] = i;
        std::stable_sort(so.begin(), so.end(), [&](size_t a, size_t b) { return src->nodes.data[a]->node_depth < src->nodes.data[b]->node_depth; });
        for (size_t i : so) {
            const ufbx_node* nd = src->nodes.data[i];
            if (srcHasBind[i] || !nd->parent) continue;
            ufbx_matrix invP = ufbx_matrix_invert(&nd->parent->node_to_world);
            ufbx_matrix rel = ufbx_matrix_mul(&invP, &nd->node_to_world);
            srcBind[i] = ufbx_matrix_mul(&srcBind[nd->parent->typed_id], &rel);
        }
    }
    std::vector<ufbx_quat> srcRestQ(src->nodes.count);
    for (size_t i = 0; i < src->nodes.count; i++) srcRestQ[i] = rotationOf(srcBind[i]);
    // Joints with the same bone offset in both rigs take the animation's own translation and
    // scale too (squash & stretch, Maya pivots); others keep this rig's proportions.
    // Files store units differently (a 0.01 scale on every joint, or only on the root), so local
    // translations are compared and copied in world units: times the parent's world scale.
    auto colScale = [](const ufbx_matrix& m) { return (float)std::sqrt(m.cols[0].x * m.cols[0].x + m.cols[0].y * m.cols[0].y + m.cols[0].z * m.cols[0].z); };
    auto srcParentScale = [&](int sn) { const ufbx_node* pn = src->nodes.data[sn]->parent; return pn ? colScale(pn->node_to_world) : 1.0f; };
    auto dstParentScale = [&](int n) { int p = nodeParents[n]; return p >= 0 ? std::max(1e-8f, length(Vec3(m_restWorld[p].m[0][0], m_restWorld[p].m[1][0], m_restWorld[p].m[2][0]))) : 1.0f; };
    // src local translation -> our local translation
    auto convT = [&](ufbx_vec3 t, int sn, int n) {
        double k = srcParentScale(sn) / dstParentScale(n);
        return ufbx_vec3{ t.x * k, t.y * k, t.z * k };
    };
    std::vector<char> sameBone(joints.size(), 0);
    for (size_t j = 0; j < joints.size(); j++) {
        if (mapSrc[j] < 0) continue;
        ufbx_vec3 a = convT(src->nodes.data[mapSrc[j]]->local_transform.translation, mapSrc[j], joints[j].node);
        ufbx_vec3 b = restXf(joints[j].node).translation;
        Vec3 va((float)a.x, (float)a.y, (float)a.z), vb((float)b.x, (float)b.y, (float)b.z);
        sameBone[j] = length(va - vb) <= 0.02f * std::max(length(vb), 1e-4f) + 1e-5f;
    }
    // Same rig (same joint name and bone length), but the animation file has no rest pose of its
    // own (no skin, no BindPose): its default pose is usually just a frame of the motion, so use our
    // bind pose as its rest. Then every matched joint reproduces the file exactly.
    for (size_t j = 0; j < joints.size(); j++) {
        int sn = mapSrc[j];
        if (sn < 0 || srcHasBind[sn] || !sameBone[j]) continue;
        if (baseJointName(toStd(src->nodes.data[sn]->name)) != baseJointName(joints[j].name)) continue;
        srcRestQ[sn] = rotationOf(toUfbx(bindWorld[joints[j].node]));
    }
    // Different rest poses (A-pose vs T-pose, or a rest that is really a frame of the motion):
    // first swing each of our bones to point the way the source's bone points at rest, so the
    // animation's poses come through as they look in the file, not offset by the rest difference.
    std::vector<ufbx_quat> align(joints.size(), ufbx_quat{ 0, 0, 0, 1 });
    {
        auto isAncestor = [&](int anc, int n) {
            for (const ufbx_node* x = src->nodes.data[n]->parent; x; x = x->parent) if ((int)x->typed_id == anc) return true;
            return false;
        };
        for (size_t j = 0; j < joints.size(); j++) {
            int sn = mapSrc[j];
            if (sn < 0 || mapKey[j] == "hips") continue;
            // Only limbs: their rest really differs by pose (A-pose vs T-pose arms, legs apart).
            // Feet, toes, clavicles, spine, neck and head differ by where each rig put its joints,
            // not by pose - copying those directions tipped the toes down and hunched the shoulders.
            {
                static const char* limbs[] = { "upperarm", "forearm", "lowerarm", "hand", "thigh", "calf",
                                               "thumb", "index", "middle", "ring", "pinky" };
                bool limb = false;
                for (const char* l : limbs) if (mapKey[j].rfind(l, 0) == 0) { limb = true; break; }
                if (!limb) continue;
            }
            int child = -1;
            for (size_t c = 0; c < joints.size(); c++)
                if (joints[c].parent == (int)j && mapSrc[c] >= 0 && mapSrc[c] != sn && isAncestor(sn, mapSrc[c])) { child = (int)c; break; }
            if (child < 0) continue;
            Vec3 d = bindWorld[joints[child].node].translation() - bindWorld[joints[j].node].translation();
            ufbx_vec3 a = srcBind[mapSrc[child]].cols[3], b = srcBind[sn].cols[3];
            Vec3 sd((float)(a.x - b.x), (float)(a.y - b.y), (float)(a.z - b.z));
            if (srcHasBind[sn] == 0 && sameBone[j] && baseJointName(toStd(src->nodes.data[sn]->name)) == baseJointName(joints[j].name)) continue;
            if (length(d) < 1e-5f || length(sd) < 1e-5f) continue;
            d = normalize(d); sd = normalize(sd);
            float c = std::clamp(dot(d, sd), -1.0f, 1.0f);
            if (c > 0.99985f) continue;
            Vec3 ax = cross(d, sd);
            ufbx_quat q;
            if (length(ax) < 1e-6f) {
                Vec3 p = std::fabs(d.x) < 0.9f ? normalize(cross(d, Vec3(1, 0, 0))) : normalize(cross(d, Vec3(0, 1, 0)));
                q = { p.x, p.y, p.z, 0 };
            } else q = ufbx_quat_normalize(ufbx_quat{ ax.x, ax.y, ax.z, 1.0 + c });
            align[j] = q;
        }
    }

    // Hips: move the body, scaled by the ratio of hip heights.
    int hipsJoint = -1;
    for (size_t j = 0; j < joints.size(); j++)
        if (mapSrc[j] >= 0 && mapKey[j] == "hips") { hipsJoint = (int)j; break; }
    if (hipsJoint < 0) {
        int best = 1 << 30;
        for (size_t j = 0; j < joints.size(); j++) if (mapSrc[j] >= 0 && joints[j].depth < best) { best = joints[j].depth; hipsJoint = (int)j; }
    }
    Vec3 dstHipsBind = bindWorld[joints[hipsJoint].node].translation();
    ufbx_vec3 sh = srcBind[mapSrc[hipsJoint]].cols[3];
    Vec3 srcHipsRest((float)sh.x, (float)sh.y, (float)sh.z);
    float hipScale = std::fabs(srcHipsRest.y) > 1e-4f ? std::fabs(dstHipsBind.y - groundHeight) / std::fabs(srcHipsRest.y) : 1.0f;
    if (!(hipScale > 0.01f && hipScale < 100.0f)) hipScale = 1.0f;

    // 3) Bake every take: world rotation relative to each skeleton's rest pose.
    std::vector<int> drivenNodes;
    for (size_t j = 0; j < joints.size(); j++) if (mapSrc[j] >= 0) drivenNodes.push_back(joints[j].node);
    // Groups above/around the skeleton with the same name in both files (e.g. an animated "Root"
    // or control group) copy their local animation directly.
    std::vector<int> copyFrom(nodes, -1);
    {
        std::map<std::string, int> srcAllByName;
        for (size_t i = 0; i < src->nodes.count; i++)
            if (!src->nodes.data[i]->is_root && !src->nodes.data[i]->mesh) srcAllByName[toStd(src->nodes.data[i]->name)] = (int)i;
        for (int n = 0; n < std::min(nodes, fbxN); n++) {
            const ufbx_node* nd = m_fbx->nodes.data[n];
            if (nd->is_root || nd->mesh || jointOfNode[n] >= 0) continue;
            auto it = srcAllByName.find(toStd(nd->name));
            if (it == srcAllByName.end()) continue;
            copyFrom[n] = it->second;
            drivenNodes.push_back(n);
        }
    }
    // Helper joints the animation doesn't have (twist, correctives): held in their bind pose
    std::vector<ufbx_transform> heldLocal(nodes);
    std::vector<char> held(nodes, 0);
    for (size_t j = 0; j < joints.size(); j++) {
        int n = joints[j].node, p = nodeParents[n];
        if (mapSrc[j] >= 0 || copyFrom[n] >= 0 || p < 0 || !hasBind[n]) continue;
        ufbx_matrix rel = toUfbx(inverse(bindWorld[p]) * bindWorld[n]);
        heldLocal[n] = ufbx_matrix_to_transform(&rel);
        held[n] = 1;
        drivenNodes.push_back(n);
    }
    std::vector<int> slot(nodes, -1);
    for (size_t k = 0; k < drivenNodes.size(); k++) slot[drivenNodes[k]] = (int)k;

    double srcFps = src->settings.frames_per_second > 0 ? src->settings.frames_per_second : fps;
    std::string fileName = stemOf(filePath);
    int added = 0;
    std::vector<ufbx_quat> worldQ(nodes);
    int movingTakes = 0;
    for (size_t si = 0; si < src->anim_stacks.count; si++) { double kb, ke; if (stackMoves(src->anim_stacks.data[si], kb, ke)) movingTakes++; }
    for (size_t si = 0; si < src->anim_stacks.count; si++) {
        const ufbx_anim_stack* st = src->anim_stacks.data[si];
        double kb = 0, ke = 0;
        if (!stackMoves(st, kb, ke)) continue;
        double t0 = st->time_begin, t1 = std::max(st->time_begin, st->time_end);
        if (t1 - t0 < 1e-4 && ke > kb) { t0 = kb; t1 = ke; }
        int frames = std::min(20000, (int)std::floor((t1 - t0) * srcFps + 0.5) + 1);
        ExternalClip ec;
        ec.nodes = drivenNodes;
        ec.frames = frames;
        ec.xforms.resize((size_t)frames * drivenNodes.size() * 10);
        for (int f = 0; f < frames; f++) {
            double t = std::min(t1, t0 + f / srcFps);
            ufbx_scene* ev = ufbx_evaluate_scene(src, st->anim, t, nullptr, nullptr);
            const ufbx_scene* S = ev ? ev : src;
            for (int n : order) {
                int p = nodeParents[n];
                int j = jointOfNode[n];
                ufbx_quat parentQ = p >= 0 ? worldQ[p] : ufbx_quat{ 0, 0, 0, 1 };
                if (copyFrom[n] >= 0) {
                    const ufbx_transform& x = S->nodes.data[copyFrom[n]]->local_transform;
                    worldQ[n] = p >= 0 ? ufbx_quat_normalize(ufbx_quat_mul(parentQ, x.rotation)) : rotationOf(S->nodes.data[copyFrom[n]]->node_to_world);
                    float* d = &ec.xforms[((size_t)f * drivenNodes.size() + slot[n]) * 10];
                    d[0] = (float)x.translation.x; d[1] = (float)x.translation.y; d[2] = (float)x.translation.z;
                    d[3] = (float)x.rotation.x; d[4] = (float)x.rotation.y; d[5] = (float)x.rotation.z; d[6] = (float)x.rotation.w;
                    d[7] = (float)x.scale.x; d[8] = (float)x.scale.y; d[9] = (float)x.scale.z;
                    continue;
                }
                if (j < 0 || mapSrc[j] < 0) {
                    worldQ[n] = p >= 0 ? ufbx_quat_normalize(ufbx_quat_mul(parentQ, restLocalQ[n])) : rootWorldQ[n];
                    if (held[n]) {
                        const ufbx_transform& x = heldLocal[n];
                        float* d = &ec.xforms[((size_t)f * drivenNodes.size() + slot[n]) * 10];
                        d[0] = (float)x.translation.x; d[1] = (float)x.translation.y; d[2] = (float)x.translation.z;
                        d[3] = (float)x.rotation.x; d[4] = (float)x.rotation.y; d[5] = (float)x.rotation.z; d[6] = (float)x.rotation.w;
                        d[7] = (float)x.scale.x; d[8] = (float)x.scale.y; d[9] = (float)x.scale.z;
                    }
                    continue;
                }
                int sn = mapSrc[j];
                ufbx_quat srcNow = rotationOf(S->nodes.data[sn]->node_to_world);
                ufbx_quat delta = ufbx_quat_mul(srcNow, qinv(srcRestQ[sn]));
                ufbx_quat restMatched = ufbx_quat_mul(align[j], rotationOf(toUfbx(bindWorld[n])));
                ufbx_quat want = ufbx_quat_normalize(ufbx_quat_mul(delta, restMatched));
                ufbx_quat local = ufbx_quat_normalize(ufbx_quat_mul(qinv(parentQ), want));
                worldQ[n] = want;

                const ufbx_transform rest = restXf(n);
                ufbx_vec3 tr = rest.translation;
                ufbx_vec3 sc = rest.scale;
                if (sameBone[j] && j != hipsJoint) {
                    tr = convT(S->nodes.data[sn]->local_transform.translation, sn, n);
                    ufbx_vec3 s0 = src->nodes.data[sn]->local_transform.scale, s1 = S->nodes.data[sn]->local_transform.scale;
                    sc = { sc.x * s1.x / (s0.x != 0 ? s0.x : 1), sc.y * s1.y / (s0.y != 0 ? s0.y : 1), sc.z * s1.z / (s0.z != 0 ? s0.z : 1) };
                }
                if (j == hipsJoint && sameBone[j] && std::fabs(hipScale - 1.0f) < 0.02f) {
                    tr = convT(S->nodes.data[sn]->local_transform.translation, sn, n);
                } else if (j == hipsJoint) {
                    ufbx_vec3 sp = S->nodes.data[sn]->node_to_world.cols[3];
                    Vec3 move = Vec3((float)sp.x, (float)sp.y, (float)sp.z) - srcHipsRest;
                    Vec3 wpos = dstHipsBind + move * hipScale;
                    Mat4 parentWorld = p >= 0 ? m_restWorld[p] : Mat4::identity();
                    Vec3 lp = inverse(parentWorld).transformPoint(wpos);
                    tr = { lp.x, lp.y, lp.z };
                }
                float* d = &ec.xforms[((size_t)f * drivenNodes.size() + slot[n]) * 10];
                d[0] = (float)tr.x; d[1] = (float)tr.y; d[2] = (float)tr.z;
                d[3] = (float)local.x; d[4] = (float)local.y; d[5] = (float)local.z; d[6] = (float)local.w;
                d[7] = (float)sc.x; d[8] = (float)sc.y; d[9] = (float)sc.z;
            }
            if (ev) ufbx_free_scene(ev);
        }
        AnimClip c;
        std::string take = toStd(st->name);
        // just the file name when it has one real take (Maya calls every take "Take 001")
        c.name = movingTakes > 1 ? fileName + " / " + (take.empty() ? "Take " + std::to_string(si + 1) : take) : fileName;
        c.timeBegin = t0; c.timeEnd = t1;
        c.external = (int)m_external.size();
        c.fps = srcFps;
        m_external.push_back(std::move(ec));
        clips.push_back(c);
        added++;
    }
    // A plain-text report of how each joint was matched (Help > Save animation import report)
    {
        std::string r = "Stager animation import report\nCharacter: " + path + "\nAnimation: " + filePath + "\n";
        char line[512];
        snprintf(line, sizeof(line), "Source has its own rest pose (skin / BindPose): %s\nHips height ratio: %.3f\n\n",
                 std::any_of(srcHasBind.begin(), srcHasBind.end(), [](char c) { return c != 0; }) ? "yes" : "no (uses its default pose)", hipScale);
        r += line;
        r += "joint | matched source joint | how | same bone length | rest swing (deg)\n";
        for (size_t j = 0; j < joints.size(); j++) {
            int sn = mapSrc[j];
            float sw = 2.0f * std::acos(std::clamp((float)std::fabs(align[j].w), 0.0f, 1.0f)) * 180.0f / 3.14159265f;
            std::string how = sn < 0 ? (copyFrom[joints[j].node] >= 0 ? "copies another joint" : "not in the file: holds its bind pose")
                            : (baseJointName(toStd(src->nodes.data[sn]->name)) == baseJointName(joints[j].name) ? "same name" : "matched as " + mapKey[j]);
            snprintf(line, sizeof(line), "%s | %s | %s | %s | %.1f\n", joints[j].name.c_str(), sn >= 0 ? toStd(src->nodes.data[sn]->name).c_str() : "-",
                     how.c_str(), sn >= 0 ? (sameBone[j] ? "yes" : "no") : "-", sn >= 0 ? sw : 0.0f);
            r += line;
        }
        lastRetargetReport = r;
    }
    // Report the important bones that found no partner.
    lastRetargetMissing.clear();
    for (size_t j = 0; j < joints.size(); j++)
        if (mapSrc[j] < 0 && !mapKey[j].empty() && mapKey[j].find_first_of("0123456789") == std::string::npos)
            lastRetargetMissing.push_back(joints[j].name);
    ufbx_free_scene(src);
    if (added > 0) ops.push_back({ 1, filePath, true });
    return added;
}

// Builds the per-frame world-matrix cache for an imported clip. ufbx evaluates our own scene
// with the joints' local transforms overridden, so Maya details (segment scale compensate,
// pivots, joint orients) stay correct.
void Scene::selectExternal(int clipIndex) {
    const AnimClip& clip = clips[clipIndex];
    const ExternalClip& ec = m_external[clip.external];
    const int nodes = mainNodeCount();
    const double srcFps = clip.fps > 0 ? clip.fps : (fps > 0 ? fps : 30.0);
    fps = fpsOverride > 0 ? fpsOverride : srcFps;
    m_cacheFps = srcFps;

    std::vector<size_t> order(ec.nodes.size());
    for (size_t k = 0; k < order.size(); k++) order[k] = k;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return ec.nodes[a] < ec.nodes[b]; });

    int frames = ec.frames;
    const int maxFrames = std::max(2, (int)(4000000 / std::max(1, nodes)));
    if (frames > maxFrames) frames = maxFrames;
    m_cache.resize((size_t)frames * nodes);
    // nodes from the file are evaluated by ufbx (Maya details stay right); joints added in Stager
    // (Rig Builder) aren't in it: they're built here from their own local transforms
    const int fbxN = std::min(nodes, fbxNodeCount());
    std::vector<ufbx_transform_override> overrides;
    overrides.reserve(ec.nodes.size());
    std::vector<const float*> addedXf(nodes, nullptr);
    for (int f = 0; f < frames; f++) {
        overrides.clear();
        std::fill(addedXf.begin(), addedXf.end(), nullptr);
        for (size_t i = 0; i < order.size(); i++) {
            size_t k = order[i];
            const float* d = &ec.xforms[((size_t)f * ec.nodes.size() + k) * 10];
            const int nd = ec.nodes[k];
            if (nd < 0 || nd >= nodes) continue;
            if (nd >= fbxN) { addedXf[nd] = d; continue; }
            ufbx_transform_override o = {};
            o.node_id = (uint32_t)nd;
            o.transform.translation = { d[0], d[1], d[2] };
            o.transform.rotation = { d[3], d[4], d[5], d[6] };
            o.transform.scale = { d[7], d[8], d[9] };
            overrides.push_back(o);
        }
        ufbx_anim* anim = nullptr;
        ufbx_scene* ev = nullptr;
        if (m_fbx) {
            ufbx_anim_opts ao = {};
            ao.transform_overrides.data = overrides.data();
            ao.transform_overrides.count = overrides.size();
            anim = ufbx_create_anim(m_fbx, &ao, nullptr);
            ev = anim ? ufbx_evaluate_scene(m_fbx, anim, 0.0, nullptr, nullptr) : nullptr;
        }
        Mat4* dst = &m_cache[(size_t)f * nodes];
        for (int n = 0; n < fbxN; n++) dst[n] = ev ? toMat4(ev->nodes.data[n]->node_to_world) : m_restWorld[n];
        for (int n = fbxN; n < nodes; n++) {
            Mat4 local = m_restLocal[n];
            if (const float* d = addedXf[n]) {
                ufbx_transform t;
                t.translation = { d[0], d[1], d[2] };
                t.rotation = { d[3], d[4], d[5], d[6] };
                t.scale = { d[7], d[8], d[9] };
                local = toMat4(ufbx_transform_to_matrix(&t));
            }
            const int p = nodeParents[n];
            dst[n] = p >= 0 && p < n ? dst[p] * local : (addedXf[n] ? local : m_restWorld[n]);
        }
        if (ev) ufbx_free_scene(ev);
        if (anim) ufbx_free_anim(anim);
    }
    m_cacheFrames = frames;
    m_cacheT0 = clip.timeBegin;
    m_cacheT1 = clip.timeBegin + (frames - 1) / srcFps;
    currentClip = clipIndex;
}

// Subdivision (Loop scheme on the triangle mesh)
// Positions follow the Loop rules on the position-welded mesh, so UV seams and hard edges
// don't tear. Every other attribute (UV, weights, tangents) is interpolated per render vertex,
// so skinning keeps working on the smooth mesh.
static void blendWeights(const Vertex& a, const Vertex& b, Vertex& out) {
    uint16_t ids[8]; float w[8]; int n = 0;
    auto add = [&](uint16_t id, float wt) {
        if (wt <= 0) return;
        for (int i = 0; i < n; i++) if (ids[i] == id) { w[i] += wt; return; }
        ids[n] = id; w[n] = wt; n++;
    };
    for (int k = 0; k < 4; k++) { add(a.bones[k], a.weights[k] * 0.5f); add(b.bones[k], b.weights[k] * 0.5f); }
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (w[j] > w[i]) { std::swap(w[i], w[j]); std::swap(ids[i], ids[j]); }
    float sum = 0;
    for (int k = 0; k < 4; k++) { out.bones[k] = k < n ? ids[k] : 0; out.weights[k] = k < n ? w[k] : 0; sum += out.weights[k]; }
    if (sum > 0) for (int k = 0; k < 4; k++) out.weights[k] /= sum;
    else { out.bones[0] = 0; out.weights[0] = 1; }
}

// mode 0: Loop (smooth), 1: PN triangles (curved from the normals, corners stay), 2: flat (just more triangles)
static void loopOnce(std::vector<Vertex>& V, std::vector<uint32_t>& I, std::vector<float>& colors, int colorStride,
                     std::vector<uint32_t>& controlPoint, int mode = 0) {
    const size_t nv = V.size(), nt = I.size() / 3;
    // 1) Weld by position
    std::vector<uint32_t> pid(nv);
    std::vector<Vec3> P;
    {
        std::unordered_map<uint64_t, uint32_t> map;
        map.reserve(nv * 2);
        for (size_t i = 0; i < nv; i++) {
            int32_t q[3];
            for (int k = 0; k < 3; k++) q[k] = (int32_t)std::lround(V[i].pos[k] * 1e5f);
            uint64_t key = ((uint64_t)(uint32_t)q[0] * 73856093ull) ^ ((uint64_t)(uint32_t)q[1] * 19349663ull << 1) ^ ((uint64_t)(uint32_t)q[2] * 83492791ull << 2);
            auto it = map.find(key);
            if (it != map.end() && std::fabs(P[it->second].x - V[i].pos[0]) < 1e-4f && std::fabs(P[it->second].y - V[i].pos[1]) < 1e-4f &&
                std::fabs(P[it->second].z - V[i].pos[2]) < 1e-4f) pid[i] = it->second;
            else { pid[i] = (uint32_t)P.size(); map[key] = pid[i]; P.push_back(Vec3(V[i].pos[0], V[i].pos[1], V[i].pos[2])); }
        }
    }
    const size_t np = P.size();
    // 2) Position edges with their opposite vertices
    struct EdgeInfo { uint32_t opp[2]; int count = 0; };
    std::unordered_map<uint64_t, EdgeInfo> edges;
    edges.reserve(nt * 3);
    auto ekey = [](uint32_t a, uint32_t b) { if (a > b) std::swap(a, b); return ((uint64_t)a << 32) | b; };
    for (size_t t = 0; t < nt; t++)
        for (int k = 0; k < 3; k++) {
            uint32_t a = pid[I[t * 3 + k]], b = pid[I[t * 3 + (k + 1) % 3]], c = pid[I[t * 3 + (k + 2) % 3]];
            EdgeInfo& e = edges[ekey(a, b)];
            if (e.count < 2) e.opp[e.count] = c;
            e.count++;
        }
    // 3) New positions for old vertices
    std::vector<Vec3> sum(np, Vec3(0, 0, 0)), bsum(np, Vec3(0, 0, 0));
    std::vector<int> valence(np, 0), bcount(np, 0);
    for (auto& kv : edges) {
        uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)(kv.first & 0xffffffffu);
        sum[a] += P[b]; sum[b] += P[a]; valence[a]++; valence[b]++;
        if (kv.second.count == 1) { bsum[a] += P[b]; bsum[b] += P[a]; bcount[a]++; bcount[b]++; }
    }
    std::vector<Vec3> newP(np);
    std::vector<Vec3> PN(np, Vec3(0, 0, 0));
    if (mode == 1) {
        for (size_t i = 0; i < nv; i++) PN[pid[i]] += Vec3(V[i].nrm[0], V[i].nrm[1], V[i].nrm[2]);
        for (Vec3& n : PN) n = length(n) > 1e-12f ? normalize(n) : Vec3(0, 1, 0);
    }
    for (size_t i = 0; i < np && mode != 0; i++) newP[i] = P[i];
    for (size_t i = 0; i < np && mode == 0; i++) {
        if (bcount[i] >= 2) newP[i] = P[i] * 0.75f + bsum[i] * (0.125f * 2.0f / bcount[i]);
        else if (bcount[i] > 0 || valence[i] < 3) newP[i] = P[i];
        else {
            float n = (float)valence[i];
            float beta = valence[i] == 3 ? 3.0f / 16.0f : 3.0f / (8.0f * n);
            newP[i] = P[i] * (1.0f - n * beta) + sum[i] * beta;
        }
    }
    auto edgePoint = [&](uint32_t a, uint32_t b) {
        if (mode == 2) return (P[a] + P[b]) * 0.5f;
        if (mode == 1) {
            Vec3 bab = (P[a] * 2.0f + P[b] - PN[a] * dot(P[b] - P[a], PN[a])) * (1.0f / 3.0f);
            Vec3 bba = (P[b] * 2.0f + P[a] - PN[b] * dot(P[a] - P[b], PN[b])) * (1.0f / 3.0f);
            return (P[a] + P[b]) * 0.125f + (bab + bba) * 0.375f;
        }
        const EdgeInfo& e = edges[ekey(a, b)];
        if (e.count == 2) return (P[a] + P[b]) * 0.375f + (P[e.opp[0]] + P[e.opp[1]]) * 0.125f;
        return (P[a] + P[b]) * 0.5f;
    };
    // 4) Render vertices: originals moved, plus one per render edge
    std::vector<Vertex> NV(V);
    for (size_t i = 0; i < nv; i++) { const Vec3& q = newP[pid[i]]; NV[i].pos[0] = q.x; NV[i].pos[1] = q.y; NV[i].pos[2] = q.z; }
    std::unordered_map<uint64_t, uint32_t> mid, edgeCP;
    mid.reserve(nt * 3);
    uint32_t nextCP = 0;
    for (uint32_t c : controlPoint) nextCP = std::max(nextCP, c + 1);
    const bool hasCP = controlPoint.size() == nv;
    const bool hasCol = colorStride > 0 && colors.size() == nv * (size_t)colorStride;
    auto midpoint = [&](uint32_t i, uint32_t j) -> uint32_t {
        uint64_t k = ekey(i, j);
        auto it = mid.find(k);
        if (it != mid.end()) return it->second;
        const Vertex &a = V[i], &b = V[j];
        Vertex m = a;
        Vec3 q = edgePoint(pid[i], pid[j]);
        m.pos[0] = q.x; m.pos[1] = q.y; m.pos[2] = q.z;
        for (int c = 0; c < 3; c++) m.nrm[c] = (a.nrm[c] + b.nrm[c]) * 0.5f;
        for (int c = 0; c < 2; c++) m.uv[c] = (a.uv[c] + b.uv[c]) * 0.5f;
        for (int c = 0; c < 4; c++) m.tan[c] = (a.tan[c] + b.tan[c]) * 0.5f;
        blendWeights(a, b, m);
        uint32_t idx = (uint32_t)NV.size();
        NV.push_back(m);
        mid[k] = idx;
        if (hasCol) for (int c = 0; c < colorStride; c++) colors.push_back((colors[i * colorStride + c] + colors[j * colorStride + c]) * 0.5f);
        if (hasCP) {
            uint64_t pk = ekey(pid[i], pid[j]);
            auto e = edgeCP.find(pk);
            if (e == edgeCP.end()) e = edgeCP.emplace(pk, nextCP++).first;
            controlPoint.push_back(e->second);
        }
        return idx;
    };
    std::vector<uint32_t> NI;
    NI.reserve(I.size() * 4);
    for (size_t t = 0; t < nt; t++) {
        uint32_t a = I[t * 3], b = I[t * 3 + 1], c = I[t * 3 + 2];
        uint32_t ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
        uint32_t tris[12] = { a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca };
        NI.insert(NI.end(), tris, tris + 12);
    }
    // 5) Smooth normals from the new faces, but keep hard edges: only faces that agree with
    //    the vertex's interpolated normal contribute. (Flat / PN keep the interpolated normals.)
    for (size_t i = nv; i < NV.size() && mode != 0; i++) {
        Vec3 n = normalize(Vec3(NV[i].nrm[0], NV[i].nrm[1], NV[i].nrm[2]));
        NV[i].nrm[0] = n.x; NV[i].nrm[1] = n.y; NV[i].nrm[2] = n.z;
    }
    std::vector<uint32_t> npid(NV.size());
    if (mode == 0) {
        std::unordered_map<uint64_t, uint32_t> map;
        uint32_t next = 0;
        for (size_t i = 0; i < NV.size(); i++) {
            int32_t q[3];
            for (int k = 0; k < 3; k++) q[k] = (int32_t)std::lround(NV[i].pos[k] * 1e5f);
            uint64_t key = ((uint64_t)(uint32_t)q[0] * 73856093ull) ^ ((uint64_t)(uint32_t)q[1] * 19349663ull << 1) ^ ((uint64_t)(uint32_t)q[2] * 83492791ull << 2);
            auto it = map.find(key);
            if (it != map.end()) npid[i] = it->second; else { npid[i] = next; map[key] = next++; }
        }
        std::vector<std::vector<Vec3>> faceN(next);
        for (size_t t = 0; t + 2 < NI.size(); t += 3) {
            const Vertex &a = NV[NI[t]], &b = NV[NI[t + 1]], &c = NV[NI[t + 2]];
            Vec3 pa(a.pos[0], a.pos[1], a.pos[2]), pb(b.pos[0], b.pos[1], b.pos[2]), pc(c.pos[0], c.pos[1], c.pos[2]);
            Vec3 fn = cross(pb - pa, pc - pa);
            for (int k = 0; k < 3; k++) faceN[npid[NI[t + k]]].push_back(fn);
        }
        for (size_t i = 0; i < NV.size(); i++) {
            Vec3 ref = normalize(Vec3(NV[i].nrm[0], NV[i].nrm[1], NV[i].nrm[2]));
            Vec3 acc(0, 0, 0);
            for (const Vec3& fn : faceN[npid[i]]) {
                float l = length(fn);
                if (l > 1e-20f && dot(fn * (1.0f / l), ref) > 0.5f) acc += fn;
            }
            if (length(acc) > 1e-20f) { acc = normalize(acc); NV[i].nrm[0] = acc.x; NV[i].nrm[1] = acc.y; NV[i].nrm[2] = acc.z; }
        }
    }
    V.swap(NV);
    I.swap(NI);
}

// Catmull-Clark on the original polygons (quads stay quads, like Maya's smooth preview).
// Positions follow the CC rules on the position-welded mesh; every other attribute is averaged
// per render vertex, so UV seams and skinning survive.
struct WeightAcc {
    uint16_t ids[16]; float w[16]; int n = 0;
    void add(const Vertex& v, float s) {
        for (int k = 0; k < 4; k++) {
            if (v.weights[k] <= 0) continue;
            int i = 0;
            for (; i < n; i++) if (ids[i] == v.bones[k]) { w[i] += v.weights[k] * s; break; }
            if (i == n && n < 16) { ids[n] = v.bones[k]; w[n] = v.weights[k] * s; n++; }
        }
    }
    void write(Vertex& out) {
        for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (w[j] > w[i]) { std::swap(w[i], w[j]); std::swap(ids[i], ids[j]); }
        float sum = 0;
        for (int k = 0; k < 4; k++) { out.bones[k] = k < n ? ids[k] : 0; out.weights[k] = k < n ? w[k] : 0; sum += out.weights[k]; }
        if (sum > 0) for (int k = 0; k < 4; k++) out.weights[k] /= sum; else { out.bones[0] = 0; out.weights[0] = 1; }
    }
};

static void ccOnce(std::vector<Vertex>& V, std::vector<uint32_t>& FS, std::vector<uint32_t>& FV, std::vector<int>& FP,
                   std::vector<float>& colors, int colorStride, std::vector<uint32_t>& controlPoint) {
    const size_t nv = V.size(), nf = FS.size();
    std::vector<uint32_t> fstart(nf + 1, 0);
    for (size_t f = 0; f < nf; f++) fstart[f + 1] = fstart[f] + FS[f];
    // weld
    std::vector<uint32_t> pid(nv);
    std::vector<Vec3> P;
    {
        std::unordered_map<uint64_t, uint32_t> map;
        map.reserve(nv * 2);
        for (size_t i = 0; i < nv; i++) {
            int32_t q[3];
            for (int k = 0; k < 3; k++) q[k] = (int32_t)std::lround(V[i].pos[k] * 1e5f);
            uint64_t key = ((uint64_t)(uint32_t)q[0] * 73856093ull) ^ ((uint64_t)(uint32_t)q[1] * 19349663ull << 1) ^ ((uint64_t)(uint32_t)q[2] * 83492791ull << 2);
            auto it = map.find(key);
            if (it != map.end()) pid[i] = it->second;
            else { pid[i] = (uint32_t)P.size(); map[key] = pid[i]; P.push_back(Vec3(V[i].pos[0], V[i].pos[1], V[i].pos[2])); }
        }
    }
    const size_t np = P.size();
    auto ekey = [](uint32_t a, uint32_t b) { if (a > b) std::swap(a, b); return ((uint64_t)a << 32) | b; };
    // face points
    std::vector<Vec3> FPt(nf);
    for (size_t f = 0; f < nf; f++) {
        Vec3 c(0, 0, 0);
        for (uint32_t k = fstart[f]; k < fstart[f + 1]; k++) c += P[pid[FV[k]]];
        FPt[f] = c * (1.0f / FS[f]);
    }
    // edges: adjacent face points
    struct E { Vec3 fsum = Vec3(0, 0, 0); int count = 0; };
    std::unordered_map<uint64_t, E> edges;
    edges.reserve(FV.size());
    for (size_t f = 0; f < nf; f++)
        for (uint32_t k = fstart[f]; k < fstart[f + 1]; k++) {
            uint32_t a = pid[FV[k]], b = pid[FV[k + 1 < fstart[f + 1] ? k + 1 : fstart[f]]];
            E& e = edges[ekey(a, b)];
            e.fsum += FPt[f]; e.count++;
        }
    auto edgePoint = [&](uint32_t a, uint32_t b) {
        const E& e = edges[ekey(a, b)];
        if (e.count == 2) return (P[a] + P[b] + e.fsum) * 0.25f;
        return (P[a] + P[b]) * 0.5f;
    };
    // vertex points
    std::vector<Vec3> Fsum(np, Vec3(0, 0, 0)), Rsum(np, Vec3(0, 0, 0)), Bsum(np, Vec3(0, 0, 0));
    std::vector<int> nF(np, 0), nE(np, 0), nB(np, 0);
    for (size_t f = 0; f < nf; f++)
        for (uint32_t k = fstart[f]; k < fstart[f + 1]; k++) { Fsum[pid[FV[k]]] += FPt[f]; nF[pid[FV[k]]]++; }
    for (auto& kv : edges) {
        uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)(kv.first & 0xffffffffu);
        Vec3 mid = (P[a] + P[b]) * 0.5f;
        Rsum[a] += mid; Rsum[b] += mid; nE[a]++; nE[b]++;
        if (kv.second.count == 1) { Bsum[a] += P[b]; Bsum[b] += P[a]; nB[a]++; nB[b]++; }
    }
    std::vector<Vec3> newP(np);
    for (size_t i = 0; i < np; i++) {
        if (nB[i] == 2) newP[i] = P[i] * 0.75f + Bsum[i] * 0.125f;
        else if (nB[i] > 0 || nF[i] < 3 || nE[i] != nF[i]) newP[i] = P[i];
        else {
            float n = (float)nF[i];
            newP[i] = (Fsum[i] * (1.0f / n) + Rsum[i] * (2.0f / n) + P[i] * (n - 3.0f)) * (1.0f / n);
        }
    }
    // new render vertices
    std::vector<Vertex> NV(V);
    for (size_t i = 0; i < nv; i++) { const Vec3& q = newP[pid[i]]; NV[i].pos[0] = q.x; NV[i].pos[1] = q.y; NV[i].pos[2] = q.z; }
    const bool hasCP = controlPoint.size() == nv;
    const bool hasCol = colorStride > 0 && colors.size() == nv * (size_t)colorStride;
    uint32_t nextCP = 0;
    for (uint32_t c : controlPoint) nextCP = std::max(nextCP, c + 1);
    std::unordered_map<uint64_t, uint32_t> edgeVert, edgeCP;
    auto edgeVertex = [&](uint32_t i, uint32_t j) -> uint32_t {
        uint64_t k = ekey(i, j);
        auto it = edgeVert.find(k);
        if (it != edgeVert.end()) return it->second;
        const Vertex &a = V[i], &b = V[j];
        Vertex m = a;
        Vec3 q = edgePoint(pid[i], pid[j]);
        m.pos[0] = q.x; m.pos[1] = q.y; m.pos[2] = q.z;
        for (int c = 0; c < 3; c++) m.nrm[c] = (a.nrm[c] + b.nrm[c]) * 0.5f;
        for (int c = 0; c < 2; c++) m.uv[c] = (a.uv[c] + b.uv[c]) * 0.5f;
        for (int c = 0; c < 4; c++) m.tan[c] = (a.tan[c] + b.tan[c]) * 0.5f;
        blendWeights(a, b, m);
        uint32_t idx = (uint32_t)NV.size();
        NV.push_back(m);
        edgeVert[k] = idx;
        if (hasCol) for (int c = 0; c < colorStride; c++) colors.push_back((colors[i * colorStride + c] + colors[j * colorStride + c]) * 0.5f);
        if (hasCP) {
            uint64_t pk = ekey(pid[i], pid[j]);
            auto e = edgeCP.find(pk);
            if (e == edgeCP.end()) e = edgeCP.emplace(pk, nextCP++).first;
            controlPoint.push_back(e->second);
        }
        return idx;
    };
    std::vector<uint32_t> NFS, NFV;
    std::vector<int> NFP;
    NFS.reserve(FV.size()); NFV.reserve(FV.size() * 4); NFP.reserve(FV.size());
    for (size_t f = 0; f < nf; f++) {
        const uint32_t s = fstart[f], n = FS[f];
        // face centre vertex: averaged attributes of its corners
        Vertex c = V[FV[s]];
        WeightAcc wa;
        float nrm[3] = { 0, 0, 0 }, uv[2] = { 0, 0 }, tan[4] = { 0, 0, 0, 0 };
        for (uint32_t k = 0; k < n; k++) {
            const Vertex& v = V[FV[s + k]];
            for (int q = 0; q < 3; q++) nrm[q] += v.nrm[q];
            for (int q = 0; q < 2; q++) uv[q] += v.uv[q];
            for (int q = 0; q < 4; q++) tan[q] += v.tan[q];
            wa.add(v, 1.0f / n);
        }
        for (int q = 0; q < 3; q++) c.nrm[q] = nrm[q] / n;
        for (int q = 0; q < 2; q++) c.uv[q] = uv[q] / n;
        for (int q = 0; q < 4; q++) c.tan[q] = tan[q] / n;
        wa.write(c);
        c.pos[0] = FPt[f].x; c.pos[1] = FPt[f].y; c.pos[2] = FPt[f].z;
        uint32_t ci = (uint32_t)NV.size();
        NV.push_back(c);
        if (hasCol) for (int q = 0; q < colorStride; q++) {
            float sum = 0;
            for (uint32_t k = 0; k < n; k++) sum += colors[FV[s + k] * colorStride + q];
            colors.push_back(sum / n);
        }
        if (hasCP) controlPoint.push_back(nextCP++);
        for (uint32_t k = 0; k < n; k++) {
            uint32_t cur = FV[s + k], nxt = FV[s + (k + 1) % n], prv = FV[s + (k + n - 1) % n];
            NFS.push_back(4);
            NFV.push_back(cur); NFV.push_back(edgeVertex(cur, nxt)); NFV.push_back(ci); NFV.push_back(edgeVertex(prv, cur));
            NFP.push_back(FP[f]);
        }
    }
    V.swap(NV); FS.swap(NFS); FV.swap(NFV); FP.swap(NFP);
}

// Smooth normals from the faces, keeping hard edges (faces must agree with the old normal)
static void smoothNormals(std::vector<Vertex>& NV, const std::vector<uint32_t>& NI) {
    std::vector<uint32_t> npid(NV.size());
    std::unordered_map<uint64_t, uint32_t> map;
    uint32_t next = 0;
    for (size_t i = 0; i < NV.size(); i++) {
        int32_t q[3];
        for (int k = 0; k < 3; k++) q[k] = (int32_t)std::lround(NV[i].pos[k] * 1e5f);
        uint64_t key = ((uint64_t)(uint32_t)q[0] * 73856093ull) ^ ((uint64_t)(uint32_t)q[1] * 19349663ull << 1) ^ ((uint64_t)(uint32_t)q[2] * 83492791ull << 2);
        auto it = map.find(key);
        if (it != map.end()) npid[i] = it->second; else { npid[i] = next; map[key] = next++; }
    }
    std::vector<std::vector<Vec3>> faceN(next);
    for (size_t t = 0; t + 2 < NI.size(); t += 3) {
        const Vertex &a = NV[NI[t]], &b = NV[NI[t + 1]], &c = NV[NI[t + 2]];
        Vec3 pa(a.pos[0], a.pos[1], a.pos[2]), pb(b.pos[0], b.pos[1], b.pos[2]), pc(c.pos[0], c.pos[1], c.pos[2]);
        Vec3 fn = cross(pb - pa, pc - pa);
        for (int k = 0; k < 3; k++) faceN[npid[NI[t + k]]].push_back(fn);
    }
    for (size_t i = 0; i < NV.size(); i++) {
        Vec3 ref = normalize(Vec3(NV[i].nrm[0], NV[i].nrm[1], NV[i].nrm[2]));
        Vec3 acc(0, 0, 0);
        for (const Vec3& fn : faceN[npid[i]]) {
            float l = length(fn);
            if (l > 1e-20f && dot(fn * (1.0f / l), ref) > 0.5f) acc += fn;
        }
        if (length(acc) > 1e-20f) { acc = normalize(acc); NV[i].nrm[0] = acc.x; NV[i].nrm[1] = acc.y; NV[i].nrm[2] = acc.z; }
    }
}

// Shading normals without subdividing: averaged over the faces around each point (Maya's Soften Edge /
// Blender's Shade Smooth), or only across edges flatter than an angle (auto smooth). Faces are weighted by
// their corner angle, so long thin triangles don't pull the normal.
void Scene::applyNormals(int meshIndex) {
    if (meshIndex < 0 || meshIndex >= (int)meshes.size()) return;
    Mesh& m = meshes[meshIndex];
    std::vector<Vertex>& V = m.baseVertices.empty() ? m.vertices : m.baseVertices;
    const std::vector<uint32_t>& I = m.baseVertices.empty() ? m.indices : m.baseIndices;
    if (m.importNormals.size() != V.size() * 3) {
        m.importNormals.resize(V.size() * 3);
        for (size_t i = 0; i < V.size(); i++) for (int k = 0; k < 3; k++) m.importNormals[i * 3 + k] = V[i].nrm[k];
    }
    if (m.normalAngle < 0) {
        for (size_t i = 0; i < V.size(); i++) for (int k = 0; k < 3; k++) V[i].nrm[k] = m.importNormals[i * 3 + k];
    } else {
        // points that share a position are one point (UV seams split vertices)
        std::vector<uint32_t> pid(V.size());
        std::unordered_map<uint64_t, uint32_t> map;
        uint32_t next = 0;
        for (size_t i = 0; i < V.size(); i++) {
            int32_t q[3];
            for (int k = 0; k < 3; k++) q[k] = (int32_t)std::lround(V[i].pos[k] * 1e5f);
            uint64_t key = ((uint64_t)(uint32_t)q[0] * 73856093ull) ^ ((uint64_t)(uint32_t)q[1] * 19349663ull << 1) ^ ((uint64_t)(uint32_t)q[2] * 83492791ull << 2);
            auto it = map.find(key);
            if (it != map.end()) pid[i] = it->second; else { pid[i] = next; map[key] = next++; }
        }
        const size_t T = I.size() / 3;
        std::vector<Vec3> fN(T);
        std::vector<std::vector<std::pair<uint32_t, float>>> around(next);   // (face, corner weight) per point
        for (size_t t = 0; t < T; t++) {
            Vec3 p[3];
            for (int k = 0; k < 3; k++) { const Vertex& v = V[I[t * 3 + k]]; p[k] = Vec3(v.pos[0], v.pos[1], v.pos[2]); }
            Vec3 n = cross(p[1] - p[0], p[2] - p[0]);
            const float l = length(n);
            fN[t] = l > 1e-20f ? n * (1.0f / l) : Vec3(0, 0, 0);
            for (int k = 0; k < 3; k++) {
                Vec3 e1 = p[(k + 1) % 3] - p[k], e2 = p[(k + 2) % 3] - p[k];
                const float l1 = length(e1), l2 = length(e2);
                float ang = (l1 > 1e-20f && l2 > 1e-20f) ? std::acos(std::clamp(dot(e1, e2) / (l1 * l2), -1.0f, 1.0f)) : 0.0f;
                around[pid[I[t * 3 + k]]].push_back({ (uint32_t)t, ang });
            }
        }
        // each vertex's own faces (a split vertex on a hard edge belongs to one side)
        std::vector<Vec3> own(V.size(), Vec3(0, 0, 0));
        for (size_t t = 0; t < T; t++) for (int k = 0; k < 3; k++) own[I[t * 3 + k]] += fN[t];
        const bool soft = m.normalAngle >= 179.5f;
        const float cosLim = std::cos(std::clamp(m.normalAngle, 0.0f, 180.0f) * 3.14159265f / 180.0f);
        for (size_t i = 0; i < V.size(); i++) {
            Vec3 ref = length(own[i]) > 1e-20f ? normalize(own[i]) : Vec3(0, 1, 0);
            Vec3 acc(0, 0, 0);
            for (const auto& fw : around[pid[i]]) {
                const Vec3& n = fN[fw.first];
                if (soft || dot(n, ref) >= cosLim) acc += n * fw.second;
            }
            if (length(acc) > 1e-20f) { acc = normalize(acc); V[i].nrm[0] = acc.x; V[i].nrm[1] = acc.y; V[i].nrm[2] = acc.z; }
        }
    }
    m.normalAngleApplied = m.normalAngle;
    if (!m.baseVertices.empty()) m.subdivApplied = -1;   // rebuild the shown mesh from the new normals
}

bool Scene::applySubdivision(int meshIndex) {
    if (meshIndex < 0 || meshIndex >= (int)meshes.size()) return false;
    Mesh& m = meshes[meshIndex];
    m.subdivLevel = std::clamp(m.subdivLevel, 0, 2);
    m.subdivMode = std::clamp(m.subdivMode, 0, 2);
    if (m.subdivLevel == m.subdivApplied && (m.subdivLevel == 0 || m.subdivMode == m.subdivModeApplied)) return true;
    if (m.baseVertices.empty()) {
        m.baseVertices = m.vertices; m.baseIndices = m.indices; m.baseParts = m.parts;
        m.baseColors = m.colors; m.baseControlPoint = m.controlPoint;
        m.baseWireIndices = m.wireIndices;
    }
    std::vector<Vertex> V = m.baseVertices;
    std::vector<uint32_t> I = m.baseIndices;
    std::vector<MeshPart> parts = m.baseParts;
    std::vector<float> colors = m.baseColors;
    std::vector<uint32_t> cp = m.baseControlPoint;
    const int stride = (int)m.colorSetNames.size() * 4;
    std::vector<uint32_t> newWire;
    const bool cc = m.subdivMode == 0 && !m.faceSizes.empty() && m.subdivLevel > 0;
    if (cc) {
        // Catmull-Clark on the polygons, then triangulate the quads part by part
        std::vector<uint32_t> FS = m.faceSizes, FV = m.faceVerts;
        std::vector<int> FP(FS.size(), 0);
        for (size_t f = 0; f < FS.size(); f++) {
            uint32_t idx = m.faceFirstTri[f] * 3;
            for (size_t p = 0; p < parts.size(); p++)
                if (idx >= parts[p].indexStart && idx < parts[p].indexStart + parts[p].indexCount) { FP[f] = (int)p; break; }
        }
        // the wireframe stays at the first level (like Marmoset): smooth shading, a light cage of lines
        std::vector<uint32_t> keepWire;
        auto faceEdges = [&](std::vector<uint32_t>& out) {
            out.clear();
            std::set<uint64_t> seenE;
            size_t s0 = 0;
            for (size_t f = 0; f < FS.size(); f++) {
                for (uint32_t k = 0; k < FS[f]; k++) {
                    uint32_t a = FV[s0 + k], b = FV[s0 + (k + 1) % FS[f]];
                    uint64_t key = a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
                    if (seenE.insert(key).second) { out.push_back(a); out.push_back(b); }
                }
                s0 += FS[f];
            }
        };
        // the cage: the mesh's own edges, followed onto the smooth surface (Maya's smooth preview)
        faceEdges(keepWire);
        for (int l = 0; l < m.subdivLevel; l++) {
            if (FV.size() * 4 > 16000000) { m.subdivLevel = l; break; }
            ccOnce(V, FS, FV, FP, colors, stride, cp);
            {
                // each kept edge a-b is now a-e-b: e is the one vertex joined to both
                std::vector<uint32_t> E; faceEdges(E);
                std::unordered_map<uint32_t, std::vector<uint32_t>> adj;
                for (size_t k = 0; k + 1 < E.size(); k += 2) { adj[E[k]].push_back(E[k + 1]); adj[E[k + 1]].push_back(E[k]); }
                std::vector<uint32_t> next;
                for (size_t k = 0; k + 1 < keepWire.size(); k += 2) {
                    const uint32_t a = keepWire[k], b = keepWire[k + 1];
                    auto ia = adj.find(a), ib = adj.find(b);
                    if (ia == adj.end() || ib == adj.end()) continue;
                    for (uint32_t e : ia->second)
                        if (std::find(ib->second.begin(), ib->second.end(), e) != ib->second.end()) { next.push_back(a); next.push_back(e); next.push_back(e); next.push_back(b); break; }
                }
                keepWire.swap(next);
            }
        }
        std::vector<std::vector<uint32_t>> perPart(parts.size());
        std::set<uint64_t> seen;
        size_t s = 0;
        for (size_t f = 0; f < FS.size(); f++) {
            const uint32_t* q = &FV[s];
            for (uint32_t k = 1; k + 1 < FS[f]; k++) { perPart[FP[f]].push_back(q[0]); perPart[FP[f]].push_back(q[k]); perPart[FP[f]].push_back(q[k + 1]); }
            for (uint32_t k = 0; k < FS[f]; k++) {
                uint32_t a = q[k], b = q[(k + 1) % FS[f]];
                uint64_t key = a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
                if (seen.insert(key).second) { newWire.push_back(a); newWire.push_back(b); }
            }
            s += FS[f];
        }
        I.clear();
        for (size_t p = 0; p < parts.size(); p++) {
            parts[p].indexStart = (uint32_t)I.size();
            parts[p].indexCount = (uint32_t)perPart[p].size();
            I.insert(I.end(), perPart[p].begin(), perPart[p].end());
        }
        smoothNormals(V, I);
        if (m.subdivLevel >= 1 && !keepWire.empty()) newWire.swap(keepWire);
    } else {
        const int mode = m.subdivMode == 0 ? 0 : m.subdivMode;
        for (int l = 0; l < m.subdivLevel; l++) {
            if (I.size() * 4 > 24000000) { m.subdivLevel = l; break; }
            loopOnce(V, I, colors, stride, cp, mode);
            for (MeshPart& p : parts) { p.indexStart *= 4; p.indexCount *= 4; }
        }
        newWire = m.baseWireIndices;   // the cage's lines between its (smoothed) corners
    }
    computeTangents(V, I);
    // Keep the original tangent handedness / bitangent direction where it existed
    m.vertices.swap(V);
    m.indices.swap(I);
    m.parts = parts;
    m.colors.swap(colors);
    m.controlPoint.swap(cp);
    if (m.subdivLevel == 0) m.wireIndices = m.baseWireIndices; else m.wireIndices = newWire;
    m.subdivApplied = m.subdivLevel;
    m.subdivModeApplied = m.subdivMode;
    totalTriangles = 0;
    for (const Mesh& mm : meshes) totalTriangles += (int)(mm.indices.size() / 3);
    return true;
}

int detectNormalConvention(const TextureData& t) {
    std::string n = t.name + " " + t.path;
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    auto has = [&](const char* k) { return n.find(k) != std::string::npos; };
    if (has("directx") || has("_dx.") || has("_dx_") || has("-dx.") || has("_dx ") || has("normaldx") || has("normal_dx")) return 1;
    if (has("opengl") || has("_gl.") || has("_gl_") || has("-gl.") || has("_gl ") || has("normalgl") || has("normal_gl")) return 0;
    const int W = t.width, H = t.height;
    if (W < 8 || H < 8 || t.rgba.size() < (size_t)W * H * 4) return -1;
    // slopes of the surface the map encodes: x = -nx / nz, rows (downwards) = +ny / nz for OpenGL
    const int step = std::max(1, std::max(W, H) / 512);
    auto slope = [&](int x, int y, float& sx, float& sy) {
        const uint8_t* p = &t.rgba[((size_t)y * W + x) * 4];
        const float nx = p[0] / 127.5f - 1.0f, ny = p[1] / 127.5f - 1.0f, nz = p[2] / 127.5f - 1.0f;
        if (nz < 0.2f) return false;
        sx = -nx / nz; sy = ny / nz;
        return true;
    };
    double curlGL = 0, curlDX = 0;
    long used = 0;
    for (int y = step; y < H - step; y += step)
        for (int x = step; x < W - step; x += step) {
            float ax, ay, bx, by, cx, cy, dx, dy;
            if (!slope(x, y - step, ax, ay) || !slope(x, y + step, bx, by) || !slope(x - step, y, cx, cy) || !slope(x + step, y, dx, dy)) continue;
            const double dSxdRow = (bx - ax), dSydCol = (dy - cy);
            curlGL += std::fabs(dSxdRow - dSydCol);
            curlDX += std::fabs(dSxdRow + dSydCol);
            used++;
        }
    if (used < 64) return -1;
    if (curlGL < curlDX * 0.9) return 0;
    if (curlDX < curlGL * 0.9) return 1;
    return -1;
}
