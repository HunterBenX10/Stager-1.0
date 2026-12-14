// Per-frame evaluation: animation, rig, attachments, physics and the simulation cache.
#include "StagerApp.h"

static size_t simCacheLimit(const App& app) { return (size_t)app.cacheMB << 20; }

static void cacheStore(App& app, int frame) {
    App::SimCache& c = app.simCache;
    if (c.frames.count(frame)) return;
    size_t b = app.physics.stateBytes();
    if (c.bytes + b > simCacheLimit(app)) return;
    app.physics.saveState(c.frames[frame]);
    c.bytes += b;
}

// Animation / pose / physics
static Vec3 characterPivot(const App& app) { return app.modelXform.transformPoint(app.turntablePivot); }

// Animated pose + the character's own transform (+ turntable spin), before physics.
// Settings for drawing: with "lights follow model", the added lights turn with the character too
// Settings for drawing: lights set to follow the model (all of them, or each light's own switch)
// turn with the character
RenderSettings lightsForModel(const App& app, const RenderSettings& in, float turntableDegrees) {
    RenderSettings s = in;
    s.modelYaw = 0;
    const bool all = s.lightsFollowModel;
    s.lightsFollowModel = false;
    bool any = all || s.key.follow || s.fill.follow || s.rim.follow;
    for (int i = 0; i < s.lightCount; i++) any |= s.lights[i].follow;
    if (!any) return s;
    const Mat4& m = app.modelXform;
    float yaw = std::atan2(m.m[0][2], m.m[0][0]) * -180.0f / kPi + turntableDegrees;
    Vec3 piv = characterPivot(app);
    // lights with a place go where the character goes (its move and turn, then the turntable spin);
    // suns only turn
    Mat4 mr = orthoNormal(m);
    Mat4 r = translation(piv) * rotationY(turntableDegrees) * translation(piv * -1.0f) * mr;
    for (LightSettings* l : { &s.key, &s.fill, &s.rim })
        if (all || l->follow) l->yaw += yaw;
    for (int i = 0; i < s.lightCount; i++) {
        ExtraLight& l = s.lights[i];
        if (!all && !l.follow) continue;
        Vec3 p = r.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
        l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
        l.yaw += yaw;
    }
    return s;
}

// Glowing materials light their surroundings in real time: each emissive mesh becomes a point light
// at its current centre, sized like the mesh, coloured by its emission (and emissive map's average).
// Ray tracing lights from the surface itself, so it doesn't need these.
void addGlowLights(App& app, RenderSettings& s) {
    if (s.rayTraced && s.mode == 0) return;
    static std::map<const void*, std::array<float, 3>> avgCache;
    struct Glow { Vec3 pos; float col[3]; float power, size; };
    std::vector<Glow> glows;
    const Scene& sc = app.scene;
    for (const Mesh& m : sc.meshes) {
        if (m.deleted || !m.visible || m.vertices.empty()) continue;
        const Material* em = nullptr;
        for (const MeshPart& p : m.parts) {
            const Material& mt = sc.materials[p.material];
            if (mt.emitLight && mt.emissionMode != 3 && mt.emissiveStrength > 0.01f && (!em || mt.emissiveStrength > em->emissiveStrength)) em = &mt;
        }
        if (!em) continue;
        float col[3] = { em->emissive[0], em->emissive[1], em->emissive[2] };
        int et = em->tex[TexEmissive];
        if (em->useTexture && et >= 0 && et < (int)sc.textures.size() && !sc.textures[et].rgba.empty()) {
            const TextureData& t = sc.textures[et];
            auto it = avgCache.find(t.rgba.data());
            if (it == avgCache.end()) {
                double a[3] = { 0, 0, 0 };
                size_t n = t.rgba.size() / 4, step = std::max<size_t>(1, n / 4096);
                size_t cnt = 0;
                for (size_t i = 0; i < n; i += step, cnt++) for (int c = 0; c < 3; c++) a[c] += t.rgba[i * 4 + c] / 255.0;
                it = avgCache.emplace(t.rgba.data(), std::array<float, 3>{ (float)(a[0] / cnt), (float)(a[1] / cnt), (float)(a[2] / cnt) }).first;
            }
            for (int c = 0; c < 3; c++) col[c] *= it->second[c];
        }
        const Vec3 lc = (m.localMin + m.localMax) * 0.5f;
        const float size = std::max(0.02f, length(m.localMax - m.localMin) * 0.5f);
        Vec3 p(0, 0, 0);
        if (m.skinned && !m.boneNodes.empty()) {
            for (size_t b = 0; b < m.boneNodes.size(); b++) p += (app.nodeWorld[m.boneNodes[b]] * m.geometryToBone[b]).transformPoint(lc);
            p = p * (1.0f / m.boneNodes.size());
        } else p = (m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(app.nodeWorld, m, 0)).transformPoint(lc);
        p = m.userXform.transformPoint(p);
        float lum = col[0] * 0.3f + col[1] * 0.6f + col[2] * 0.1f;
        if (lum <= 0.001f) continue;
        glows.push_back({ p, { col[0], col[1], col[2] }, em->emissiveStrength * lum * size * size, size });
    }
    std::sort(glows.begin(), glows.end(), [](const Glow& a, const Glow& b) { return a.power > b.power; });
    for (const Glow& g : glows) {
        if (s.lightCount >= kMaxExtraLights) break;
        ExtraLight& l = s.lights[s.lightCount++];
        l = ExtraLight();
        snprintf(l.name, sizeof(l.name), "glow");
        l.type = LightOmni;
        l.pos[0] = g.pos.x; l.pos[1] = g.pos.y; l.pos[2] = g.pos.z;
        for (int c = 0; c < 3; c++) l.color[c] = g.col[c];
        // brightness of a glowing patch this size, seen from 1 m (emission x its area)
        l.intensity = g.power / std::max(1e-4f, g.col[0] * 0.3f + g.col[1] * 0.6f + g.col[2] * 0.1f) * 1.5f;
        l.radius = g.size;
        l.range = g.size * 25.0f + 1.5f;
    }
}

// Props attached to joints (keyed parent + offset)
static Mat4 orthoLerp(const Mat4& a, const Mat4& b, float t) {
    Mat4 m = lerp(a, b, t);
    // re-orthonormalise the rotation (keep each axis' length = its scale)
    Vec3 x(m.m[0][0], m.m[1][0], m.m[2][0]), y(m.m[0][1], m.m[1][1], m.m[2][1]);
    float sx = length(x), sy = length(y), sz = length(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    x = normalize(x); Vec3 z = normalize(cross(x, y)); y = cross(z, x);
    for (int r = 0; r < 3; r++) { m.m[r][0] = (&x.x)[r] * sx; m.m[r][1] = (&y.x)[r] * sy; m.m[r][2] = (&z.x)[r] * sz; }
    return m;
}

int attachKeyIndex(const Mesh& m, double frame) {
    int k = 0;
    for (int i = 0; i < (int)m.attachKeys.size(); i++) if (m.attachKeys[i].frame <= frame + 1e-6) k = i;
    return k;
}

Mat4 attachParent(const std::vector<Mat4>& W, int node) { return node >= 0 && node < (int)W.size() ? W[node] : Mat4::identity(); }

Mat4 attachXform(const Mesh& m, const std::vector<Mat4>& W, double frame) {
    const int i = attachKeyIndex(m, frame);
    const Mesh::AttachKey& a = m.attachKeys[i];
    Mat4 off = a.offset;
    if (i + 1 < (int)m.attachKeys.size() && frame > a.frame) {
        const Mesh::AttachKey& b = m.attachKeys[i + 1];
        if (b.node == a.node && b.frame > a.frame) off = orthoLerp(a.offset, b.offset, (float)((frame - a.frame) / (b.frame - a.frame)));
    }
    return attachParent(W, a.node) * off;
}

static void sortAttachKeys(Mesh& m) {
    std::stable_sort(m.attachKeys.begin(), m.attachKeys.end(), [](const Mesh::AttachKey& a, const Mesh::AttachKey& b) { return a.frame < b.frame; });
}

// The key at this frame (made from what's active here if there isn't one)
Mesh::AttachKey& attachKeyAt(Mesh& m, int frame) {
    for (Mesh::AttachKey& k : m.attachKeys) if (k.frame == frame) return k;
    Mesh::AttachKey k = m.attachKeys[attachKeyIndex(m, frame)];
    k.frame = frame;
    m.attachKeys.push_back(k);
    sortAttachKeys(m);
    for (Mesh::AttachKey& q : m.attachKeys) if (q.frame == frame) return q;
    return m.attachKeys.back();
}

// A prop into a socket from this frame: its pivot onto the socket, the socket's axes
void attachToSocket(App& app, int mi, int si, int frame) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size() || si < 0 || si >= (int)g_sockets.size()) return;
    Mesh& m = app.scene.meshes[mi];
    const Socket& so = g_sockets[si];
    if (m.attachKeys.empty()) { Mesh::AttachKey k0; k0.frame = frame; k0.node = -1; k0.offset = m.userXform; m.attachKeys.push_back(k0); }
    Mesh::AttachKey& k = attachKeyAt(m, frame);
    k.node = so.node;
    k.offset = so.offset * translation((m.pivot + m.pivotOffset) * -1.0f);
    m.attachValid = false;
}

// a socket moved: props sitting in it (keys with its old offset) move with it
void socketMoved(App& app, int si, const Mat4& oldOffset) {
    const Socket& so = g_sockets[si];
    for (Mesh& m : app.scene.meshes) for (Mesh::AttachKey& k : m.attachKeys) {
        if (k.node != so.node) continue;
        const Mat4 want = oldOffset * translation((m.pivot + m.pivotOffset) * -1.0f);
        bool same = true;
        for (int r = 0; r < 3 && same; r++) for (int c = 0; c < 4; c++) if (std::fabs(k.offset.m[r][c] - want.m[r][c]) > 1e-4f) { same = false; break; }
        if (same) { k.offset = so.offset * translation((m.pivot + m.pivotOffset) * -1.0f); m.attachValid = false; }
    }
}

static void applyAttachments(App& app, double time, bool live) {
    const double frame = time * std::max(1.0, app.scene.fps);
    const int f = (int)std::lround(frame);
    for (Mesh& m : app.scene.meshes) {
        if (m.attachKeys.empty() || m.deleted) continue;
        if (live && m.attachValid) {
            bool edited = false;
            for (int r = 0; r < 4 && !edited; r++) for (int c = 0; c < 4; c++) if (std::fabs(m.userXform.m[r][c] - m.attachLast.m[r][c]) > 1e-5f) { edited = true; break; }
            if (edited) {
                Mesh::AttachKey& k = attachKeyAt(m, f);
                k.offset = inverse(attachParent(app.nodeWorld, k.node)) * m.userXform;
            }
        }
        m.userXform = attachXform(m, app.nodeWorld, frame);
        m.attachLast = m.userXform;
        m.attachValid = true;
    }
}

RigControlX& rx(int i) { if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size()); return g_rigX[i]; }

void rigExtrasClear() { g_rigX.clear(); g_ctrlZero.clear(); g_rigLook.clear(); g_twists.clear(); g_correctives.clear(); g_rigMulti.clear(); g_curves.clear(); g_curveIKs.clear(); g_curveAttach.clear(); g_curvePaths.clear(); g_curveSel = -1; g_ribbons.clear(); g_spineIKs.clear(); }
// the character a control belongs to is kept in a spare slot of its extras (older rigs: 0 = main)
int ctrlOwner(int i) { return i >= 0 && i < (int)g_rig.controls.size() ? (int)std::lround(rx(i).pad[2]) : -1; }
void setCtrlOwner(int i, int owner) { if (i >= 0 && i < (int)g_rig.controls.size()) rx(i).pad[2] = (float)owner; }

// The view: app.orbit is a working copy of the camera you look through
static OrbitCamera g_pulled;

static OrbitCamera& viewSource(App& app) {
    if (app.viewCam >= 0 && app.viewCam < (int)app.userCameras.size()) return app.userCameras[app.viewCam].orbit;
    app.viewCam = -1;
    return app.perspOrbit;
}

void pushView(App& app) {
    if (g_pulledCam == -2) { viewSource(app) = app.orbit; g_pulled = app.orbit; g_pulledCam = app.viewCam; return; }
    if (g_pulledCam == app.viewCam && std::memcmp(&app.orbit, &g_pulled, sizeof(OrbitCamera)) != 0) viewSource(app) = app.orbit;
}

void pullView(App& app) {
    app.orbit = viewSource(app);
    g_pulled = app.orbit; g_pulledCam = app.viewCam;
}

// Look through a saved camera (i >= 0) or the perspective camera (-1). byHand: you picked it (turns cuts off)
void setViewCam(App& app, int i, bool byHand) {
    pushView(app);
    if (byHand && app.useCuts && !app.cuts.empty()) { app.useCuts = false; showToast(app, "Camera cuts off (you picked a camera) - Timeline > Camera cuts turns them back on"); }
    app.viewCam = (i >= 0 && i < (int)app.userCameras.size()) ? i : -1;
    app.activeCamera = -1;
    app.camAnim = false;
    pullView(app);
}

static int cutCameraAt(const App& app, double t) {
    const int f = (int)std::floor(t * std::max(1.0, app.scene.fps) + 1e-4);
    int best = -100000, cam = -2;
    for (const App::Cut& c : app.cuts) if (c.frame <= f && c.frame > best) { best = c.frame; cam = c.cam; }
    if (cam == -2 && !app.cuts.empty()) {
        best = 1 << 30;
        for (const App::Cut& c : app.cuts) if (c.frame < best) { best = c.frame; cam = c.cam; }
    }
    return cam;
}

void computePose(App& app, double time, float turntableDegrees) {
    pushView(app);
    evalKeys(app, time);
    drivenKeysApply(app);   // driven keys after the animation keys: their drivers may be animated
    if (app.useCuts && !app.cuts.empty()) {
        int cam = cutCameraAt(app, time);
        if (cam >= 1000) { if (cam - 1000 < (int)app.scene.cameras.size()) { app.activeCamera = cam - 1000; app.viewCam = -1; } }
        else { app.activeCamera = -1; app.viewCam = (cam >= 0 && cam < (int)app.userCameras.size()) ? cam : -1; }
    }
    pullView(app);
    app.shakeTime = time;
    app.poseAngle = turntableDegrees;
    app.scene.updateSequence();
    app.scene.evaluate(time, app.nodeWorld);
    Mat4 r = app.modelXform;
    if (turntableDegrees != 0.0f) {
        Vec3 p = characterPivot(app);
        r = translation(p) * rotationY(turntableDegrees) * translation(-p) * r;
    }
    // The main character's own move / turn applies to its nodes; added characters have their own
    // (Scene::extras[k].xform), and the turntable spins the whole stage.
    Mat4 spin = Mat4::identity();
    if (turntableDegrees != 0.0f) { Vec3 p = characterPivot(app); spin = translation(p) * rotationY(turntableDegrees) * translation(-p); }
    const int mainN = app.scene.mainNodeCount();
    for (size_t i = 0; i < app.nodeWorld.size(); i++) app.nodeWorld[i] = ((int)i < mainN ? r : spin) * app.nodeWorld[i];
    rigApply(app, app.nodeWorld);
    ragdollApply(app, time, app.nodeWorld);
    applyAttachments(app, time, !app.job.active && !app.bake.active);
    constraintsApply(app, app.nodeWorld, 2);   // meshes following constraints
    if (app.settings.smear && app.scene.currentClip >= 0) {
        app.scene.evaluate(time - 1.0 / std::max(1.0, app.scene.fps), app.prevNodeWorld);
        for (size_t i = 0; i < app.prevNodeWorld.size(); i++) app.prevNodeWorld[i] = ((int)i < mainN ? r : spin) * app.prevNodeWorld[i];
    } else app.prevNodeWorld.clear();
}

static void growBounds(Vec3& mn, Vec3& mx, const Mat4& m, const Vec3& a, const Vec3& b) {
    for (int c = 0; c < 8; c++) {
        Vec3 p((c & 1) ? b.x : a.x, (c & 2) ? b.y : a.y, (c & 4) ? b.z : a.z);
        p = m.transformPoint(p);
        mn = vmin(mn, p); mx = vmax(mx, p);
    }
}

// Bounds of the live model plus every visible snapshot (used for shadows and framing).
void updateBounds(App& app) {
    app.scene.computeBounds(app.nodeWorld, app.boundsMin, app.boundsMax);
    for (const App::Snapshot& sn : app.snapshots)
        if (sn.visible) growBounds(app.boundsMin, app.boundsMax, sn.root, sn.bmin, sn.bmax);
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    mix(app.modelXform.m, sizeof(app.modelXform.m));
    for (const Scene::ExtraChar& e : app.scene.extras) { mix(e.xform.m, sizeof(e.xform.m)); mix(&e.removed, 1); }
    int clip = app.scene.currentClip; mix(&clip, sizeof clip);
    size_t nm = app.scene.meshes.size(), ns = app.snapshots.size(); mix(&nm, sizeof nm); mix(&ns, sizeof ns);
    for (const Mesh& m : app.scene.meshes) { mix(m.userXform.m, sizeof(m.userXform.m)); mix(&m.visible, 1); mix(&m.deleted, 1); }
    if (h != app.stageKey || app.stageMin.x > app.stageMax.x) { app.stageMin = app.boundsMin; app.stageMax = app.boundsMax; app.stageKey = h; }
    else { app.stageMin = vmin(app.stageMin, app.boundsMin); app.stageMax = vmax(app.stageMax, app.boundsMax); }
}

void simulate(App& app, double dt, bool reset) {
    if (!app.physics.settings.enabled) return;
    if (reset) app.physics.reset(app.scene, app.nodeWorld);
    else app.physics.step(app.scene, app.nodeWorld, dt);
}

int frameOf(const App& app, double t) { return (int)std::lround(t * app.scene.fps); }

// Simulation cache ("bake"): a fingerprint of everything that changes the result
static uint64_t simCacheKey(const App& app) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    auto f = [&](float v) { mix(&v, sizeof v); };
    auto i = [&](int v) { mix(&v, sizeof v); };
    auto m = [&](const Mat4& x) { mix(x.m, sizeof x.m); };
    const PhysicsSettings& p = app.physics.settings;
    i(p.enabled); f(p.gravity); f(p.windStrength); f(p.windDirection); f(p.windTurbulence);
    mix(p.springKeywords, strnlen(p.springKeywords, sizeof p.springKeywords));
    f(p.springStiffness); f(p.springDamping); f(p.springGravity); f(p.springRadius);
    f(p.clothStretch); f(p.clothBend); f(p.clothDamping); f(p.clothThickness); i(p.clothIterations); i(p.clothMaxParticles);
    i(p.bodyColliders); f(p.colliderScale); i(p.groundCollision);
    for (const ClothMeshSettings& c : app.physics.clothMeshes) { i(c.enabled); i(c.colorSet); i(c.channel); i(c.invert); f(c.maxDistance); }
    for (const WiggleSettings& w : app.physics.wiggleMeshes) { i(w.on); f(w.stiffness); f(w.damping); f(w.gravity); }
    for (uint8_t mc : app.physics.meshColliders) i(mc);
    for (const App::Collider& c : app.colliders) { i(c.enabled); i(c.shape); m(c.xform); f(c.radius); f(c.halfLength); i(c.linkedMesh); }
    for (const Mesh& me : app.scene.meshes) { m(me.userXform); i(me.subdivLevel); }
    m(app.modelXform);
    i(app.scene.currentClip);
    i((int)app.scene.meshes.size());
    return h;
}

void clearSimCache(App& app) {
    app.simCache.frames.clear();
    app.simCache.bytes = 0;
    app.simCache.chain = false;
}

// The live simulation for this frame: replay the cache when it has the frame, else simulate (and cache).
void simulateLive(App& app, double dt, bool jumped) {
    PhysicsSettings& ps = app.physics.settings;
    if (!ps.enabled) { clearSimCache(app); return; }
    App::SimCache& c = app.simCache;
    uint64_t key = simCacheKey(app);
    if (key != c.key) { clearSimCache(app); c.key = key; }
    const bool cacheable = !app.turntable && app.scene.currentClip >= 0 && !app.grabbing;
    const int frame = frameOf(app, app.time);
    const int first = frameOf(app, app.scene.timeBegin());
    auto t0 = std::chrono::steady_clock::now();
    bool done = false;
    if (cacheable) {
        auto it = c.frames.find(frame);
        if (it != c.frames.end()) {
            if (app.physics.loadState(it->second, app.scene, app.nodeWorld)) { c.chain = true; c.loaded = frame; done = true; }
            else clearSimCache(app);
        }
    }
    if (!done) {
        if (jumped) {
            simulate(app, dt, true);
            c.chain = frame == first;
        } else {
            // Carry on from a cached frame: step by the time since that frame, not since the last redraw
            if (c.loaded >= 0 && app.playing) {
                double since = app.time - c.loaded / app.scene.fps;
                if (since > 0 && since < 0.5) dt = since;
            }
            simulate(app, dt, false);
            if (app.grabbing || dt <= 0 || !app.playing) c.chain = false;
        }
        c.loaded = -1;
        if (cacheable && c.chain && app.playing) cacheStore(app, frame);
    }
    float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    app.physicsMs = app.physicsMs * 0.9f + ms * 0.1f;
}

void startBake(App& app) {
    if (app.scene.currentClip < 0 || !app.physics.settings.enabled) return;
    clearSimCache(app);
    app.simCache.key = simCacheKey(app);
    App::Bake& b = app.bake;
    b.active = true;
    b.first = frameOf(app, app.scene.timeBegin());
    b.last = frameOf(app, app.scene.timeEnd());
    b.frame = b.first;
    b.savedTime = app.time;
    b.savedPlaying = app.playing;
    app.playing = false;
}

// Simulates the whole clip a slice at a time (so the window stays responsive), storing every frame.
void stepBake(App& app) {
    App::Bake& b = app.bake;
    if (!b.active) return;
    auto t0 = std::chrono::steady_clock::now();
    const double fd = 1.0 / app.scene.fps;
    while (b.frame <= b.last) {
        computePose(app, b.frame * fd, 0.0f);
        simulate(app, fd, b.frame == b.first);
        cacheStore(app, b.frame);
        b.frame++;
        if (app.simCache.bytes >= simCacheLimit(app)) { app.message = "Bake stopped: out of cache memory (lower Cloth resolution)."; b.frame = b.last + 1; }
        if (std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count() > 30.0f) break;
    }
    app.time = std::min(b.frame, b.last) * fd;
    if (b.frame > b.last) {
        b.active = false;
        app.time = b.savedTime;
        app.playing = b.savedPlaying;
        app.simCache.chain = false;
        app.timeJumped = true;
    }
}

// Everything to draw: the live model first, then the snapshots.
std::vector<DrawInstance> buildInstances(App& app, bool includeSnapshots) {
    std::vector<DrawInstance> list;
    DrawInstance live;
    live.nodeWorld = &app.nodeWorld;
    if (!app.prevNodeWorld.empty()) live.prevNodeWorld = &app.prevNodeWorld;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) live.cloth.push_back(app.physics.clothVertices(mi));
    list.push_back(live);
    if (includeSnapshots)
        for (const App::Snapshot& sn : app.snapshots) {
            DrawInstance d;
            d.nodeWorld = sn.visible ? &sn.data->world : nullptr;
            d.root = sn.root;
            for (const auto& c : sn.data->cloth) d.cloth.push_back(c.empty() ? nullptr : &c);
            list.push_back(d);
        }
    return list;
}

void sceneLoaded(App& app) {
    cancelEyedropper();
    app.playStart = app.playEnd = -1;
    app.renderer.uploadScene(app.scene);
    // normal maps: OpenGL or DirectX, read from each map (a saved stage's own setting is restored after this)
    for (Material& m : app.scene.materials) if (m.tex[TexNormal] >= 0) detectNormalMap(app, m, m.tex[TexNormal], false);
    // The demo's ball becomes a normal collider that follows the ball mesh (move it with the gizmo).
    app.colliders.clear();
    app.userCameras.clear();
    app.viewCam = -1; app.cuts.clear(); app.useCuts = true; g_pulledCam = -2;
    app.groups.clear();
    app.multi.clear();
    for (const Scene::Sphere& sp : app.scene.demoColliders) {
        App::Collider c;
        c.name = "Ball collider";
        c.radius = sp.radius;
        c.linkedMesh = app.scene.meshes.empty() ? -1 : 0;
        c.localCenter = sp.center;
        c.xform = translation(sp.center);
        app.colliders.push_back(c);
    }
    app.scene.demoColliders.clear();
    app.physics.setup(app.scene);
    snprintf(app.springKeywordsEdit, sizeof(app.springKeywordsEdit), "%s", app.physics.settings.springKeywords);
    if (app.scene.displayName == "Cloth demo" && app.physics.clothMeshes.size() > 1) app.physics.clothMeshes[1].maxDistance = 5.0f;
    app.snapshots.clear();
    app.modelXform = Mat4::identity();
    app.selKind = App::SelNone; app.selIndex = -1;
    app.time = app.scene.timeBegin();
    app.activeCamera = -1;
    app.turntableAngle = 0;
    app.turntablePivot = Vec3(0, 0, 0);
    computePose(app, app.time, 0);
    updateBounds(app);
    app.turntablePivot = (app.boundsMin + app.boundsMax) * 0.5f;
    app.turntablePivot.y = app.scene.groundHeight;
    frameCamera(app);
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    if (app.exportEnd <= app.exportStart) app.exportEnd = app.exportStart + 119;
    app.playing = app.scene.currentClip >= 0 || app.physics.clothCount() > 0;
    app.exportTurntable = false;   // off by default (Render > 360 turntable turns it on)
    // Joints: shown by default only when the file is just a skeleton.
    app.settings.showJoints = app.scene.meshes.empty();
    app.jointsInRenders = app.scene.meshes.empty();
    app.timeJumped = true;
    snprintf(app.exportName, sizeof(app.exportName), "%s", stemName(app.scene.displayName).c_str());
    app.undoStack.clear(); app.redoStack.clear(); app.undoValid = false;
    app.cleanPending = true; app.geoDirty = false;
    rbResetAll();
    app.retargetReport.clear();
    app.grabbing = false;
}

void clearKeys(App& app) { app.curves.clear(); g_keyApplied.clear(); g_keyAppliedM.clear(); g_keyDirty = true; app.scene.keyRange = 0; g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1; g_rd = Ragdoll(); g_pe.body = -1; app.physics.bodyEdits.clear(); }

void loadFile(App& app, const std::string& path) {
    app.sunAnchorSet = false;
    std::string err;
    clearKeys(app);
    app.renderer.releaseScene();
    if (!app.scene.loadFile(path, err)) {
        app.message = "Could not load:\n" + path + "\n\n" + err;
        app.scene.makeEmpty();
    }
    sceneLoaded(app);
}

void loadDemo(App& app, bool cloth) {
    clearKeys(app);
    app.renderer.releaseScene();
    if (cloth) app.scene.makeClothDemo(); else app.scene.makeDefault();
    sceneLoaded(app);
    if (!cloth) app.playing = false;
}
