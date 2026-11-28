// ============================================================================
// Physics edit mode and ragdoll (included into main.cpp).
// Colliders draw as soft see-through capsules (like Unreal's Physics Asset editor) instead of lines.
// In Edit colliders mode you click one to select it: body capsules get their own size / ends / on-off,
// your colliders get the gizmo. The ragdoll is a particle skeleton (Verlet) with bone lengths,
// angular limits (cones), self collision between body parts, the floor and your colliders.
// ============================================================================

static bool ragdollJointWanted(const std::string& key) {   // the main bones (canonical humanoid names)
    if (key.empty()) return false;
    for (const char* k : { "hips", "spine", "neck", "head", "clavicle", "upperarm", "forearm", "hand", "thigh", "calf", "foot", "toe" })
        if (key.compare(0, std::strlen(k), k) == 0) return true;
    return false;
}
static float defaultLimit(const std::string& key) {
    if (key.rfind("spine", 0) == 0) return 25;
    if (key.rfind("neck", 0) == 0) return 35;
    if (key.rfind("head", 0) == 0) return 40;
    if (key.rfind("clavicle", 0) == 0) return 20;
    if (key.rfind("upperarm", 0) == 0) return 85;
    if (key.rfind("forearm", 0) == 0) return 70;
    if (key.rfind("hand", 0) == 0) return 50;
    if (key.rfind("thigh", 0) == 0) return 70;
    if (key.rfind("calf", 0) == 0) return 70;
    if (key.rfind("foot", 0) == 0) return 35;
    if (key.rfind("toe", 0) == 0) return 25;
    return 30;
}
static void ragdollBuild(App& app) {
    Scene& sc = app.scene;
    g_rd.joints.clear(); g_rd.cache.clear(); g_rd.lastFrame = -1;
    std::map<int, int> idxOfJoint;
    std::vector<int> order;
    for (int j = 0; j < (int)sc.joints.size(); j++) {
        const Joint& J = sc.joints[j];
        if (J.owner != 0) continue;
        if (!ragdollJointWanted(canonicalJointName(J.name))) continue;
        order.push_back(j);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return sc.joints[a].depth < sc.joints[b].depth; });
    for (int j : order) {
        RagdollJoint r;
        r.joint = j;
        for (int p = sc.joints[j].parent; p >= 0; p = sc.joints[p].parent) { auto it = idxOfJoint.find(p); if (it != idxOfJoint.end()) { r.parent = it->second; break; } }
        r.limit = defaultLimit(canonicalJointName(sc.joints[j].name));
        // radius from the body capsule starting at this joint (else a guess from the bone length)
        r.radius = 0.04f;
        for (const Capsule& c : app.physics.bodyCapsules()) if (c.jointA == j) { r.radius = c.radius * app.physics.settings.colliderScale * c.scale; break; }
        idxOfJoint[j] = (int)g_rd.joints.size();
        g_rd.joints.push_back(r);
    }
}
static Vec3 closestSeg(const Vec3& p, const Vec3& a, const Vec3& b) { Vec3 ab = b - a; float l2 = dot(ab, ab); float t = l2 > 1e-12f ? std::clamp(dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f; return a + ab * t; }
static void segSegClosest(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, float& s, float& t) {
    Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    if (a <= 1e-9f && e <= 1e-9f) { s = t = 0; return; }
    if (a <= 1e-9f) { s = 0; t = std::clamp(f / e, 0.0f, 1.0f); return; }
    float c = dot(d1, r);
    if (e <= 1e-9f) { t = 0; s = std::clamp(-c / a, 0.0f, 1.0f); return; }
    float b = dot(d1, d2), den = a * e - b * b;
    s = den != 0 ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
    t = (b * s + f) / e;
    if (t < 0) { t = 0; s = std::clamp(-c / a, 0.0f, 1.0f); }
    else if (t > 1) { t = 1; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
}
// One step of the particle ragdoll (fixed dt)
static void ragdollStep(App& app, std::vector<Vec3>& P, std::vector<Vec3>& prev, float dt) {
    const Scene& sc = app.scene;
    const size_t n = P.size();
    const float g = app.physics.settings.gravity;
    // No point may move faster than this: one bad step can't fling the body into the air
    const float vmax = 14.0f * dt;
    for (size_t i = 0; i < n; i++) {
        Vec3 v = (P[i] - prev[i]) * (1.0f - g_rd.damping);
        float lv = length(v);
        if (lv > vmax) v = v * (vmax / lv);
        prev[i] = P[i];
        P[i] = P[i] + v + Vec3(0, -g * dt * dt, 0);
    }
    // Pairs of bones that already overlap in the start pose (chest and upper arms, hips and thighs) never
    // collide with each other - like Unreal's "disable collision" between touching bodies. Pushing them
    // apart every step pumped energy in and threw the ragdoll in the air.
    std::vector<char> skip;
    if (g_rd.selfCollision) {
        skip.assign(n * n, 0);
        for (size_t i = 0; i < n; i++) {
            int pi = g_rd.joints[i].parent; if (pi < 0) continue;
            for (size_t k = i + 1; k < n; k++) {
                int pk = g_rd.joints[k].parent; if (pk < 0) continue;
                float s, t;
                segSegClosest(g_rd.rest[pi], g_rd.rest[i], g_rd.rest[pk], g_rd.rest[k], s, t);
                Vec3 a = g_rd.rest[pi] + (g_rd.rest[i] - g_rd.rest[pi]) * s, b = g_rd.rest[pk] + (g_rd.rest[k] - g_rd.rest[pk]) * t;
                if (length(a - b) < (g_rd.joints[pi].radius + g_rd.joints[pk].radius) * 1.05f) skip[i * n + k] = 1;
            }
        }
    }
    const float floorY = app.scene.groundHeight;
    std::vector<Capsule> ext;
    for (const App::Collider& c : app.colliders) if (c.enabled) ext.push_back(colliderWorld(app, c));
    for (int it = 0; it < 12; it++) {
        // bones keep their length
        for (size_t i = 0; i < n; i++) {
            int p = g_rd.joints[i].parent;
            if (p < 0) continue;
            float L = length(g_rd.rest[i] - g_rd.rest[p]);
            Vec3 d = P[i] - P[p]; float l = length(d);
            if (l < 1e-6f) continue;
            Vec3 corr = d * ((l - L) / l * 0.5f * g_rd.stiffness);
            P[i] = P[i] - corr; P[p] = P[p] + corr;
        }
        // angular limits: a bone may turn at most `limit` degrees from where its parent bone would carry it
        for (size_t i = 0; i < n; i++) {
            int p = g_rd.joints[i].parent;
            if (p < 0) continue;
            int gp = g_rd.joints[p].parent;
            Vec3 restDir = normalize(g_rd.rest[i] - g_rd.rest[p]);
            Vec3 ref = restDir;
            if (gp >= 0) {   // turn the rest direction by how the parent bone turned
                Vec3 pr = normalize(g_rd.rest[p] - g_rd.rest[gp]), pc = normalize(P[p] - P[gp]);
                Vec3 ax = cross(pr, pc); float sn = length(ax), cs = dot(pr, pc);
                if (sn > 1e-6f) { ax = ax * (1.0f / sn); float a = std::atan2(sn, cs); ref = restDir * std::cos(a) + cross(ax, restDir) * std::sin(a) + ax * dot(ax, restDir) * (1 - std::cos(a)); }
            }
            Vec3 cur = P[i] - P[p]; float L = length(cur);
            if (L < 1e-6f) continue;
            Vec3 cd = cur * (1.0f / L);
            float lim = g_rd.joints[i].limit * g_rd.limitScale * 3.14159265f / 180.0f;
            float ang = std::acos(std::clamp(dot(cd, ref), -1.0f, 1.0f));
            if (ang > lim) {
                Vec3 ax = cross(ref, cd); float sn = length(ax);
                if (sn < 1e-6f) continue;
                ax = ax * (1.0f / sn);
                Vec3 nd = ref * std::cos(lim) + cross(ax, ref) * std::sin(lim);
                Vec3 target = P[p] + nd * L;
                Vec3 corr = (target - P[i]) * 0.5f;   // half each way: turns the bone without pushing the body along
                P[i] = P[i] + corr; P[p] = P[p] - corr;
            }
        }
        // self collision: bones that don't touch push apart
        if (g_rd.selfCollision)
            for (size_t i = 0; i < n; i++) {
                int pi = g_rd.joints[i].parent; if (pi < 0) continue;
                for (size_t k = i + 1; k < n; k++) {
                    int pk = g_rd.joints[k].parent; if (pk < 0) continue;
                    if (pk == (int)i || pi == (int)k || pk == pi || pk == g_rd.joints[pi].parent || pi == g_rd.joints[pk].parent) continue;   // neighbours
                    if (skip[i * n + k]) continue;   // touching from the start
                    float s, t;
                    segSegClosest(P[pi], P[i], P[pk], P[k], s, t);
                    Vec3 a = P[pi] + (P[i] - P[pi]) * s, b = P[pk] + (P[k] - P[pk]) * t;
                    float r = g_rd.joints[pi].radius + g_rd.joints[pk].radius;
                    Vec3 d = a - b; float l = length(d);
                    if (l >= r || l < 1e-6f) continue;
                    Vec3 push = d * ((r - l) / l * 0.25f);
                    P[pi] = P[pi] + push * (1 - s); P[i] = P[i] + push * s;
                    P[pk] = P[pk] - push * (1 - t); P[k] = P[k] - push * t;
                }
            }
        // the floor and your colliders
        for (size_t i = 0; i < n; i++) {
            float r = g_rd.joints[i].radius;
            if (P[i].y < floorY + r) {
                // land, don't bounce: the push out of the floor mustn't become upward speed (Verlet keeps
                // it as velocity otherwise), and the floor grips a little
                P[i].y = floorY + r;
                prev[i].y = P[i].y;
                prev[i].x += (P[i].x - prev[i].x) * 0.3f;
                prev[i].z += (P[i].z - prev[i].z) * 0.3f;
            }
            for (const Capsule& c : ext) {
                Vec3 q = closestSeg(P[i], c.a, c.b); Vec3 d = P[i] - q; float l = length(d), R = c.radius + r;
                if (l < R && l > 1e-6f) { Vec3 np = q + d * (R / l); prev[i] = prev[i] + (np - P[i]); P[i] = np; }   // slide out without a kick
            }
        }
    }
    (void)sc;
}
// rotation that takes frame (a1, a2) onto (b1, b2): first direction exactly, second as near as it can
static Mat4 rotTwo(Vec3 a1, Vec3 a2, Vec3 b1, Vec3 b2) {
    auto frame = [](Vec3 x, Vec3 y) { x = normalize(x); Vec3 z = cross(x, y); if (length(z) < 1e-6f) z = cross(x, std::fabs(x.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0)); z = normalize(z); y = cross(z, x);
        Mat4 m = Mat4::identity(); m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z; m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z; m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z; return m; };
    Mat4 A = frame(a1, a2), B = frame(b1, b2);
    Mat4 At = A; for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) At.m[r][c] = A.m[c][r];
    return B * At;
}
// Puts the simulated points onto the skeleton: each joint turns so its bones point at its children
static void ragdollPose(App& app, const std::vector<Vec3>& P, std::vector<Mat4>& W) {
    const Scene& sc = app.scene;
    nodeOrder(sc);
    const size_t n = g_rd.joints.size();
    std::vector<std::vector<int>> kids(n);
    for (size_t i = 0; i < n; i++) if (g_rd.joints[i].parent >= 0) kids[g_rd.joints[i].parent].push_back((int)i);
    for (size_t i = 0; i < n; i++) {   // parents first (the list is sorted by depth)
        const int node = sc.joints[g_rd.joints[i].joint].node;
        const Mat4& S = g_rd.startPose[node];
        Mat4 R = Mat4::identity();
        Vec3 sp = S.translation();
        if (kids[i].size() >= 2) {
            Vec3 a1 = g_rd.startPose[sc.joints[g_rd.joints[kids[i][0]].joint].node].translation() - sp;
            Vec3 a2 = g_rd.startPose[sc.joints[g_rd.joints[kids[i][1]].joint].node].translation() - sp;
            R = rotTwo(a1, a2, P[kids[i][0]] - P[i], P[kids[i][1]] - P[i]);
        } else if (kids[i].size() == 1) {
            Vec3 a = g_rd.startPose[sc.joints[g_rd.joints[kids[i][0]].joint].node].translation() - sp;
            // keep the twist the parent had: start from its turn, then aim the bone
            Mat4 base = Mat4::identity();
            int p = g_rd.joints[i].parent;
            if (p >= 0) { int pn = sc.joints[g_rd.joints[p].joint].node; base = W[pn] * inverse(g_rd.startPose[pn]); base.m[0][3] = base.m[1][3] = base.m[2][3] = 0; }
            Vec3 ab = base.transformPoint(a) - base.transformPoint(Vec3(0, 0, 0));
            R = rotBetween(ab, P[kids[i][0]] - P[i]) * base;
        } else {   // an end (hand, foot, head): turns with its parent
            int p = g_rd.joints[i].parent;
            if (p >= 0) { int pn = sc.joints[g_rd.joints[p].joint].node; R = W[pn] * inverse(g_rd.startPose[pn]); R.m[0][3] = R.m[1][3] = R.m[2][3] = 0; }
        }
        Mat4 rot = S; rot.m[0][3] = rot.m[1][3] = rot.m[2][3] = 0;
        Mat4 nw = R * rot;
        nw.m[0][3] = P[i].x; nw.m[1][3] = P[i].y; nw.m[2][3] = P[i].z;
        setNodeWorld(sc, W, node, nw);
    }
}
// Live: the ragdoll simulates in real time from the pose it started in (Unreal's Simulate), Ctrl+drag pulls it
struct RagdollLive { bool on = false; std::vector<Vec3> P, prev; int grab = -1; Vec3 target; float depth = 0; };
static RagdollLive g_rl;
static void ragdollApply(App& app, double time, std::vector<Mat4>& W) {
    if (g_rl.on && !g_rd.joints.empty() && !app.job.active) {
        const Scene& sc = app.scene;
        const size_t n = g_rd.joints.size();
        if (g_rl.P.size() != n || g_rd.startPose.size() != W.size()) {   // start from this pose, at rest
            g_rd.startPose = W;
            g_rd.rest.resize(n);
            for (size_t i = 0; i < n; i++) g_rd.rest[i] = W[sc.joints[g_rd.joints[i].joint].node].translation();
            g_rl.P = g_rl.prev = g_rd.rest;
        }
        const float dt = std::clamp(ImGui::GetIO().DeltaTime, 1.0f / 240.0f, 1.0f / 20.0f);
        for (int s = 0; s < 3; s++) {
            if (g_rl.grab >= 0 && g_rl.grab < (int)n) { g_rl.P[g_rl.grab] = g_rl.P[g_rl.grab] + (g_rl.target - g_rl.P[g_rl.grab]) * 0.5f; }
            ragdollStep(app, g_rl.P, g_rl.prev, dt / 3);
        }
        ragdollPose(app, g_rl.P, W);
        app.timeJumped = false;
        return;
    }
    if (!g_rd.on || g_rd.joints.empty()) return;
    const double fps = std::max(1.0, app.scene.fps);
    const int frame = (int)std::floor(time * fps + 1e-6);
    if (frame < g_rd.startFrame) return;
    const Scene& sc = app.scene;
    const size_t n = g_rd.joints.size();
    if (g_rd.cache.empty() || g_rd.startPose.size() != W.size()) {   // the start: the pose at the start frame, moving like the animation was
        std::vector<Mat4> S;
        app.scene.evaluate(g_rd.startFrame / fps, S);
        const int mainN = app.scene.mainNodeCount();
        for (int k = 0; k < (int)S.size() && k < mainN; k++) S[k] = app.modelXform * S[k];
        rigApply(app, S);
        if (S.size() != W.size()) S = W;
        g_rd.startPose = S;
        W = S;
        g_rd.rest.resize(n);
        for (size_t i = 0; i < n; i++) g_rd.rest[i] = S[sc.joints[g_rd.joints[i].joint].node].translation();
        // the frame before (for velocity)
        std::vector<Mat4> before;
        app.scene.evaluate((g_rd.startFrame - 1) / fps, before);
        std::vector<Vec3> prev(n);
        for (size_t i = 0; i < n; i++) { int node = sc.joints[g_rd.joints[i].joint].node; prev[i] = node < (int)before.size() ? (app.modelXform * before[node]).translation() : g_rd.rest[i]; }
        g_rd.cache.clear();
        g_rd.cache[g_rd.startFrame - 1] = prev;
        g_rd.cache[g_rd.startFrame] = g_rd.rest;
    }
    // simulate forward to this frame (cached; scrubbing back just reads the cache)
    int last = g_rd.cache.rbegin()->first;
    const int maxNew = 600;
    for (int f = last + 1, k = 0; f <= frame && k < maxNew; f++, k++) {
        std::vector<Vec3> P = g_rd.cache[f - 1], prev = g_rd.cache.count(f - 2) ? g_rd.cache[f - 2] : P;
        const int sub = 4;
        for (int s = 0; s < sub; s++) ragdollStep(app, P, prev, (float)(1.0 / fps / sub));
        g_rd.cache[f] = P;
    }
    auto it = g_rd.cache.find(frame);
    if (it == g_rd.cache.end()) it = std::prev(g_rd.cache.end());
    ragdollPose(app, it->second, W);
}

// ---- drawing the colliders as soft capsules, and picking them
struct ViewCap { Vec3 a, b; float r; int kind; int index; float depth; bool off; };
static void gatherCaps(App& app, std::vector<ViewCap>& out) {
    out.clear();
    const Scene& sc = app.scene;
    const auto& caps = app.physics.bodyCapsules();
    for (int i = 0; i < (int)caps.size(); i++) {
        const Capsule& c = caps[i];
        if (c.jointA < 0) continue;
        Vec3 a = app.nodeWorld[sc.joints[c.jointA].node].translation();
        Vec3 b = c.jointB >= 0 ? app.nodeWorld[sc.joints[c.jointB].node].translation() : a;
        Vec3 ax = b - a; float l = length(ax); Vec3 d = l > 1e-6f ? ax * (1.0f / l) : Vec3(0, 1, 0);
        a = a - d * c.extA; b = b + d * c.extB;
        out.push_back({ a, b, c.radius * app.physics.settings.colliderScale * c.scale, 0, i, 0, c.off });
    }
    for (int i = 0; i < (int)app.colliders.size(); i++) {
        if (!app.colliders[i].enabled) continue;
        Capsule k = colliderWorld(app, app.colliders[i]);
        out.push_back({ k.a, k.b, k.radius, 1, i, 0, false });
    }
}
static bool physicsOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    const bool showBody = app.physics.settings.showColliders || g_pe.editMode;
    std::vector<ViewCap> caps;
    gatherCaps(app, caps);
    if (!showBody) {   // your own colliders always show (softly); the body ones only when asked
        caps.erase(std::remove_if(caps.begin(), caps.end(), [&](const ViewCap& c) { return c.kind == 0 || app.colliders[c.index].linkedMesh >= 0; }), caps.end());
        if (caps.empty() && !g_rl.on) return false;
    }
    Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out, float& w) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]);
    struct Scr { ImVec2 a, b; float ra, rb; };
    std::vector<Scr> scr(caps.size());
    std::vector<char> ok(caps.size(), 0);
    for (size_t i = 0; i < caps.size(); i++) {
        float wa, wb; ImVec2 ea, eb;
        if (!proj(caps[i].a, scr[i].a, wa) || !proj(caps[i].b, scr[i].b, wb)) continue;
        proj(caps[i].a + right * caps[i].r, ea, wa); proj(caps[i].b + right * caps[i].r, eb, wb);
        scr[i].ra = std::hypot(ea.x - scr[i].a.x, ea.y - scr[i].a.y); scr[i].rb = std::hypot(eb.x - scr[i].b.x, eb.y - scr[i].b.y);
        caps[i].depth = length((caps[i].a + caps[i].b) * 0.5f - cam.position);
        ok[i] = 1;
    }
    std::vector<int> order;
    for (size_t i = 0; i < caps.size(); i++) if (ok[i]) order.push_back((int)i);
    std::sort(order.begin(), order.end(), [&](int x, int y) { return caps[x].depth > caps[y].depth; });
    // hover: inside a capsule's outline on screen (nearest wins)
    const ImVec2 mp = ImGui::GetIO().MousePos;
    int hover = -1;
    if (g_pe.editMode && hovered)
        for (int i : order) {
            const Scr& s = scr[i];
            float vx = s.b.x - s.a.x, vy = s.b.y - s.a.y, l2 = vx * vx + vy * vy;
            float t = l2 > 0 ? std::clamp(((mp.x - s.a.x) * vx + (mp.y - s.a.y) * vy) / l2, 0.0f, 1.0f) : 0;
            float d = std::hypot(s.a.x + vx * t - mp.x, s.a.y + vy * t - mp.y);
            if (d <= s.ra + (s.rb - s.ra) * t) hover = i;   // later (nearer) ones win
        }
    auto hull = [&](ImVec2 c1, float r1, ImVec2 c2, float r2, ImU32 col) {
        float dx = c2.x - c1.x, dy = c2.y - c1.y, L = std::hypot(dx, dy);
        if (L <= std::fabs(r1 - r2) + 0.5f) { if (r1 >= r2) dl->AddCircleFilled(c1, r1, col, 32); else dl->AddCircleFilled(c2, r2, col, 32); return; }
        float phi = std::atan2(dy, dx), al = std::acos(std::clamp((r1 - r2) / L, -1.0f, 1.0f));
        std::vector<ImVec2> pts;
        const int N = 18;
        for (int k = 0; k <= N; k++) { float a = phi + al + (2 * 3.14159265f - 2 * al) * k / N; pts.push_back(ImVec2(c1.x + r1 * std::cos(a), c1.y + r1 * std::sin(a))); }
        for (int k = 0; k <= N; k++) { float a = phi - al + (2 * al) * k / N; pts.push_back(ImVec2(c2.x + r2 * std::cos(a), c2.y + r2 * std::sin(a))); }
        dl->AddConvexPolyFilled(pts.data(), (int)pts.size(), col);
    };
    for (int i : order) {
        const ViewCap& c = caps[i];
        bool sel = (c.kind == 0 && g_pe.body == c.index) || (c.kind == 1 && app.selKind == App::SelCollider && app.selIndex == c.index);
        if (c.off && !sel && !g_pe.editMode) continue;
        ImVec4 col = c.kind == 0 ? ImVec4(0.35f, 0.65f, 1.0f, 1) : ImVec4(1.0f, 0.6f, 0.25f, 1);
        if (c.off) col = ImVec4(0.5f, 0.5f, 0.55f, 1);
        if (sel) col = ImVec4(1.0f, 0.9f, 0.3f, 1);
        float a = (i == hover ? 0.42f : 0.22f) * (c.off ? 0.6f : 1.0f);
        // two layers: the body, and a brighter core (reads as a rounded volume, no outline)
        hull(scr[i].a, scr[i].ra, scr[i].b, scr[i].rb, ImGui::ColorConvertFloat4ToU32(ImVec4(col.x, col.y, col.z, a)));
        hull(scr[i].a, scr[i].ra * 0.55f, scr[i].b, scr[i].rb * 0.55f, ImGui::ColorConvertFloat4ToU32(ImVec4(std::min(1.0f, col.x + 0.25f), std::min(1.0f, col.y + 0.25f), std::min(1.0f, col.z + 0.25f), a * 0.6f)));
    }
    bool used = false;
    // live ragdoll: Ctrl + drag grabs the nearest body point and pulls it
    if (g_rl.on && !g_rl.P.empty()) {
        ImGuiIO& io = ImGui::GetIO();
        auto ray = [&](Vec3& o, Vec3& d) { mouseRay(cam, (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f, o, d); };
        if (hovered && io.KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            float best = 60.0f * ImGui::GetStyle().FontScaleDpi; int bi = -1;
            for (size_t i = 0; i < g_rl.P.size(); i++) { ImVec2 sp; float w; if (proj(g_rl.P[i], sp, w)) { float d = std::hypot(sp.x - mp.x, sp.y - mp.y); if (d < best) { best = d; bi = (int)i; } } }
            if (bi >= 0) { g_rl.grab = bi; g_rl.depth = length(g_rl.P[bi] - cam.position); g_rl.target = g_rl.P[bi]; used = true; }
        }
        if (g_rl.grab >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) { Vec3 o, d; ray(o, d); g_rl.target = o + d * g_rl.depth; used = true;
                ImVec2 a, b; float w; if (proj(g_rl.P[g_rl.grab], a, w) && proj(g_rl.target, b, w)) dl->AddLine(a, b, IM_COL32(255, 220, 80, 230), 2.0f); }
            else g_rl.grab = -1;
        }
    }
    if (g_pe.editMode && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
        if (hover >= 0) {
            if (caps[hover].kind == 0) { g_pe.body = caps[hover].index; app.selKind = App::SelNone; app.selIndex = -1; }
            else { g_pe.body = -1; selectItem(app, App::SelCollider, caps[hover].index); }
            used = true;
        } else if (!ImGuizmo::IsOver()) { g_pe.body = -1; }
    }
    if (hover >= 0) {
        const ViewCap& c = caps[hover];
        if (c.kind == 0) {
            const Capsule& k = app.physics.bodyCapsules()[c.index];
            ImGui::SetTooltip("%s%s%s", app.scene.joints[k.jointA].name.c_str(), k.jointB >= 0 ? " > " : "", k.jointB >= 0 ? app.scene.joints[k.jointB].name.c_str() : "");
        } else ImGui::SetTooltip("%s", app.colliders[c.index].name.c_str());
    }
    return used;
}

// ---- the Physics panel's collider editing and ragdoll sections
static void physicsEditPanel(App& app) {
    Physics& ph = app.physics;
    if (beginSection("Collider edit mode")) {
        if (lCheckbox("Edit colliders", &g_pe.editMode)) { if (g_pe.editMode) ph.settings.showColliders = true; else g_pe.body = -1; }
        helpMarker("Shows the colliders as see-through capsules: click one to select it. Body capsules (blue) are edited\nhere; your colliders (orange) get the move / turn / scale gizmo.");
        const auto& caps = ph.bodyCapsules();
        if (g_pe.body >= 0 && g_pe.body < (int)caps.size()) {
            const Capsule& c = caps[g_pe.body];
            std::pair<int, int> key{ c.jointA, c.jointB };
            Physics::BodyEdit e = ph.bodyEdits.count(key) ? ph.bodyEdits[key] : Physics::BodyEdit{};
            ImGui::Text("%s%s%s", app.scene.joints[c.jointA].name.c_str(), c.jointB >= 0 ? " > " : "", c.jointB >= 0 ? app.scene.joints[c.jointB].name.c_str() : "");
            bool ch = false;
            bool on = !e.off;
            ch |= lCheckbox("Collides", &on); e.off = !on;
            ch |= lSliderFloat("Radius", &e.scale, 0.2f, 3.0f, "%.2fx");
            helpMarker("Thicker or thinner than the automatic fit (the skin around the bone).");
            ch |= lSliderFloat("Start", &e.extA, -0.2f, 0.2f, "%.3f m");
            ch |= lSliderFloat("End", &e.extB, -0.2f, 0.2f, "%.3f m");
            helpMarker("Push each end out (+) or pull it in (-) along the bone.");
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton("Reset")) { ph.bodyEdits.erase(key); ph.markDirty(); }
            if (ch) { ph.bodyEdits[key] = e; ph.applyBodyEdits(); ph.markDirty(); }
        } else if (g_pe.editMode) ImGui::TextDisabled("Click a capsule in the viewport.");
        endSection();
    }
    if (beginSection("Bodies (bones and capsules)", false)) {
        // Unreal's Skeleton Tree for a physics asset: every capsule on its bones, click to select, tick to collide
        const auto& caps = ph.bodyCapsules();
        std::vector<int> order(caps.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
        auto depthOf = [&](int i) { return caps[i].jointA >= 0 ? app.scene.joints[caps[i].jointA].depth : 0; };
        std::sort(order.begin(), order.end(), [&](int a, int b) { return depthOf(a) < depthOf(b) || (depthOf(a) == depthOf(b) && a < b); });
        ImGui::BeginChild("##bodies", ImVec2(0, ImGui::GetFontSize() * 12), ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##bt", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Bone", ImGuiTableColumnFlags_WidthStretch, 3.0f);
            ImGui::TableSetupColumn("Radius", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
            ImGui::TableHeadersRow();
            for (int i : order) {
                const Capsule& c = caps[i];
                if (c.jointA < 0) continue;
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                std::string nm = app.scene.joints[c.jointA].name + (c.jointB >= 0 ? " > " + app.scene.joints[c.jointB].name : std::string());
                ImGui::Indent(std::min(depthOf(i), 12) * 6.0f);
                if (ImGui::Selectable(nm.c_str(), g_pe.body == i)) { g_pe.body = i; g_pe.editMode = true; ph.settings.showColliders = true; app.selKind = App::SelNone; app.selIndex = -1; }
                ImGui::Unindent(std::min(depthOf(i), 12) * 6.0f);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f cm", c.radius * ph.settings.colliderScale * c.scale * 100.0f);
                ImGui::TableNextColumn();
                bool on = !c.off;
                if (ImGui::Checkbox("##on", &on)) { std::pair<int, int> key{ c.jointA, c.jointB }; Physics::BodyEdit e = ph.bodyEdits.count(key) ? ph.bodyEdits[key] : Physics::BodyEdit{}; e.off = !on; ph.bodyEdits[key] = e; ph.applyBodyEdits(); ph.markDirty(); }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::TextDisabled("%zu capsules (fingers and correctives share their main bone's).", caps.size());
        endSection();
    }
    if (beginSection("Ragdoll", false)) {
        {
            const bool live = g_rl.on;
            if (live) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.55f, 0.25f, 1));
            if (ImGui::Button(live ? "Stop simulating" : "Simulate (live)", ImVec2(-FLT_MIN, 0))) {
                g_rl = RagdollLive(); g_rl.on = !live;
                if (g_rl.on) { ragdollBuild(app); app.playing = false; }
                app.timeJumped = true;
            }
            if (live) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Like Unreal's Simulate: the character drops as a ragdoll right now, in real time.\nCtrl + drag a body part in the viewport to pull it around.");
        }
        if (ImGui::Checkbox("Ragdoll from frame", &g_rd.on)) { if (g_rd.on && g_rd.joints.empty()) ragdollBuild(app); g_rd.cache.clear(); app.timeJumped = true; }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
        if (ImGui::DragInt("##rdstart", &g_rd.startFrame, 0.3f, 0, 100000)) { g_rd.cache.clear(); app.timeJumped = true; }
        ImGui::SameLine();
        if (ImGui::SmallButton("This frame")) { g_rd.startFrame = frameOf(app, app.time); g_rd.cache.clear(); app.timeJumped = true; }
        helpMarker("From this frame on, the body goes limp and falls (Unreal-style ragdoll): bones keep their length, joints\nbend only within their limits, body parts push each other away, and it lands on the floor and your colliders.\nEarlier frames play the animation; it falls with the speed the animation had.");
        bool ch = false;
        ch |= lCheckbox("Self collision", &g_rd.selfCollision);
        ch |= lSliderFloat("Limits", &g_rd.limitScale, 0.2f, 2.0f, "%.2fx");
        helpMarker("All angular limits at once: lower = stiffer joints, higher = floppier.");
        ch |= lSliderFloat("Damping", &g_rd.damping, 0.0f, 0.2f, "%.3f");
        if (ImGui::TreeNode("Angular limits (per joint)")) {
            for (RagdollJoint& r : g_rd.joints) {
                ImGui::PushID(r.joint);
                ch |= lSliderFloat(app.scene.joints[r.joint].name.c_str(), &r.limit, 0.0f, 180.0f, "%.0f deg");
                ImGui::PopID();
            }
            if (ImGui::SmallButton("Defaults")) { ragdollBuild(app); ch = true; }
            ImGui::TreePop();
        }
        if (ch) { g_rd.cache.clear(); app.timeJumped = true; }
        ImGui::TextDisabled("%zu bodies. Play or scrub from frame %d to see it fall.", g_rd.joints.size(), g_rd.startFrame);
        endSection();
    }
}

// ---- Cameras in the viewport: a small camera body (frustum) for every FBX camera and saved view you aren't looking through
static void cameraOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam) {
    Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    const float size = std::max(0.05f, length(app.boundsMax - app.boundsMin) * 0.08f);
    const float aspect = (float)app.viewportW / std::max(1, app.viewportH);
    auto drawCam = [&](const CameraView& cv, const char* name, ImU32 col) {
        Mat4 iv = inverse(cv.view);
        Vec3 pos = iv.translation();
        Vec3 r(iv.m[0][0], iv.m[1][0], iv.m[2][0]), u(iv.m[0][1], iv.m[1][1], iv.m[2][1]), f(-iv.m[0][2], -iv.m[1][2], -iv.m[2][2]);
        float h = std::tan(cv.fovY * 0.5f) * size, w = h * aspect;
        Vec3 c[4] = { pos + f * size + r * w + u * h, pos + f * size - r * w + u * h, pos + f * size - r * w - u * h, pos + f * size + r * w - u * h };
        ImVec2 p0, pc[4];
        if (!proj(pos, p0)) return;
        for (int k = 0; k < 4; k++) if (!proj(c[k], pc[k])) return;
        for (int k = 0; k < 4; k++) { dl->AddLine(p0, pc[k], col, 1.3f); dl->AddLine(pc[k], pc[(k + 1) % 4], col, 1.3f); }
        ImVec2 top; if (proj(pos + f * size + u * (h * 1.6f), top)) dl->AddTriangleFilled(ImVec2(top.x, top.y - 4), ImVec2(top.x - 5, top.y + 3), ImVec2(top.x + 5, top.y + 3), col);   // which way is up
        dl->AddText(ImVec2(p0.x + 6, p0.y - 16), col, name);
    };
    const int keepActive = app.activeCamera;
    const OrbitCamera keepOrbit = app.orbit;
    for (int i = 0; i < (int)app.scene.cameras.size(); i++) {
        if (i == keepActive) continue;
        app.activeCamera = i;
        CameraView cv = buildCamera(app, aspect);
        drawCam(cv, app.scene.cameras[i].name.c_str(), IM_COL32(200, 200, 210, 200));
    }
    app.activeCamera = -1;
    for (int i = 0; i < (int)app.userCameras.size(); i++) {
        app.orbit = app.userCameras[i].orbit;
        CameraView cv = buildCamera(app, aspect);
        drawCam(cv, app.userCameras[i].name.c_str(), app.selKind == App::SelCamera && app.selIndex == i ? IM_COL32(255, 200, 60, 255) : IM_COL32(170, 210, 255, 210));
    }
    app.activeCamera = keepActive;
    app.orbit = keepOrbit;
}
