// Ray picking against meshes, joints, lights and helpers.
#include "StagerApp.h"

// Picking: which mesh is under the mouse? (CPU ray test, only on click)
bool rayTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
    Vec3 e1 = b - a, e2 = c - a, p = cross(d, e2);
    float det = dot(e1, p);
    if (std::fabs(det) < 1e-12f) return false;
    float inv = 1.0f / det;
    Vec3 s = o - a;
    float u = dot(s, p) * inv;
    if (u < 0 || u > 1) return false;
    Vec3 q = cross(s, e1);
    float v = dot(d, q) * inv;
    if (v < 0 || u + v > 1) return false;
    t = dot(e2, q) * inv;
    return t > 0;
}

// Ray through a viewport point (nx, ny in -1..1).
void mouseRay(const CameraView& cam, float nx, float ny, Vec3& o, Vec3& d) {
    Mat4 inv = inverse(cam.proj * cam.view);
    auto unproject = [&](float z) {
        float v[4] = { nx, ny, z, 1 }, r[4];
        for (int i = 0; i < 4; i++) r[i] = inv.m[i][0] * v[0] + inv.m[i][1] * v[1] + inv.m[i][2] * v[2] + inv.m[i][3] * v[3];
        return Vec3(r[0] / r[3], r[1] / r[3], r[2] / r[3]);
    };
    o = unproject(0.0f);
    d = normalize(unproject(1.0f) - o);
}

static float maxScale(const Mat4& m) {
    float sx = length(Vec3(m.m[0][0], m.m[1][0], m.m[2][0]));
    float sy = length(Vec3(m.m[0][1], m.m[1][1], m.m[2][1]));
    float sz = length(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    return std::max(sx, std::max(sy, sz));
}

// World-space shape of a collider (follows its mesh when linked).
Capsule colliderWorld(const App& app, const App::Collider& c) {
    Capsule k;
    if (c.linkedMesh >= 0 && c.linkedMesh < (int)app.scene.meshes.size()) {
        const Mesh& m = app.scene.meshes[c.linkedMesh];
        Mat4 w = m.userXform;
        if (!m.instanceNodes.empty()) w = m.userXform * instanceWorld(app.nodeWorld, m, 0);
        k.a = k.b = w.transformPoint(c.localCenter);
        k.radius = c.radius * maxScale(w);
        return k;
    }
    float h = c.shape == 1 ? c.halfLength : 0.0f;
    k.a = c.xform.transformPoint(Vec3(0, -h, 0));
    k.b = c.xform.transformPoint(Vec3(0, h, 0));
    k.radius = c.radius * maxScale(c.xform);
    return k;
}

// Ray vs capsule (sampled closest approach; plenty for clicking).
bool rayCapsule(const Vec3& o, const Vec3& d, const Capsule& k, float& t) {
    float best = 1e30f;
    bool hit = false;
    for (int i = 0; i <= 16; i++) {
        Vec3 c = k.a + (k.b - k.a) * (i / 16.0f);
        Vec3 oc = o - c;
        float b = dot(oc, d), cc = dot(oc, oc) - k.radius * k.radius;
        float disc = b * b - cc;
        if (disc < 0) continue;
        float tt = -b - std::sqrt(disc);
        if (tt > 0 && tt < best) { best = tt; hit = true; }
        if (k.a.x == k.b.x && k.a.y == k.b.y && k.a.z == k.b.z) break;
    }
    t = best;
    return hit;
}

// Wireframe circles for colliders (drawn as debug lines).
static void colliderWire(const Capsule& k, std::vector<Vec3>& out) {
    const int N = 24;
    Vec3 axis = k.b - k.a;
    float len = length(axis);
    Vec3 up = len > 1e-6f ? axis * (1.0f / len) : Vec3(0, 1, 0);
    Vec3 side = std::fabs(up.y) < 0.9f ? normalize(cross(up, Vec3(0, 1, 0))) : normalize(cross(up, Vec3(1, 0, 0)));
    Vec3 fwd = cross(up, side);
    auto circle = [&](const Vec3& c, const Vec3& u, const Vec3& v) {
        for (int i = 0; i < N; i++) {
            float a0 = 2 * kPi * i / N, a1 = 2 * kPi * (i + 1) / N;
            out.push_back(c + (u * std::cos(a0) + v * std::sin(a0)) * k.radius);
            out.push_back(c + (u * std::cos(a1) + v * std::sin(a1)) * k.radius);
        }
    };
    circle(k.a, side, fwd);
    if (len > 1e-6f) {
        circle(k.b, side, fwd);
        for (const Vec3& s : { side, side * -1.0f, fwd, fwd * -1.0f }) { out.push_back(k.a + s * k.radius); out.push_back(k.b + s * k.radius); }
    }
    circle((k.a + k.b) * 0.5f, up, side);
    circle((k.a + k.b) * 0.5f, up, fwd);
}

// A mesh's vertices where they are now (skinned / cloth / instanced), in world space
void meshWorldPoints(App& app, int mi, std::vector<Vec3>& out) {
    out.clear();
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    const Mesh& m = app.scene.meshes[mi];
    const std::vector<Mat4>& W = app.nodeWorld;
    const std::vector<Vertex>* cloth = app.physics.clothVertices(mi);
    if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;
    std::vector<Mat4> pal, rigid;
    if (cloth) rigid.push_back(m.userXform);
    else if (m.skinned) { for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(m.userXform * W[m.boneNodes[b]] * m.geometryToBone[b]); }
    else for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(m.userXform * instanceWorld(W, m, k));
    const size_t passes = (m.skinned && !cloth) ? 1 : rigid.size();
    for (size_t pass = 0; pass < passes; pass++)
        for (size_t v = 0; v < m.vertices.size(); v++) {
            const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
            Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
            if (m.skinned && !cloth) {
                Vec3 r(0, 0, 0);
                for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                out.push_back(r);
            } else out.push_back(rigid[pass].transformPoint(p));
        }
}

void pick(App& app, const CameraView& cam, float nx, float ny, int& outInstance, int& outMesh) {
    outInstance = -1; outMesh = -1;
    Vec3 o, d;
    mouseRay(cam, nx, ny, o, d);
    float best = 1e30f;
    std::vector<DrawInstance> inst = buildInstances(app);
    std::vector<Vec3> pos;
    std::vector<Mat4> pal;
    for (size_t ii = 0; ii < inst.size(); ii++) {
        if (!inst[ii].nodeWorld) continue;
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            const Mesh& m = app.scene.meshes[mi];
            if (!m.visible || m.locked) continue;
            Mat4 top = inst[ii].root * m.userXform;
            pos.resize(m.vertices.size());
            const std::vector<Vertex>* cloth = mi < inst[ii].cloth.size() ? inst[ii].cloth[mi] : nullptr;
            if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;
            const std::vector<Mat4>& W = *inst[ii].nodeWorld;
            std::vector<Mat4> rigid;
            if (cloth) { rigid.push_back(top); }
            else if (m.skinned) {
                pal.clear();
                for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(top * W[m.boneNodes[b]] * m.geometryToBone[b]);
            } else {
                for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(top * instanceWorld(W, m, k));
            }
            size_t passes = m.skinned && !cloth ? 1 : rigid.size();
            for (size_t pass = 0; pass < passes; pass++) {
                for (size_t v = 0; v < m.vertices.size(); v++) {
                    const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
                    Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
                    if (m.skinned && !cloth) {
                        Vec3 r(0, 0, 0);
                        for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                        pos[v] = r;
                    } else pos[v] = rigid[pass].transformPoint(p);
                }
                for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                    float hit;
                    if (rayTriangle(o, d, pos[m.indices[t]], pos[m.indices[t + 1]], pos[m.indices[t + 2]], hit) && hit < best) {
                        best = hit; outInstance = (int)ii; outMesh = (int)mi; g_pickIndex = t;
                    }
                }
            }
        }
    }
    g_pickDistance = best;
}

void assignDroppedMaterial(App& app, int mi, int mat, int index) {
    Mesh& m = app.scene.meshes[mi];
    bool done = false;
    if (index >= 0)
        for (MeshPart& p : m.parts)
            if ((uint32_t)index >= p.indexStart && (uint32_t)index < p.indexStart + p.indexCount) { p.material = mat; done = true; }
    if (!done) for (MeshPart& p : m.parts) p.material = mat;
    app.selMaterial = mat;
    app.timeJumped = true;
}

// A preset dropped on an object: the part under the mouse (or all of it) gets a new material made from
// its current one (textures kept) with the preset applied
void dropPreset(App& app, int mi, int preset, int index) {
    Mesh& m = app.scene.meshes[mi];
    int src = -1;
    if (index >= 0) for (MeshPart& p : m.parts) if ((uint32_t)index >= p.indexStart && (uint32_t)index < p.indexStart + p.indexCount) src = p.material;
    if (src < 0 && !m.parts.empty()) src = m.parts[0].material;
    Material nm = (src >= 0 && src < (int)app.scene.materials.size()) ? app.scene.materials[src] : Material();
    applyMaterialPreset(nm, preset);
    nm.name = m.name + " - " + kMaterialPresets[preset];
    app.scene.materials.push_back(nm);
    assignDroppedMaterial(app, mi, (int)app.scene.materials.size() - 1, index);
}

float sceneRadius(const App& app) { return std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f); }

// Lights on the gizmo: a matrix whose Z axis is where the light points, so it can be rotated.
Vec3 yawPitchDir(float yawDeg, float pitchDeg) {
    float yaw = yawDeg * kPi / 180.0f, pitch = pitchDeg * kPi / 180.0f;
    return normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
}

void dirYawPitch(const Vec3& d, float& yawDeg, float& pitchDeg) {
    Vec3 n = normalize(d);
    pitchDeg = std::asin(std::clamp(n.y, -1.0f, 1.0f)) * 180.0f / kPi;
    if (std::fabs(n.y) < 0.9999f) yawDeg = std::atan2(n.x, n.z) * 180.0f / kPi;
}

static Mat4 lightFrame(const Vec3& pos, const Vec3& dir) {
    Vec3 z = normalize(dir);
    Vec3 x = std::fabs(z.y) < 0.99f ? normalize(cross(Vec3(0, 1, 0), z)) : normalize(cross(Vec3(1, 0, 0), z));
    Vec3 y = cross(z, x);
    Mat4 m = Mat4::identity();
    m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z;
    m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z;
    m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
    m.m[0][3] = pos.x; m.m[1][3] = pos.y; m.m[2][3] = pos.z;
    return m;
}

static Vec3 frameDir(const Mat4& m) { return Vec3(m.m[0][2], m.m[1][2], m.m[2][2]); }

// Where a light without a position (directional / studio) sits on screen: out from the character.
// while a light's gizmo is being dragged, its handle is wherever the drag put it (not rebuilt from the
// light's angles every frame - that fought the drag and made the light shake)
bool g_lightDragging = false;

// the point a sun's handle swings around (the same one the handle is placed from)
static Vec3 sunCenter(const App& app) {
    Vec3 c = (app.stageMin + app.stageMax) * 0.5f;
    if (!app.settings.lightsFollowModel && !app.settings.lightsFollowCamera && app.stageMax.x > app.stageMin.x && app.sunAnchorSet) c = app.sunAnchor;
    return c;
}

Vec3 sunHandlePos(const App& app, const Vec3& pointDir) {
    Vec3 c = (app.stageMin + app.stageMax) * 0.5f;
    float r = std::max(1e-3f, length(app.stageMax - app.stageMin) * 0.5f);
    if (!app.settings.lightsFollowModel && !app.settings.lightsFollowCamera && app.stageMax.x > app.stageMin.x) {
        if (!app.sunAnchorSet) { app.sunAnchor = c; app.sunAnchorR = r; app.sunAnchorSet = true; }
        c = app.sunAnchor; r = app.sunAnchorR;
    }
    return c - normalize(pointDir) * r * 1.3f;
}

// A lighting setup's key / fill / rim become ordinary scene lights (directional, same direction, brightness, colour
// and softness, so the look doesn't change): from then on they're lights like any other - rename, delete, rotate,
// scale (softness), change their type to spot / point / area and place them. Returns how many were made.
int convertStudioLights(App& app) {
    RenderSettings& s = app.settings;
    LightSettings* ls[3] = { &s.key, &s.fill, &s.rim };
    static const char* names[3] = { "Key light", "Fill light", "Rim light" };
    int made = 0;
    for (int i = 0; i < 3; i++) {
        LightSettings& st = *ls[i];
        if (st.removed || s.lightCount >= kMaxExtraLights) continue;
        ExtraLight l;
        const std::string nm = !app.studioLightNames[i].empty() ? app.studioLightNames[i] : names[i];
        snprintf(l.name, sizeof(l.name), "%s", nm.c_str());
        l.type = LightDirectional;
        l.enabled = st.enabled;
        l.follow = st.follow;
        // a studio light's yaw / pitch say where it comes from; a scene light's where it points
        const Vec3 point = yawPitchDir(st.yaw, st.pitch) * -1.0f;
        dirYawPitch(point, l.yaw, l.pitch);
        l.intensity = st.intensity;
        for (int c = 0; c < 3; c++) l.color[c] = st.color[c];
        l.radius = st.softness;   // a directional light's size, in degrees
        const Vec3 p = sunHandlePos(app, point);
        l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
        s.lights[s.lightCount++] = l;
        st.removed = true;
        app.studioLightNames[i].clear();
        made++;
    }
    if (made && app.selKind == App::SelStudioLight) { app.selKind = App::SelNone; app.selIndex = -1; }
    return made;
}

LightSettings* studioLight(App& app, int i) {
    LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
    return i >= 0 && i < 3 ? ls[i] : nullptr;
}

// Writes the gizmo's light proxy back to the selected light.
// scaling a light's gizmo sizes the light (bulb / panel size, or a sun's softness), from where the drag started
static bool g_lightScaleArmed = false;
static float g_lightScaleBase = 1.0f;
void lightFromGizmo(App& app) {
    Vec3 d = frameDir(app.lightXform);
    if (length(d) < 1e-6f) return;
    {
        const Mat4& m = app.lightXform;
        const float sc = (length(Vec3(m.m[0][0], m.m[1][0], m.m[2][0])) + length(Vec3(m.m[0][1], m.m[1][1], m.m[2][1])) + length(d)) / 3.0f;
        float* size = nullptr;
        if (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) size = &app.settings.lights[app.selIndex].radius;
        else if (app.selKind == App::SelStudioLight) { if (LightSettings* ls = studioLight(app, app.selIndex)) size = &ls->softness; }
        if (size && std::fabs(sc - 1.0f) > 1e-4f) {
            if (!g_lightScaleArmed) { g_lightScaleBase = *size; g_lightScaleArmed = true; }
            *size = std::max(0.001f, g_lightScaleBase * sc);
        }
    }
    d = normalize(d);
    // Lights without a position: moving the handle swings the light around the character.
    bool sun = app.selKind == App::SelStudioLight ||
               (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount && app.settings.lights[app.selIndex].type == LightDirectional);
    if (sun) {
        Vec3 p = app.lightXform.translation();
        if (length(p - sunHandlePos(app, d)) > sceneRadius(app) * 1e-3f) {
            const Vec3 c = sunCenter(app);
            if (length(c - p) > 1e-5f) d = c - p;
        }
    }
    if (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) {
        ExtraLight& l = app.settings.lights[app.selIndex];
        if (l.type != LightDirectional) {
            Vec3 p = app.lightXform.translation();
            l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
        }
        if (l.type != LightOmni) dirYawPitch(d, l.yaw, l.pitch);
    } else if (app.selKind == App::SelStudioLight) {
        if (LightSettings* ls = studioLight(app, app.selIndex)) dirYawPitch(d * -1.0f, ls->yaw, ls->pitch);
    }
}

// 1234567 -> "1,234,567"
std::string withCommas(unsigned long long v) {
    std::string s = std::to_string(v);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}

// Vertices in the scene, counting each point once (recounted only when the meshes change).
size_t sceneVertexCount(const App& app) {
    static size_t key = ~(size_t)0, count = 0;
    size_t k = app.scene.meshes.size();
    for (const Mesh& m : app.scene.meshes) k = k * 31 + m.vertices.size() + (m.deleted ? 7 : 0);
    if (k == key) return count;
    key = k; count = 0;
    for (const Mesh& m : app.scene.meshes) {
        if (m.deleted) continue;
        if (m.controlPoint.size() != m.vertices.size()) { count += m.vertices.size(); continue; }
        std::vector<uint32_t> cp(m.controlPoint.begin(), m.controlPoint.end());
        std::sort(cp.begin(), cp.end());
        count += (size_t)(std::unique(cp.begin(), cp.end()) - cp.begin());
    }
    return count;
}

// The gizmo moves "Xform" while showing it at "Xform * anchor".
bool selectionMatrices(App& app, Mat4*& xform, Mat4& anchor) {
    switch (app.selKind) {
    case App::SelCharacter:
        xform = &app.modelXform; anchor = translation(app.turntablePivot); return true;
    case App::SelMesh: {
        if (app.selIndex < 0 || app.selIndex >= (int)app.scene.meshes.size()) return false;
        Mesh& m = app.scene.meshes[app.selIndex];
        xform = &m.userXform;
        // Gizmo at the mesh's current (animated) centre, before the user's own offset.
        Vec3 c = m.pivotOffset;
        if (m.skinned && !m.boneNodes.empty()) {
            Vec3 a(0, 0, 0);
            for (int b : m.boneNodes) a += app.nodeWorld[b].translation();
            c += a * (1.0f / m.boneNodes.size());
        } else if (!m.instanceNodes.empty()) {
            c += instanceWorld(app.nodeWorld, m, 0).transformPoint((m.localMin + m.localMax) * 0.5f);
        } else c += app.modelXform.transformPoint(m.pivot);
        anchor = translation(c);
        return true;
    }
    case App::SelExtra: {
        if (app.selIndex < 0 || app.selIndex >= (int)app.scene.extras.size()) return false;
        Scene::ExtraChar& e = app.scene.extras[app.selIndex];
        xform = &e.xform;
        // gizmo at the character's feet, under its middle (its rest pose, before the move)
        Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        Mat4 inv = inverse(e.xform);
        for (int i = 0; i < e.nodeCount; i++) { Vec3 q = inv.transformPoint(app.nodeWorld[e.nodeOffset + i].translation()); mn = vmin(mn, q); mx = vmax(mx, q); }
        anchor = translation(e.pivotSet ? e.pivot : e.nodeCount > 0 ? Vec3((mn.x + mx.x) * 0.5f, mn.y, (mn.z + mx.z) * 0.5f) : Vec3(0, 0, 0));
        return true;
    }
    case App::SelSnapshot:
        if (app.selIndex < 0 || app.selIndex >= (int)app.snapshots.size()) return false;
        xform = &app.snapshots[app.selIndex].root; anchor = translation(app.snapshots[app.selIndex].center); return true;
    case App::SelCollider:
        if (app.selIndex < 0 || app.selIndex >= (int)app.colliders.size()) return false;
        if (app.colliders[app.selIndex].linkedMesh >= 0) return false;
        xform = &app.colliders[app.selIndex].xform; anchor = Mat4::identity(); return true;
    case App::SelGroup: {
        // The gizmo sits at the middle of the members; moving it moves all of them (see applyGroupDelta).
        if (app.selIndex < 0 || app.selIndex >= (int)app.groups.size()) return false;
        App::Group& g = app.groups[app.selIndex];
        Vec3 c(0, 0, 0);
        int n = 0;
        for (int m : g.members) {
            App::SelKind k = g.kind == App::GroupMeshes ? App::SelMesh : g.kind == App::GroupLights ? App::SelLight :
                             g.kind == App::GroupColliders ? App::SelCollider : g.kind == App::GroupSnapshots ? App::SelSnapshot : App::SelNone;
            if (k == App::SelNone) return false;
            App::SelKind sk = app.selKind; int si = app.selIndex;
            app.selKind = k; app.selIndex = m;
            Mat4* x = nullptr; Mat4 a;
            bool ok = selectionMatrices(app, x, a);
            app.selKind = sk; app.selIndex = si;
            if (ok) { c += (*x * a).translation(); n++; }
        }
        if (n == 0) return false;
        app.groupXform = translation(c * (1.0f / n) + g.pivotOffset);
        xform = &app.groupXform; anchor = Mat4::identity(); return true;
    }
    case App::SelLight: {
        if (app.selIndex < 0 || app.selIndex >= app.settings.lightCount) return false;
        if (g_lightDragging) { xform = &app.lightXform; anchor = Mat4::identity(); return true; }
        g_lightScaleArmed = false;
        const ExtraLight& l = app.settings.lights[app.selIndex];
        Vec3 d = yawPitchDir(l.yaw, l.pitch);
        Vec3 p = l.type == LightDirectional ? sunHandlePos(app, d) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
        app.lightXform = lightFrame(p, d);
        xform = &app.lightXform; anchor = Mat4::identity(); return true;
    }
    case App::SelStudioLight: {
        LightSettings* ls = studioLight(app, app.selIndex);
        if (!ls) return false;
        if (g_lightDragging) { xform = &app.lightXform; anchor = Mat4::identity(); return true; }
        g_lightScaleArmed = false;
        Vec3 d = yawPitchDir(ls->yaw, ls->pitch) * -1.0f;
        app.lightXform = lightFrame(sunHandlePos(app, d), d);
        xform = &app.lightXform; anchor = Mat4::identity(); return true;
    }
    default: return false;
    }
}
