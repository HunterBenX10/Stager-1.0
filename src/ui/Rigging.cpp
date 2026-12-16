#include <unordered_map>
#include <atomic>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// Rig controls, constraints, IK and skin binding.
#include "StagerApp.h"

static void rigControlsPanel(App& app);
struct RigSpineIK;
static void spineSwitch(App& app, const RigSpineIK& sp, bool toFK, bool match);
static void spineMatch(App& app, const RigSpineIK& sp, bool fkSet);
static void correctivesPanel(App& app, int pickedNode);
static void addControlPanel(App& app);
static void quickAutoRigPanel(App& app);
static void bakeToRigPanel(App& app);
static void riggingDisplay(App& app);

// Rigging Toolkit: bind a mesh to the skeleton, paint skin weights
// (Maya: Replace / Add / Scale / Smooth), flood, prune, normalize and mirror weights.
static char g_rigFilter[64] = "";

static float g_bindFalloff = 4.0f;

static int g_bindMaxInf = 4;
static int continuingChild(const Scene& sc, const std::vector<Mat4>& W, int node);
static int g_bindSmooth = 8;      // passes of smoothing over the surface
static bool g_bindHeat = true;    // heat map (Blender's automatic weights / bone heat): weights spread over the surface
static int g_bindOneJoint = -1;
static bool g_matchOnSwitch = false;   // IK / FK switches snap the set switched to onto the pose (else each set keeps its own)
static float g_pelvisFade = 0.6f, g_pelvisTo2 = 1.0f;   // where the pelvis weight starts fading out above the hips (x the first spine joint's height)
static float g_corRadius = 2.6f, g_corShare = 0.55f;
static bool g_twistKeepsEnd = true;
static bool g_chestNoClav = false;
static float g_pelvisReach = 1.0f;   // a file's own correctives: patch radius (x its distance to its joint) and share
static std::vector<char> g_bindMask;   // Bind to: these joints only (by joint index; empty = all)
static bool g_bindChecked = false;   // a prop / accessory: every point on this one joint (a joint index), -1 = closest bones

static int g_mirrorDir = 0;

// World position of every joint of the main character (current pose)
static Vec3 jointWorld(App& app, int node) { return node >= 0 && node < (int)app.nodeWorld.size() ? app.nodeWorld[node].translation() : Vec3(0, 0, 0); }

static float segDist(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 ab = b - a; float l2 = dot(ab, ab);
    float t = l2 > 1e-12f ? std::clamp(dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return length(p - (a + ab * t));
}

// Heat map weights (Baran & Popovic's bone heat, Blender's automatic weights): each joint's weight is heat
// spreading over the surface from where that joint is the nearest bone, so it follows the shape (it doesn't jump
// across a gap from one thigh to the other, or from the arm into the ribs). Solves (L + A H) w = A H p per joint:
// L the cotangent Laplacian of the welded surface, A the area around each point, H = 1 / (distance to the nearest
// bone)^2, p = 1 where this joint is the nearest. Conjugate gradients, joints spread over the CPU's cores.
namespace {
struct HeatSys {
    int n = 0;
    std::vector<int> rs, col;      // CSR off-diagonals
    std::vector<float> val, diag;  // matrix = diag + off-diagonals
    std::vector<float> ah;         // A * H per point
    std::vector<int> nearestJ;     // the nearest joint per point
    std::vector<int> joints;       // joints to solve
    std::vector<std::vector<float>> result;   // per joint (same order), per point
    std::atomic<int> next{ 0 };
};
void heatSolveOne(HeatSys& S, int k) {
    const int n = S.n, J = S.joints[k];
    std::vector<float> b(n, 0.0f), x(n, 0.0f), r(n), z(n), pd(n), Ap(n);
    double bn = 0;
    for (int i = 0; i < n; i++) if (S.nearestJ[i] == J) { b[i] = S.ah[i]; x[i] = 1.0f; bn += (double)b[i] * b[i]; }
    if (bn <= 0) { S.result[k].assign(n, 0.0f); return; }
    auto mul = [&](const std::vector<float>& v, std::vector<float>& out) {
        for (int i = 0; i < n; i++) {
            float acc = S.diag[i] * v[i];
            for (int e = S.rs[i]; e < S.rs[i + 1]; e++) acc += S.val[e] * v[S.col[e]];
            out[i] = acc;
        }
    };
    mul(x, Ap);
    double rz = 0;
    for (int i = 0; i < n; i++) { r[i] = b[i] - Ap[i]; z[i] = r[i] / S.diag[i]; pd[i] = z[i]; rz += (double)r[i] * z[i]; }
    const double tol2 = 1e-10 * bn;
    for (int it = 0; it < 800; it++) {
        double rr = 0;
        for (int i = 0; i < n; i++) rr += (double)r[i] * r[i];
        if (rr < tol2) break;
        mul(pd, Ap);
        double pAp = 0;
        for (int i = 0; i < n; i++) pAp += (double)pd[i] * Ap[i];
        if (pAp <= 0) break;
        const float a = (float)(rz / pAp);
        for (int i = 0; i < n; i++) { x[i] += a * pd[i]; r[i] -= a * Ap[i]; }
        double rz2 = 0;
        for (int i = 0; i < n; i++) { z[i] = r[i] / S.diag[i]; rz2 += (double)r[i] * z[i]; }
        const float beta = (float)(rz2 / std::max(rz, 1e-300));
        rz = rz2;
        for (int i = 0; i < n; i++) pd[i] = z[i] + beta * pd[i];
    }
    for (float& v : x) v = std::clamp(v, 0.0f, 1.0f);
    S.result[k] = std::move(x);
}
DWORD WINAPI heatWorker(LPVOID p) {
    HeatSys& S = *(HeatSys*)p;
    for (int k; (k = S.next.fetch_add(1)) < (int)S.joints.size();) heatSolveOne(S, k);
    return 0;
}
void heatSolveAll(HeatSys& S) {
    S.result.assign(S.joints.size(), {});
    SYSTEM_INFO si; GetSystemInfo(&si);
    const int nt = std::clamp((int)si.dwNumberOfProcessors, 1, 16);
    std::vector<HANDLE> th;
    for (int t = 1; t < nt; t++) { HANDLE h = CreateThread(nullptr, 0, heatWorker, &S, 0, nullptr); if (h) th.push_back(h); }
    heatWorker(&S);
    if (!th.empty()) WaitForMultipleObjects((DWORD)th.size(), th.data(), TRUE, INFINITE);
    for (HANDLE h : th) CloseHandle(h);
}
}

// Bind Skin (Maya: Bind Skin, closest distance): each point takes its nearest bones, by distance to the
// bone segments (a joint owns the segments to its children), falloff^-power, top N, normalized.
bool bindSkin(App& app, int mi) {
    Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.meshes.size()) return false;
    Mesh& m = sc.meshes[mi];
    if (m.skinned) { app.message = "That mesh is already skinned. Paint its weights instead."; return false; }
    // the mesh's own character's skeleton (an added character's mesh binds to that character)
    const int owner = std::max(0, m.owner);
    std::vector<int> js;
    for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].owner == owner && sc.joints[j].node >= 0) js.push_back(j);
    if (js.empty()) { app.message = "There's no skeleton to bind to. Import a character (or a skeleton), or build one in the Rig Builder."; return false; }
    pushGeoUndo(app, mi, "Bind skin");
    if (m.subdivLevel > 0 || !m.baseVertices.empty()) {
        m.subdivLevel = 0; sc.applySubdivision(mi);
        m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
    }
    std::vector<Vec3> wp;
    restPositions(app, mi, wp);
    // Linear blend skinning, the way a game rig wants it: each joint owns its bone (twist joints split their
    // bone into slices), sharp falloff by distance, then smoothed over the surface (so weight doesn't jump
    // across to a nearby limb), corrective joints take a share around them, then at most 4 influences,
    // tiny weights pruned, normalized.
    struct Seg { int joint; Vec3 a, b; };
    std::vector<Seg> segs;
    std::set<int> jsSet(js.begin(), js.end());
    auto nameOf = [&](int j) { return sc.nodeNames[sc.joints[j].node]; };
    auto has = [&](int j, const char* t) { return nameOf(j).find(t) != std::string::npos; };
    std::set<int> corJ, segDone;
    for (const RigCorrective& cr : g_correctives) for (int j : js) if (sc.joints[j].node == cr.node) corJ.insert(j);
    for (int j : js) if (has(j, "_cor")) corJ.insert(j);
    // a skeleton's carrier at the top (Unreal's root on the floor, an armature / reference joint) never takes
    // skin: its bone up to the pelvis runs through the crotch and would pull the hips' and thighs' weight to it
    auto lowerName = [&](int j) { std::string l = nameOf(j); for (char& ch : l) ch = (char)std::tolower((unsigned char)ch); return l; };
    auto isCarrier = [&](int j) {
        const std::string l = lowerName(j);
        if (l.find("pelvis") != std::string::npos || l.find("hips") != std::string::npos) return false;
        const int p = sc.joints[j].parent;
        const bool top = p < 0 || !jsSet.count(p);
        if (!top) return false;
        if (l == "root" || l.find("_root") != std::string::npos || l.find("root_") != std::string::npos || l.find("armature") != std::string::npos || l.find("reference") != std::string::npos) return true;
        // any top joint whose child is the pelvis / hips carries the skeleton
        for (int c : js) if (sc.joints[c].parent == j) { const std::string lc = lowerName(c); if (lc.find("pelvis") != std::string::npos || lc.find("hips") != std::string::npos) return true; }
        return false;
    };
    for (int j : js) {
        if (corJ.count(j) || has(j, "_end") || segDone.count(j) || isCarrier(j)) continue;
        const Vec3 a = jointWorld(app, sc.joints[j].node);
        std::vector<int> mains, twists;
        for (int c : js) if (sc.joints[c].parent == j && !corJ.count(c) && !has(c, "_end")) (has(c, "twist") ? twists : mains).push_back(c);
        // the pelvis owns the hips and seat, not the waist: its bone to the spine is left out, so the belly and
        // lower back go to spine_01 (it keeps its bones out to the thighs)
        {
            std::string lj = nameOf(j); for (char& ch : lj) ch = (char)std::tolower((unsigned char)ch);
            if ((lj.find("pelvis") != std::string::npos || lj.find("hips") != std::string::npos) && lj.find("twist") == std::string::npos) {
                std::vector<int> keep;
                for (int c : mains) { std::string lc = nameOf(c); for (char& ch : lc) ch = (char)std::tolower((unsigned char)ch); if (lc.find("spine") == std::string::npos) keep.push_back(c); }
                if (!keep.empty()) mains.swap(keep);
            }
        }
        // the top of the spine owns the ribcage, not the shoulders: its bones out to the clavicles are left out
        // (the clavicles take the shoulder tops, the spine below the chest)
        if (g_chestNoClav && has(j, "spine")) {
            std::vector<int> keep;
            for (int c : mains) { std::string lc = nameOf(c); for (char& ch : lc) ch = (char)std::tolower((unsigned char)ch);
                if (lc.find("clavicle") == std::string::npos && lc.find("shoulder") == std::string::npos) keep.push_back(c); }
            if (!keep.empty()) mains.swap(keep);
        }
        // end joints still end the bone (head_end, toe_end, finger tips)
        std::vector<int> ends;
        for (int c : js) if (sc.joints[c].parent == j && has(c, "_end")) ends.push_back(c);
        if (mains.empty() && !ends.empty()) mains = ends;
        bool any = false;
        const bool isPelvis = [&] { std::string l = nameOf(j); for (char& ch : l) ch = (char)std::tolower((unsigned char)ch);
            return (l.find("pelvis") != std::string::npos || l.find("hips") != std::string::npos) && l.find("twist") == std::string::npos; }();
        for (int c : mains) {
            Vec3 e = jointWorld(app, sc.joints[c].node);
            // the pelvis's bones to the thighs stop part way: the hip sockets and the tops of the legs are the thighs'
            if (isPelvis) e = a + (e - a) * g_pelvisReach;
            const Vec3 d = e - a;
            const float L2 = dot(d, d);
            // twist joints lying along this bone: the bone is cut into slices, one per joint
            std::vector<std::pair<float, int>> along;
            for (int t : twists) {
                if (segDone.count(t) || L2 < 1e-12f) continue;
                const Vec3 p = jointWorld(app, sc.joints[t].node);
                const float u = dot(p - a, d) / L2;
                if (u > 0.02f && u < 0.98f && length(p - (a + d * u)) < 0.15f * std::sqrt(L2)) along.push_back({ u, t });
            }
            std::sort(along.begin(), along.end());
            // an upper arm / thigh (its twist joints hold the shoulder / hip still): the slice at the shoulder
            // belongs to the first twist joint, the next to the next, and the one at the elbow to the bone
            // itself - so rolling the arm turns the elbow end and fades out toward the shoulder (like Unreal's
            // upperarm_twist_01 at the top). A forearm / shin: the bone at the elbow, the twists toward the wrist.
            const bool holdsTop = has(j, "upperarm") || has(j, "UpperArm") || has(j, "thigh") || has(j, "Thigh") || has(j, "UpLeg");
            if (holdsTop && !along.empty()) {
                Vec3 from = a;
                for (size_t q = 0; q < along.size(); q++) {
                    const Vec3 p = jointWorld(app, sc.joints[along[q].second].node);
                    segs.push_back({ along[q].second, from, p }); from = p; segDone.insert(along[q].second);
                }
                // the slice at the knee / elbow: the last twist joint's (Unreal-style rigs - Jigsaw, the Rig
                // builder's - weight the bone itself nowhere: its twists, its children, carry all of it)
                segs.push_back({ g_twistKeepsEnd ? along.back().second : j, from, e });
            } else {
                int owner = j; Vec3 from = a;
                for (auto& [u, t] : along) { const Vec3 p = jointWorld(app, sc.joints[t].node); segs.push_back({ owner, from, p }); owner = t; from = p; segDone.insert(t); }
                segs.push_back({ owner, from, e });
            }
            any = true;
        }
        if (!any) {
            // a last joint with nothing after it (a fingertip's last knuckle, Jigsaw-style): its bone runs on the
            // way its parent's points, about as long as the parent's, so the tip is its own
            const int pj = sc.joints[j].parent;
            if (pj >= 0 && jsSet.count(pj) && !corJ.count(pj)) {
                const Vec3 pa = jointWorld(app, sc.joints[pj].node);
                const Vec3 d = a - pa;
                const float L = length(d);
                if (L > 1e-5f) { segs.push_back({ j, a, a + d * 0.85f }); continue; }
            }
            segs.push_back({ j, a, a });
        }
    }
    for (int t : js) if (!segDone.count(t) && !corJ.count(t) && has(t, "twist")) { const Vec3 p = jointWorld(app, sc.joints[t].node); segs.push_back({ t, p, p }); }
    if (segs.empty()) { app.message = "No joints to bind to."; return false; }
    // a prop (sword, hat, backpack...): rides on one joint, all of it
    if (g_bindChecked && !g_bindMask.empty() && g_bindOneJoint < 0) {
        // only the ticked joints take weight (their segments run to their children all the same)
        std::vector<Seg> keep;
        for (const Seg& sg : segs) if (sg.joint < (int)g_bindMask.size() && g_bindMask[sg.joint]) keep.push_back(sg);
        if (keep.empty()) { app.message = "None of the ticked joints is on this character."; return false; }
        segs.swap(keep);
    }
    if (g_bindOneJoint >= 0 && jsSet.count(g_bindOneJoint)) { segs.clear(); segs.push_back({ g_bindOneJoint, jointWorld(app, sc.joints[g_bindOneJoint].node), jointWorld(app, sc.joints[g_bindOneJoint].node) }); }
    const int nV = (int)m.vertices.size();
    // left / right: a point clearly on one side never takes a joint clearly on the other
    // (legs of pants, the inner thighs, hands near the hips - parts that sit close across the middle)
    float midX = 0, Hc = 0;
    {
        float lo = 1e30f, hi = -1e30f, sx = 0; int n = 0;
        for (int j : js) { const Vec3 p = jointWorld(app, sc.joints[j].node); lo = std::min(lo, p.y); hi = std::max(hi, p.y); }
        Hc = std::max(1e-3f, hi - lo);
        int pel = -1;
        for (int j : js) { const std::string& nm = nameOf(j); if (nm.find("pelvis") != std::string::npos || nm.find("hips") != std::string::npos || nm.find("Hips") != std::string::npos) { pel = j; break; } }
        if (pel >= 0) midX = jointWorld(app, sc.joints[pel].node).x;
        else { for (int j : js) { sx += jointWorld(app, sc.joints[j].node).x; n++; } midX = n ? sx / n : 0; }
    }
    auto acrossMid = [&](const Vec3& p, int j) {
        const float pv = p.x - midX, jv = jointWorld(app, sc.joints[j].node).x - midX;
        return std::fabs(pv) > 0.004f * Hc && std::fabs(jv) > 0.03f * Hc && pv * jv < 0;
    };
    typedef std::vector<std::pair<int, float>> Wts;   // (joint, weight)
    auto topK = [](Wts& w, int k) {
        std::sort(w.begin(), w.end(), [](auto& x, auto& y) { return x.second > y.second; });
        if ((int)w.size() > k) w.resize(k);
    };
    // points shared across UV seams are one point (welded)
    std::vector<int> weld(nV);
    int nW = 0;
    {
        std::map<std::array<int64_t, 3>, int> cell;
        Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        for (const Vec3& p : wp) { lo = Vec3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)); hi = Vec3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)); }
        const float q = std::max(1e-6f, length(hi - lo) * 1e-6f);
        for (int v = 0; v < nV; v++) {
            std::array<int64_t, 3> k = { (int64_t)std::llround(wp[v].x / q), (int64_t)std::llround(wp[v].y / q), (int64_t)std::llround(wp[v].z / q) };
            auto it = cell.find(k);
            if (it == cell.end()) it = cell.emplace(k, nW++).first;
            weld[v] = it->second;
        }
    }
    std::vector<int> firstV(nW, -1);
    for (int v = 0; v < nV; v++) if (firstV[weld[v]] < 0) firstV[weld[v]] = v;
    std::vector<std::vector<int>> adj(nW);
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
        for (int e = 0; e < 3; e++) {
            const int a = weld[m.indices[t + e]], b2 = weld[m.indices[t + (e + 1) % 3]];
            if (a != b2) { adj[a].push_back(b2); adj[b2].push_back(a); }
        }
    for (auto& l : adj) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }
    auto normalizeW = [](Wts& w) { float s = 0; for (auto& p : w) s += p.second; if (s > 0) for (auto& p : w) p.second /= s; };
    std::vector<Wts> Wd(nW);
    const bool heat = g_bindHeat && g_bindOneJoint < 0 && segs.size() > 1;
    if (heat) {
        HeatSys S;
        S.n = nW;
        std::vector<Vec3> P(nW);
        for (int v = 0; v < nW; v++) P[v] = wp[firstV[v]];
        // the nearest bone per point (never one across the middle) and its distance
        std::vector<float> dmin(nW, 1e30f);
        S.nearestJ.assign(nW, -1);
        for (int v = 0; v < nW; v++) {
            for (const Seg& sg : segs) {
                if (acrossMid(P[v], sg.joint)) continue;
                const float d = segDist(P[v], sg.a, sg.b);
                if (d < dmin[v]) { dmin[v] = d; S.nearestJ[v] = sg.joint; }
            }
            if (S.nearestJ[v] < 0) for (const Seg& sg : segs) { const float d = segDist(P[v], sg.a, sg.b); if (d < dmin[v]) { dmin[v] = d; S.nearestJ[v] = sg.joint; } }
        }
        // cotangent weights and areas (negative cotangents - obtuse triangles - clamped to 0)
        std::vector<float> area(nW, 0.0f);
        std::unordered_map<uint64_t, float> ew;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
            const int id[3] = { weld[m.indices[t]], weld[m.indices[t + 1]], weld[m.indices[t + 2]] };
            if (id[0] == id[1] || id[1] == id[2] || id[0] == id[2]) continue;
            const Vec3 cr = cross(P[id[1]] - P[id[0]], P[id[2]] - P[id[0]]);
            const float a2 = length(cr);
            if (a2 < 1e-14f) continue;
            for (int k = 0; k < 3; k++) area[id[k]] += a2 / 6.0f;
            for (int k = 0; k < 3; k++) {
                const int o = id[k], i = id[(k + 1) % 3], j = id[(k + 2) % 3];
                const Vec3 e1 = P[i] - P[o], e2 = P[j] - P[o];
                const float cot = dot(e1, e2) / std::max(length(cross(e1, e2)), 1e-12f);
                const uint64_t key = i < j ? ((uint64_t)i << 32 | (uint32_t)j) : ((uint64_t)j << 32 | (uint32_t)i);
                ew[key] += 0.5f * std::max(cot, 0.0f);
            }
        }
        float meanA = 0; int na = 0;
        for (float a : area) if (a > 0) { meanA += a; na++; }
        meanA = na ? meanA / na : 1e-6f;
        std::vector<std::vector<std::pair<int, float>>> rows(nW);
        S.diag.assign(nW, 0.0f);
        for (auto& [key, w] : ew) {
            if (w <= 0) continue;
            const int i = (int)(key >> 32), j = (int)(key & 0xffffffffu);
            rows[i].push_back({ j, -w }); rows[j].push_back({ i, -w });
            S.diag[i] += w; S.diag[j] += w;
        }
        S.ah.resize(nW);
        for (int v = 0; v < nW; v++) {
            const float A = area[v] > 0 ? area[v] : meanA;
            const float d = std::max(dmin[v], 1e-3f * Hc);
            S.ah[v] = A / (d * d);
            S.diag[v] += S.ah[v];
        }
        S.rs.assign(nW + 1, 0);
        for (int v = 0; v < nW; v++) S.rs[v + 1] = S.rs[v] + (int)rows[v].size();
        S.col.resize(S.rs[nW]); S.val.resize(S.rs[nW]);
        for (int v = 0; v < nW; v++) for (size_t e = 0; e < rows[v].size(); e++) { S.col[S.rs[v] + e] = rows[v][e].first; S.val[S.rs[v] + e] = rows[v][e].second; }
        std::set<int> js2;
        for (int v = 0; v < nW; v++) if (S.nearestJ[v] >= 0) js2.insert(S.nearestJ[v]);
        S.joints.assign(js2.begin(), js2.end());
        heatSolveAll(S);
        for (int v = 0; v < nW; v++) {
            Wts w;
            for (size_t k = 0; k < S.joints.size(); k++) {
                const float x = S.result[k].empty() ? 0.0f : S.result[k][v];
                if (x > 0.004f && !acrossMid(P[v], S.joints[k])) w.push_back({ S.joints[k], x });
            }
            if (w.empty() && S.nearestJ[v] >= 0) w.push_back({ S.nearestJ[v], 1.0f });
            topK(w, 6);
            normalizeW(w);
            Wd[v] = std::move(w);
        }
    }
    // 1. seed by distance (the heat map replaces this and the smoothing)
    const float power = std::max(2.0f, g_bindFalloff * 2.0f);
    std::vector<Wts> W0(heat ? 0 : nV);
    if (!heat) {
        std::vector<float> dj;
        std::vector<int> jIdx;
        std::map<int, int> slotOf;
        for (const Seg& sg : segs) if (!slotOf.count(sg.joint)) { slotOf[sg.joint] = (int)jIdx.size(); jIdx.push_back(sg.joint); }
        dj.resize(jIdx.size());
        for (int v = 0; v < nV; v++) {
            std::fill(dj.begin(), dj.end(), 1e30f);
            float dmin = 1e30f;
            for (const Seg& sg : segs) {
                if (segs.size() > 1 && acrossMid(wp[v], sg.joint)) continue;
                const float d = segDist(wp[v], sg.a, sg.b); float& x = dj[slotOf[sg.joint]]; if (d < x) x = d; if (d < dmin) dmin = d;
            }
            if (dmin > 1e29f) for (const Seg& sg : segs) { const float d = segDist(wp[v], sg.a, sg.b); float& x = dj[slotOf[sg.joint]]; if (d < x) x = d; if (d < dmin) dmin = d; }
            const float eps = std::max(1e-4f, dmin * 0.05f);
            Wts w;
            for (size_t k = 0; k < jIdx.size(); k++) {
                if (dj[k] > dmin * 2.0f + eps) continue;
                w.push_back({ jIdx[k], std::pow((dmin + eps) / (dj[k] + eps), power) });
            }
            topK(w, 6);
            W0[v] = std::move(w);
        }
    }
    // 2. smooth over the surface (welded across UV seams)
    if (!heat) {
    for (int v = 0; v < nW; v++) Wd[v] = W0[firstV[v]];
    for (Wts& w : Wd) normalizeW(w);
    for (int it = 0; it < g_bindSmooth; it++) {
        std::vector<Wts> nx(nW);
        for (int v = 0; v < nW; v++) {
            if (adj[v].empty()) { nx[v] = Wd[v]; continue; }
            std::map<int, float> acc;
            for (auto& p : Wd[v]) acc[p.first] += p.second * 0.5f;
            const float k = 0.5f / adj[v].size();
            for (int u : adj[v]) for (auto& p : Wd[u]) acc[p.first] += p.second * k;
            // smoothing doesn't carry weight across the middle either
            if (acc.size() > 1) for (auto a = acc.begin(); a != acc.end();) { if (acc.size() > 1 && acrossMid(wp[firstV[v]], a->first)) a = acc.erase(a); else ++a; }
            Wts w(acc.begin(), acc.end());
            topK(w, 6);
            normalizeW(w);
            nx[v] = std::move(w);
        }
        Wd.swap(nx);
    }
    }
    // 2b. the hips: where the thighs meet the pelvis, a plain distance bind gives a hard line between the pelvis
    // and the thigh (and the buttocks pinch). A second, local pass blends it wider there, on top of the first.
    {
        std::vector<char> zone(nW, 0);
        bool any = false;
        for (int j : js) {
            const int node = sc.joints[j].node;
            std::string nm = sc.nodeNames[node]; for (char& ch : nm) ch = (char)std::tolower((unsigned char)ch);
            const bool thigh = (nm.find("thigh") != std::string::npos || nm.find("upleg") != std::string::npos) && nm.find("twist") == std::string::npos && nm.find("_cor") == std::string::npos;
            if (!thigh) continue;
            const int knee = continuingChild(sc, app.nodeWorld, node);
            if (knee < 0) continue;
            const Vec3 hp = jointWorld(app, node);
            const float r = 0.45f * length(jointWorld(app, knee) - hp);
            for (int v = 0; v < nW; v++) if (length(wp[firstV[v]] - hp) < r) { zone[v] = 1; any = true; }
        }
        for (int it = 0; any && it < 10; it++) {
            std::vector<Wts> nx = Wd;
            for (int v = 0; v < nW; v++) {
                if (!zone[v] || adj[v].empty()) continue;
                std::map<int, float> acc;
                for (auto& p : Wd[v]) acc[p.first] += p.second * 0.4f;
                const float k = 0.6f / adj[v].size();
                for (int u : adj[v]) for (auto& p : Wd[u]) acc[p.first] += p.second * k;
                if (acc.size() > 1) for (auto a = acc.begin(); a != acc.end();) { if (acc.size() > 1 && acrossMid(wp[firstV[v]], a->first)) a = acc.erase(a); else ++a; }
                Wts w(acc.begin(), acc.end());
                topK(w, 6);
                normalizeW(w);
                nx[v] = std::move(w);
            }
            Wd.swap(nx);
        }
    }
    // the pelvis stops at the waist: above the first spine joint its weight fades out (to that spine joint) by the
    // second, so moving the hips doesn't drag the belly and lower back with them
    if (g_pelvisFade > 0) {
        auto lname = [&](int node) { std::string l = sc.nodeNames[node]; for (char& ch : l) ch = (char)std::tolower((unsigned char)ch); return l; };
        int pj = -1;
        for (int j : js) { const std::string l = lname(sc.joints[j].node); if ((l.find("pelvis") != std::string::npos || l.find("hips") != std::string::npos) && l.find("twist") == std::string::npos && l.find("_cor") == std::string::npos) { pj = j; break; } }
        int s1 = -1, s2 = -1;
        if (pj >= 0) for (int j : js) if (sc.joints[j].parent == pj && lname(sc.joints[j].node).find("spine") != std::string::npos) s1 = j;
        if (s1 >= 0) for (int j : js) if (sc.joints[j].parent == s1 && lname(sc.joints[j].node).find("spine") != std::string::npos) s2 = j;
        if (s1 >= 0) {
            const Vec3 pp = jointWorld(app, sc.joints[pj].node), p1 = jointWorld(app, sc.joints[s1].node);
            const Vec3 p2 = s2 >= 0 ? jointWorld(app, sc.joints[s2].node) : p1 + (p1 - pp);
            const Vec3 up = normalize(p1 - pp);
            const float h0 = dot(p1 - pp, up) * g_pelvisFade, h1 = std::max(h0 + 1e-4f, dot(p2 - pp, up));
            for (int v = 0; v < nW; v++) {
                const float t = dot(wp[firstV[v]] - pp, up);
                if (t <= h0) continue;
                const float u = std::clamp((t - h0) / (h1 - h0), 0.0f, 1.0f);
                const float keep = 1 - u * u * (3 - 2 * u);
                float moved = 0;
                for (auto& q : Wd[v]) if (q.first == pj) { moved = q.second * (1 - keep); q.second *= keep; break; }
                if (moved <= 0) continue;
                // to the spine joints around that height: the first near the waist, the second higher up
                const float to2 = s2 >= 0 ? u * g_pelvisTo2 : 0.0f;
                auto give = [&](int jj, float w) { if (jj < 0 || w <= 0) return; for (auto& r2 : Wd[v]) if (r2.first == jj) { r2.second += w; return; } Wd[v].push_back({ jj, w }); };
                give(s1, moved * (1 - to2));
                give(s2, moved * to2);
            }
        }
    }
    // 3. correctives: a share around each _cor joint, taken from what's there
    for (const RigCorrective& cr : g_correctives) {
        int cj = -1;
        for (int j : js) if (sc.joints[j].node == cr.node) cj = j;
        if (cj < 0 || cr.pivot < 0) continue;
        const Vec3 c = jointWorld(app, cr.node);
        const int other = cr.child >= 0 ? cr.child : cr.parent;
        // a holder (the chest's: stays on the ribcage while the arm lifts) takes most of the skin around it
        const bool holder = cr.mode == 1 && cr.follow < 0.05f;
        const float r = std::max(1e-3f, (holder ? 0.4f : 0.3f) * length(jointWorld(app, other) - jointWorld(app, cr.pivot)));
        for (int v = 0; v < nW; v++) {
            const float d = length(wp[firstV[v]] - c);
            if (d >= r) continue;
            const float f = holder ? 0.85f * (1 - d / r) : 0.45f * (1 - d / r) * (1 - d / r);
            for (auto& p : Wd[v]) p.second *= (1 - f);
            Wd[v].push_back({ cj, f });
        }
    }
    // correctives that came with the skeleton (a file's _cor joints, not built here): a soft patch of skin around
    // each, sized by how far it sits from the joint it rides on (they sit on the skin next to the joint they
    // help - hip front / back, knee, pecs, delts, elbow, wrist). They're what lets a hand-rigged pelvis or
    // shoulder keep its shape, so a rebind keeps that working.
    {
        std::set<int> known;
        for (const RigCorrective& cr : g_correctives) known.insert(cr.node);
        for (int cj : corJ) {
            if (known.count(sc.joints[cj].node)) continue;
            const int pj = sc.joints[cj].parent;
            if (pj < 0 || !jsSet.count(pj)) continue;
            const Vec3 c = jointWorld(app, sc.joints[cj].node);
            const float d0 = length(c - jointWorld(app, sc.joints[pj].node));
            const float r = std::clamp(g_corRadius * d0, 0.01f, 0.25f);
            for (int v = 0; v < nW; v++) {
                const float d = length(wp[firstV[v]] - c);
                if (d >= r) continue;
                const float t = 1 - d / r;
                const float f = g_corShare * t * t;
                for (auto& p : Wd[v]) p.second *= (1 - f);
                Wd[v].push_back({ cj, f });
            }
        }
    }
    // the bones this mesh uses: joints in order (only those that end up with weight)
    std::map<int, int> slot;
    std::vector<int> boneNodes;
    const int maxInf = std::clamp(g_bindMaxInf, 1, 4);
    for (int v = 0; v < nV; v++) {
        Wts w = Wd[weld[v]];
        topK(w, maxInf);
        // prune tiny weights (the largest always stays)
        for (size_t k = 1; k < w.size();) { if (w[k].second < 0.01f) w.erase(w.begin() + k); else k++; }
        normalizeW(w);
        Vertex& vx = m.vertices[v];
        for (int k = 0; k < 4; k++) { vx.bones[k] = 0; vx.weights[k] = 0; }
        for (size_t k = 0; k < w.size(); k++) {
            const int j = w[k].first;
            if (!slot.count(j)) { slot[j] = (int)boneNodes.size(); boneNodes.push_back(sc.joints[j].node); }
            vx.bones[k] = (uint16_t)slot[j]; vx.weights[k] = w[k].second;
        }
        if (w.empty()) { int j = segs[0].joint; if (!slot.count(j)) { slot[j] = (int)boneNodes.size(); boneNodes.push_back(sc.joints[j].node); } vx.bones[0] = (uint16_t)slot[j]; vx.weights[0] = 1; }
    }
    // bind matrices: at this pose the skinned mesh sits exactly where it is now
    const Mat4 g = m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(app.nodeWorld, m, 0);
    m.boneNodes = boneNodes;
    m.geometryToBone.resize(boneNodes.size());
    for (size_t b = 0; b < boneNodes.size(); b++) m.geometryToBone[b] = inverse(app.nodeWorld[boneNodes[b]]) * g;
    m.instanceNodes.clear(); m.geometryToNode.clear();
    m.skinned = true;
    m.prop = false;   // skinned: part of its character
    m.owner = owner;
    m.edited = true;
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    if (g_ms.mesh == mi) g_ms.em = mdl::fromMesh(m);
    showToast(app, "Bound to " + std::to_string(boneNodes.size()) + " joints");
    return true;
}

// Copy skin weights from another mesh (Maya: Copy Skin Weights, closest point on surface): each point of this
// mesh takes the weights of the nearest point on the source's surface, blended across that triangle - clothes,
// hair and eyes move exactly with the body under them.
namespace {
Vec3 closestOnTri(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, float& u, float& v, float& w) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { u = 1; v = w = 0; return a; }
    const Vec3 bp = p - b; const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { v = 1; u = w = 0; return b; }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { const float t = d1 / (d1 - d3); u = 1 - t; v = t; w = 0; return a + ab * t; }
    const Vec3 cp = p - c; const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { w = 1; u = v = 0; return c; }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { const float t = d2 / (d2 - d6); u = 1 - t; w = t; v = 0; return a + ac * t; }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) { const float t = (d4 - d3) / ((d4 - d3) + (d5 - d6)); v = 1 - t; w = t; u = 0; return b + (c - b) * t; }
    const float den = 1.0f / (va + vb + vc);
    v = vb * den; w = vc * den; u = 1 - v - w;
    return a + ab * v + ac * w;
}
}

bool copySkinFromMesh(App& app, int dst, int src) {
    Scene& sc = app.scene;
    if (dst < 0 || src < 0 || dst >= (int)sc.meshes.size() || src >= (int)sc.meshes.size() || dst == src) return false;
    Mesh& m = sc.meshes[dst];
    const Mesh& sm = sc.meshes[src];
    if (!sm.skinned || sm.indices.size() < 3) { app.message = "The mesh to copy from isn't skinned."; return false; }
    if (m.skinned) unbindSkin(app, dst);
    pushGeoUndo(app, dst, "Copy skin weights");
    if (m.subdivLevel > 0 || !m.baseVertices.empty()) {
        m.subdivLevel = 0; sc.applySubdivision(dst);
        m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
    }
    std::vector<Vec3> wp, sp;
    restPositions(app, dst, wp);
    restPositions(app, src, sp);
    // source weights by joint index
    std::map<int, int> jointOfNode;
    for (int j = 0; j < (int)sc.joints.size(); j++) if (sc.joints[j].node >= 0) jointOfNode[sc.joints[j].node] = j;
    typedef std::vector<std::pair<int, float>> Wts;
    // a grid over the source's triangles
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const Vec3& p : sp) { lo = Vec3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)); hi = Vec3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)); }
    const size_t T = sm.indices.size() / 3;
    const float cs = std::max(1e-4f, length(hi - lo) / std::max(8.0f, std::cbrt((float)T) * 1.5f));
    auto cellOf = [&](float x, float lo0) { return (int)std::floor((x - lo0) / cs); };
    const int gx = cellOf(hi.x, lo.x) + 1, gy = cellOf(hi.y, lo.y) + 1, gz = cellOf(hi.z, lo.z) + 1;
    std::unordered_map<int64_t, std::vector<int>> grid;
    auto key = [&](int x, int y, int z) { return ((int64_t)x * gy + y) * gz + z; };
    for (size_t t = 0; t < T; t++) {
        const Vec3 &a = sp[sm.indices[t * 3]], &b = sp[sm.indices[t * 3 + 1]], &c = sp[sm.indices[t * 3 + 2]];
        const int x0 = cellOf(std::min({ a.x, b.x, c.x }), lo.x), x1 = cellOf(std::max({ a.x, b.x, c.x }), lo.x);
        const int y0 = cellOf(std::min({ a.y, b.y, c.y }), lo.y), y1 = cellOf(std::max({ a.y, b.y, c.y }), lo.y);
        const int z0 = cellOf(std::min({ a.z, b.z, c.z }), lo.z), z1 = cellOf(std::max({ a.z, b.z, c.z }), lo.z);
        for (int x = x0; x <= x1; x++) for (int y = y0; y <= y1; y++) for (int z = z0; z <= z1; z++) grid[key(x, y, z)].push_back((int)t);
    }
    auto srcW = [&](uint32_t v, float f, std::map<int, float>& acc) {
        const Vertex& vx = sm.vertices[v];
        for (int k = 0; k < 4; k++) {
            if (vx.weights[k] <= 0 || vx.bones[k] >= sm.boneNodes.size()) continue;
            auto it = jointOfNode.find(sm.boneNodes[vx.bones[k]]);
            if (it != jointOfNode.end()) acc[it->second] += vx.weights[k] * f;
        }
    };
    const int maxInf = std::clamp(g_bindMaxInf, 1, 4);
    std::map<int, int> slot;
    std::vector<int> boneNodes;
    const int maxRing = std::max({ gx, gy, gz });
    for (size_t v = 0; v < m.vertices.size(); v++) {
        const Vec3 p = wp[v];
        const int cx = std::clamp(cellOf(p.x, lo.x), -1, gx), cy = std::clamp(cellOf(p.y, lo.y), -1, gy), cz = std::clamp(cellOf(p.z, lo.z), -1, gz);
        float best = 1e30f; int bt = -1; float bu = 1, bv = 0, bw = 0;
        // grow the search a ring of cells at a time, until no nearer triangle can be in the next ring
        for (int r = 0; r <= maxRing + 1; r++) {
            for (int x = cx - r; x <= cx + r; x++) for (int y = cy - r; y <= cy + r; y++) for (int z = cz - r; z <= cz + r; z++) {
                if (std::max({ std::abs(x - cx), std::abs(y - cy), std::abs(z - cz) }) != r) continue;
                auto it = grid.find(key(x, y, z));
                if (it == grid.end()) continue;
                for (int t : it->second) {
                    float u, vv, w;
                    const Vec3 q = closestOnTri(p, sp[sm.indices[t * 3]], sp[sm.indices[t * 3 + 1]], sp[sm.indices[t * 3 + 2]], u, vv, w);
                    const float d = length(q - p);
                    if (d < best) { best = d; bt = t; bu = u; bv = vv; bw = w; }
                }
            }
            if (bt >= 0 && best < r * cs) break;
        }
        std::map<int, float> acc;
        if (bt >= 0) { srcW(sm.indices[bt * 3], bu, acc); srcW(sm.indices[bt * 3 + 1], bv, acc); srcW(sm.indices[bt * 3 + 2], bw, acc); }
        Wts w(acc.begin(), acc.end());
        std::sort(w.begin(), w.end(), [](auto& x, auto& y) { return x.second > y.second; });
        if ((int)w.size() > maxInf) w.resize(maxInf);
        for (size_t k = 1; k < w.size();) { if (w[k].second < 0.01f) w.erase(w.begin() + k); else k++; }
        float sum = 0; for (auto& q : w) sum += q.second;
        if (sum > 0) for (auto& q : w) q.second /= sum;
        Vertex& vx = m.vertices[v];
        for (int k = 0; k < 4; k++) { vx.bones[k] = 0; vx.weights[k] = 0; }
        if (w.empty() && !sm.boneNodes.empty()) { auto it = jointOfNode.find(sm.boneNodes[0]); if (it != jointOfNode.end()) w.push_back({ it->second, 1.0f }); }
        for (size_t k = 0; k < w.size(); k++) {
            const int j = w[k].first;
            if (!slot.count(j)) { slot[j] = (int)boneNodes.size(); boneNodes.push_back(sc.joints[j].node); }
            vx.bones[k] = (uint16_t)slot[j]; vx.weights[k] = w[k].second;
        }
    }
    if (boneNodes.empty()) { app.message = "Nothing to copy."; return false; }
    const Mat4 g = m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(app.nodeWorld, m, 0);
    m.boneNodes = boneNodes;
    m.geometryToBone.resize(boneNodes.size());
    for (size_t b = 0; b < boneNodes.size(); b++) m.geometryToBone[b] = inverse(app.nodeWorld[boneNodes[b]]) * g;
    m.instanceNodes.clear(); m.geometryToNode.clear();
    m.skinned = true;
    m.prop = false;   // skinned: part of its character
    m.owner = sm.owner;
    m.edited = true;
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, dst);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    if (g_ms.mesh == dst) g_ms.em = mdl::fromMesh(m);
    showToast(app, "Copied " + sm.name + "'s weights to " + m.name);
    return true;
}

// The body of a character (its weights are the ones the clothes copy): a mesh called body, else the biggest
int characterBodyMesh(const App& app, int owner, int exclude) {
    const Scene& sc = app.scene;
    int best = -1; size_t bestN = 0;
    for (int i = 0; i < (int)sc.meshes.size(); i++) {
        const Mesh& m = sc.meshes[i];
        if (i == exclude || m.deleted || m.prop || std::max(0, m.owner) != owner || m.role != 0) continue;
        std::string n = m.name; for (char& c : n) c = (char)std::tolower((unsigned char)c);
        if (n.find("body") != std::string::npos) return i;
        if (m.vertices.size() > bestN) { bestN = m.vertices.size(); best = i; }
    }
    return best;
}

// Rebind a whole character (its own skeleton too, e.g. an FBX's): every mesh is unbound where it is, the body is
// bound with the heat map, then the clothes, hair and eyes copy the body. Meant for the bind pose.
static void rigResetPose();
void rebindCharacter(App& app, int owner) {
    Scene& sc = app.scene;
    rigResetPose();
    computePose(app, app.time, 0.0f);
    std::vector<int> ms;
    for (int i = 0; i < (int)sc.meshes.size(); i++) {
        const Mesh& m = sc.meshes[i];
        if (m.deleted || m.prop || m.role != 0 || !m.visible || std::max(0, m.owner) != owner) continue;
        ms.push_back(i);
    }
    if (ms.empty()) { app.message = "That character has no meshes to bind."; return; }
    // the body first (it's found among the character's meshes - unbinding below makes them loose for a moment)
    const int body = characterBodyMesh(app, owner);
    if (body < 0) { app.message = "Couldn't tell which mesh is the body."; return; }
    for (int i : ms) if (sc.meshes[i].skinned) { unbindSkin(app, i); sc.meshes[i].prop = false; }   // still part of the character
    if (!bindSkin(app, body)) {
        app.message = "Binding " + sc.meshes[body].name + " failed: " + app.message;
        return;
    }
    int copied = 0;
    for (int i : ms) if (i != body && copySkinFromMesh(app, i, body)) copied++;
    char b[256];
    snprintf(b, sizeof(b), "%s bound with the heat map; %d other mesh(es) copied its weights.", sc.meshes[body].name.c_str(), copied);
    showToast(app, b);
}

// A whole mesh on one joint, rigidly (props, gun parts)
bool bindSkinToJoint(App& app, int mi, int joint) {
    g_bindOneJoint = joint;
    const bool ok = bindSkin(app, mi);
    g_bindOneJoint = -1;
    return ok;
}

// Unbind: freeze the mesh where it is now (Maya: Unbind Skin, keep history off)
void unbindSkin(App& app, int mi) {
    Mesh& m = app.scene.meshes[mi];
    if (!m.skinned) return;
    pushGeoUndo(app, mi, "Unbind skin");
    std::vector<Vec3> wp;
    restPositions(app, mi, wp);
    const Mat4 inv = inverse(m.userXform);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        Vec3 p = inv.transformPoint(wp[v]);
        m.vertices[v].pos[0] = p.x; m.vertices[v].pos[1] = p.y; m.vertices[v].pos[2] = p.z;
        for (int k = 0; k < 4; k++) { m.vertices[v].bones[k] = 0; m.vertices[v].weights[k] = k == 0 ? 1.0f : 0.0f; }
    }
    m.skinned = false; m.boneNodes.clear(); m.geometryToBone.clear();
    m.instanceNodes.assign(1, -1); m.geometryToNode.assign(1, Mat4::identity());
    m.prop = true; m.edited = true;
    // normals follow the pose too
    mdl::EditMesh em = mdl::fromMesh(m);
    mdl::toMesh(em, m);
    app.renderer.uploadMesh(app.scene, mi);
    app.renderer.invalidateRayTracing();
    app.physics.markDirty();
    if (g_ms.mesh == mi) g_ms.em = mdl::fromMesh(m);
}

bool skinSaveByName(App& app, int mi, SkinByName& out) {
    const Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.meshes.size()) return false;
    const Mesh& m = sc.meshes[mi];
    if (!m.skinned || m.boneNodes.empty()) return false;
    out.nv = m.vertices.size();
    restPositions(app, mi, out.pos);
    out.w.assign(out.nv, {});
    out.names.clear();
    for (int n : m.boneNodes) if (n >= 0 && n < (int)sc.nodeNames.size()) out.names.insert(sc.nodeNames[n]);
    for (size_t v = 0; v < out.nv; v++)
        for (int k = 0; k < 4; k++) {
            const Vertex& x = m.vertices[v];
            if (x.weights[k] <= 0 || x.bones[k] >= m.boneNodes.size()) continue;
            const int n = m.boneNodes[x.bones[k]];
            if (n >= 0 && n < (int)sc.nodeNames.size()) out.w[v].push_back({ sc.nodeNames[n], x.weights[k] });
        }
    return true;
}

// The saved weights onto the mesh's new skin, joint by joint name. Joints the old skin didn't have (new
// correctives) keep the share the fresh bind gave them; the rest of each point is the saved painting.
bool skinRestoreByName(App& app, int mi, int owner, const SkinByName& in, float cellIn, bool nearestOnly) {
    Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.meshes.size()) return false;
    Mesh& m = sc.meshes[mi];
    if (!m.skinned || m.boneNodes.empty() || in.nv == 0) return false;
    // each point's saved weights: the same point if the mesh kept its layout, else the nearest saved point
    std::vector<int> from(m.vertices.size(), -1);
    // by position, always: a rebuilt mesh can hold the same points in another order (the count alone says
    // nothing), so the number of a point is only trusted when every point is still where it was
    std::vector<Vec3> now;
    restPositions(app, mi, now);
    bool sameOrder = !nearestOnly && m.vertices.size() == in.nv && in.pos.size() == in.nv && now.size() == in.nv;
    for (size_t v = 0; sameOrder && v < in.nv; v++) if (length(now[v] - in.pos[v]) > 1e-4f) sameOrder = false;
    if (sameOrder) { for (size_t v = 0; v < in.nv; v++) from[v] = (int)v; }
    else if (in.pos.size() == in.nv) {
        const float cell = nearestOnly ? cellIn : 0.005f;
        std::unordered_map<long long, std::vector<int>> grid;
        auto key = [&](int x, int y, int z) { return ((long long)(x & 0x1FFFFF) << 42) | ((long long)(y & 0x1FFFFF) << 21) | (long long)(z & 0x1FFFFF); };
        auto cellOf = [&](const Vec3& p, int& x, int& y, int& z) { x = (int)std::floor(p.x / cell); y = (int)std::floor(p.y / cell); z = (int)std::floor(p.z / cell); };
        for (size_t v = 0; v < in.nv; v++) { int x, y, z; cellOf(in.pos[v], x, y, z); grid[key(x, y, z)].push_back((int)v); }
        for (size_t v = 0; v < now.size() && v < from.size(); v++) {
            int x, y, z; cellOf(now[v], x, y, z);
            float best = 1e30f;
            for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) for (int dz = -1; dz <= 1; dz++) {
                auto it = grid.find(key(x + dx, y + dy, z + dz));
                if (it == grid.end()) continue;
                for (int u : it->second) { const Vec3 d = in.pos[u] - now[v]; const float dd = dot(d, d); if (dd < best) { best = dd; from[v] = u; } }
            }
        }
    } else return false;
    std::map<std::string, int> byName;
    for (const Joint& j : sc.joints) if (j.owner == owner && j.node >= 0) byName[sc.nodeNames[j.node]] = j.node;
    std::map<int, int> slotOf;
    for (size_t b = 0; b < m.boneNodes.size(); b++) slotOf[m.boneNodes[b]] = (int)b;
    const Mat4 g = sc.restWorld(m.boneNodes[0]) * m.geometryToBone[0];
    auto slot = [&](int node) {
        auto it = slotOf.find(node);
        if (it != slotOf.end()) return it->second;
        m.boneNodes.push_back(node);
        m.geometryToBone.push_back(inverse(sc.restWorld(node)) * g);
        return slotOf[node] = (int)m.boneNodes.size() - 1;
    };
    for (size_t v = 0; v < m.vertices.size(); v++) {
        const int u = from[v];
        if (u < 0 || in.w[u].empty()) continue;
        Vertex& x = m.vertices[v];
        std::map<int, float> acc;
        float fresh = 0;
        for (int k = 0; k < 4; k++) {
            if (x.weights[k] <= 0 || x.bones[k] >= m.boneNodes.size()) continue;
            const int n = m.boneNodes[x.bones[k]];
            if (!in.names.count(sc.nodeNames[n])) { acc[n] += x.weights[k]; fresh += x.weights[k]; }
        }
        float kept = 0;
        for (const auto& p : in.w[u]) {
            auto it = byName.find(p.first);
            if (it == byName.end()) continue;
            acc[it->second] += p.second * (1.0f - fresh);
            kept += p.second;
        }
        if (kept <= 0) continue;   // nothing of the old skin is left on this point: the fresh bind stays
        std::vector<std::pair<int, float>> w(acc.begin(), acc.end());
        std::sort(w.begin(), w.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        if (w.size() > 4) w.resize(4);
        float sum = 0; for (auto& p : w) sum += p.second;
        if (sum <= 0) continue;
        for (int k = 0; k < 4; k++) { x.bones[k] = 0; x.weights[k] = 0; }
        for (size_t k = 0; k < w.size(); k++) { x.bones[k] = (uint16_t)slot(w[k].first); x.weights[k] = w[k].second / sum; }
    }
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, mi);
    app.renderer.invalidateRayTracing();
    return true;
}

static std::string mirrorJointName(const std::string& n) {
    struct P { const char* a; const char* b; };
    static const P pairs[] = { { "Left", "Right" }, { "left", "right" }, { "LEFT", "RIGHT" }, { "_L", "_R" }, { "_l", "_r" }, { "L_", "R_" }, { "l_", "r_" }, { ".L", ".R" }, { "Lf", "Rt" } };
    for (const P& p : pairs) {
        size_t i = n.find(p.a);
        if (i != std::string::npos) return n.substr(0, i) + p.b + n.substr(i + std::strlen(p.a));
        i = n.find(p.b);
        if (i != std::string::npos) return n.substr(0, i) + p.a + n.substr(i + std::strlen(p.b));
    }
    return n;
}

// Mirror skin weights across X (Maya: Mirror Skin Weights): each point on the target side copies the
// weights of the nearest point on the other side, with left / right joints swapped.
static int mirrorWeights(App& app, int mi) {
    Scene& sc = app.scene;
    Mesh& m = sc.meshes[mi];
    if (!m.skinned) return 0;
    pushGeoUndo(app, mi, "Mirror weights");
    // joint node -> its mirror's bone slot (added to the mesh's bones if it isn't there yet)
    std::map<int, int> nodeSlot;
    for (size_t b = 0; b < m.boneNodes.size(); b++) nodeSlot[m.boneNodes[b]] = (int)b;
    auto mirrorSlot = [&](int b) {
        int node = m.boneNodes[b];
        std::string mn = mirrorJointName(sc.nodeNames[node]);
        if (mn == sc.nodeNames[node]) return b;
        // the twin in the same skeleton as this joint (a character can carry its file's own skeleton beside the
        // rig's, with the same names: a twin from the other one never moves, and the skin would stretch to it)
        auto rootOf = [&](int n) { while (n >= 0 && n < (int)sc.nodeParents.size() && sc.nodeParents[n] >= 0) n = sc.nodeParents[n]; return n; };
        const int myRoot = rootOf(node);
        int other = -1, anyTwin = -1;
        const int owner = std::max(0, m.owner);
        for (const Joint& j : sc.joints) {
            if (j.owner != owner || j.node < 0 || sc.nodeNames[j.node] != mn) continue;
            if (anyTwin < 0) anyTwin = j.node;
            if (rootOf(j.node) == myRoot) { other = j.node; break; }
        }
        if (other < 0) other = nodeSlot.count(anyTwin) ? anyTwin : -1;   // a twin of another skeleton only if the mesh already uses it
        if (other < 0) return b;
        auto it = nodeSlot.find(other);
        if (it != nodeSlot.end()) return it->second;
        // a new bone slot: its bind matrix from the source's (mirrored joint, same mesh space, at the bind pose)
        int s = (int)m.boneNodes.size();
        m.boneNodes.push_back(other);
        const Mat4 meshToWorld = sc.restWorld(node) * m.geometryToBone[b];
        m.geometryToBone.push_back(inverse(sc.restWorld(other)) * meshToWorld);
        nodeSlot[other] = s;
        return s;
    };
    // where each point is at the bind pose (world), measured from the character's middle (its hips),
    // so a mesh modelled off the world's centre still mirrors across the body
    const size_t nv = m.vertices.size();
    std::vector<Vec3> P(nv);
    std::vector<Mat4> pal(m.boneNodes.size());
    for (size_t b = 0; b < m.boneNodes.size(); b++) pal[b] = sc.restWorld(m.boneNodes[b]) * m.geometryToBone[b];
    float midX = 0; int nmid = 0;
    {
        const int owner = std::max(0, m.owner);
        for (const Joint& j : sc.joints) {
            if (j.owner != owner || j.node < 0) continue;
            std::string ln = j.name; for (char& ch : ln) ch = (char)std::tolower((unsigned char)ch);
            if (ln.find("pelvis") != std::string::npos || ln.find("hips") != std::string::npos) { midX = sc.restWorld(j.node).translation().x; nmid = 1; break; }
        }
    }
    for (size_t v = 0; v < nv; v++) {
        const Vertex& x = m.vertices[v];
        Vec3 p(0, 0, 0); float ws = 0;
        for (int k = 0; k < 4; k++) if (x.weights[k] > 0 && x.bones[k] < pal.size()) { p += pal[x.bones[k]].transformPoint(Vec3(x.pos[0], x.pos[1], x.pos[2])) * x.weights[k]; ws += x.weights[k]; }
        P[v] = ws > 0 ? p : Vec3(x.pos[0], x.pos[1], x.pos[2]);
        P[v].x -= midX;
    }
    (void)nmid;
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const Vec3& p : P) { lo = vmin(lo, p); hi = vmax(hi, p); }
    // a coarse grid for the nearest search
    float cell = std::max(1e-3f, length(hi - lo) / 64.0f);
    std::unordered_map<int64_t, std::vector<int>> grid;
    auto key = [&](const Vec3& p) { int64_t x = (int64_t)std::floor(p.x / cell), y = (int64_t)std::floor(p.y / cell), z = (int64_t)std::floor(p.z / cell); return (x * 73856093) ^ (y * 19349663) ^ (z * 83492791); };
    for (size_t v = 0; v < nv; v++) grid[key(P[v])].push_back((int)v);
    std::vector<Vertex> out = m.vertices;
    int changed = 0;
    for (size_t v = 0; v < nv; v++) {
        const bool target = g_mirrorDir == 0 ? P[v].x < -1e-5f : P[v].x > 1e-5f;
        if (!target) continue;
        Vec3 q(-P[v].x, P[v].y, P[v].z);
        int best = -1; float bd = 1e30f;
        for (int r = 0; r <= 2 && best < 0; r++)
            for (int dx = -r; dx <= r; dx++) for (int dy = -r; dy <= r; dy++) for (int dz = -r; dz <= r; dz++) {
                auto it = grid.find(key(Vec3(q.x + dx * cell, q.y + dy * cell, q.z + dz * cell)));
                if (it == grid.end()) continue;
                for (int c : it->second) { float d = length(P[c] - q); if (d < bd) { bd = d; best = c; } }
            }
        if (best < 0 || bd > 2.5f * cell) continue;   // nothing on the other side here (a one-sided part): leave it
        Vertex& o = out[v];
        const Vertex& src = m.vertices[best];
        for (int k = 0; k < 4; k++) { o.bones[k] = (uint16_t)(src.weights[k] > 0 ? mirrorSlot(src.bones[k]) : 0); o.weights[k] = src.weights[k]; }
        changed++;
    }
    // clean-up (Maya mirrors then you prune and normalise): drop slivers under 1%, merge a joint listed twice,
    // and make every point add up to 1
    for (Vertex& o : out) {
        for (int k = 0; k < 4; k++) for (int q = k + 1; q < 4; q++)
            if (o.weights[k] > 0 && o.weights[q] > 0 && o.bones[k] == o.bones[q]) { o.weights[k] += o.weights[q]; o.weights[q] = 0; }
        float sum = 0;
        for (int k = 0; k < 4; k++) { if (o.weights[k] < 0.01f) o.weights[k] = 0; sum += o.weights[k]; }
        if (sum <= 0) continue;
        for (int k = 0; k < 4; k++) { o.weights[k] /= sum; if (o.weights[k] == 0) o.bones[k] = 0; }
    }
    for (size_t v = 0; v < nv; v++) for (int k = 0; k < 4; k++) { m.vertices[v].bones[k] = out[v].bones[k]; m.vertices[v].weights[k] = out[v].weights[k]; }
    m.edited = true;
    m.boneBoxMin.clear(); m.boneBoxMax.clear();
    app.renderer.uploadMesh(sc, mi);
    app.physics.markDirty();
    return changed;
}

static void pruneWeights(App& app, int mi, float below) {
    Mesh& m = app.scene.meshes[mi];
    pushGeoUndo(app, mi, "Prune weights");
    for (Vertex& v : m.vertices) {
        float s = 0;
        for (int k = 0; k < 4; k++) { if (v.weights[k] < below) v.weights[k] = 0; s += v.weights[k]; }
        if (s <= 0) continue;
        for (int k = 0; k < 4; k++) v.weights[k] /= s;
    }
    m.edited = true;
    app.renderer.uploadMesh(app.scene, mi);
}

// Controls: curves you grab to pose the skeleton (FK), IK handles with pole vectors, and the
// constraints joining them to joints. Evaluated every frame after the animation (rigApply).
static Mat4 rotAxisAngle(const Vec3& axis, float a) {
    Vec3 u = normalize(axis); float c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat4 r = Mat4::identity();
    r.m[0][0] = t * u.x * u.x + c;       r.m[0][1] = t * u.x * u.y - s * u.z; r.m[0][2] = t * u.x * u.z + s * u.y;
    r.m[1][0] = t * u.x * u.y + s * u.z; r.m[1][1] = t * u.y * u.y + c;       r.m[1][2] = t * u.y * u.z - s * u.x;
    r.m[2][0] = t * u.x * u.z - s * u.y; r.m[2][1] = t * u.y * u.z + s * u.x; r.m[2][2] = t * u.z * u.z + c;
    return r;
}

// rotation taking direction a onto b (shortest arc)
Mat4 rotBetween(Vec3 a, Vec3 b) {
    a = normalize(a); b = normalize(b);
    Vec3 ax = cross(a, b);
    float s = length(ax), c = std::clamp(dot(a, b), -1.0f, 1.0f);
    if (s < 1e-7f) {
        if (c > 0) return Mat4::identity();
        Vec3 p = std::fabs(a.x) < 0.9f ? cross(a, Vec3(1, 0, 0)) : cross(a, Vec3(0, 1, 0));
        return rotAxisAngle(p, 3.14159265f);
    }
    return rotAxisAngle(ax, std::atan2(s, c));
}

Mat4 orthoNormal(Mat4 m) {
    Vec3 x(m.m[0][0], m.m[1][0], m.m[2][0]), y(m.m[0][1], m.m[1][1], m.m[2][1]);
    x = normalize(x); Vec3 z = normalize(cross(x, y)); y = cross(z, x);
    m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z; m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z; m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
    return m;
}

static Mat4 rotOnly(const Mat4& m) { Mat4 r = orthoNormal(m); r.m[0][3] = r.m[1][3] = r.m[2][3] = 0; return r; }
static std::map<int, Mat4> g_bendFrame;

// The control a control follows now: its space (Rig Builder: IK hands / head can switch) or its parent
static int ctrlParent(int i) {
    const RigControl& c = g_rig.controls[i];
    if (i < (int)g_rigX.size()) {
        const RigControlX& x = g_rigX[i];
        const int k = std::clamp((int)std::lround(x.space), 0, 3);
        if (k > 0 && x.spaces[k] != -1) { const int sp = x.spaces[k]; return sp == -2 ? -1 : (sp != i ? sp : c.parent); }
    }
    return c.parent;
}

static std::vector<Mat4>* g_curW = nullptr;

static int ctrlFollowNode(int i) {
    if (i >= (int)g_rigX.size()) return -1;
    const RigControlX& x = g_rigX[i];
    if (x.kind == 7) return (int)x.pad[1];
    if (x.pad[0] > 0.5f) return x.joint2;
    return -1;
}

// extra turns in a control's parent space (finger curl from the hand's attributes, like driven offset groups)
static std::map<int, Mat4> g_ctrlPre;

static Mat4 ctrlParentWorldRaw(int i) {
    auto bf = g_bendFrame.find(i);
    if (bf != g_bendFrame.end()) return bf->second;
    Mat4 pf;
    if (!g_curvePaths.empty() && curvePathFrame(i, pf)) return pf;
    const int fn = ctrlFollowNode(i);
    if (fn >= 0 && g_curW && fn < (int)g_curW->size()) return orthoNormal((*g_curW)[fn]);
    // an FK control's space (the head's World / Chest / COG) is an orient space, like a Maya rig's: it stays on
    // its own parent (the neck) and only takes its turn from the space. Each space is matched at the rest pose,
    // so zeroed out it's the built pose in any space. IK hands / feet and poles move with their space as well.
    if (i < (int)g_rigX.size()) {
        const RigControlX& x = g_rigX[i];
        const int k = std::clamp((int)std::lround(x.space), 0, 3);
        const int c0 = g_rig.controls[i].parent;
        const int n = (int)g_ctrlWorld.size();
        if (k > 0 && x.spaces[k] != -1 && x.kind != 1 && x.kind != 2 && x.kind != 8 && c0 >= 0 && c0 < n && c0 != i) {
            const int sp = x.spaces[k];
            const Mat4 P = g_ctrlWorld[c0];
            const Mat4 Prest = c0 < (int)g_rigX.size() ? rotOnly(g_rigX[c0].rest) : Mat4::identity();
            Mat4 S = Mat4::identity(), Srest = Mat4::identity();
            if (sp >= 0 && sp < n && sp != i) { S = rotOnly(g_ctrlWorld[sp]); Srest = sp < (int)g_rigX.size() ? rotOnly(g_rigX[sp].rest) : Mat4::identity(); }
            const Mat4 R = S * inverse(Srest) * Prest;
            const float scl = length(Vec3(P.m[0][0], P.m[1][0], P.m[2][0]));
            Mat4 out = R;
            for (int r = 0; r < 3; r++) for (int c2 = 0; c2 < 3; c2++) out.m[r][c2] *= scl;
            out.m[0][3] = P.m[0][3]; out.m[1][3] = P.m[1][3]; out.m[2][3] = P.m[2][3];
            return out;
        }
    }
    const int p = ctrlParent(i);
    return (p >= 0 && p < (int)g_ctrlWorld.size() && p != i) ? g_ctrlWorld[p] : Mat4::identity();
}

Mat4 ctrlParentWorld(int i) {
    auto pr = g_ctrlPre.find(i);
    return (pr == g_ctrlPre.end() ? ctrlParentWorldRaw(i) : ctrlParentWorldRaw(i) * pr->second) * ctrlZero(i);
}

static int continuingChild(const Scene& sc, const std::vector<Mat4>& W, int node);
// Hinges: the elbow's and knee's FK controls turn about one of their axes only - the one the joint bends
// about (from the arm's / leg's own bend, or square to the facing when it's straight). Stored as 1..3 (X..Z).
void rigSetHinges(App& app, int first) {
    const Scene& sc = app.scene;
    rigControlWorlds();
    for (int i = std::max(0, first); i < (int)g_rig.controls.size(); i++) {
        const RigControl& c = g_rig.controls[i];
        if (c.joint < 0 || c.ikUpper >= 0 || i >= (int)g_rigX.size() || g_rigX[i].kind != 0) continue;
        std::string jl = sc.nodeNames[c.joint]; for (char& ch : jl) ch = (char)std::tolower((unsigned char)ch);
        const bool arm = jl.find("lowerarm") != std::string::npos || jl.find("forearm") != std::string::npos || jl.find("elbow") != std::string::npos;
        const bool leg = jl.find("calf") != std::string::npos || jl.find("shin") != std::string::npos || jl.find("knee") != std::string::npos || jl.find("lowerleg") != std::string::npos;
        if ((!arm && !leg) || jl.find("twist") != std::string::npos || jl.find("_cor") != std::string::npos) continue;
        const int par = sc.nodeParents[c.joint], ch = continuingChild(sc, app.nodeWorld, c.joint);
        if (par < 0 || ch < 0) continue;
        const Vec3 pj = app.nodeWorld[c.joint].translation();
        const Vec3 up = pj - app.nodeWorld[par].translation(), dn = app.nodeWorld[ch].translation() - pj;
        Vec3 h = cross(up, dn);
        if (length(h) < 0.05f * length(up) * length(dn)) h = cross(dn, leg ? g_rigForward : g_rigForward * -1.0f);
        if (length(h) < 1e-6f) continue;
        h = normalize(h);
        const Mat4 R = rotOnly(g_ctrlWorld[i]);
        int best = 0; float bv = -1;
        for (int k = 0; k < 3; k++) { const float v = std::fabs(R.m[0][k] * h.x + R.m[1][k] * h.y + R.m[2][k] * h.z); if (v > bv) { bv = v; best = k; } }
        rigLook(i).spare3[1] = (float)(best + 1);
    }
}

// A hinge control's turn kept to its one axis (the rest of a turn dropped: swing-twist about that axis)
void hingeLimit(int i, Mat4& local) {
    if (i < 0 || i >= (int)g_rigLook.size()) return;
    const int k = (int)std::lround(g_rigLook[i].spare3[1]) - 1;
    if (k < 0 || k > 2) return;
    // rotation part as a quaternion, keep its twist about axis k
    const Mat4 R = rotOnly(local);
    float w = std::sqrt(std::max(0.0f, 1.0f + R.m[0][0] + R.m[1][1] + R.m[2][2])) * 0.5f;
    float q[3] = { 0, 0, 0 };
    if (w > 1e-4f) { q[0] = (R.m[2][1] - R.m[1][2]) / (4 * w); q[1] = (R.m[0][2] - R.m[2][0]) / (4 * w); q[2] = (R.m[1][0] - R.m[0][1]) / (4 * w); }
    else { q[k] = 1.0f; }
    const float tw = q[k], tn = std::sqrt(w * w + tw * tw);
    float ang = 0;
    if (tn > 1e-6f) ang = 2.0f * std::atan2(tw, w);
    Vec3 ax(0, 0, 0); (&ax.x)[k] = 1.0f;
    Mat4 nr = rotAxisAngle(ax, ang);
    // keep the scale it had
    for (int col = 0; col < 3; col++) {
        const float s = std::sqrt(local.m[0][col] * local.m[0][col] + local.m[1][col] * local.m[1][col] + local.m[2][col] * local.m[2][col]);
        for (int r = 0; r < 3; r++) local.m[r][col] = nr.m[r][col] * s;
    }
}

// Freeze (Maya: offset groups): each of these controls' rest becomes its zero, so its channels read 0 0 0
// at the bind pose and keys are offsets from it. Face, bend and curve controls keep their own scheme.
void rigFreezeOffsets(int first) {
    const int nC = (int)g_rig.controls.size();
    if ((int)g_ctrlZero.size() < nC) g_ctrlZero.resize(nC, Mat4::identity());
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    for (int i = std::max(0, first); i < nC; i++) {
        const int k = g_rigX[i].kind;
        if (k == 3 || k == 5 || k == 6 || k == 7 || ctrlFollowNode(i) >= 0) continue;
        RigControl& c = g_rig.controls[i];
        g_ctrlZero[i] = g_ctrlZero[i] * c.bindLocal;
        c.local = inverse(c.bindLocal) * c.local;
        c.bindLocal = Mat4::identity();
    }
    rigControlWorlds();
}

// constrained controls: where their constraints put them this frame (they don't follow their parents)
std::map<int, Mat4> g_ctrlOverride;

void rigControlWorlds() {
    g_ctrlWorld.resize(g_rig.controls.size());
    // a spine switched to FK: its (hidden) chest control rides on the top FK circle, so what hangs from the
    // chest - neck, head, clavicles, arms - goes with the FK spine
    std::map<int, int> chestFK;
    for (const RigSpineIK& sp : g_spineIKs) {
        const int cg = spineCog(sp);
        if (cg < 0 || cg >= (int)g_rigLook.size() || g_rigLook[cg].spare2[0] < 0.5f || sp.chest < 0 || sp.joints.empty()) continue;
        for (int f = 0; f < (int)g_rig.controls.size() && f < (int)g_rigX.size(); f++)
            if (g_rigX[f].sub == 3 && g_rigX[f].kind == 0 && g_rigX[f].joint2 == sp.joints.back()) chestFK[sp.chest] = f;
    }
    auto one = [&](size_t i) {
        auto ov = g_ctrlOverride.find((int)i);
        auto fk = chestFK.find((int)i);
        if (ov != g_ctrlOverride.end()) g_ctrlWorld[i] = ov->second;
        else if (fk != chestFK.end() && fk->second < (int)g_ctrlWorld.size() && (int)i < (int)g_rigX.size())
            g_ctrlWorld[i] = g_ctrlWorld[fk->second] * inverse(g_rigX[fk->second].rest) * g_rigX[i].rest;
        else g_ctrlWorld[i] = ctrlParentWorld((int)i) * g_rig.controls[i].local;
    };
    for (size_t i = 0; i < g_rig.controls.size(); i++) one(i);
    // controls whose parent comes later in the list (a leg's pole riding on its IK foot): once more
    for (size_t i = 0; i < g_rig.controls.size(); i++) if (ctrlParent((int)i) > (int)i || g_rig.controls[i].parent > (int)i) one(i);
}

// Mirrored behaviour (Maya's "Behavior" mirror): a right-side control's axes are its left twin's, mirrored
// and turned round, so the same rotation on both sides moves both arms the same way (out, in, forward...)
// instead of both swinging toward the same world side. The joints don't change: the controls' offsets take it.
void rigMirrorBehavior(int first) {
    const int nC = (int)g_rig.controls.size();
    if (first < 0 || first >= nC) return;
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    rigControlWorlds();
    const std::vector<Mat4> W0 = g_ctrlWorld;
    std::vector<Mat4> W1 = W0;
    std::vector<char> changed(nC, 0);
    std::map<std::string, int> byName;
    for (int i = first; i < nC; i++) byName[g_rig.controls[i].name] = i;
    for (int i = first; i < nC; i++) {
        const RigControl& c = g_rig.controls[i];
        const int kind = g_rigX[i].kind;
        if (kind != 0 && kind != 1) continue;
        if (kind == 0 && (c.joint < 0 || c.ikUpper >= 0)) continue;
        std::string nm = c.name;
        const size_t at = nm.rfind("_r_");
        if (at == std::string::npos) continue;
        nm.replace(at, 3, "_l_");
        auto it = byName.find(nm);
        if (it == byName.end() || g_rigX[it->second].kind != kind) continue;
        const Mat4 L = rotOnly(W0[it->second]);
        Mat4 Rr = Mat4::identity();
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) Rr.m[r][k] = -(r == 0 ? -L.m[r][k] : L.m[r][k]);
        bool same = true;
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) if (std::fabs(Rr.m[r][k] - rotOnly(W0[i]).m[r][k]) > 1e-3f) same = false;
        if (same) continue;
        const Vec3 p = W0[i].translation();
        Rr.m[0][3] = p.x; Rr.m[1][3] = p.y; Rr.m[2][3] = p.z;
        W1[i] = Rr; changed[i] = 1;
        rigLook(i).spare3[0] = 1.0f;   // its drawing mirrored back (the axes turned round turn an arrow round too)
    }
    for (int i = first; i < nC; i++) {
        RigControl& c = g_rig.controls[i];
        const int p = c.parent;
        const bool parentMoved = p >= 0 && p < nC && changed[p];
        if (!changed[i] && !parentMoved) continue;
        if (g_rigX[i].kind == 3) continue;
        // a control riding on a joint (fingers on the hand) hangs from that joint, which hasn't moved
        const bool rides = ctrlFollowNode(i) >= 0;
        if (rides && !changed[i]) continue;
        const Mat4 pw = rides ? ctrlParentWorld(i) : (p >= 0 && p < nC) ? W1[p] : Mat4::identity();
        c.local = c.bindLocal = inverse(pw) * W1[i];
        if (changed[i]) c.offset = inverse(W1[i]) * W0[i] * c.offset;
    }
    rigControlWorlds();
}

// A leg's pole rides on its IK foot (Maya's "follow foot"); Space can switch it to World or the COG
void poleFollowsFoot(int ik, int cog) {
    if (ik < 0 || ik >= (int)g_rig.controls.size()) return;
    const int pole = g_rig.controls[ik].pole;
    if (pole < 0 || pole >= (int)g_rig.controls.size()) return;
    rigControlWorlds();
    const Mat4 w = g_ctrlWorld[pole];
    g_rig.controls[pole].parent = ik;
    if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size());
    RigControlX& x = g_rigX[pole];
    x.space = 0; x.spaces[1] = -2; x.spaces[2] = cog; x.spaces[3] = -1;
    rigControlWorlds();
    g_rig.controls[pole].local = g_rig.controls[pole].bindLocal = inverse(g_ctrlWorld[ik]) * w;
    rigControlWorlds();
}

// Node depths (parents first), for pushing changes down the hierarchy
static std::vector<int> g_nodeOrder;

void nodeOrder(const Scene& sc) {
    const int n = (int)sc.nodeParents.size();
    if ((int)g_nodeOrder.size() == n) return;
    std::vector<int> depth(n, 0);
    for (int i = 0; i < n; i++) { int d = 0; for (int p = sc.nodeParents[i]; p >= 0 && d < 1000; p = sc.nodeParents[p]) d++; depth[i] = d; }
    g_nodeOrder.resize(n);
    for (int i = 0; i < n; i++) g_nodeOrder[i] = i;
    std::stable_sort(g_nodeOrder.begin(), g_nodeOrder.end(), [&](int a, int b) { return depth[a] < depth[b]; });
}

// W[node] changed to `nw`: its descendants keep their local transforms
static float axisAngleOf(const Mat4& r, Vec3& axis);
// How far into its driven range a corrective is: 0 at rest .. 1 at its full bend (the pivot's turn beyond its parent's)
float correctiveDrive(const Scene& sc, const std::vector<Mat4>& W, const RigCorrective& cr) {
    const int nN = (int)W.size();
    if (cr.parent < 0 || cr.parent >= nN || cr.pivot < 0 || cr.pivot >= nN) return 0;
    const Mat4 dF = rotOnly(W[cr.parent]) * inverse(rotOnly(sc.restWorld(cr.parent)));
    const Mat4 dJ = rotOnly(W[cr.pivot]) * inverse(rotOnly(sc.restWorld(cr.pivot)));
    Vec3 ax; const float ang = axisAngleOf(dJ * inverse(dF), ax);
    const float lo = std::clamp(cr.spare[0], 0.0f, 179.0f) * kPi / 180.0f, hi = std::max(cr.spare[0] + 1.0f, cr.maxAngle) * kPi / 180.0f;
    const float t = std::clamp((ang - lo) / std::max(1e-4f, hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);   // eased in and out, like flat-tangent driven keys
}
float correctiveAngleDeg(const Scene& sc, const std::vector<Mat4>& W, const RigCorrective& cr) {
    const int nN = (int)W.size();
    if (cr.parent < 0 || cr.parent >= nN || cr.pivot < 0 || cr.pivot >= nN) return 0;
    const Mat4 dF = rotOnly(W[cr.parent]) * inverse(rotOnly(sc.restWorld(cr.parent)));
    const Mat4 dJ = rotOnly(W[cr.pivot]) * inverse(rotOnly(sc.restWorld(cr.pivot)));
    Vec3 ax; return axisAngleOf(dJ * inverse(dF), ax) * 180.0f / kPi;
}
// The corrective's full move in world space now: out from the body's middle, up and forward, turned with its parent
Vec3 correctiveMoveWorld(const Scene& sc, const std::vector<Mat4>& W, const RigCorrective& cr) {
    const Vec3 up(0, 1, 0);
    Vec3 fwd = g_rigForward; fwd.y = 0; fwd = length(fwd) > 1e-5f ? normalize(fwd) : Vec3(0, 0, 1);
    Vec3 side = cross(up, fwd);
    int root = cr.node;
    while (root >= 0 && root < (int)sc.nodeParents.size() && sc.nodeParents[root] >= 0) root = sc.nodeParents[root];
    const Vec3 rel = sc.restWorld(cr.node).translation() - (root >= 0 ? sc.restWorld(root).translation() : Vec3(0, 0, 0));
    if (dot(rel, side) < 0) side = side * -1.0f;
    const Vec3 o = side * cr.move[0] + up * cr.move[1] + fwd * cr.move[2];
    if (cr.parent < 0 || cr.parent >= (int)W.size()) return o;
    const Mat4 carry = rotOnly(W[cr.parent]) * inverse(rotOnly(sc.restWorld(cr.parent)));
    return carry.transformPoint(o) - carry.transformPoint(Vec3(0, 0, 0));
}

void setNodeWorld(const Scene& sc, std::vector<Mat4>& W, int node, const Mat4& nw) {
    std::vector<Mat4> old = W;
    W[node] = nw;
    std::vector<char> moved(W.size(), 0);
    moved[node] = 1;
    for (int n : g_nodeOrder) {
        int p = n < (int)sc.nodeParents.size() ? sc.nodeParents[n] : -1;
        if (p < 0 || !moved[p] || n == node) continue;
        W[n] = W[p] * inverse(old[p]) * old[n];
        moved[n] = 1;
    }
}

// Twist about `axis` (world) of rotation `cur` relative to `rest`, both world matrices (radians)
static float twistAbout(const Mat4& rest, const Mat4& cur, const Vec3& axisW) {
    Vec3 a = normalize(axisW);
    Vec3 p = std::fabs(a.y) < 0.9f ? normalize(cross(a, Vec3(0, 1, 0))) : normalize(cross(a, Vec3(1, 0, 0)));
    // p carried by the change from rest to now, then laid back on the plane across the bone
    Mat4 d = orthoNormal(cur) * inverse(orthoNormal(rest));
    Vec3 q = d.transformPoint(p) - d.transformPoint(Vec3(0, 0, 0));
    // undo the swing: rotate the bone's rest axis onto its current axis first
    Vec3 a0 = d.transformPoint(a) - d.transformPoint(Vec3(0, 0, 0));
    Mat4 unswing = rotBetween(a0, a);
    q = unswing.transformPoint(q) - unswing.transformPoint(Vec3(0, 0, 0));
    q = q - a * dot(q, a);
    if (length(q) < 1e-6f) return 0;
    q = normalize(q);
    return std::atan2(dot(cross(p, q), a), dot(p, q));
}

static Mat4 blendRot(const Mat4& a, const Mat4& b, float t) { return orthoNormal(lerp(a, b, t)); }

static Vec3 rotV(const Mat4& m, const Vec3& v) { return Vec3(m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z, m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z, m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z); }
static Mat4 aboutPoint(const Vec3& p, const Vec3& axis, float rad) { return translation(p) * rotAxisAngle(axis, rad) * translation(p * -1.0f); }
// a rotation matrix as axis and angle (radians)
static float axisAngleOf(const Mat4& r, Vec3& axis) {
    const float c = std::clamp((r.m[0][0] + r.m[1][1] + r.m[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f);
    const float a = std::acos(c);
    Vec3 v(r.m[2][1] - r.m[1][2], r.m[0][2] - r.m[2][0], r.m[1][0] - r.m[0][1]);
    if (length(v) < 1e-6f) {
        if (a < 1e-3f) { axis = Vec3(1, 0, 0); return 0; }
        // 180 degrees: the axis from the diagonal
        Vec3 d(std::sqrt(std::max(0.0f, (r.m[0][0] + 1) * 0.5f)), std::sqrt(std::max(0.0f, (r.m[1][1] + 1) * 0.5f)), std::sqrt(std::max(0.0f, (r.m[2][2] + 1) * 0.5f)));
        if (r.m[0][1] < 0) d.y = -d.y;
        if (r.m[0][2] < 0) d.z = -d.z;
        axis = length(d) > 1e-6f ? normalize(d) : Vec3(1, 0, 0);
        return a;
    }
    axis = normalize(v);
    return a;
}

// The child that carries a joint's bone on (the neck from the chest, the middle finger from the wrist),
// not just the first one in the file
static int continuingChild(const Scene& sc, const std::vector<Mat4>& W, int node) {
    if (node < 0 || node >= (int)W.size()) return -1;
    const Vec3 p = W[node].translation();
    const int par = node < (int)sc.nodeParents.size() ? sc.nodeParents[node] : -1;
    Vec3 in = par >= 0 && par < (int)W.size() ? p - W[par].translation() : Vec3(0, 1, 0);
    if (length(in) < 1e-6f) in = Vec3(0, 1, 0);
    in = normalize(in);
    int best = -1; float bs = -1e9f;
    for (int n = 0; n < (int)sc.nodeParents.size() && n < (int)W.size(); n++) {
        if (sc.nodeParents[n] != node) continue;
        const std::string& nm = sc.nodeNames[n];
        if (nm.find("_cor") != std::string::npos) continue;
        Vec3 d = W[n].translation() - p;
        const float L = length(d);
        if (L < 1e-6f) continue;
        const float sc2 = dot(d * (1.0f / L), in) + (nm.find("twist") != std::string::npos ? -0.05f : 0.0f);
        if (sc2 > bs) { bs = sc2; best = n; }
    }
    return best;
}

// A hand at rest: its fingers (chains from the hand), which one is the thumb, and the palm's frame
struct HandRest {
    std::vector<std::vector<int>> chains;   // each finger, base to tip
    int thumb = -1;                         // index into chains
    std::vector<int> order;                 // the other fingers, index to pinky
    Vec3 D, side, n;                        // along the fingers, toward the index side, out of the palm
    float len = 0.05f;
};
static bool handRest(const Scene& sc, int hand, bool flip, HandRest& h) {
    h = HandRest();
    const int nN = (int)sc.nodeParents.size();
    if (hand < 0 || hand >= nN) return false;
    auto RP = [&](int n) { return sc.restWorld(n).translation(); };
    std::vector<std::vector<int>> kids(1);
    auto childrenOf = [&](int p) { std::vector<int> c; for (int n = 0; n < nN; n++) if (sc.nodeParents[n] == p) c.push_back(n); return c; };
    const Vec3 hp = RP(hand);
    for (int c : childrenOf(hand)) {
        const std::string& nm = sc.nodeNames[c];
        if (nm.find("_cor") != std::string::npos || nm.find("twist") != std::string::npos) continue;
        std::vector<int> ch = { c };
        for (int k = 0; k < 4; k++) {
            std::vector<int> cc = childrenOf(ch.back());
            if (cc.empty()) break;
            // the one going on in the same direction
            Vec3 dir = RP(ch.back()) - (ch.size() > 1 ? RP(ch[ch.size() - 2]) : hp);
            int best = -1; float bs = -2;
            for (int q : cc) { Vec3 d = RP(q) - RP(ch.back()); if (length(d) < 1e-6f || length(dir) < 1e-6f) continue; float sv = dot(normalize(d), normalize(dir)); if (sv > bs) { bs = sv; best = q; } }
            if (best < 0) break;
            ch.push_back(best);
        }
        if (ch.size() >= 2) h.chains.push_back(ch);
    }
    if (h.chains.empty()) return false;
    std::vector<Vec3> dirs;
    Vec3 mean(0, 0, 0);
    for (auto& ch : h.chains) { Vec3 d = normalize(RP(ch.back()) - RP(ch[0])); dirs.push_back(d); mean = mean + d; }
    mean = normalize(mean);
    if (h.chains.size() >= 3) {
        float lo = 2;
        for (size_t f = 0; f < dirs.size(); f++) { float v = dot(dirs[f], mean); if (v < lo) { lo = v; h.thumb = (int)f; } }
    }
    Vec3 D(0, 0, 0), avg(0, 0, 0); int cnt = 0;
    for (size_t f = 0; f < h.chains.size(); f++) if ((int)f != h.thumb) { D = D + dirs[f]; avg = avg + RP(h.chains[f][0]); cnt++; h.order.push_back((int)f); }
    if (cnt == 0) return false;
    D = normalize(D); avg = avg * (1.0f / cnt);
    h.D = D; h.len = std::max(1e-3f, length(avg - hp));
    // index first: the finger next to the thumb
    if (h.thumb >= 0) {
        const Vec3 tb = RP(h.chains[h.thumb][0]);
        std::sort(h.order.begin(), h.order.end(), [&](int a, int b) { return length(RP(h.chains[a][0]) - tb) < length(RP(h.chains[b][0]) - tb); });
    }
    Vec3 sd = h.order.size() >= 2 ? RP(h.chains[h.order.front()][0]) - RP(h.chains[h.order.back()][0]) : cross(D, Vec3(0, 1, 0));
    sd = sd - D * dot(sd, D);
    if (length(sd) < 1e-6f) sd = std::fabs(D.y) < 0.9f ? cross(D, Vec3(0, 1, 0)) : Vec3(1, 0, 0);
    h.side = normalize(sd);
    Vec3 n = normalize(cross(D, h.side));
    // the palm. Best cue: modelled fingers rest a little curled, so their tips sag toward the palm.
    // Then the thumb (it reaches toward the palm side), then palms down (a T-pose).
    float curlCue = 0;
    for (int f : h.order) {
        const auto& ch = h.chains[f];
        if (ch.size() < 3) continue;
        const Vec3 b0 = RP(ch[0]), d0 = RP(ch[1]) - b0;
        if (length(d0) < 1e-6f) continue;
        const Vec3 d = normalize(d0), tip = RP(ch.back()) - b0;
        const Vec3 sag = tip - d * dot(tip, d);
        curlCue += dot(sag, n) / std::max(1e-6f, length(tip));
    }
    float thumbCue = 0;
    if (h.thumb >= 0) { const auto& t = h.chains[h.thumb]; Vec3 v = (RP(t.back()) - RP(t[0])) + (RP(t[0]) - avg) * 0.5f; v = v - D * dot(v, D) - h.side * dot(v, h.side); thumbCue = dot(v, n) / std::max(1e-6f, h.len); }
    float sgn;
    if (std::fabs(curlCue) > 0.04f * std::max<size_t>(1, h.order.size())) sgn = curlCue;
    else if (std::fabs(thumbCue) > 0.05f) sgn = thumbCue;
    else sgn = -n.y;
    if (sgn < 0) n = n * -1.0f;
    if (flip) n = n * -1.0f;
    h.n = n;
    return true;
}

// The turns the hand's attributes give each finger joint, as rotations in the joint's parent space
static void handTurns(const Scene& sc, int hand, const RigLook& a, std::vector<std::pair<int, Mat4>>& out) {
    out.clear();
    float fc = 0; for (float v : a.fingerCurl) fc += std::fabs(v);
    if (std::fabs(a.fist) + std::fabs(a.cup) + std::fabs(a.spread) + std::fabs(a.relax) + fc < 1e-4f) return;
    HandRest h;
    if (!handRest(sc, hand, a.flipCurl != 0, h)) return;
    auto RP = [&](int n) { return sc.restWorld(n).translation(); };
    const float deg = kPi / 180.0f;
    const int nf = (int)h.order.size();
    // the middle of the palm (the middle finger's base): where the thumb folds toward
    Vec3 palmMid = RP(hand);
    if (nf > 0 && !h.chains[h.order[nf / 2]].empty()) palmMid = (RP(hand) + RP(h.chains[h.order[nf / 2]][0]) * 2.0f) * (1.0f / 3.0f);
    auto turnsFor = [&](std::vector<int> ch, int fi, bool thumb) {
        // a finger's metacarpal (palm bone) doesn't curl: the curl starts at the knuckle after it. (The thumb's
        // meta is its base joint, which does the swing across the palm.)
        if (!thumb && ch.size() > 2) { std::string n0 = sc.nodeNames[ch[0]]; for (char& c0 : n0) c0 = (char)std::tolower((unsigned char)c0); if (n0.find("_meta") != std::string::npos) ch.erase(ch.begin()); }
        for (size_t k = 0; k < ch.size(); k++) {
            const int j = ch[k];
            // the last joint (no tip joint after it, Jigsaw-style) bends along the way the one before it points
            const Vec3 b = k + 1 < ch.size() ? RP(ch[k + 1]) - RP(j) : k > 0 ? RP(j) - RP(ch[k - 1]) : Vec3(0, 0, 0);
            if (length(b) < 1e-6f) continue;
            Vec3 ax = cross(b, h.n);
            if (thumb) {
                // the thumb doesn't fold like a finger: it bends across the palm, toward the middle of the hand
                // and into it (its nail faces sideways), so its tip ends on the fingers in a fist
                Vec3 toMid = palmMid - RP(j);
                toMid = toMid - b * (dot(toMid, b) / std::max(1e-8f, dot(b, b)));
                const Vec3 T = (length(toMid) > 1e-6f ? normalize(toMid) * 0.6f : Vec3(0, 0, 0)) + h.n * 0.8f;
                ax = cross(b, T);
            }
            if (length(ax) < 1e-6f) continue;
            ax = normalize(ax);
            const float t = nf > 1 ? (float)fi / (nf - 1) : 0.0f;   // 0 index .. 1 pinky
            // each finger's own curl on top (thumb, index, middle, ring, pinky)
            const int slot = thumb ? 0 : std::min(4, 1 + fi);
            // the thumb's base hardly curls (it swings across instead, below); its last two joints do (at 10:
            // about 15 / 35 / 45 degrees)
            float curl = thumb ? (a.fist + a.fingerCurl[0]) * (k == 0 ? 1.5f : k == 1 ? 3.5f : 4.5f) : (a.fist + a.fingerCurl[slot]) * 9.0f + a.relax * (1.5f + 3.5f * t);
            // relax: the thumb eases in too - mostly at its base and middle, only a little at its last joint
            if (thumb) curl += a.relax * (k == 0 ? 1.2f : k == 1 ? 2.0f : 0.7f);
            // cup: the hand round a ball - every joint of each finger curves a little (at 10: about 30 / 35 / 25
            // degrees, the outer fingers a touch more), so the fingertips meet the ball's surface
            if (!thumb) curl += a.cup * (k == 0 ? 3.0f * (0.85f + 0.3f * t) : k == 1 ? 3.5f : 2.5f);
            else curl += a.cup * (k == 0 ? 0.5f : 2.0f);
            Mat4 R = rotAxisAngle(ax, curl * deg);
            if (k == 0) {
                // spread: fan out about the palm normal (thumb and index one way, ring and pinky the other);
                // a cupped hand fans a little too (the ball's wider than a flat hand)
                const float w = thumb ? 2.0f : 1.5f - 3.0f * t;
                const float sgn = dot(cross(h.n, b), h.side) >= 0 ? 1.0f : -1.0f;
                const float spr = a.spread * 2.0f + (thumb ? 0.0f : std::max(0.0f, a.cup) * 0.5f);
                R = rotAxisAngle(h.n, spr * w * sgn * deg) * R;
                if (thumb && std::fabs(a.fist + a.fingerCurl[0]) > 1e-4f) {
                    // in a fist the thumb's base swings round across the palm so the thumb lies over the fingers
                    const float s2 = dot(cross(h.D, b), h.n) >= 0 ? 1.0f : -1.0f;
                    R = rotAxisAngle(h.D, (a.fist + a.fingerCurl[0]) * 2.5f * s2 * deg) * R;
                }
                if (thumb && std::fabs(a.relax) > 1e-4f) {
                    // relaxed, the thumb also drifts a little in toward the palm
                    const float s2 = dot(cross(h.D, b), h.n) >= 0 ? 1.0f : -1.0f;
                    R = rotAxisAngle(h.D, a.relax * 1.2f * s2 * deg) * R;
                }
                if (thumb && std::fabs(a.cup) > 1e-4f) {
                    // the thumb swings round under the ball to face the fingers
                    const float s2 = dot(cross(h.D, b), h.n) >= 0 ? 1.0f : -1.0f;
                    R = rotAxisAngle(h.D, a.cup * 4.0f * s2 * deg) * R;
                }
            }
            const int par = sc.nodeParents[j];
            const Mat4 PR = par >= 0 ? rotOnly(sc.restWorld(par)) : Mat4::identity();
            out.push_back({ j, inverse(PR) * R * PR });
        }
    };
    for (int f = 0; f < nf; f++) turnsFor(h.chains[h.order[f]], f, false);
    if (h.thumb >= 0) turnsFor(h.chains[h.thumb], 0, true);
}

// Edit shape mode, and the shape's own placement (offset, turn, scale) in the control's space
bool g_editShape = false;
Mat4 shapeMatrix(const RigLook& lk) {
    const float trs[9] = { lk.off[0], lk.off[1], lk.off[2], lk.rot[0], lk.rot[1], lk.rot[2], lk.scl[0], lk.scl[1], lk.scl[2] };
    Mat4 m = trsMatrix(trs, 0);
    if (lk.spare3[0] > 0.5f) for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) m.m[r][k] = -m.m[r][k];   // a mirrored side's drawing
    return m;
}

// A control drawn as a box of these half sizes (world axes at rest), its centre moved by a world offset
void ctrlBoxLook(int i, const Vec3& half, const Vec3& worldOff) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    rigControlWorlds();
    RigControl& c = g_rig.controls[i];
    const Mat4 R = rotOnly(g_ctrlWorld[i]);
    RigLook& lk = rigLook(i);
    c.shape = 2;
    const float h[3] = { half.x, half.y, half.z };
    for (int k = 0; k < 3; k++) {
        float e = 0;
        for (int j = 0; j < 3; j++) e += std::fabs(R.m[j][k]) * h[j];   // the local axis k measured across the world box
        lk.scl[k] = std::max(0.05f, e / std::max(1e-5f, c.size * 0.6f));
    }
    const Vec3 lo = Vec3(R.m[0][0] * worldOff.x + R.m[1][0] * worldOff.y + R.m[2][0] * worldOff.z,
                         R.m[0][1] * worldOff.x + R.m[1][1] * worldOff.y + R.m[2][1] * worldOff.z,
                         R.m[0][2] * worldOff.x + R.m[1][2] * worldOff.y + R.m[2][2] * worldOff.z);
    lk.off[0] = lo.x; lk.off[1] = lo.y; lk.off[2] = lo.z;
}

// A control's frame turned to the world (its pivot kept, the joint it drives left exactly as it was):
// the COG, like an animator expects it. Its child controls keep where they are.
void ctrlWorldAligned(int i) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    rigControlWorlds();
    const std::vector<Mat4> before = g_ctrlWorld;
    RigControl& c = g_rig.controls[i];
    const Mat4 oldW = before[i];
    // the character's own facing: Y up, Z the way it looks, X to its left
    Vec3 F = g_rigForward; F.y = 0; F = length(F) > 1e-4f ? normalize(F) : Vec3(0, 0, 1);
    const Vec3 Xa = normalize(cross(Vec3(0, 1, 0), F));
    Mat4 nw = Mat4::identity();
    for (int r = 0; r < 3; r++) { nw.m[r][0] = (&Xa.x)[r]; nw.m[r][1] = r == 1 ? 1.0f : 0.0f; nw.m[r][2] = (&F.x)[r]; }
    { const Vec3 t = oldW.translation(); nw.m[0][3] = t.x; nw.m[1][3] = t.y; nw.m[2][3] = t.z; }
    c.offset = inverse(nw) * oldW * c.offset;
    {
        // the drawing stays where it was in the world (a head box offset above the head stays above it)
        RigLook& lk = rigLook(i);
        const Mat4 D = inverse(rotOnly(nw)) * rotOnly(oldW);   // old axes -> new axes
        const Vec3 o(lk.off[0], lk.off[1], lk.off[2]);
        for (int r = 0; r < 3; r++) lk.off[r] = D.m[r][0] * o.x + D.m[r][1] * o.y + D.m[r][2] * o.z;
        // a box: how far it reaches along each new axis (no Shape turn: a fresh rig's controls read 0 0 0)
        float ns[3] = { 0, 0, 0 };
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) ns[r] += std::fabs(D.m[r][k]) * lk.scl[k];
        for (int k = 0; k < 3; k++) { lk.scl[k] = std::max(0.02f, ns[k]); lk.rot[k] = 0.0f; }
    }
    c.local = c.bindLocal = inverse(ctrlParentWorld(i)) * nw;
    rigControlWorlds();
    for (int k = 0; k < (int)g_rig.controls.size(); k++)
        if (g_rig.controls[k].parent == i && ctrlFollowNode(k) < 0) {
            g_rig.controls[k].local = g_rig.controls[k].bindLocal = inverse(ctrlParentWorld(k)) * before[k];
        }
    rigControlWorlds();
}

// the shape moved by a world offset (its pivot stays)
void ctrlOffsetWorld(int i, const Vec3& w) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    rigControlWorlds();
    const Mat4 R = rotOnly(g_ctrlWorld[i]);
    RigLook& lk = rigLook(i);
    lk.off[0] = R.m[0][0] * w.x + R.m[1][0] * w.y + R.m[2][0] * w.z;
    lk.off[1] = R.m[0][1] * w.x + R.m[1][1] * w.y + R.m[2][1] * w.z;
    lk.off[2] = R.m[0][2] * w.x + R.m[1][2] * w.y + R.m[2][2] * w.z;
}

// The finishing looks both builders share (Maya-rig style): a flat world-aligned box for the COG, an arrow
// over each shoulder for the clavicles (outside the mesh), the head's box floating above it
void rigLookPolish(App& app, float H) {
    const Scene& sc = app.scene;
    for (int i = 0; i < (int)g_rig.controls.size(); i++) {
        RigControl& c = g_rig.controls[i];
        std::string nm = c.name;
        for (char& ch : nm) ch = (char)std::tolower((unsigned char)ch);
        const std::string jn = c.joint >= 0 && c.joint < sc.nodeCount() ? sc.nodeNames[c.joint] : "";
        std::string jl = jn; for (char& ch : jl) ch = (char)std::tolower((unsigned char)ch);
        const bool trunk = c.ikUpper < 0 && i < (int)g_rigX.size() && g_rigX[i].kind != 2 && g_rigX[i].kind != 8 &&
            (jl.find("spine") != std::string::npos || jl.find("neck") != std::string::npos || jl.find("pelvis") != std::string::npos ||
             jl.find("hips") != std::string::npos || jl.find("chest") != std::string::npos ||
             nm.find("spine") != std::string::npos || nm.find("hips") != std::string::npos || nm.find("chest") != std::string::npos ||
             (jl.find("head") != std::string::npos && jl.find("end") == std::string::npos && jl.find("top") == std::string::npos));
        if (trunk && nm.find("cog") == std::string::npos) { ctrlWorldAligned(i); if (c.shape == 0 || c.shape == 1) c.axis = 1; }
        // master and global: the character's facing too (Z forward), lying flat on the ground
        if (nm == "master_ctrl" || nm == "global_ctrl") { ctrlWorldAligned(i); c.axis = 1; }
        if (nm.find("cog") != std::string::npos) {
            ctrlWorldAligned(i);
            ctrlBoxLook(i, Vec3(0.14f * H, 0.035f * H, 0.10f * H), Vec3(0, 0, 0));
        } else if (jl.find("clavicle") != std::string::npos || jl.find("shoulder") != std::string::npos) {
            if (c.ikUpper >= 0) continue;
            c.shape = 10;
            c.size = std::max(c.size, 0.045f * H);
            // above the shoulder and out along the clavicle, away from the neck
            Vec3 along(0, 0, 0);
            const int ch = continuingChild(sc, app.nodeWorld, c.joint);
            if (ch >= 0) { along = app.nodeWorld[ch].translation() - app.nodeWorld[c.joint].translation(); along.y = 0; }
            ctrlOffsetWorld(i, Vec3(0, 0.07f * H, 0) + along * 0.45f);
            // the arrow points out along the clavicle, towards the shoulder, on both sides (mirroring the right
            // side's behaviour can leave its drawing pointing back at the neck)
            {
                rigControlWorlds();
                RigLook& lk = rigLook(i);
                const Vec3 ld = c.axis == 2 ? Vec3(0, 1, 0) : Vec3(0, 0, 1);
                const Mat4 M = rotOnly(g_ctrlWorld[i]) * shapeMatrix(lk);
                const Vec3 wd = M.transformPoint(ld) - M.transformPoint(Vec3(0, 0, 0));
                Vec3 want = along;
                if (dot(want, want) < 1e-10f) want = Vec3(app.nodeWorld[c.joint].translation().x >= 0 ? 1.0f : -1.0f, 0, 0);
                if (dot(wd, want) < 0) { const int k = c.axis == 2 ? 1 : 2; lk.scl[k] = -lk.scl[k]; }
            }
        } else if ((jl.find("head") != std::string::npos && jl.find("end") == std::string::npos && jl.find("top") == std::string::npos) && c.shape != 2 && c.ikUpper < 0) {
            const Vec3 hp = app.nodeWorld[c.joint].translation();
            Vec3 top = hp + Vec3(0, 0.12f * H, 0);
            for (int n = 0; n < sc.nodeCount(); n++) if (sc.nodeParents[n] == c.joint) { std::string cn = sc.nodeNames[n]; for (char& ch : cn) ch = (char)std::tolower((unsigned char)ch); if (cn.find("end") != std::string::npos || cn.find("top") != std::string::npos) top = app.nodeWorld[n].translation(); }
            ctrlBoxLook(i, Vec3(0.065f * H, 0.022f * H, 0.065f * H), (top - hp) + Vec3(0, 0.04f * H, 0));
        }
    }
    rigControlWorlds();
}

// the arm IK a hand switch control (kind 9) switches: the IK handle at its hand
int handSwitchIK(int ctrl) {
    if (ctrl < 0 || ctrl >= (int)g_rigX.size() || g_rigX[ctrl].kind != 9) return -1;
    const int hand = g_rigX[ctrl].joint2;
    for (int k = 0; k < (int)g_rig.controls.size() && k < (int)g_rigX.size(); k++)
        if (g_rigX[k].kind == 1 && g_rig.controls[k].joint == hand && g_rig.controls[k].ikUpper >= 0) return k;
    return -1;
}

// a settings control on the hand (fist, cup, spread, relax), riding on it above the back of the hand
int addFingerAttrCtrl(App& app, int hand, int side, float H) {
    const Scene& sc = app.scene;
    HandRest h;
    if (!handRest(sc, hand, false, h)) return -1;
    float col[3]; sideColor(side, col);
    for (float& c : col) c = std::min(1.0f, c * 0.6f + 0.4f);
    std::string nm = sc.nodeNames[hand]; size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
    rigControlWorlds();
    const Vec3 hp = app.nodeWorld[hand].translation();
    // a sphere out past the back of the hand, clear of the mesh
    const Vec3 p = hp + h.D * (h.len * 0.3f) - h.n * (h.len * 1.7f);
    int c = addLocator((nm + "_switch_ctrl").c_str(), p, 3, H * 0.016f, col, -1);
    if (c < 0) return -1;
    if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size());
    RigControlX& x = g_rigX[c];
    x.kind = 9; x.joint2 = hand; x.pad[0] = 1.0f;
    g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(orthoNormal(app.nodeWorld[hand])) * translation(p);
    return c;
}

// Spline IK spine (Maya: IK spline handle / Unreal: spline IK): a curve from the hips to the chest whose ends
// leave along the hips' and chest's own directions, bent by the mid control. The joints sit along it by
// length and turn with it, the twist shared from the hips to the chest. At rest it's exactly the bind pose.
static Vec3 bez(const Vec3* P, float u) { const float v = 1 - u; return P[0] * (v * v * v) + P[1] * (3 * v * v * u) + P[2] * (3 * v * u * u) + P[3] * (u * u * u); }
static Vec3 bezD(const Vec3* P, float u) { const float v = 1 - u; return (P[1] - P[0]) * (3 * v * v) + (P[2] - P[1]) * (6 * v * u) + (P[3] - P[2]) * (3 * u * u); }
// The COG a spine hangs from (its hips control's parent): it carries the spine's IK / FK and stretch settings
int spineCog(const RigSpineIK& sp) {
    if (sp.hips < 0 || sp.hips >= (int)g_rig.controls.size()) return -1;
    // Quick auto-rig: the COG is the hips control itself (pelvis_COG drives the pelvis)
    if (sp.hips < (int)g_rigX.size() && g_rigX[sp.hips].sub == 4) return sp.hips;
    const int c = g_rig.controls[sp.hips].parent;
    return c >= 0 && c < (int)g_rig.controls.size() ? c : -1;
}

struct ArcTable {
    float len[33] = {};
    void build(const Vec3* P) { Vec3 prev = P[0]; len[0] = 0; for (int k = 1; k <= 32; k++) { Vec3 q = bez(P, k / 32.0f); len[k] = len[k - 1] + length(q - prev); prev = q; } }
    float param(float frac) const {
        const float want = std::clamp(frac, 0.0f, 1.0f) * len[32];
        for (int k = 1; k <= 32; k++) if (len[k] >= want) { const float seg = std::max(1e-9f, len[k] - len[k - 1]); return ((k - 1) + (want - len[k - 1]) / seg) / 32.0f; }
        return 1.0f;
    }
};

static void applySpineIK(App& app, std::vector<Mat4>& W, const RigSpineIK& sp, std::vector<Vec3>* curveOut) {
    const int n = (int)sp.joints.size();
    if (n < 2 || sp.hips < 0 || sp.chest < 0 || sp.hips >= (int)g_ctrlWorld.size() || sp.chest >= (int)g_ctrlWorld.size()) return;
    for (int j : sp.joints) if (j < 0 || j >= (int)W.size()) return;
    const Scene& sc = app.scene;
    const Mat4 H = g_ctrlWorld[sp.hips] * g_rig.controls[sp.hips].offset;
    const Mat4 C = g_ctrlWorld[sp.chest] * g_rig.controls[sp.chest].offset;
    const int cogC = spineCog(sp);
    if (cogC >= 0 && rigLook(cogC).spare2[0] > 0.5f) {
        // FK: each spine joint turns with its FK control (the top one with the chest control); joints without
        // one keep their rest turn on the joint below
        for (int k = 1; k < n; k++) {
            const int j = sp.joints[k], pj = sc.nodeParents[j];
            if (pj < 0 || pj >= (int)W.size()) continue;
            Mat4 rot;
            int f = -1;
            for (int i = 0; i < (int)g_rig.controls.size() && i < (int)g_rigX.size(); i++) if (g_rigX[i].sub == 3 && g_rigX[i].kind == 0 && g_rigX[i].joint2 == j) { f = i; break; }
            if (f >= 0) rot = rotOnly(g_ctrlWorld[f]) * inverse(rotOnly(g_rigX[f].rest)) * rotOnly(sc.restWorld(j));
            else if (k == n - 1) rot = rotOnly(C);
            else rot = rotOnly(W[pj]) * inverse(rotOnly(sc.restWorld(pj))) * rotOnly(sc.restWorld(j));
            const Vec3 pos = W[pj].transformPoint((inverse(sc.restWorld(pj)) * sc.restWorld(j)).translation());
            Mat4 nw = rot; nw.m[0][3] = pos.x; nw.m[1][3] = pos.y; nw.m[2][3] = pos.z;
            setNodeWorld(sc, W, j, nw);
        }
        if (curveOut) curveOut->clear();
        return;
    }
    const bool noStretch = cogC >= 0 && rigLook(cogC).spare2[1] > 0.5f;
    std::vector<Vec3> rp(n);
    std::vector<float> rl(n, 0);
    for (int k = 0; k < n; k++) rp[k] = sc.restWorld(sp.joints[k]).translation();
    for (int k = 1; k < n; k++) rl[k] = rl[k - 1] + length(rp[k] - rp[k - 1]);
    const float total = std::max(1e-5f, rl[n - 1]);
    const Mat4 dH = rotOnly(H) * inverse(rotOnly(sc.restWorld(sp.joints[0])));
    const Mat4 dC = rotOnly(C) * inverse(rotOnly(sc.restWorld(sp.joints[n - 1])));
    Vec3 tH = rp[1] - rp[0], tC = rp[n - 1] - rp[n - 2];
    tH = length(tH) > 1e-6f ? normalize(tH) : Vec3(0, 1, 0);
    tC = length(tC) > 1e-6f ? normalize(tC) : Vec3(0, 1, 0);
    const float hl = total / 3.0f;
    const Vec3 R[4] = { rp[0], rp[0] + tH * hl, rp[n - 1] - tC * hl, rp[n - 1] };
    Vec3 mid(0, 0, 0);
    if (sp.mid >= 0 && sp.mid < (int)g_ctrlWorld.size())
        mid = g_ctrlWorld[sp.mid].translation() - (ctrlParentWorld(sp.mid) * g_rig.controls[sp.mid].bindLocal).translation();
    const Vec3 p0 = W[sp.joints[0]].translation(), p3 = C.translation();
    // the chest hangs from the mid (it goes where the mid goes): then the chest's end of the curve already
    // carries the mid's push, and adding it again would throw that end past the chest (the curve folds back
    // and the joints at the top flip). Only the hips' end takes the push then.
    bool chestUnderMid = false;
    for (int c = sp.chest; c >= 0 && c < (int)g_rig.controls.size(); c = g_rig.controls[c].parent) if (c == sp.mid && c != sp.chest) { chestUnderMid = true; break; }
    Vec3 P[4] = { p0, p0 + rotV(dH, tH) * hl + mid * (4.0f / 3.0f), p3 - rotV(dC, tC) * hl + (chestUnderMid ? Vec3(0, 0, 0) : mid * (4.0f / 3.0f)), p3 };
    {
        // never let the inner points pass the ends (or each other) along hips -> chest: the curve can bend as
        // far as you like, but it can't fold back on itself
        const Vec3 ax3 = p3 - p0;
        const float L = length(ax3);
        if (L > 1e-5f) {
            const Vec3 ax = ax3 * (1.0f / L);
            auto clampAlong = [&](Vec3& q, float lo, float hi) { const float a = dot(q - p0, ax); const float c = std::clamp(a, lo, hi); q = q + ax * (c - a); };
            clampAlong(P[1], 0.05f * L, 0.80f * L);
            clampAlong(P[2], std::max(0.20f * L, dot(P[1] - p0, ax)), 0.95f * L);
        }
    }
    ArcTable ar, ac; ar.build(R); ac.build(P);
    // stretch off: the joints keep their lengths along the curve (they stop short of a chest pulled away)
    const float fs = noStretch && ac.len[32] > total ? total / ac.len[32] : 1.0f;
    // The turn at each joint, carried up the curve a small step at a time (parallel transport) from the hips:
    // each step only follows how much the curve's direction changes there, so a curve that folds back on
    // itself (the mid above the chest) bends round smoothly instead of flipping. The chest's twist is then
    // spread along it (Maya's spline IK advanced twist).
    auto tanAt = [&](const Vec3* B4, float u) { Vec3 t = bezD(B4, u); return length(t) > 1e-7f ? normalize(t) : Vec3(0, 0, 0); };
    std::vector<Mat4> Qk(n, Mat4::identity());
    std::vector<Vec3> TcK(n);
    {
        Vec3 pr = tanAt(R, 0.0f), pc = tanAt(P, 0.0f);
        if (length(pr) < 0.5f) pr = tH;
        if (length(pc) < 0.5f) pc = rotV(dH, tH);
        Mat4 Q = rotOnly(rotBetween(rotV(dH, pr), pc) * dH);
        Qk[0] = Q; TcK[0] = pc;
        const int S = 8;
        for (int k = 1; k < n; k++) {
            const float f0 = rl[k - 1] / total, f1 = rl[k] / total;
            for (int s2 = 1; s2 <= S; s2++) {
                const float f = f0 + (f1 - f0) * s2 / S;
                const Vec3 tr = tanAt(R, ar.param(f)), tc = tanAt(P, ac.param(f * fs));
                if (length(tr) < 0.5f || length(tc) < 0.5f) continue;
                // Q' = (turn of the current curve) * Q * (turn of the rest curve)^-1: keeps Q * tr == tc
                Q = rotOnly(rotBetween(pc, tc) * Q * inverse(rotBetween(pr, tr)));
                pr = tr; pc = tc;
            }
            Qk[k] = Q; TcK[k] = pc;
        }
        // the twist left between the carried frame and the chest's, about the curve's end direction
        const Vec3 tEnd = TcK[n - 1];
        Vec3 ref = rotV(rotOnly(sc.restWorld(sp.joints[n - 1])), Vec3(0, 0, 1));
        if (std::fabs(dot(ref, tC)) > 0.9f) ref = rotV(rotOnly(sc.restWorld(sp.joints[n - 1])), Vec3(1, 0, 0));
        Vec3 a = rotV(Qk[n - 1], ref), b = rotV(dC, ref);
        a = a - tEnd * dot(a, tEnd); b = b - tEnd * dot(b, tEnd);
        if (length(a) > 1e-5f && length(b) > 1e-5f) {
            a = normalize(a); b = normalize(b);
            const float tw = std::atan2(dot(cross(a, b), tEnd), dot(a, b));
            for (int k = 1; k < n; k++) Qk[k] = rotOnly(rotAxisAngle(TcK[k], tw * rl[k] / total) * Qk[k]);
        }
    }
    for (int k = 1; k < n; k++) {
        const float f = rl[k] / total;
        const float ur = ar.param(f), uc = ac.param(f * fs);
        const Vec3 Rr = bez(R, ur), Rc = bez(P, uc);
        const Mat4 Q = Qk[k];
        Mat4 nw = rotOnly(Q * rotOnly(sc.restWorld(sp.joints[k])));
        const Vec3 pos = Rc + rotV(Q, rp[k] - Rr);
        nw.m[0][3] = pos.x; nw.m[1][3] = pos.y; nw.m[2][3] = pos.z;
        setNodeWorld(sc, W, sp.joints[k], nw);
    }
    if (curveOut) { curveOut->clear(); for (int k = 0; k <= 24; k++) curveOut->push_back(bez(P, k / 24.0f)); }
}

void rigApply(App& app, std::vector<Mat4>& W) {
    g_curW = &W;
    g_ctrlOverride.clear();
    if (!g_rig.on || (g_rig.controls.empty() && g_curves.empty())) {
        g_ctrlWorld.clear(); rigControlWorlds(); if (!g_curves.empty()) curvesUpdate(app, app.nodeWorld);
        constraintsApply(app, W, 0);
        return;
    }
    const Scene& sc = app.scene;
    nodeOrder(sc);
    const int nN = (int)W.size();
    const int nC = (int)g_rig.controls.size();
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    const bool drawCurves = &W == &app.nodeWorld;
    if (drawCurves) g_spineCurves.assign(g_spineIKs.size(), {});
    auto spineCurve = [&](int s) -> std::vector<Vec3>* { return drawCurves && s >= 0 && s < (int)g_spineCurves.size() ? &g_spineCurves[s] : nullptr; };
    // hand settings controls: the finger turns. Fingers with an FK control turn through it (its parent space,
    // so the control follows); the rest turn their joints directly after the pass below.
    g_ctrlPre.clear();
    std::vector<std::pair<int, Mat4>> directTurns;
    {
        std::vector<int> ctrlOfNode(nN, -1);
        for (int i = 0; i < nC; i++) { const RigControl& c = g_rig.controls[i]; if (c.joint >= 0 && c.joint < nN && c.con > 0 && c.ikUpper < 0) ctrlOfNode[c.joint] = i; }
        // fingers an IK handle is posing (IK on) are left to it
        std::vector<char> ikPosed(nN, 0);
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            if (c.ikUpper >= 0 && g_rigX[i].ikfk >= 0.5f) for (int q : { c.ikUpper, c.ikLower, c.joint }) if (q >= 0 && q < nN) ikPosed[q] = 1;
        }
        std::vector<std::pair<int, Mat4>> turns;
        for (int i = 0; i < nC; i++) {
            if (g_rigX[i].kind != 9 || g_rigX[i].joint2 < 0 || g_rigX[i].joint2 >= nN) continue;
            handTurns(sc, g_rigX[i].joint2, rigLook(i), turns);
            for (auto& [j, R] : turns) {
                if (j >= nN || ikPosed[j]) continue;
                const int ci = ctrlOfNode[j];
                if (ci >= 0) {
                    // the turn is in the joint's parent space; the control's parent may face another way
                    // (mirrored right side, a world-aligned hand control): turn it into that space
                    Mat4 Rc = R;
                    const int pc = g_rig.controls[ci].parent, pj = sc.nodeParents[j];
                    // the frame the control hangs in at rest: the joint it rides on (fingers riding the hand -
                    // the same as the turn's own frame), else its parent control (which may be mirrored, the right side)
                    const int fn = ctrlFollowNode(ci);
                    if (pj >= 0 && (fn >= 0 || (pc >= 0 && pc < nC))) {
                        const Mat4 CP = fn >= 0 ? rotOnly(sc.restWorld(fn)) : rotOnly(g_rigX[pc].rest);
                        const Mat4 M = inverse(CP) * rotOnly(sc.restWorld(pj));
                        Rc = M * R * inverse(M);
                    }
                    const Vec3 p = (ctrlZero(ci) * g_rig.controls[ci].bindLocal).translation();
                    g_ctrlPre[ci] = translation(p) * Rc * translation(p * -1.0f);
                }
                else directTurns.push_back({ j, R });
            }
        }
    }
    rigControlWorlds();
    // controls following constraints (their targets as they are now), then everything under them
    if (constraintsApply(app, W, 1)) rigControlWorlds();
    // curves first (their points ride on controls), then again for controls on motion paths
    curvesUpdate(app, W);
    if (!g_curvePaths.empty()) { rigControlWorlds(); curvesUpdate(app, W); }
    // which joints each control drives (FK / point / parent), applied parents first
    std::vector<int> byNode(nN, -1);
    for (int i = 0; i < nC; i++) { const RigControl& c = g_rig.controls[i]; if (c.joint >= 0 && c.joint < nN && c.con > 0 && c.ikUpper < 0) byNode[c.joint] = i; }
    // controls riding on a joint (fingers on the hand, face on the head) - and everything under them - go after the IK
    std::vector<char> late(nC, 0);
    for (int i = 0; i < nC; i++) { const int p = ctrlParent(i), p0 = g_rig.controls[i].parent; late[i] = ctrlFollowNode(i) >= 0 || (p >= 0 && p < i && late[p]) || (p0 >= 0 && p0 < i && late[p0]); }
    // IK spines (one per rigged character): applied when the walk reaches their first bending joint
    std::vector<int> spineAt(nN, -1);
    std::vector<char> inSpine(nN, 0), spineDone(g_spineIKs.size(), 1);
    for (size_t s = 0; s < g_spineIKs.size(); s++) {
        const RigSpineIK& sp = g_spineIKs[s];
        if (sp.joints.size() < 2 || sp.joints[1] < 0 || sp.joints[1] >= nN) continue;
        spineDone[s] = 0;
        spineAt[sp.joints[1]] = (int)s;
        for (size_t k = 1; k < sp.joints.size(); k++) if (sp.joints[k] >= 0 && sp.joints[k] < nN) inSpine[sp.joints[k]] = 1;
    }
    for (int n : g_nodeOrder) {
        if (n >= nN) continue;
        if (spineAt[n] >= 0 && !spineDone[spineAt[n]]) { applySpineIK(app, W, g_spineIKs[spineAt[n]], spineCurve(spineAt[n])); spineDone[spineAt[n]] = 1; }
        if (byNode[n] < 0 || late[byNode[n]]) continue;
        if (inSpine[n]) continue;
        const RigControl& c = g_rig.controls[byNode[n]];
        Mat4 t = g_ctrlWorld[byNode[n]] * c.offset;
        Mat4 nw = W[n];
        // neck stretch: a head control moved away from where the neck holds the head spreads the move
        // down the neck joints (each takes an even share), then the head goes where the control is
        if (c.con == 1 && byNode[n] < (int)g_rigLook.size() && g_rigLook[byNode[n]].spare3[2] > 0.5f) {
            const int p = sc.nodeParents[n];
            if (p >= 0 && p < nN) {
                std::vector<int> chain;   // neck joints, bottom first
                for (int q = p; q >= 0 && q < nN; q = sc.nodeParents[q]) {
                    std::string ln = sc.nodeNames[q]; for (char& ch : ln) ch = (char)std::tolower((unsigned char)ch);
                    if (ln.find("neck") == std::string::npos) break;
                    chain.insert(chain.begin(), q);
                }
                const Vec3 natural = (W[p] * inverse(sc.restWorld(p)) * sc.restWorld(n)).translation();
                const Vec3 d = t.translation() - natural;
                if (!chain.empty() && length(d) > 1e-5f) {
                    const Vec3 step = d * (1.0f / (float)(chain.size() + 1));
                    for (int q : chain) { Mat4 qw = W[q]; qw.m[0][3] += step.x; qw.m[1][3] += step.y; qw.m[2][3] += step.z; setNodeWorld(sc, W, q, qw); }
                }
            }
        }
        if (c.con == 1) nw = t;
        else if (c.con == 2) { for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = t.m[r][k]; }
        else if (c.con == 3) { nw.m[0][3] = t.m[0][3]; nw.m[1][3] = t.m[1][3]; nw.m[2][3] = t.m[2][3]; }
        setNodeWorld(sc, W, n, nw);
    }
    for (size_t s = 0; s < g_spineIKs.size(); s++) if (!spineDone[s]) applySpineIK(app, W, g_spineIKs[s], spineCurve((int)s));
    if (!g_curveIKs.empty()) { curvesUpdate(app, W); curvesApplyIK(app, W); }
    // IK: two bones reach the handle, bending toward the pole; blended with FK by the handle's IK/FK
    std::vector<std::pair<int, Mat4>> toePlant;   // ball roll: the toes held flat (joint, the turn that undoes the ball's)
    auto solveIK = [&](int i) {
        const RigControl& c = g_rig.controls[i];
        if (c.ikUpper < 0 || c.ikLower < 0 || c.joint < 0 || c.ikUpper >= nN || c.ikLower >= nN || c.joint >= nN) return;
        RigControlX& x = g_rigX[i];
        const float w = std::clamp(x.ikfk, 0.0f, 1.0f);
        const Mat4 fk[3] = { W[c.ikUpper], W[c.ikLower], W[c.joint] };
        if (w <= 0.0f) return;
        Mat4 handle = g_ctrlWorld[i] * c.offset;
        // foot roll: + rolls onto the ball (heel lifts), - back onto the heel (toes lift)
        // reverse foot pivots, Maya order: heel > toe tip > ball > ankle
        //   Foot roll: + onto the ball, - back on the heel; Ball roll: heel lifts, toes stay flat (run cycles);
        //   Toe roll: up on the tips of the toes; Heel roll: rock back on the heel
        Mat4 rollM = Mat4::identity(), ballM = Mat4::identity(); bool rolled = false, ballRolled = false;
        if (x.kind == 8) {
            const RigLook& fl = rigLook(i);
            // Foot roll like a Maya reverse foot: up to 30 degrees it rolls onto the ball (heel up, toes flat);
            // from 30 to 60 the ball hands over to the toe tip; past 60 it's all on the tip. Back: the heel.
            const float r = x.roll, bendLim = 30.0f, straight = 60.0f;
            const float ballFromRoll = r <= 0 ? 0.0f : r <= bendLim ? r : std::max(0.0f, bendLim * (straight - r) / (straight - bendLim));
            const float toeFromRoll = r > 0 ? r - ballFromRoll : 0.0f;
            const float ballA = ballFromRoll + fl.spare2[0], toeA = toeFromRoll + fl.spare2[1], heelA = std::max(0.0f, -r) + fl.spare2[2];
            if (std::fabs(ballA) + std::fabs(toeA) + std::fabs(heelA) > 1e-3f) {
                const Vec3 side(g_ctrlWorld[i].m[0][0], g_ctrlWorld[i].m[1][0], g_ctrlWorld[i].m[2][0]);
                const Vec3 ankle = handle.translation();
                Vec3 ballP = ankle + g_rigForward * (c.size * 0.6f);
                if (x.joint2 >= 0 && x.joint2 < nN) ballP = (handle * inverse(fk[2]) * W[x.joint2]).translation();
                Vec3 fwd = ballP - ankle; fwd.y = 0; fwd = length(fwd) > 1e-6f ? normalize(fwd) : g_rigForward;
                Vec3 heelP = ankle; heelP.y = sc.groundHeight; heelP = heelP - fwd * (c.size * 0.4f);
                Vec3 toeP = ballP + fwd * (length(ballP - ankle) * 0.5f); toeP.y = sc.groundHeight;
                auto about = [&](const Vec3& p, float deg) { return translation(p) * rotAxisAngle(side, deg * kPi / 180.0f) * translation(p * -1.0f); };
                const Mat4 Hh = std::fabs(heelA) > 1e-3f ? about(heelP, -heelA) : Mat4::identity();
                const Mat4 Ht = std::fabs(toeA) > 1e-3f ? about(toeP, toeA) : Mat4::identity();
                ballM = std::fabs(ballA) > 1e-3f ? about(ballP, ballA) : Mat4::identity();
                ballRolled = std::fabs(ballA) > 1e-3f;
                rollM = Hh * Ht;   // what the toes keep (they undo the ball's turn)
                handle = Hh * Ht * ballM * handle; rolled = true;
            }
        }
        // reverse foot: bank onto the outer / inner edge, twist about the heel or the toes
        if (x.kind == 8) {
            const RigLook& fa = rigLook(i);
            if (std::fabs(fa.bank) + std::fabs(fa.heelTwist) + std::fabs(fa.toeTwist) > 1e-3f) {
                const Mat4 cw = rotOnly(g_ctrlWorld[i]);
                const Vec3 up = normalize(rotV(cw, Vec3(0, 1, 0)));
                Vec3 fwd = rotV(cw, g_rigForward); fwd = fwd - up * dot(fwd, up);
                fwd = length(fwd) > 1e-6f ? normalize(fwd) : Vec3(0, 0, 1);
                const Vec3 left = normalize(cross(up, fwd));
                const Vec3 ankle = (g_ctrlWorld[i] * c.offset).translation();
                Vec3 ball = ankle + fwd * (c.size * 0.6f);
                if (x.joint2 >= 0 && x.joint2 < nN) ball = (g_ctrlWorld[i] * c.offset * inverse(fk[2]) * W[x.joint2]).translation();
                auto onGround = [&](Vec3 p) { p = p - up * dot(p - ankle, up); return p - up * std::max(0.0f, dot(ankle, up) - sc.groundHeight * up.y); };
                const Vec3 heel = onGround(ankle) - fwd * (c.size * 0.4f);
                const Vec3 toe = onGround(ball) + fwd * (length(ball - ankle) * 0.5f);
                int sd = 0; for (const Joint& jj : sc.joints) if (jj.node == c.joint) { sd = jj.side; break; }
                const Vec3 outer = sd == 2 ? left * -1.0f : left;
                const float wdt = c.size * 0.45f;
                Mat4 M = Mat4::identity();
                if (std::fabs(fa.bank) > 1e-3f) {
                    const Vec3 pv = onGround(ball) + (fa.bank > 0 ? outer : outer * -1.0f) * wdt;
                    const float sgn = dot(outer, left) > 0 ? -1.0f : 1.0f;   // the top of the foot tips toward the edge it rolls onto
                    M = aboutPoint(pv, fwd, sgn * fa.bank * kPi / 180.0f) * M;
                }
                if (std::fabs(fa.toeTwist) > 1e-3f) M = aboutPoint(toe, up, fa.toeTwist * kPi / 180.0f) * M;
                if (std::fabs(fa.heelTwist) > 1e-3f) M = aboutPoint(heel, up, fa.heelTwist * kPi / 180.0f) * M;
                handle = M * handle; rolled = true;
            }
        }
        Vec3 pa = W[c.ikUpper].translation(), pb = W[c.ikLower].translation(), pc = W[c.joint].translation();
        const float l1r = length(pb - pa), l2r = length(pc - pb);
        if (l1r < 1e-5f || l2r < 1e-5f) return;
        Vec3 t = handle.translation();
        Vec3 toT = t - pa;
        // the animator's lengths, then stretch to reach the handle (when on)
        const RigLook& sl = rigLook(i);
        float l1 = l1r * std::clamp(sl.upperLen, 0.05f, 10.0f), l2 = l2r * std::clamp(sl.lowerLen, 0.05f, 10.0f);
        if (sl.stretch && length(toT) > l1 + l2) { const float k = length(toT) / (l1 + l2); l1 *= k; l2 *= k; }
        const bool lengthsChanged = std::fabs(l1 - l1r) > 1e-6f || std::fabs(l2 - l2r) > 1e-6f;
        float d = std::clamp(length(toT), std::fabs(l1 - l2) + 1e-4f, l1 + l2 - 1e-4f);
        Vec3 dir = normalize(toT);
        Vec3 pole = (c.pole >= 0 && c.pole < (int)g_ctrlWorld.size()) ? g_ctrlWorld[c.pole].translation() : pb;
        Vec3 side = pole - pa;
        Vec3 bend = side - dir * dot(side, dir);
        if (length(bend) < 1e-5f) bend = (pb - pa) - dir * dot(pb - pa, dir);
        if (length(bend) < 1e-5f) bend = std::fabs(dir.y) < 0.9f ? cross(dir, Vec3(0, 1, 0)) : cross(dir, Vec3(1, 0, 0));
        bend = normalize(bend);
        float cosA = std::clamp((l1 * l1 + d * d - l2 * l2) / (2 * l1 * d), -1.0f, 1.0f);
        Vec3 nb = pa + (dir * cosA + bend * std::sqrt(1 - cosA * cosA)) * l1;
        Mat4 R1 = translation(pa) * rotBetween(pb - pa, nb - pa) * translation(pa * -1.0f);
        setNodeWorld(sc, W, c.ikUpper, R1 * W[c.ikUpper]);
        if (lengthsChanged) { Mat4 lw = W[c.ikLower]; lw.m[0][3] = nb.x; lw.m[1][3] = nb.y; lw.m[2][3] = nb.z; setNodeWorld(sc, W, c.ikLower, lw); }
        Vec3 pb2 = W[c.ikLower].translation(), pc2 = W[c.joint].translation();
        Vec3 goal = pa + dir * d;
        Mat4 R2 = translation(pb2) * rotBetween(pc2 - pb2, goal - pb2) * translation(pb2 * -1.0f);
        setNodeWorld(sc, W, c.ikLower, R2 * W[c.ikLower]);
        if (lengthsChanged) { Mat4 ew = W[c.joint]; ew.m[0][3] = goal.x; ew.m[1][3] = goal.y; ew.m[2][3] = goal.z; setNodeWorld(sc, W, c.joint, ew); }
        {
            Mat4 nw = W[c.joint];
            for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = handle.m[r][k];
            setNodeWorld(sc, W, c.joint, nw);
        }
        if (ballRolled && x.joint2 >= 0 && x.joint2 < nN) {
            // the toes stay where the heel / toe pivots put them: undo only the ball's turn
            Mat4 bw = W[x.joint2];
            const Vec3 bp = bw.translation();
            Mat4 rg = rollM; rg.m[0][3] = rg.m[1][3] = rg.m[2][3] = 0;
            Mat4 rb = ballM; rb.m[0][3] = rb.m[1][3] = rb.m[2][3] = 0;
            const Mat4 undo = rg * inverse(rb) * inverse(rg);
            setNodeWorld(sc, W, x.joint2, translation(bp) * undo * translation(bp * -1.0f) * bw);
            toePlant.push_back({ x.joint2, undo });   // again after the toe's own control has had its say
        }
        if (x.kind == 8 && x.joint2 >= 0 && x.joint2 < nN && std::fabs(rigLook(i).toeTap) > 1e-3f) {
            // toe tap: the toes lift (+) or curl down (-) at the ball
            const Vec3 bp = W[x.joint2].translation();
            const int tc = continuingChild(sc, W, x.joint2);
            Vec3 t = tc >= 0 ? W[tc].translation() - bp : bp - W[c.joint].translation();
            Vec3 u = W[c.joint].translation() - bp;
            Vec3 ax = cross(t, u);
            if (length(ax) > 1e-7f) setNodeWorld(sc, W, x.joint2, aboutPoint(bp, normalize(ax), rigLook(i).toeTap * kPi / 180.0f) * W[x.joint2]);
        }
        if (w < 1.0f) {
            const Mat4 ik[3] = { W[c.ikUpper], W[c.ikLower], W[c.joint] };
            const int nodes[3] = { c.ikUpper, c.ikLower, c.joint };
            for (int k = 0; k < 3; k++) {
                Mat4 m = blendRot(fk[k], ik[k], w);
                Vec3 p = fk[k].translation() * (1 - w) + ik[k].translation() * w;
                m.m[0][3] = p.x; m.m[1][3] = p.y; m.m[2][3] = p.z;
                if (k > 0) { m.m[0][3] = W[nodes[k]].m[0][3]; m.m[1][3] = W[nodes[k]].m[1][3]; m.m[2][3] = W[nodes[k]].m[2][3]; }
                setNodeWorld(sc, W, nodes[k], m);
            }
        }
    };
    for (int i = 0; i < nC; i++) if (ctrlFollowNode(i) < 0) solveIK(i);
    {
        rigControlWorlds();
        for (int n : g_nodeOrder) {
            if (n >= nN || byNode[n] < 0 || !late[byNode[n]]) continue;
            const RigControl& c = g_rig.controls[byNode[n]];
            Mat4 t = g_ctrlWorld[byNode[n]] * c.offset;
            Mat4 nw = W[n];
            if (c.con == 1) nw = t;
            else if (c.con == 2) { for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) nw.m[r][k] = t.m[r][k]; }
            else if (c.con == 3) { nw.m[0][3] = t.m[0][3]; nw.m[1][3] = t.m[1][3]; nw.m[2][3] = t.m[2][3]; }
            setNodeWorld(sc, W, n, nw);
        }
        rigControlWorlds();
        bool any = false;
        for (int i = 0; i < nC; i++) if (ctrlFollowNode(i) >= 0 && g_rig.controls[i].ikUpper >= 0) { solveIK(i); any = true; }
        if (any) rigControlWorlds();
        // the toe control rides on the foot and turned the toes with it: keep them planted (foot peel)
        if (!toePlant.empty()) {
            for (int n : g_nodeOrder) {
                if (n >= nN || byNode[n] < 0 || !late[byNode[n]]) continue;
                for (const auto& [j, undo] : toePlant) if (j == n) {
                    const Vec3 bp = W[j].translation();
                    setNodeWorld(sc, W, j, translation(bp) * undo * translation(bp * -1.0f) * W[j]);
                }
            }
        }
    }
    for (auto& [j, R] : directTurns) {
        const int par = sc.nodeParents[j];
        const Mat4 PW = par >= 0 && par < nN ? rotOnly(W[par]) : Mat4::identity();
        const Mat4 Rw = PW * R * inverse(PW);
        const Vec3 p = W[j].translation();
        setNodeWorld(sc, W, j, translation(p) * Rw * translation(p * -1.0f) * W[j]);
    }
    // twist joints: a share of the twist along the bone (forearm / shin take the hand's / foot's twist)
    for (const RigTwist& tw : g_twists) {
        if (tw.node < 0 || tw.node >= nN || tw.start < 0 || tw.start >= nN || tw.end < 0 || tw.end >= nN) continue;
        const Mat4& S = W[tw.start];
        Vec3 ps = S.translation(), pe = W[tw.end].translation();
        Vec3 axis = pe - ps;
        if (length(axis) < 1e-6f) continue;
        float ang = 0;
        if (tw.mode == 0) {
            Mat4 restRel = inverse(orthoNormal(sc.restWorld(tw.start))) * orthoNormal(sc.restWorld(tw.end));
            Mat4 curRel = inverse(orthoNormal(S)) * orthoNormal(W[tw.end]);
            Vec3 axL = inverse(orthoNormal(S)).transformPoint(pe) - inverse(orthoNormal(S)).transformPoint(ps);
            ang = twistAbout(restRel, curRel, axL) * tw.t;
        } else {
            const int par = tw.start < (int)sc.nodeParents.size() ? sc.nodeParents[tw.start] : -1;
            if (par >= 0) {
                Mat4 restRel = inverse(orthoNormal(sc.restWorld(par))) * orthoNormal(sc.restWorld(tw.start));
                Mat4 curRel = inverse(orthoNormal(W[par])) * orthoNormal(S);
                Vec3 axL = inverse(orthoNormal(W[par])).transformPoint(pe) - inverse(orthoNormal(W[par])).transformPoint(ps);
                ang = -twistAbout(restRel, curRel, axL) * (1.0f - tw.t);
            }
        }
        Mat4 base = S * tw.restLocal;
        Vec3 p = base.translation();
        W[tw.node] = translation(p) * rotAxisAngle(axis, ang) * translation(p * -1.0f) * base;
    }
    // corrective joints (pivot: a share of the joint's bend about the joint; anchor: between two carriers)
    for (const RigCorrective& cr : g_correctives) {
        if (cr.node < 0 || cr.node >= nN || cr.parent < 0 || cr.parent >= nN || cr.pivot < 0 || cr.pivot >= nN) continue;
        const Mat4 base = W[cr.parent] * cr.restLocal;
        Mat4 nw;
        if (cr.mode == 1) {
            const Vec3 pa = base.translation(), pb = (W[cr.pivot] * cr.restLocal2).translation();
            nw = rotOnly(base);
            const Vec3 pos = pa + (pb - pa) * cr.follow;
            nw.m[0][3] = pos.x; nw.m[1][3] = pos.y; nw.m[2][3] = pos.z;
        } else {
            // the pivot's turn beyond what the parent carries, as axis + angle; a share of it about the joint
            const Mat4 dF = rotOnly(W[cr.parent]) * inverse(rotOnly(sc.restWorld(cr.parent)));
            const Mat4 dJ = rotOnly(W[cr.pivot]) * inverse(rotOnly(sc.restWorld(cr.pivot)));
            Vec3 ax; const float ang = axisAngleOf(dJ * inverse(dF), ax);
            const Vec3 pv = W[cr.pivot].translation();
            nw = aboutPoint(pv, ax, ang * cr.follow) * base;
            if (std::fabs(cr.push) > 1e-6f && cr.child >= 0 && cr.child < nN) {
                Vec3 a2 = W[cr.parent].translation() - pv, b2 = W[cr.child].translation() - pv;
                if (length(a2) > 1e-6f && length(b2) > 1e-6f) {
                    Vec3 in = normalize(a2) + normalize(b2);   // into the crease
                    const float bend = kPi - std::acos(std::clamp(dot(normalize(a2), normalize(b2)), -1.0f, 1.0f));
                    if (length(in) > 1e-5f) { const Vec3 d = normalize(in) * (-cr.push * bend / (kPi * 0.5f)); nw.m[0][3] += d.x; nw.m[1][3] += d.y; nw.m[2][3] += d.z; }
                }
            }
        }
        // the driven range: a move (out / up / forward, carried by the parent) and a bulge, blended in by the bend
        if (std::fabs(cr.move[0]) + std::fabs(cr.move[1]) + std::fabs(cr.move[2]) > 1e-7f || std::fabs(cr.bulge - 1.0f) > 1e-4f) {
            const float w = correctiveDrive(sc, W, cr);
            if (w > 1e-5f) {
                const Vec3 d = correctiveMoveWorld(sc, W, cr) * w;
                nw.m[0][3] += d.x; nw.m[1][3] += d.y; nw.m[2][3] += d.z;
                const float k = 1.0f + (cr.bulge - 1.0f) * w;
                for (int r = 0; r < 3; r++) for (int c2 = 0; c2 < 3; c2++) nw.m[r][c2] *= k;
            }
        }
        setNodeWorld(sc, W, cr.node, nw);
    }
    // bendy limbs: each bend control sits mid-segment; moving it curves the twist joints of that segment
    g_bendFrame.clear();
    for (int i = 0; i < nC; i++) {
        const RigControlX& x = g_rigX[i];
        if (x.kind != 3 || x.segA < 0 || x.segB < 0 || x.segA >= nN || x.segB >= nN) continue;
        Vec3 a = W[x.segA].translation(), b = W[x.segB].translation();
        Mat4 F = orthoNormal(W[x.segA]);
        Vec3 mid = (a + b) * 0.5f;
        F.m[0][3] = mid.x; F.m[1][3] = mid.y; F.m[2][3] = mid.z;
        g_bendFrame[i] = F;
        g_ctrlWorld[i] = F * ctrlZero(i) * g_rig.controls[i].local;
        Vec3 off = g_ctrlWorld[i].translation() - mid;
        const float L = length(b - a);
        for (const RigTwist& tw : g_twists) {
            if (tw.start != x.segA || tw.node < 0 || tw.node >= nN) continue;
            float t = std::clamp(dot(W[tw.node].translation() - a, b - a) / std::max(1e-8f, L * L), 0.0f, 1.0f);
            float k = std::sin(t * kPi);
            W[tw.node].m[0][3] += off.x * k; W[tw.node].m[1][3] += off.y * k; W[tw.node].m[2][3] += off.z * k;
        }
    }
    // face: eyes look at their aim, lids follow their controls, ribbons (lips / brows) follow the drivers
    for (int i = 0; i < nC; i++) {
        const RigControlX& x = g_rigX[i];
        const RigControl& c = g_rig.controls[i];
        if (x.kind == 6 && c.joint >= 0 && c.joint < nN) {
            const Mat4 eyeRest = sc.restWorld(c.joint);
            Vec3 restDir = x.rest.translation() - eyeRest.translation();
            if (length(restDir) < 1e-6f) continue;
            const int hp = c.joint < (int)sc.nodeParents.size() ? sc.nodeParents[c.joint] : -1;
            Mat4 carry = hp >= 0 ? orthoNormal(W[hp]) * inverse(orthoNormal(sc.restWorld(hp))) : Mat4::identity();
            Vec3 d0 = carry.transformPoint(restDir) - carry.transformPoint(Vec3(0, 0, 0));
            Vec3 pos = W[c.joint].translation();
            Vec3 d1 = g_ctrlWorld[i].translation() - pos;
            if (length(d1) < 1e-6f) continue;
            W[c.joint] = translation(pos) * rotBetween(d0, d1) * translation(pos * -1.0f) * W[c.joint];
        } else if (x.kind == 7 && x.joint2 >= 0 && x.joint2 < nN) {
            Vec3 dl = c.local.translation() - c.bindLocal.translation();
            const float range = std::max(1e-4f, c.size * 2.0f);
            const float ang = std::clamp(-dl.y / range, -1.0f, 1.2f) * (kPi * 0.33f) * (x.sub == 0 ? 1.0f : -1.0f);
            const int hp = x.joint2 < (int)sc.nodeParents.size() ? sc.nodeParents[x.joint2] : -1;
            Vec3 ax = hp >= 0 ? Vec3(W[hp].m[0][0], W[hp].m[1][0], W[hp].m[2][0]) : Vec3(1, 0, 0);
            Vec3 pos = W[x.joint2].translation();
            W[x.joint2] = translation(pos) * rotAxisAngle(ax, ang) * translation(pos * -1.0f) * W[x.joint2];
        }
    }
    for (const RigRibbon& rb : g_ribbons) {
        // each driver: how far it moved from its rest spot (in its parent's space)
        std::vector<Vec3> off(rb.drivers.size(), Vec3(0, 0, 0));
        for (size_t k = 0; k < rb.drivers.size(); k++) {
            const int d = rb.drivers[k];
            if (d < 0 || d >= nC) continue;
            const RigControl& c = g_rig.controls[d];
            Mat4 pw = ctrlParentWorld(d);
            Vec3 dl = c.local.translation() - c.bindLocal.translation();
            off[k] = pw.transformPoint(dl) - pw.transformPoint(Vec3(0, 0, 0));
        }
        for (size_t j = 0; j < rb.joints.size(); j++) {
            const int n = rb.joints[j];
            if (n < 0 || n >= nN) continue;
            const int par = n < (int)sc.nodeParents.size() ? sc.nodeParents[n] : -1;
            Mat4 base = (par >= 0 ? W[par] : Mat4::identity()) * rb.restLocal[j];
            // smooth blend of the drivers around it along the curve (piecewise, eased)
            const float u = rb.ju[j];
            Vec3 o(0, 0, 0);
            int lo = -1, hi = -1;
            for (size_t k = 0; k < rb.du.size(); k++) { if (rb.du[k] <= u && (lo < 0 || rb.du[k] > rb.du[lo])) lo = (int)k; if (rb.du[k] >= u && (hi < 0 || rb.du[k] < rb.du[hi])) hi = (int)k; }
            if (lo < 0) lo = hi;
            if (hi < 0) hi = lo;
            if (lo >= 0) {
                float t = (hi == lo) ? 0.0f : (u - rb.du[lo]) / std::max(1e-5f, rb.du[hi] - rb.du[lo]);
                t = t * t * (3 - 2 * t);
                o = off[lo] * (1 - t) + off[hi] * t;
            }
            base.m[0][3] += o.x; base.m[1][3] += o.y; base.m[2][3] += o.z;
            W[n] = base;
        }
    }
    if (!g_curveAttach.empty()) { curvesUpdate(app, W); curvesApplyAttach(app, W); }
    constraintsApply(app, W, 0);   // joints following constraints, last (after IK, twists, ribbons)
    // the curves as they'll be drawn (never left pointing at a temporary pose)
    if (!g_curves.empty()) curvesUpdate(app, app.nodeWorld);
}

static void ctrlSegments(const RigControl& c, std::vector<Vec3>& seg, int idx = -1);
static void ctrlToCVs(int i);
static bool cvEditViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static int g_cvCtrl = -1;               // the control whose CVs are being edited
static int g_ctrlMenuFor = -1;
static void mirrorCVs(int i);
static std::vector<std::pair<int, int>> g_cvSel;   // picked CVs (loop, index)
// Shapes, as line segments in the control's own space (unit size; flat shapes face along `axis`)
static void ctrlSegments(const RigControl& c, std::vector<Vec3>& seg, int idx) {
    seg.clear();
    if (c.shape == 11) {
        // custom CVs: each loop as a uniform cubic B-spline (Maya's degree 3), or straight between its CVs
        auto it = g_ctrlCVs.find(idx);
        if (it == g_ctrlCVs.end()) return;
        for (const CVLoop& L : it->second) {
            const int n = (int)L.p.size();
            if (n < 2) continue;
            if (L.linear || n < 3) {
                for (int k = 0; k + 1 < n; k++) { seg.push_back(L.p[k]); seg.push_back(L.p[k + 1]); }
                if (L.closed && n > 2) { seg.push_back(L.p[n - 1]); seg.push_back(L.p[0]); }
                continue;
            }
            auto at = [&](int k) { return L.closed ? L.p[((k % n) + n) % n] : L.p[std::clamp(k, 0, n - 1)]; };
            const int spans = L.closed ? n : n + 1, steps = 8;
            Vec3 prev; bool first = true;
            for (int sp = L.closed ? 0 : -1; sp < (L.closed ? spans : n); sp++) {
                const Vec3 p0 = at(sp - 1), p1 = at(sp), p2 = at(sp + 1), p3 = at(sp + 2);
                for (int st = 0; st <= steps; st++) {
                    if (st == 0 && !first) continue;
                    const float t = (float)st / steps, t2 = t * t, t3 = t2 * t;
                    const Vec3 q = p0 * ((1 - t) * (1 - t) * (1 - t) / 6.0f) + p1 * ((3 * t3 - 6 * t2 + 4) / 6.0f) + p2 * ((-3 * t3 + 3 * t2 + 3 * t + 1) / 6.0f) + p3 * (t3 / 6.0f);
                    if (!first) { seg.push_back(prev); seg.push_back(q); }
                    prev = q; first = false;
                }
            }
        }
        return;
    }
    auto P = [&](float a, float b, float n) {
        if (c.axis == 0) return Vec3(n, a, b);
        if (c.axis == 1) return Vec3(a, n, b);
        return Vec3(a, b, n);
    };
    auto ring = [&](int ax) {
        const int N = 32;
        for (int i = 0; i < N; i++) {
            float a0 = 6.2831853f * i / N, a1 = 6.2831853f * (i + 1) / N;
            Vec3 p0, p1;
            if (ax == 0) { p0 = Vec3(0, std::cos(a0), std::sin(a0)); p1 = Vec3(0, std::cos(a1), std::sin(a1)); }
            else if (ax == 1) { p0 = Vec3(std::cos(a0), 0, std::sin(a0)); p1 = Vec3(std::cos(a1), 0, std::sin(a1)); }
            else { p0 = Vec3(std::cos(a0), std::sin(a0), 0); p1 = Vec3(std::cos(a1), std::sin(a1), 0); }
            seg.push_back(p0); seg.push_back(p1);
        }
    };
    switch (c.shape) {
    case 1: { Vec3 q[4] = { P(-1, -1, 0), P(1, -1, 0), P(1, 1, 0), P(-1, 1, 0) }; for (int i = 0; i < 4; i++) { seg.push_back(q[i]); seg.push_back(q[(i + 1) % 4]); } break; }
    case 2: { for (int e = 0; e < 12; e++) { static const int E[12][2] = { {0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7} };
                for (int k = 0; k < 2; k++) { int v = E[e][k]; seg.push_back(Vec3(v & 1 ? 1.f : -1.f, v & 2 ? 1.f : -1.f, v & 4 ? 1.f : -1.f) * 0.6f); } } break; }
    case 3: ring(0); ring(1); ring(2); break;
    case 4: {
        const float a[][2] = { {0.25f,0.25f},{0.25f,0.7f},{0.45f,0.7f},{0,1.15f},{-0.45f,0.7f},{-0.25f,0.7f},{-0.25f,0.25f} };
        for (int q = 0; q < 4; q++) {
            float ang = q * 1.5707963f, cs = std::cos(ang), sn = std::sin(ang);
            for (int i = 0; i < 6; i++) {
                float x0 = a[i][0] * cs - a[i][1] * sn, y0 = a[i][0] * sn + a[i][1] * cs, x1 = a[i + 1][0] * cs - a[i + 1][1] * sn, y1 = a[i + 1][0] * sn + a[i + 1][1] * cs;
                seg.push_back(P(x0, y0, 0)); seg.push_back(P(x1, y1, 0));
            }
        }
        break;
    }
    case 5: { Vec3 v[6] = { Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,1,0), Vec3(0,-1,0), Vec3(0,0,1), Vec3(0,0,-1) };
              for (int i = 0; i < 2; i++) for (int j = 2; j < 6; j++) { seg.push_back(v[i] * 0.6f); seg.push_back(v[j] * 0.6f); }
              seg.push_back(v[2] * 0.6f); seg.push_back(v[4] * 0.6f); seg.push_back(v[4] * 0.6f); seg.push_back(v[3] * 0.6f); seg.push_back(v[3] * 0.6f); seg.push_back(v[5] * 0.6f); seg.push_back(v[5] * 0.6f); seg.push_back(v[2] * 0.6f); break; }
    case 6: seg = { Vec3(-1,0,0), Vec3(1,0,0), Vec3(0,-1,0), Vec3(0,1,0), Vec3(0,0,-1), Vec3(0,0,1) }; break;
    case 7: {   // target: a ring with a cross through it (pivots)
        ring(c.axis);
        seg.push_back(P(-1.3f, 0, 0)); seg.push_back(P(1.3f, 0, 0)); seg.push_back(P(0, -1.3f, 0)); seg.push_back(P(0, 1.3f, 0));
        break;
    }
    case 9: break;   // its shape is a curve (drawn with the curves)
    case 10: {   // an arrow down the bone (clavicles), flat
        const float a[][2] = { {-0.15f,0}, {-0.15f,0.9f}, {-0.42f,0.9f}, {0,1.45f}, {0.42f,0.9f}, {0.15f,0.9f}, {0.15f,0} };
        for (int i = 0; i < 7; i++) { const int j = (i + 1) % 7; seg.push_back(P(0, a[i][0], a[i][1])); seg.push_back(P(0, a[j][0], a[j][1])); }
        break;
    }
    case 8: {   // dashed ring (master / global)
        ring(c.axis);
        std::vector<Vec3> d;
        for (size_t k = 0; k + 1 < seg.size(); k += 2) if ((k / 2) % 2 == 0) { d.push_back(seg[k]); d.push_back(seg[k + 1]); }
        seg.swap(d);
        break;
    }
    default: ring(c.axis); break;
    }
}

void sideColor(int side, float* c) {
    if (side == 1) { c[0] = 0.08f; c[1] = 0.42f; c[2] = 1.0f; }
    else if (side == 2) { c[0] = 1.0f; c[1] = 0.08f; c[2] = 0.08f; }
    else { c[0] = 1.0f; c[1] = 0.92f; c[2] = 0.0f; }
}

static int jointSideOf(const Scene& sc, int node) { for (const Joint& j : sc.joints) if (j.node == node) return j.side; return 0; }

// A control on joint `node` (FK by default), parented to the control of its nearest driven ancestor
int addControl(App& app, int node, int con, int shape, float size, const char* suffix) {
    Scene& sc = app.scene;
    rigControlWorlds();
    RigControl c;
    std::string nm = sc.nodeNames[node];
    size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
    snprintf(c.name, sizeof(c.name), "%s_%s", nm.c_str(), suffix);
    c.shape = shape; c.size = size; c.joint = node; c.con = con;
    sideColor(jointSideOf(sc, node), c.color);
    Mat4 jw = app.nodeWorld[node];
    Mat4 cw = orthoNormal(jw);
    // the flat shapes face down the bone (the child carrying it on: the neck from the chest, the middle finger from the wrist)
    const int child = continuingChild(sc, app.nodeWorld, node);
    Vec3 bone = child >= 0 ? app.nodeWorld[child].translation() - jw.translation() : (sc.nodeParents[node] >= 0 ? jw.translation() - app.nodeWorld[sc.nodeParents[node]].translation() : Vec3(0, 1, 0));
    float best = -1;
    for (int k = 0; k < 3; k++) { Vec3 ax(cw.m[0][k], cw.m[1][k], cw.m[2][k]); float d = std::fabs(dot(ax, normalize(bone))); if (d > best) { best = d; c.axis = k; } }
    // parent: the control of the closest ancestor that has one, else the root control (no joint), else none
    c.parent = -1;
    for (int p = sc.nodeParents[node]; p >= 0 && c.parent < 0; p = sc.nodeParents[p])
        for (int i = (int)g_rig.controls.size() - 1; i >= 0; i--) if (g_rig.controls[i].joint == p && g_rig.controls[i].ikUpper < 0) { c.parent = i; break; }
    if (c.parent < 0) for (int i = 0; i < (int)g_rig.controls.size(); i++) if (g_rig.controls[i].joint < 0 && g_rig.controls[i].shape == 4) { c.parent = i; break; }
    Mat4 pw = c.parent >= 0 ? g_ctrlWorld[c.parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * cw;
    c.offset = inverse(cw) * jw;
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

int addLocator(const char* name, const Vec3& pos, int shape, float size, const float* col, int parent) {
    rigControlWorlds();
    RigControl c;
    snprintf(c.name, sizeof(c.name), "%s", name);
    c.shape = shape; c.size = size; c.joint = -1; c.con = 0; c.parent = parent; c.axis = 1;
    for (int k = 0; k < 3; k++) c.color[k] = col[k];
    Mat4 pw = parent >= 0 ? g_ctrlWorld[parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * translation(pos);
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

// IK handle at `end` for upper -> lower -> end, with a pole behind the middle joint
int addIK(App& app, int upper, int lower, int end, float size, int parent, int bend) {
    Scene& sc = app.scene;
    rigControlWorlds();
    const Vec3 pa = app.nodeWorld[upper].translation(), pb = app.nodeWorld[lower].translation(), pc = app.nodeWorld[end].translation();
    float col[3]; sideColor(jointSideOf(sc, end), col);
    std::string nm = sc.nodeNames[end]; size_t colon = nm.find_last_of(':'); if (colon != std::string::npos) nm = nm.substr(colon + 1);
    // pole: out from the middle joint, the way it bends. A (nearly) straight limb, or one bent the wrong way,
    // uses the character's facing: knees bend forward, elbows back.
    Vec3 mid = pa + (pc - pa) * 0.5f;
    Vec3 out = pb - mid;
    const float chain = length(pb - pa) + length(pc - pb);
    Vec3 axis = pc - pa;
    axis = length(axis) > 1e-6f ? normalize(axis) : Vec3(0, -1, 0);
    // knees in front, elbows behind: told by the caller (an arm in an A-pose hangs down steeply enough to look
    // like a leg, which put its pole in front), else guessed from a chain hanging straight down
    const bool leg = bend != 0 ? bend > 0 : axis.y < -0.7f;
    Vec3 want = (leg ? g_rigForward : g_rigForward * -1.0f);
    want = want - axis * dot(want, axis);
    if (length(want) < 1e-4f) want = Vec3(0, 0, leg ? 1.0f : -1.0f);
    want = normalize(want);
    // (a leg bent a little inward would put both poles in the middle, on top of each other)
    if (length(out) < chain * 0.1f || dot(normalize(out), want) < 0.7f) out = want;
    Vec3 polePos = pb + normalize(out) * chain * 0.6f;
    int pole = addLocator((nm + "_pole").c_str(), polePos, 5, size * 0.9f, col, parent);
    RigControl c;
    snprintf(c.name, sizeof(c.name), "%s_IK", nm.c_str());
    c.shape = 2; c.size = size; c.joint = end; c.con = 2; c.parent = parent; c.ikUpper = upper; c.ikLower = lower; c.pole = pole;
    for (int k = 0; k < 3; k++) c.color[k] = col[k];
    Mat4 cw = orthoNormal(app.nodeWorld[end]);
    Mat4 pw = parent >= 0 ? g_ctrlWorld[parent] : Mat4::identity();
    c.local = c.bindLocal = inverse(pw) * cw;
    c.offset = inverse(cw) * app.nodeWorld[end];
    g_rig.controls.push_back(c);
    return (int)g_rig.controls.size() - 1;
}

// Auto-rig a biped (Mixamo / Unreal / HumanIK / Advanced Skeleton names): modules for the
// root, spine, neck / head, clavicles, arms (FK or IK), legs (IK or FK), fingers and toes.
static bool g_arIKArms = true, g_arIKLegs = true, g_arFingers = true, g_arOther = false;

static float g_arSize = 1.0f;

static void autoRig(App& app);
// Rig builder > Controls: Quick auto-rig - the builder makes the joints and skin from the guides, then this puts
// Quick auto-rig's controls on them (its correctives and twist joints are kept)
void quickAutoRigOnBuilt(App& app) {
    std::vector<RigCorrective> cor = g_correctives;
    std::vector<RigTwist> tw = g_twists;
    autoRig(app);
    if (g_correctives.empty()) g_correctives = cor;
    if (g_twists.empty()) g_twists = tw;
}
static void autoRig(App& app) {
    Scene& sc = app.scene;
    if (sc.joints.empty()) { app.message = "There's no skeleton to rig."; return; }
    g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1;
    // canonical names -> nodes (main character)
    std::map<std::string, int> key;
    std::vector<int> spine, neck;
    for (const Joint& j : sc.joints) {
        if (j.owner != 0 || j.node < 0) continue;
        std::string k = canonicalJointName(j.name);
        if (k.empty()) continue;
        if (k == "spine") spine.push_back(j.node);
        else if (k == "neck") neck.push_back(j.node);
        else if (!key.count(k)) key[k] = j.node;
    }
    auto depthOf = [&](int n) { int d = 0; for (int p = sc.nodeParents[n]; p >= 0; p = sc.nodeParents[p]) d++; return d; };
    std::sort(spine.begin(), spine.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    std::sort(neck.begin(), neck.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
    if (!key.count("hips")) { app.message = "Auto-rig couldn't find the hips / pelvis joint.\nIt reads Mixamo, Unreal, HumanIK and similar names."; return; }
    // the character's height sets control sizes
    float y0 = 1e30f, y1 = -1e30f;
    for (const Joint& j : sc.joints) if (j.owner == 0 && j.node >= 0) { float y = app.nodeWorld[j.node].m[1][3]; y0 = std::min(y0, y); y1 = std::max(y1, y); }
    const float H = std::max(0.3f, y1 - y0) * g_arSize;
    const int hips = key["hips"];
    {
        Vec3 f(0, 0, 0);
        for (const char* s : { "_l", "_r" })
            if (key.count(std::string("foot") + s) && key.count(std::string("toe") + s)) {
                Vec3 d = app.nodeWorld[key[std::string("toe") + s]].translation() - app.nodeWorld[key[std::string("foot") + s]].translation();
                d.y = 0; f = f + d;
            }
        g_rigForward = length(f) > 1e-5f ? normalize(f) : Vec3(0, 0, 1);
    }
    float gcol[3] = { 1.0f, 0.85f, 0.1f };
    Vec3 hp = app.nodeWorld[hips].translation();
    const float grn[3] = { 0.15f, 0.9f, 0.25f };
    (void)gcol;
    int master = addLocator("master_ctrl", Vec3(hp.x, y0, hp.z), 8, H * 0.42f, grn, -1);
    int global = addLocator("global_ctrl", Vec3(hp.x, y0, hp.z), 0, H * 0.3f, gcol, master);
    int hipsC = addControl(app, hips, 1, 0, H * 0.16f, "COG");
    g_rig.controls[hipsC].parent = global;
    { rigControlWorlds(); Mat4 cw = orthoNormal(app.nodeWorld[hips]); g_rig.controls[hipsC].local = g_rig.controls[hipsC].bindLocal = inverse(g_ctrlWorld[global]) * cw; }
    bool startSpineFK = false;
    if (spine.size() >= 2) {
        // the spine as the Biped Rig Builder's (Maya) one: FK circles per spine joint, plus IK (mid and chest on
        // a curve), switched on the COG - it starts in FK
        rx(hipsC).sub = 4;   // the COG is the hips control: it carries the spine's IK / FK and stretch
        const float yl[3] = { 1.0f, 0.85f, 0.1f };
        rigControlWorlds();
        int prev = hipsC;
        for (int n : spine) {
            const int f = addLocator((sc.nodeNames[n] + "_ctrl").c_str(), app.nodeWorld[n].translation(), 0, H * 0.13f, yl, prev);
            rigControlWorlds();
            g_rig.controls[f].local = g_rig.controls[f].bindLocal = inverse(g_ctrlWorld[prev]) * orthoNormal(app.nodeWorld[n]);
            g_rig.controls[f].axis = 1;
            rx(f).joint2 = n; rx(f).sub = 3;
            prev = f;
        }
        const int midN = spine[(spine.size() - 1) / 2];
        const int mid = addLocator("spine_mid_ctrl", app.nodeWorld[midN].translation(), 0, H * 0.1f, yl, hipsC);
        g_rig.controls[mid].axis = 1;
        rx(mid).kind = 4; rx(mid).sub = 1;
        const int top = spine.back();
        const int chestC = addControl(app, top, 0, 0, H * 0.11f, "chest_ctrl");
        rigControlWorlds();
        {
            const Mat4 cw = orthoNormal(app.nodeWorld[top]);
            g_rig.controls[chestC].parent = mid;
            rigControlWorlds();
            g_rig.controls[chestC].local = g_rig.controls[chestC].bindLocal = inverse(g_ctrlWorld[mid]) * cw;
            g_rig.controls[chestC].offset = inverse(cw) * app.nodeWorld[top];
        }
        rx(chestC).kind = 4; rx(chestC).sub = 2;
        RigSpineIK sik;
        sik.joints.push_back(hips);
        for (int n : spine) sik.joints.push_back(n);
        sik.hips = hipsC; sik.mid = mid; sik.chest = chestC;
        g_spineIKs.push_back(sik);
        startSpineFK = true;
    } else for (int n : spine) addControl(app, n, 2, 0, H * 0.13f);
    for (int n : neck) addControl(app, n, 2, 0, H * 0.06f);
    if (key.count("head")) addControl(app, key["head"], 2, 0, H * 0.09f);
    for (const char* s : { "l", "r" }) {
        std::string S = s;
        auto has = [&](const char* k) { return key.count(std::string(k) + "_" + S) > 0; };
        auto get = [&](const char* k) { return key[std::string(k) + "_" + S]; };
        if (has("clavicle")) addControl(app, get("clavicle"), 2, 0, H * 0.05f);
        if (has("upperarm") && has("forearm") && has("hand")) {
            if (g_arIKArms) {
                // FK controls too (hidden while in IK), so the arm can switch IK / FK with the pose kept
                const int fu = addControl(app, get("upperarm"), 2, 0, H * 0.05f), fl = addControl(app, get("forearm"), 2, 0, H * 0.04f), fh = addControl(app, get("hand"), 2, 0, H * 0.045f);
                const int aik = addIK(app, get("upperarm"), get("forearm"), get("hand"), H * 0.04f, global, -1);
                RigControlX& ax = rx(aik); ax.fk[0] = fu; ax.fk[1] = fl; ax.fk[2] = fh; ax.ikfk = 1.0f;
                ax.spaces[1] = -2; ax.spaces[2] = hipsC;
                if (g_rig.controls[aik].pole >= 0) rx(g_rig.controls[aik].pole).kind = 2;
            }
            else { addControl(app, get("upperarm"), 2, 0, H * 0.05f); addControl(app, get("forearm"), 2, 0, H * 0.04f); addControl(app, get("hand"), 2, 0, H * 0.045f); }
        }
        if (g_arFingers) {
            for (const char* f : { "thumb", "index", "middle", "ring", "pinky" }) {
                bool first = true;
                for (int k = 0; k <= 3; k++) {
                    std::string fk = std::string(f) + std::to_string(k);
                    if (!has(fk.c_str())) continue;
                    const int c = addControl(app, get(fk.c_str()), 2, 0, H * 0.012f);
                    // each finger's first control rides on the hand joint (not on the FK or IK hand control),
                    // so the fingers stay on the hand in IK and FK alike
                    if (first && c >= 0 && has("hand")) {
                        rx(c).joint2 = get("hand"); rx(c).pad[0] = 1.0f;
                        rigControlWorlds();
                        g_rig.controls[c].parent = -1;
                        g_rig.controls[c].local = g_rig.controls[c].bindLocal = inverse(orthoNormal(app.nodeWorld[get("hand")])) * orthoNormal(app.nodeWorld[get(fk.c_str())]);
                    }
                    first = false;
                }
            }
            if (has("hand")) addFingerAttrCtrl(app, get("hand"), S == "l" ? 1 : 2, H);
        }
        if (has("thigh") && has("calf") && has("foot")) {
            if (g_arIKLegs) {
                const int fu = addControl(app, get("thigh"), 2, 0, H * 0.07f), fl = addControl(app, get("calf"), 2, 0, H * 0.055f), ff = addControl(app, get("foot"), 2, 0, H * 0.05f);
                const int lik = addIK(app, get("thigh"), get("calf"), get("foot"), H * 0.05f, global, 1);
                // a reverse foot (ball / toe / heel roll, bank, twists) like the Rig Builder's, and FK to switch to
                RigControlX& x = rx(lik); x.kind = 8; x.ikfk = 1.0f; x.fk[0] = fu; x.fk[1] = fl; x.fk[2] = ff;
                if (has("toe")) x.joint2 = get("toe");
                x.spaces[1] = -2; x.spaces[2] = hipsC;
                if (g_rig.controls[lik].pole >= 0) rx(g_rig.controls[lik].pole).kind = 2;
                poleFollowsFoot(lik, hipsC);
            }
            else { addControl(app, get("thigh"), 2, 0, H * 0.07f); addControl(app, get("calf"), 2, 0, H * 0.055f); addControl(app, get("foot"), 2, 0, H * 0.05f); }
        }
        if (has("toe")) addControl(app, get("toe"), 2, 0, H * 0.03f);
    }
    if (g_arOther) {
        std::set<int> done;
        for (const RigControl& c : g_rig.controls) done.insert(c.joint);
        std::vector<int> rest;
        for (const Joint& j : sc.joints) if (j.owner == 0 && j.node >= 0 && !done.count(j.node) && canonicalJointName(j.name).empty()) {
            bool leaf = true; for (int n = 0; n < (int)sc.nodeParents.size(); n++) if (sc.nodeParents[n] == j.node) leaf = false;
            if (!leaf) rest.push_back(j.node);
        }
        std::sort(rest.begin(), rest.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
        for (int n : rest) addControl(app, n, 2, 0, H * 0.03f);
    }
    // the right side mirrors the left's behaviour (the same turn moves both arms the same way), as the
    // Rig Builder's rigs do - this also turns the right clavicle's control the right way round
    rigMirrorBehavior(0);
    rigLookPolish(app, H / std::max(0.1f, g_arSize));
    rigSetHinges(app, 0);
    rigFreezeOffsets(0);
    // every control's rest (the spine's FK / IK and the spaces are measured from it)
    rigControlWorlds();
    for (int i = 0; i < (int)g_rig.controls.size(); i++) rx(i).rest = g_ctrlWorld[i];
    // the spine starts in FK, like the Maya rig (set once the rests are known: the hidden chest rides the FK)
    if (startSpineFK) { rigLook(hipsC).spare2[0] = 1.0f; rigControlWorlds(); }
    g_rig.on = true;
    app.settings.showJoints = false;
    showToast(app, "Rig built: " + std::to_string(g_rig.controls.size()) + " controls");
    afterRigBuilt(app);
}

// viewport: draw the controls, pick them, move them with the gizmo
static bool g_ctrlDragging = false;

// The set an IK limb isn't using is hidden (FK controls while in IK, the handle and pole while in FK);
// both show while blending.
void rigModeHidden(std::vector<char>& hid) {
    const int nC = (int)g_rig.controls.size();
    hid.assign(nC, 0);
    for (int i = 0; i < nC && i < (int)g_rigX.size(); i++) {
        const RigControlX& x = g_rigX[i];
        if (x.kind != 1 && x.kind != 8) continue;
        if (x.ikfk >= 0.999f) { for (int f : x.fk) if (f >= 0 && f < nC) hid[f] = 1; }
        else if (x.ikfk <= 0.001f) { hid[i] = 1; const int p = g_rig.controls[i].pole; if (p >= 0 && p < nC) hid[p] = 1; }
    }
    // a spine with both sets: FK shows its FK circles, IK its mid and chest (the hips stay either way)
    bool anyFKChain = false;
    for (int i = 0; i < nC && i < (int)g_rigX.size(); i++) if (g_rigX[i].sub == 3 && g_rigX[i].kind == 0) anyFKChain = true;
    if (anyFKChain) for (const RigSpineIK& sp : g_spineIKs) {
        const int cg = spineCog(sp);
        const bool fk = cg >= 0 && cg < (int)g_rigLook.size() && g_rigLook[cg].spare2[0] > 0.5f;
        if (fk) { if (sp.mid >= 0 && sp.mid < nC) hid[sp.mid] = 1; if (sp.chest >= 0 && sp.chest < nC) hid[sp.chest] = 1; }
        else for (int i = 0; i < nC && i < (int)g_rigX.size(); i++) if (g_rigX[i].sub == 3 && g_rigX[i].kind == 0) { for (int j : sp.joints) if (g_rigX[i].joint2 == j) hid[i] = 1; }
    }
}

// Drawn through the meshes: pole vectors, bend controls, the reverse foot (and the face's, which sit on the skin)
bool ctrlDrawnOnTopDefault(int i) {
    const int k = i < (int)g_rigX.size() ? g_rigX[i].kind : 0;
    return k == 3 || k == 8 || k == 5 || k == 6 || k == 7;   // poles stay behind the mesh (Draw: on top to see them through)
}
bool ctrlDrawnOnTop(int i) {
    const RigLook& lk = rigLook(i);
    if (lk.xray >= 0) return lk.xray != 0;
    return ctrlDrawnOnTopDefault(i);
}

bool rigViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (g_rig.controls.empty() || !g_rig.show) return false;
    if (g_ctrlWorld.size() != g_rig.controls.size()) rigControlWorlds();
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    // lines as thin camera-facing strips the renderer depth-tests against the scene
    const Vec3 camFwd = normalize(Vec3(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]));
    const float tanH = std::tan(cam.fovY * 0.5f);
    const float vh = (float)std::max(1, app.viewportH);
    auto pxWorld = [&](const Vec3& p) { if (cam.ortho) return cam.orthoHeight / vh; return 2.0f * std::max(1e-4f, dot(p - cam.position, camFwd)) * tanH / vh; };
    auto strip = [&](std::vector<OverlayVertex>& out, const Vec3& a, const Vec3& b, float px, const float* col) {
        const Vec3 va = cam.ortho ? camFwd : normalize(a - cam.position), vb = cam.ortho ? camFwd : normalize(b - cam.position);
        const Vec3 d = b - a;
        const float L = length(d);
        if (L < 1e-9f) return;
        Vec3 sa = cross(d, va), sb = cross(d, vb);
        if (length(sa) < 1e-12f || length(sb) < 1e-12f) return;
        const float wa = pxWorld(a), wb = pxWorld(b);
        sa = normalize(sa) * (px * 0.5f * wa); sb = normalize(sb) * (px * 0.5f * wb);
        // a little longer (round-ish joins) and a little toward the camera (lines lying on the skin still show)
        const Vec3 e = d * (1.0f / L);
        const Vec3 A = a - e * (px * 0.5f * wa) - va * (wa * 3.0f), B = b + e * (px * 0.5f * wb) - vb * (wb * 3.0f);
        const Vec3 q[6] = { A - sa, A + sa, B + sb, A - sa, B + sb, B - sb };
        for (const Vec3& p : q) out.push_back({ { p.x, p.y, p.z }, { col[0], col[1], col[2], col[3] } });
    };
    std::vector<char> hid;
    rigModeHidden(hid);
    const ImVec2 mp = io.MousePos;
    int hover = -1; float hd = 10.0f * dpi;
    std::vector<Vec3> seg;
    for (int i = 0; i < (int)g_rig.controls.size(); i++) {
        const RigControl& c = g_rig.controls[i];
        if (!c.visible || hid[i]) continue;
        ctrlSegments(c, seg, i);
        Mat4 w = g_ctrlWorld[i];
        const bool sel = g_rig.sel == i || rigInMulti(i);
        const RigLook& lk = rigLook(i);
        const Vec3 off(lk.off[0], lk.off[1], lk.off[2]);
        const float op = std::clamp(lk.opacity, 0.05f, 1.0f);
        float col[4] = { c.color[0], c.color[1], c.color[2], op };
        if (sel) { col[0] = col[1] = col[2] = 1.0f; col[3] = 1.0f; }
        const float th = (sel ? 2.0f : 1.25f) * dpi * g_ctrlThick * std::max(0.2f, lk.width);
        std::vector<OverlayVertex>& out = (sel || ctrlDrawnOnTop(i)) ? g_ctrlTrisTop : g_ctrlTris;
        for (size_t k = 0; k + 1 < seg.size(); k += 2) {
            ImVec2 a, b;
            const Mat4 SM = shapeMatrix(lk);
            auto shp = [&](const Vec3& v) { return SM.transformPoint(v * c.size); };
            Vec3 pa = w.transformPoint(shp(seg[k])), pb = w.transformPoint(shp(seg[k + 1]));
            strip(out, pa, pb, th, col);
            if (!proj(pa, a) || !proj(pb, b)) continue;
            float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
            float t = l2 > 0 ? std::clamp(((mp.x - a.x) * vx + (mp.y - a.y) * vy) / l2, 0.0f, 1.0f) : 0;
            float d = std::hypot(a.x + vx * t - mp.x, a.y + vy * t - mp.y);
            if (d < hd) { hd = d; hover = i; }
        }
        if (c.pole >= 0 && c.pole < (int)g_ctrlWorld.size() && c.ikLower >= 0 && c.ikLower < (int)app.nodeWorld.size()) {
            const float pc[4] = { 0.8f, 0.8f, 0.8f, 0.45f };
            strip(g_ctrlTrisTop, app.nodeWorld[c.ikLower].translation(), g_ctrlWorld[c.pole].translation(), 1.0f * dpi, pc);
        }
    }
    // the spine curves
    bool spinePicked = false;
    for (const RigSpineIK& sp : g_spineIKs) if (g_rig.sel >= 0 && (g_rig.sel == sp.hips || g_rig.sel == sp.mid || g_rig.sel == sp.chest)) spinePicked = true;
    if (spinePicked) for (const auto& cv : g_spineCurves) {
        const float cc[4] = { 1.0f, 0.92f, 0.2f, 0.35f };
        for (size_t k = 0; k + 1 < cv.size(); k++) strip(g_ctrlTrisTop, cv[k], cv[k + 1], 1.5f * dpi, cc);
    }
    (void)dl;
    bool used = false;
    if (g_cvCtrl >= 0 && cvEditViewport(app, dl, origin, cam, hovered)) return true;
    // right-click a control: its menu (edit its CVs like Maya's Control Vertex mode, or its shape)
    if (hover >= 0 && hovered && !io.KeyAlt && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x + ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y < 16.0f) {
        g_ctrlMenuFor = hover;
        ImGui::OpenPopup("##ctrlmenu");
    }
    // (the press over a control is ours: the viewport's own right-click menu stays shut)
    if (hover >= 0 && hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) used = true;
    if (ImGui::BeginPopup("##ctrlmenu")) {
        const int ci = g_ctrlMenuFor;
        if (ci >= 0 && ci < (int)g_rig.controls.size()) {
            ImGui::TextDisabled("%s", g_rig.controls[ci].name);
            ImGui::Separator();
            if (ImGui::MenuItem("Edit CVs")) { rigPick(ci); ctrlToCVs(ci); g_cvCtrl = ci; g_cvSel.clear(); g_editShape = false; }
            if (ImGui::MenuItem("Edit shape (move / turn / scale)")) { rigPick(ci); g_editShape = true; g_cvCtrl = -1; }
            if (g_rig.controls[ci].shape == 11 && ImGui::MenuItem("Mirror CVs to the other side")) mirrorCVs(ci);
            if (ImGui::MenuItem("Hide", "H")) g_rig.controls[ci].visible = false;
        }
        ImGui::EndPopup();
    }
    // gizmo on the selected control
    if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size() && app.gizmoOp != 3 && !hid[g_rig.sel]) {
        RigControl& c = g_rig.controls[g_rig.sel];
        float view[16], pr[16], m16[16];
        toGL(cam.view, view); toGL(cam.proj, pr);
        ImGuizmo::OPERATION op = app.gizmoOp == 0 ? ImGuizmo::TRANSLATE : app.gizmoOp == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        if (g_editShape) {
            // Edit shape (like Maya's CV editing): the gizmo moves / turns / scales the drawing only - the
            // control's pivot, its orientation and the joint stay exactly where they are
            RigLook& lk = rigLook(g_rig.sel);
            Mat4 sw = g_ctrlWorld[g_rig.sel] * shapeMatrix(lk);
            toGL(sw, m16);
            ImGuizmo::PushID(4243);
            if (ImGuizmo::Manipulate(view, pr, op, app.gizmoOp == 2 ? ImGuizmo::LOCAL : (app.gizmoLocal ? ImGuizmo::LOCAL : ImGuizmo::WORLD), m16)) {
                Mat4 local = inverse(g_ctrlWorld[g_rig.sel]) * fromGL(m16);
                if (lk.spare3[0] > 0.5f) for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) local.m[r][k] = -local.m[r][k];
                float trs[9]; matrixTRS(local, trs, 0);
                for (int k = 0; k < 3; k++) { lk.off[k] = trs[k]; lk.rot[k] = trs[3 + k]; lk.scl[k] = std::max(0.02f, trs[6 + k]); }
            }
            const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
            g_overlayGizmoBusy |= busy;
            ImGuizmo::PopID();
            if (busy) return true;
        }
        toGL(g_ctrlWorld[g_rig.sel], m16);
        ImGuizmo::PushID(4242);
        // World / Object (toolbar): rotate and move along the world's axes or the control's own; scale is always its own
        const int hingeK = g_rig.sel < (int)g_rigLook.size() ? (int)std::lround(g_rigLook[g_rig.sel].spare3[1]) : 0;
        const bool hinge = hingeK >= 1 && hingeK <= 3 && app.gizmoOp == 1;
        // a hinge shows all three rings (easier to grab), but only its own axis turns it: any drag is kept to
        // that axis (hingeLimit below), so the other rings / the free-rotate centre give just their share of it
        const bool core = app.gizmoOp == 1 && !g_editShape && hovered && !ImGuizmo::IsUsing() && freeRotateCore(app, cam, origin, g_ctrlWorld[g_rig.sel]);
        if (core) ImGuizmo::Enable(false);
        // a hinge's one ring is on its own axis (world axes would mean nothing for it)
        bool changed = !g_editShape && ImGuizmo::Manipulate(view, pr, op, app.gizmoLocal || app.gizmoOp == 2 || hinge ? ImGuizmo::LOCAL : ImGuizmo::WORLD, m16);
        if (core) ImGuizmo::Enable(true);
        bool freeBusy = false;
        if (!changed && app.gizmoOp == 1 && !g_editShape) {
            Mat4 w = fromGL(m16);
            if (freeRotate(app, dl, cam, origin, w, 2, hovered, !core && (ImGuizmo::IsUsing() || ImGuizmo::IsOver()), freeBusy)) { toGL(w, m16); changed = true; }
        }
        if (changed) {
            Mat4 nw = fromGL(m16);
            const Mat4 w0 = g_ctrlWorld[g_rig.sel];
            Mat4 pw = ctrlParentWorld(g_rig.sel);
            c.local = inverse(pw) * nw;
            hingeLimit(g_rig.sel, c.local);
            rigControlWorlds();
            // the other picked controls: the same move, or the same turn about their own pivots
            if (!g_rigMulti.empty()) {
                const Vec3 dt = nw.translation() - w0.translation();
                const Mat4 dr = rotOnly(nw) * inverse(rotOnly(w0));
                std::set<int> picked(g_rigMulti.begin(), g_rigMulti.end());
                picked.insert(g_rig.sel);
                // parents before children: a picked finger chain curls joint by joint, each turn adding to the
                // ones above it (Maya: rotate several joints of a finger at once)
                auto depth = [&](int i) { int d = 0; for (int p = g_rig.controls[i].parent; p >= 0 && p < (int)g_rig.controls.size() && d < 256; p = g_rig.controls[p].parent) d++; return d; };
                std::vector<int> order(g_rigMulti.begin(), g_rigMulti.end());
                std::stable_sort(order.begin(), order.end(), [&](int a2, int b2) {
                    const bool va = a2 >= 0 && a2 < (int)g_rig.controls.size(), vb = b2 >= 0 && b2 < (int)g_rig.controls.size();
                    return va && vb ? depth(a2) < depth(b2) : va; });
                for (int m : order) {
                    if (m == g_rig.sel || m < 0 || m >= (int)g_rig.controls.size()) continue;
                    // a move: a picked parent already carries it. A turn: every picked control turns (curls)
                    if (app.gizmoOp != 1) {
                        bool under = false;
                        for (int p = g_rig.controls[m].parent; p >= 0 && p < (int)g_rig.controls.size(); p = g_rig.controls[p].parent) if (picked.count(p)) { under = true; break; }
                        if (under) continue;
                    }
                    Mat4 wm = g_ctrlWorld[m];
                    if (app.gizmoOp == 1) {
                        const Vec3 pm = wm.translation();
                        if (app.gizmoLocal) {
                            // the same turn in each control's own axes (Maya's Object mode): mirrored controls
                            // (the right side) turn the mirrored way - both clavicles up, both arms out
                            const Mat4 dl = inverse(rotOnly(w0)) * rotOnly(nw);
                            Mat4 rm = rotOnly(wm) * dl;
                            Mat4 out = rm;
                            for (int k = 0; k < 3; k++) {
                                const float s = std::sqrt(wm.m[0][k] * wm.m[0][k] + wm.m[1][k] * wm.m[1][k] + wm.m[2][k] * wm.m[2][k]);
                                for (int r = 0; r < 3; r++) out.m[r][k] = rm.m[r][k] * s;
                            }
                            out.m[0][3] = pm.x; out.m[1][3] = pm.y; out.m[2][3] = pm.z;
                            wm = out;
                        } else wm = translation(pm) * dr * translation(pm * -1.0f) * wm;
                    }
                    else if (app.gizmoOp == 0) { wm.m[0][3] += dt.x; wm.m[1][3] += dt.y; wm.m[2][3] += dt.z; }
                    else continue;
                    g_rig.controls[m].local = inverse(ctrlParentWorld(m)) * wm;
                    rigControlWorlds();
                }
            }
            app.timeJumped = true;
        }
        const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver() || freeBusy;
        g_overlayGizmoBusy |= busy;
        ImGuizmo::PopID();
        if (busy) return true;
    }
    if (hover >= 0 && hovered && !io.KeyAlt) {
        ImGui::SetTooltip("%s", g_rig.controls[hover].name);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            rigPick(hover);
            app.selKind = App::SelNone; app.selIndex = -1;
            if (app.gizmoOp == 3) app.gizmoOp = 1;
            used = true;
        }
    } else if (hovered && !io.KeyAlt && !io.KeyShift && !io.KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && g_rig.sel >= 0) {
        g_rig.sel = -1; g_rigMulti.clear();
    }
    return used;
}

// Click: pick one. Shift / Ctrl + click: add it to the picked ones (or take it out), like Maya
bool rigInMulti(int i) { return std::find(g_rigMulti.begin(), g_rigMulti.end(), i) != g_rigMulti.end(); }
void rigPick(int i) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyShift || io.KeyCtrl) {
        if (g_rigMulti.empty() && g_rig.sel >= 0 && g_rig.sel != i) g_rigMulti.push_back(g_rig.sel);
        auto it = std::find(g_rigMulti.begin(), g_rigMulti.end(), i);
        if (it != g_rigMulti.end() && io.KeyCtrl) {
            g_rigMulti.erase(it);
            if (g_rig.sel == i) g_rig.sel = g_rigMulti.empty() ? -1 : g_rigMulti.back();
            return;
        }
        if (it == g_rigMulti.end()) g_rigMulti.push_back(i);
        g_rig.sel = i;
        return;
    }
    g_rigMulti.clear();
    g_rig.sel = i;
}

// every control you can see (the rig showing, not hidden, not the IK / FK set that's switched off)
void rigSelectAllControls() {
    if (!g_rig.show) return;
    std::vector<char> hid; rigModeHidden(hid);
    g_rigMulti.clear();
    for (int i = 0; i < (int)g_rig.controls.size(); i++) if (g_rig.controls[i].visible && !(i < (int)hid.size() && hid[i])) g_rigMulti.push_back(i);
    g_rig.sel = g_rigMulti.empty() ? -1 : g_rigMulti.front();
}

bool rigKeys(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    // Ctrl+A: all the controls, none of the meshes
    if (!io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false) && g_rig.show && !g_rig.controls.empty()) {
        rigSelectAllControls(); app.selKind = App::SelNone; app.selIndex = -1; app.multi.clear();
        showToast(app, std::to_string(g_rigMulti.size()) + " controls picked");
        return true;
    }
    if (io.WantTextInput || g_rig.sel < 0) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { g_rig.sel = -1; g_rigMulti.clear(); return true; }
    (void)app;
    return false;
}

static void rigResetPose() { for (RigControl& c : g_rig.controls) c.local = c.bindLocal; rigControlWorlds(); }

static void deleteControl(int i) {
    g_rigMulti.clear();
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    // children move up to its parent (keeping where they are)
    rigControlWorlds();
    const int par = g_rig.controls[i].parent;
    for (int k = 0; k < (int)g_rig.controls.size(); k++) {
        RigControl& c = g_rig.controls[k];
        if (c.parent == i) { Mat4 pw = (par >= 0 ? g_ctrlWorld[par] : Mat4::identity()) * ctrlZero(k); c.local = inverse(pw) * g_ctrlWorld[k]; c.bindLocal = c.local; c.parent = par; }
        if (c.pole == i) c.pole = -1;
    }
    if (i < (int)g_rigX.size()) g_rigX.erase(g_rigX.begin() + i);
    if (i < (int)g_ctrlZero.size()) g_ctrlZero.erase(g_ctrlZero.begin() + i);
    if (i < (int)g_rigLook.size()) g_rigLook.erase(g_rigLook.begin() + i);
    {
        std::map<int, std::vector<CVLoop>> cv;
        for (auto& [k, v] : g_ctrlCVs) if (k != i) cv[k > i ? k - 1 : k] = std::move(v);
        g_ctrlCVs.swap(cv);
        g_cvCtrl = -1; g_cvSel.clear();
    }
    g_rig.controls.erase(g_rig.controls.begin() + i);
    for (RigControl& c : g_rig.controls) { if (c.parent > i) c.parent--; if (c.pole > i) c.pole--; }
    auto fix = [&](int& r) { if (r == i) r = -1; else if (r > i) r--; };
    for (RigControlX& x : g_rigX) { for (int& f : x.fk) fix(f); for (int& sp : x.spaces) if (sp >= 0) fix(sp); }
    for (RigRibbon& rb : g_ribbons) for (size_t k = 0; k < rb.drivers.size(); k++) fix(rb.drivers[k]);
    for (RigSpineIK& sp : g_spineIKs) { fix(sp.hips); fix(sp.mid); fix(sp.chest); }
    {
        std::vector<int> map(g_rig.controls.size() + 1);
        for (int k = 0; k < (int)map.size(); k++) map[k] = k == i ? -1 : k > i ? k - 1 : k;
        curvesRemapControls(map);
    }
    g_rig.sel = -1;
    rigControlWorlds();
}

// The skeleton as a tree (Maya's outliner / influence list): fold arrows, side colours, a tick box per joint
// that ticks its whole branch, a click that picks it. show: which joints to list (with their ancestors), or all.
static int jointTree(App& app, int owner, std::vector<char>* ticks, int picked, const std::vector<char>* show, const std::vector<char>* bold) {
    const Scene& sc = app.scene;
    const int nJ = (int)sc.joints.size();
    std::vector<std::vector<int>> kids(nJ);
    std::vector<int> roots;
    std::vector<char> vis(nJ, 0);
    for (int j = 0; j < nJ; j++) {
        if (sc.joints[j].owner != owner || sc.joints[j].node < 0) continue;
        if (show && (j >= (int)show->size() || !(*show)[j])) continue;
        for (int q = j; q >= 0 && !vis[q]; q = sc.joints[q].parent) vis[q] = 1;
    }
    for (int j = 0; j < nJ; j++) {
        if (!vis[j]) continue;
        const int p = sc.joints[j].parent;
        if (p >= 0 && p < nJ && vis[p]) kids[p].push_back(j); else roots.push_back(j);
    }
    int clicked = -1;
    static const ImVec4 sideCol[3] = { ImVec4(0.95f, 0.80f, 0.25f, 1), ImVec4(0.35f, 0.60f, 1.0f, 1), ImVec4(1.0f, 0.38f, 0.35f, 1) };
    std::function<void(int, int)> setBranch = [&](int j, int v) { if (ticks && j < (int)ticks->size()) (*ticks)[j] = (char)v; for (int k : kids[j]) setBranch(k, v); };
    std::function<void(int, int)> draw = [&](int j, int depth) {
        ImGui::PushID(j);
        if (ticks) {
            bool t = j < (int)ticks->size() && (*ticks)[j];
            if (ImGui::Checkbox("##t", &t)) setBranch(j, t ? 1 : 0);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Ticks / unticks this joint and everything under it");
            ImGui::SameLine();
        }
        ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnDoubleClick;
        if (kids[j].empty()) fl |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (depth < 4) fl |= ImGuiTreeNodeFlags_DefaultOpen;
        if (j == picked) fl |= ImGuiTreeNodeFlags_Selected;
        const bool dim = bold && (j >= (int)bold->size() || !(*bold)[j]);
        ImVec4 col = sideCol[std::clamp(sc.joints[j].side, 0, 2)];
        if (dim) col.w = 0.45f;
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        const bool open = ImGui::TreeNodeEx("##n", fl, "%s", sc.joints[j].name.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) clicked = j;
        if (open && !kids[j].empty()) { for (int k : kids[j]) draw(k, depth + 1); ImGui::TreePop(); }
        ImGui::PopID();
    };
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, ImGui::GetFontSize() * 0.8f);
    for (int r : roots) draw(r, 0);
    ImGui::PopStyleVar();
    return clicked;
}

// Mirror weights (Maya: Mirror Skin Weights): one side's weights onto the other, joints swapped (_l / _r).
// Always shown under the mesh list: with no mesh picked it mirrors every skinned mesh.
static void mirrorWeightsRow(App& app, int mi) {
    Scene& sc = app.scene;
    if (!subFold("Mirror weights", false)) return;
    // the character's left: +X when it faces +Z, -X when it faces -Z
    const bool leftIsPlusX = g_rigForward.z >= 0;
    static bool allMeshes = false;
    const bool picked = mi >= 0 && mi < (int)sc.meshes.size() && sc.meshes[mi].skinned;
    const bool all = allMeshes || !picked;
    auto run = [&](bool leftToRight) {
        g_mirrorDir = (leftToRight == leftIsPlusX) ? 0 : 1;   // 0: +X side copied onto -X
        int n = 0, meshes = 0;
        const int owner = picked ? sc.meshes[mi].owner : -999;
        if (all) { for (int k = 0; k < (int)sc.meshes.size(); k++) if (sc.meshes[k].skinned && !sc.meshes[k].deleted && (owner == -999 || sc.meshes[k].owner == owner)) { n += mirrorWeights(app, k); meshes++; } }
        else { n = mirrorWeights(app, mi); meshes = 1; }
        showToast(app, std::string("Mirrored ") + (leftToRight ? "left to right" : "right to left") + ": " + std::to_string(n) + " points on " + std::to_string(meshes) + " mesh(es)");
    };
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Left -> Right", ImVec2(bw, 0))) run(true);
    ImGui::SameLine();
    if (ImGui::Button("Right -> Left", ImVec2(bw, 0))) run(false);
    if (picked) lCheckbox("Every skinned mesh", &allMeshes);
    else ImGui::TextDisabled("No mesh picked: mirrors every skinned mesh.");
    helpMarker("Copies the weights from one side of the character onto the other - each point takes its mirror twin's weights, with the joints swapped (_l <-> _r, Left <-> Right). The middle line is the hips.");
}

static void skinPaintPanel(App& app, Mesh& m, int mi) {
    Scene& sc = app.scene;
    if (subFold("Paint weights", true)) {
        const bool painting = app.paint.active && app.paint.target == 2 && app.paint.mesh == mi;
        if (ImGui::Button(painting ? "Done painting (Enter)" : "Paint skin weights", ImVec2(-FLT_MIN, 0))) { if (painting) endPaint(app); else startPaint(app, mi, 2); }
        const char* ops[] = { "Replace", "Add", "Scale", "Smooth" };
        lCombo("Operation", &app.paint.op, ops, 4);
        helpMarker("Replace: set the joint's weight to the value. Add: raise it by the value. Scale: multiply it. Smooth: blend with the neighbours.\nIn the viewport: Ctrl paints 0, Shift smooths.");
        lSliderFloat("Value", &app.paint.value, 0.0f, 1.0f, "%.2f");
        lSliderFloat("Radius", &app.paint.radius, 0.005f, 0.5f, "%.3f m", ImGuiSliderFlags_Logarithmic);
        lSliderFloat("Strength", &app.paint.strength, 0.05f, 1.0f, "%.2f");
        if (ImGui::Button("Flood")) {
            pushGeoUndo(app, mi, "Flood weights");
            const int was = app.paint.target; app.paint.target = 2;
            for (size_t v = 0; v < m.vertices.size(); v++) {
                float w = paintWeight(app, mi, v), to = app.paint.value;
                if (app.paint.op == 1) to = w + app.paint.value; else if (app.paint.op == 2) to = w * app.paint.value; else if (app.paint.op == 3) to = w;
                setPaintWeight(app, mi, v, to);
            }
            app.paint.target = was;
            app.renderer.uploadMesh(sc, mi); m.edited = true;
        }
        ImGui::SameLine(); if (ImGui::Button("Prune < 0.01")) pruneWeights(app, mi, 0.01f);
        // influences
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##jf", "Filter joints...", g_rigFilter, sizeof(g_rigFilter));
        ImGui::BeginChild("##influences", ImVec2(0, ImGui::GetFontSize() * 18), ImGuiChildFlags_Borders);
        {
            // the skeleton as a tree; the joints that carry weight in full colour, the rest dim. Picking one
            // that isn't an influence yet adds it (Maya: Add Influence) so you can paint weight onto it.
            const int owner = std::max(0, m.owner);
            std::vector<float> total(m.boneNodes.size(), 0.0f);
            for (const Vertex& v : m.vertices) for (int k = 0; k < 4; k++) if (v.bones[k] < total.size()) total[v.bones[k]] += v.weights[k];
            std::vector<char> show(sc.joints.size(), 0), has(sc.joints.size(), 0);
            std::string f = g_rigFilter;
            std::transform(f.begin(), f.end(), f.begin(), ::tolower);
            int pickedJ = -1;
            for (size_t j = 0; j < sc.joints.size(); j++) {
                const int node = sc.joints[j].node;
                if (sc.joints[j].owner != owner || node < 0) continue;
                std::string ln = sc.joints[j].name; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
                show[j] = f.empty() || ln.find(f) != std::string::npos;
                for (size_t b = 0; b < m.boneNodes.size(); b++) if (m.boneNodes[b] == node) { if (total[b] > 1e-4f) has[j] = 1; if ((int)b == app.paint.joint) pickedJ = (int)j; }
            }
            const int c = jointTree(app, owner, nullptr, pickedJ, &show, &has);
            if (c >= 0) {
                const int node = sc.joints[c].node;
                int slot = -1;
                for (size_t b = 0; b < m.boneNodes.size(); b++) if (m.boneNodes[b] == node) slot = (int)b;
                if (slot < 0 && !m.boneNodes.empty() && m.boneNodes.size() < 65535) {
                    // a new influence, bound where the mesh is bound: the same bind as its first influence
                    const Mat4 g = sc.restWorld(m.boneNodes[0]) * m.geometryToBone[0];
                    m.boneNodes.push_back(node);
                    m.geometryToBone.push_back(inverse(sc.restWorld(node)) * g);
                    m.boneBoxMin.clear(); m.boneBoxMax.clear();
                    slot = (int)m.boneNodes.size() - 1;
                    app.renderer.uploadMesh(sc, mi);
                    showToast(app, sc.joints[c].name + " added as an influence - paint weight onto it");
                }
                if (slot >= 0) { app.paint.joint = slot; if (!painting) startPaint(app, mi, 2); }
            }
        }
        ImGui::EndChild();
        ImGui::TextDisabled("Dim joints have no weight on this mesh yet - pick one to paint onto it.");
    }
    // the corrective joints' ranges (the one picked in the joint list, if it's a _cor joint)
    if (subFold("Correctives", false))
        correctivesPanel(app, app.paint.joint >= 0 && app.paint.joint < (int)m.boneNodes.size() ? m.boneNodes[app.paint.joint] : -1);
}

void riggingWindow(App& app) {
    if (!app.showRigging) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###rigging") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_PEOPLE, "Rigging Toolkit###rigging"), &app.showRigging)) { ImGui::End(); return; }
    // the steps in order: build -> skin -> controls -> animate, then the extras
    rigBuilderPanel(app);
    Scene& sc = app.scene;
    const int mi = app.paint.active && app.paint.target == 2 ? app.paint.mesh : (app.selKind == App::SelMesh ? app.selIndex : -1);
    if (beginSection("Skin weights", false)) {
        lCheckbox("Click the body to pick it", &g_rigPickMeshes);
        helpMarker("Like Maya's selection mask: on, a click on a mesh in the viewport picks it (to bind or paint its weights) even with the rig's controls showing. Off, clicks only pick controls. Also in the viewport's Show menu.");
        // every mesh in the scene: the body, clothes, hair, props - pick one to bind it or fix its weights
        // (clicking the body in the viewport picks controls, so the list is the way in once rigged)
        {
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            int shown = 0;
            for (const Mesh& mm : sc.meshes) if (!mm.deleted && mm.role == 0) shown++;
            ImGui::BeginChild("##skinMeshes", ImVec2(0, std::min(shown, 7) * ImGui::GetTextLineHeightWithSpacing() + 8 * dpi), ImGuiChildFlags_Borders);
            for (int k = 0; k < (int)sc.meshes.size(); k++) {
                const Mesh& mm = sc.meshes[k];
                if (mm.deleted || mm.role != 0) continue;
                ImGui::PushID(k);
                const std::string lab = mm.name + (mm.skinned ? "" : "   (not skinned)");
                if (ImGui::Selectable(lab.c_str(), k == mi)) { app.selKind = App::SelMesh; app.selIndex = k; g_rig.sel = -1; g_rigMulti.clear(); }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        {
            // the whole character at once: the body by heat map, everything else copies the body
            const int owner = (mi >= 0 && mi < (int)sc.meshes.size()) ? std::max(0, sc.meshes[mi].owner) : 0;
            if (ImGui::Button("Rebind character (heat map + clothes copy the body)", ImVec2(-FLT_MIN, 0))) rebindCharacter(app, owner);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unbinds every mesh of the character, binds the body with the heat map,\nthen the clothes, hair and eyes take the body's weights. Works on a file's own skeleton too.\nDo it in the bind pose: the rig is reset first (painted weights are replaced - Ctrl+Z undoes per mesh).");
        }
        mirrorWeightsRow(app, mi);
        if (mi < 0 || mi >= (int)sc.meshes.size()) {
            ImGui::TextDisabled("Pick a mesh above to bind it or paint its weights.");
            ImGui::TextDisabled("(Build rig binds a new skeleton's skin for you.)");
        } else {
            Mesh& m = sc.meshes[mi];
            ImGui::Text("%s", m.name.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled(m.skinned ? "(skinned, %zu joints)" : "(not skinned)", m.boneNodes.size());
            {
                // Copy Skin Weights (Maya) onto every picked mesh: clothes, hair, eyes take the body's weights
                const int body = characterBodyMesh(app, std::max(0, m.owner));
                std::vector<int> targets;
                auto addT = [&](int k) { if (k >= 0 && k < (int)sc.meshes.size() && k != body && !sc.meshes[k].deleted && std::find(targets.begin(), targets.end(), k) == targets.end()) targets.push_back(k); };
                addT(mi);
                if (app.multiKind == App::GroupMeshes) for (int k : app.multi) addT(k);
                if (body >= 0 && sc.meshes[body].skinned && !targets.empty()) {
                    const std::string lbl = "Copy weights from " + sc.meshes[body].name + (targets.size() > 1 ? " to " + std::to_string(targets.size()) + " meshes" : std::string());
                    if (ImGui::Button(lbl.c_str(), ImVec2(-FLT_MIN, 0))) {
                        int n = 0;
                        for (int k : targets) if (copySkinFromMesh(app, k, body)) n++;
                        showToast(app, std::to_string(n) + " mesh(es) took " + sc.meshes[body].name + "'s weights");
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Every picked mesh (Shift / Ctrl-click in the Scene list): each point takes the weights of the nearest\npoint on the body, so clothes, hair and eyes move exactly with the skin under them (Maya: Copy Skin Weights).\nReplaces their current weights (Ctrl+Z undoes per mesh).");
                }
            }
            if (!m.skinned) {
              if (subFold("Bind", true)) {
                lSliderInt("Max influences", &g_bindMaxInf, 1, 4);
                lCheckbox("Heat map", &g_bindHeat);
                helpMarker("Heat map (Blender's automatic weights): each joint's weight spreads over the surface from the bone it's nearest, so it follows the shape and doesn't jump across gaps (thigh to thigh, arm to ribs). Off: by distance, then smoothed.");
                if (!g_bindHeat) {
                    lSliderFloat("Falloff", &g_bindFalloff, 1.0f, 10.0f, "%.1f");
                    lSliderInt("Smoothing", &g_bindSmooth, 0, 30);
                    helpMarker("Falloff: how quickly a joint's pull fades. Smoothing: passes over the surface so weights blend.");
                }
                {
                    // Bind to (Maya): every joint, or only the ones ticked in the tree (a branch ticks with its parent)
                    const int owner = std::max(0, m.owner);
                    int mode = g_bindChecked ? 1 : 0;
                    const char* modes[] = { "All joints", "Ticked joints" };
                    lCombo("Bind to", &mode, modes, 2);
                    g_bindChecked = mode == 1;
                    if (g_bindChecked) {
                        if (g_bindMask.size() != sc.joints.size()) {
                            g_bindMask.assign(sc.joints.size(), 0);
                            for (size_t j = 0; j < sc.joints.size(); j++) {
                                std::string ln = sc.joints[j].name; for (char& ch : ln) ch = (char)std::tolower((unsigned char)ch);
                                g_bindMask[j] = sc.joints[j].owner == owner && ln.find("_end") == std::string::npos && ln.find("_cor") == std::string::npos;
                            }
                        }
                        ImGui::BeginChild("##bindjoints", ImVec2(0, ImGui::GetFontSize() * 14), ImGuiChildFlags_Borders);
                        jointTree(app, owner, &g_bindMask, -1, nullptr, nullptr);
                        ImGui::EndChild();
                        if (ImGui::SmallButton("Tick all")) for (size_t j = 0; j < sc.joints.size(); j++) g_bindMask[j] = sc.joints[j].owner == owner;
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Untick all")) std::fill(g_bindMask.begin(), g_bindMask.end(), 0);
                    }
                }
                if (ImGui::Button("Bind to the skeleton", ImVec2(-FLT_MIN, 0))) { g_bindOneJoint = -1; bindSkin(app, mi); }
              }
                // props and accessories: rigid on one joint (a sword in the hand, a hat on the head)
                if (subFold("Attach to a joint (prop)", false)) {
                    static int pick = -1;
                    const int owner = std::max(0, m.owner);
                    const char* cur = pick >= 0 && pick < (int)sc.joints.size() && sc.joints[pick].node >= 0 ? sc.nodeNames[sc.joints[pick].node].c_str() : "Choose a joint";
                    leftLabel("Joint");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::BeginCombo("##oneJoint", cur, ImGuiComboFlags_HeightLarge)) {
                        for (int j = 0; j < (int)sc.joints.size(); j++) {
                            if (sc.joints[j].owner != owner || sc.joints[j].node < 0) continue;
                            const std::string& nm = sc.nodeNames[sc.joints[j].node];
                            if (nm.find("_cor") != std::string::npos || nm.find("_end") != std::string::npos) continue;
                            if (ImGui::Selectable(nm.c_str(), j == pick)) pick = j;
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::BeginDisabled(pick < 0);
                    if (ImGui::Button("Attach to that joint (prop)", ImVec2(-FLT_MIN, 0))) { g_bindOneJoint = pick; bindSkin(app, mi); g_bindOneJoint = -1; }
                    ImGui::EndDisabled();
                    helpMarker("Props, weapons, hats, armour plates: the whole mesh follows one joint rigidly.");
                }
            } else {
                if (ImGui::Button("Unbind (freeze in this pose)", ImVec2(-FLT_MIN, 0))) unbindSkin(app, mi);
                skinPaintPanel(app, m, mi);
            }
        }
        endSection();
    }
    // Animate: the rig's switches, then mocap / clips (folded), inbetweening and baking
    if (!g_rig.controls.empty() && beginSection("Animate")) {
        rigControlsPanel(app);
        if (subFold("Mocap and clips", false)) { rbAnimationButtons(app); bakeToRigPanel(app); }
        if (subFold("Inbetweening", false)) inbetweenPanel(app);
        endSection();
    }
    // everything else, folded away until you need it (exports are in File > Export)
    if (beginSection("More tools", false)) {
        addControlPanel(app);
        constraintsPanel(app);
        drivenKeysPanel(app);
        if (beginSection("Curves", false)) { curvesPanel(app); endSection(); }
        socketsPanel(app);
        riggingDisplay(app);
        endSection();
    }
    ImGui::End();
}

// Bake the clip onto the rig (like Unreal's "Bake to Control Rig" / Maya's bake to controls):
// a key on every frame on every control so it reproduces the clip, then (optionally) the keys that
// add nothing are removed. Edit the curves in the Graph Editor; File > Export animation bakes it back.
static float g_bakeTolRot = 0.4f, g_bakeTolMove = 0.15f;

static bool g_bakeReduce = true;

// Removes keys the curve doesn't need: each one goes if the curve without it stays within tol of the samples
static int reduceCurve(Curve& c, const std::vector<std::pair<double, float>>& samples, float tol) {
    int removed = 0;
    bool any = true;
    while (any && c.keys.size() > 2) {
        any = false;
        for (size_t i = 1; i + 1 < c.keys.size(); ) {
            Key k = c.keys[i];
            // auto tangents reach one key further each way: check that whole stretch
            const double ta = c.keys[i >= 2 ? i - 2 : 0].t, tb = c.keys[std::min(i + 2, c.keys.size() - 1)].t;
            c.keys.erase(c.keys.begin() + i);
            c.update();
            bool ok = true;
            for (const auto& sp : samples) {
                if (sp.first < ta - 1e-9 || sp.first > tb + 1e-9) continue;
                if (std::fabs(c.eval(sp.first) - sp.second) > tol) { ok = false; break; }
            }
            if (ok) { removed++; any = true; }
            else { c.keys.insert(c.keys.begin() + i, k); c.update(); i++; }
        }
    }
    // a flat curve: one key is enough
    bool flat = true;
    for (const auto& sp : samples) if (std::fabs(sp.second - samples.front().second) > tol) { flat = false; break; }
    if (flat && c.keys.size() > 1) { removed += (int)c.keys.size() - 1; c.keys.resize(1); c.keys[0].v = samples.front().second; c.update(); }
    return removed;
}

// owner -1: every control over the main clip; otherwise that character's controls over its own clip
void bakeClipToRig(App& app, int owner) {
    Scene& sc = app.scene;
    if (sc.joints.empty()) { app.message = "There's no skeleton."; return; }
    if (g_rig.controls.empty()) {
        if (owner > 0) { app.message = "Build that character's rig first (Rig Builder)."; return; }
        computePose(app, sc.timeBegin(), 0.0f);
        autoRig(app);
        if (g_rig.controls.empty()) return;
    }
    const double fps = std::max(1.0, sc.fps);
    double tB = sc.timeBegin(), tE = sc.timeEnd();
    // an added character loops its own clip on the main clock, starting where the main clip starts
    if (owner > 0 && owner - 1 < (int)sc.extras.size() && sc.extras[owner - 1].scene) {
        const Scene& sub = *sc.extras[owner - 1].scene;
        tE = tB + std::max(0.0, sub.timeEnd() - sub.timeBegin());
    }
    const int f0 = (int)std::lround(tB * fps), f1 = std::max(f0, (int)std::lround(tE * fps));
    const int nC = (int)g_rig.controls.size();
    // samples per control channel
    std::vector<std::array<std::vector<std::pair<double, float>>, 9>> smp(nC);
    std::vector<std::array<float, 9>> last(nC);
    const bool wasOn = g_rig.on;
    std::vector<Mat4> want(nC);
    for (int f = f0; f <= f1; f++) {
        const double t = f / fps;
        g_rig.on = false;
        computePose(app, t, 0.0f);
        const std::vector<Mat4>& W = app.nodeWorld;
        rigControlWorlds();
        // what a control hangs from in the clip's pose: a control riding on a joint (the fingers on the hand)
        // hangs from that joint as the clip has it, else its parent control as baked (fingers landed off
        // the hand: they were keyed against the rig's hand, not the clip's)
        auto bakeParent = [&](int i) -> Mat4 {
            const int fn = ctrlFollowNode(i);
            if (fn >= 0 && fn < (int)W.size()) return orthoNormal(W[fn]);
            const int p = g_rig.controls[i].parent;
            return (p >= 0 && p < nC && p != i && p < i) ? want[p] : Mat4::identity();
        };
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            Mat4 cw = g_ctrlWorld[i];
            if (c.joint >= 0 && c.joint < (int)W.size() && (c.con > 0 || c.ikUpper >= 0)) cw = W[c.joint] * inverse(c.offset);
            // an FK spine circle (no joint of its own): it takes its spine joint's turn from the clip
            const bool fkSpine = c.joint < 0 && i < (int)g_rigX.size() && g_rigX[i].sub == 3 && g_rigX[i].kind == 0 && g_rigX[i].joint2 >= 0 && g_rigX[i].joint2 < (int)W.size();
            if (fkSpine) {
                const int j = g_rigX[i].joint2;
                cw = rotOnly(W[j]) * inverse(rotOnly(sc.restWorld(j))) * rotOnly(g_rigX[i].rest);
                cw.m[0][3] = W[j].m[0][3]; cw.m[1][3] = W[j].m[1][3]; cw.m[2][3] = W[j].m[2][3];
            }
            if (c.con == 2 && c.ikUpper < 0) {
                Mat4 keep = bakeParent(i) * ctrlZero(i) * c.bindLocal;
                cw.m[0][3] = keep.m[0][3]; cw.m[1][3] = keep.m[1][3]; cw.m[2][3] = keep.m[2][3];
            }
            want[i] = cw;
        }
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            if (c.ikUpper < 0 || c.pole < 0 || c.pole >= nC || c.ikLower < 0) continue;
            Vec3 pa = W[c.ikUpper].translation(), pb = W[c.ikLower].translation(), pc = W[c.joint].translation();
            Vec3 ax = pc - pa; float la = length(ax);
            if (la < 1e-5f) continue;
            ax = ax * (1.0f / la);
            Vec3 bend = (pb - pa) - ax * dot(pb - pa, ax);
            if (length(bend) < 1e-5f) continue;
            Vec3 pos = pb + normalize(bend) * (length(pb - pa) + length(pc - pb)) * 0.6f;
            want[c.pole].m[0][3] = pos.x; want[c.pole].m[1][3] = pos.y; want[c.pole].m[2][3] = pos.z;
        }
        for (int i = 0; i < nC; i++) {
            const RigControl& c = g_rig.controls[i];
            const bool fkSpineK = i < (int)g_rigX.size() && g_rigX[i].sub == 3 && g_rigX[i].kind == 0 && g_rigX[i].joint2 >= 0;
            if (c.joint < 0 && c.ikUpper < 0 && !fkSpineK) {
                bool isPole = false;
                for (const RigControl& o : g_rig.controls) if (o.pole == i) isPole = true;
                if (!isPole) continue;
            }
            Mat4 local = inverse(bakeParent(i) * ctrlZero(i)) * want[i];
            float trs[9]; matrixTRS(local, trs, std::clamp((int)std::lround(rx(i).pad[3]), 0, 5));
            for (int k = 0; k < 9; k++) {
                float v = trs[k];
                if (k >= 3 && k < 6 && f > f0) v = unwrapNear(v, last[i][k]);
                last[i][k] = v;
                smp[i][k].push_back({ t, v });
            }
        }
    }
    g_rig.on = wasOn;
    // the keys
    int keys = 0, removed = 0, baked = 0;
    for (int i = 0; i < nC; i++) {
        if (owner >= 0 && ctrlOwner(i) != owner) continue;
        baked++;
        for (int k = 0; k < 9; k++) {
            if (smp[i][k].empty()) continue;
            const std::string id = "ctrl:" + std::to_string(i) + "." + std::string("tx\0ty\0tz\0rx\0ry\0rz\0sx\0sy\0sz" + k * 3);
            Curve& cv = app.curves[id];
            cv.keys.clear();
            for (const auto& sp : smp[i][k]) { Key key; key.t = sp.first; key.v = sp.second; key.tangent = TanAuto; cv.keys.push_back(key); }
            cv.update();
            if (g_bakeReduce) removed += reduceCurve(cv, smp[i][k], k < 3 ? g_bakeTolMove * 0.01f : k < 6 ? g_bakeTolRot : 0.001f);
            keys += (int)cv.keys.size();
        }
    }
    g_rig.on = true;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    updateKeyRange(app);
    app.timeJumped = true;
    app.showGraph = true;
    char b[256];
    snprintf(b, sizeof(b), "Baked %d frames onto %d controls: %d keys%s.\nSelect a control and edit its curves in the Graph Editor.\nFile > Export animation (FBX) bakes the result back onto the skeleton for Unreal.",
             f1 - f0 + 1, baked, keys, g_bakeReduce ? (" (" + std::to_string(removed) + " unneeded ones removed)").c_str() : "");
    app.message = b;
}

// Animation and the rig together (Maya / MotionBuilder style): a clip that's playing is plotted onto the
// controls, so it plays with the rig on - tweak, key over or delete keys, and Reduce keys cleans it up.
static bool anyControlKeys(const App& app) {
    for (const auto& kv : app.curves) if (kv.first.rfind("ctrl:", 0) == 0 && !kv.second.keys.empty()) return true;
    return false;
}
void afterRigBuilt(App& app) {
    if (g_rig.controls.empty() || app.scene.currentClip < 0 || app.scene.clips.empty() || anyControlKeys(app)) return;
    bakeClipToRig(app, -1);
    showToast(app, "The clip is on the rig: tweak it, key over it, delete keys");
}
void afterAnimationImported(App& app) {
    if (g_rig.controls.empty() || !g_rig.on || app.scene.currentClip < 0) return;
    bakeClipToRig(app, -1);
    showToast(app, "Plotted onto the rig: tweak it, key over it, delete keys");
}

// Rotate order (Maya's rotateOrder). Keys are converted so the animation looks the same.
static void setRotOrder(App& app, int i, int order) {
    const int old = std::clamp((int)std::lround(rx(i).pad[3]), 0, 5);
    if (old == order) return;
    const std::string o = "ctrl:" + std::to_string(i);
    static const char* rn[3] = { "rx", "ry", "rz" };
    Curve* cv[3] = { nullptr, nullptr, nullptr };
    std::set<double> times;
    for (int k = 0; k < 3; k++) {
        auto it = app.curves.find(o + "." + rn[k]);
        if (it == app.curves.end()) continue;
        cv[k] = &it->second;
        for (const Key& key : it->second.keys) times.insert(key.t);
    }
    float cur[9]; matrixTRS(g_rig.controls[i].local, cur, old);
    std::vector<std::pair<double, std::array<float, 3>>> out;
    float prev[3] = { 0, 0, 0 };
    bool first = true;
    for (double t : times) {
        float trs[9] = { 0, 0, 0, 0, 0, 0, 1, 1, 1 };
        for (int k = 0; k < 3; k++) trs[3 + k] = cv[k] ? cv[k]->eval(t) : cur[3 + k];
        float n[9]; matrixTRS(trsMatrix(trs, old), n, order);
        std::array<float, 3> e = { n[3], n[4], n[5] };
        if (!first) for (int k = 0; k < 3; k++) e[k] = unwrapNear(e[k], prev[k]);
        for (int k = 0; k < 3; k++) prev[k] = e[k];
        first = false;
        out.push_back({ t, e });
    }
    for (int k = 0; k < 3; k++) {
        if (out.empty()) break;
        Curve& c = app.curves[o + "." + rn[k]];
        for (auto& [t, e] : out) c.setKey(t, e[k]);
    }
    rx(i).pad[3] = (float)order;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    app.timeJumped = true;
}

// Controls / auto-rig part of the toolkit (works without a mesh selected)
[[maybe_unused]] static void quickAutoRigPanel(App& app) {
    if (beginSection("Quick auto-rig", false)) {
        lCheckbox("IK legs", &g_arIKLegs);
        lCheckbox("IK arms", &g_arIKArms);
        helpMarker("IK: a handle at the hand / foot and a pole for the elbow / knee. Off: FK circles on each bone.");
        lCheckbox("Finger controls", &g_arFingers);
        lCheckbox("Other chains (hair, tails...)", &g_arOther);
        lSliderFloat("Control size", &g_arSize, 0.3f, 3.0f, "%.2fx");
        if (ImGui::Button(g_rig.controls.empty() ? "Build rig" : "Rebuild rig", ImVec2(-FLT_MIN, 0))) autoRig(app);
        endSection();
    }
}

static void bakeToRigPanel(App& app) {
    {
        lCheckbox("Reduce keys", &g_bakeReduce);
        helpMarker("Off: a key on every frame (exact, like Maya's bake). On: keys the curve doesn't need are removed,\nso the curves are easy to edit, staying within these tolerances of the original.");
        if (g_bakeReduce) {
            lSliderFloat("Rotation tolerance", &g_bakeTolRot, 0.05f, 3.0f, "%.2f deg");
            lSliderFloat("Move tolerance", &g_bakeTolMove, 0.02f, 2.0f, "%.2f cm");
        }
        if (ImGui::Button("Bake clip to rig", ImVec2(-FLT_MIN, 0))) bakeClipToRig(app, -1);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replaces the controls' keys with the current clip (whole clip range).");
    }
}

static void rigControlsPanel(App& app) {
    Scene& sc = app.scene;
    {
        lCheckbox("Rig drives the skeleton", &g_rig.on);
        helpMarker("On: the controls pose the joints (the clip is ignored where a control drives a joint). Off: the animation plays as it was.");
        if (lCheckbox("Show controls", &g_rig.show) && !g_rig.show) { g_rig.sel = -1; g_rigMulti.clear(); }
        helpMarker("Also in the viewport's Show menu. H hides the picked controls, Shift+H shows them all again.");
        if (ImGui::Button("Select all (Ctrl+A)")) { rigSelectAllControls(); app.selKind = App::SelNone; app.selIndex = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Every control you can see - no meshes. Drag a box in the viewport to pick some.");
        ImGui::SameLine();
        if (ImGui::Button("Reset pose")) { rigResetPose(); app.timeJumped = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Every control back to where the rig was built");
    }
    (void)sc;
}

static void addControlPanel(App& app) {
    Scene& sc = app.scene;
    if (beginSection("Add control", false)) {
        static char filter[64] = "";
        static int pick = -1, shape = 0, con = 2;
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##cf", "Filter joints...", filter, sizeof(filter));
        ImGui::BeginChild("##cj", ImVec2(0, ImGui::GetFontSize() * 8), ImGuiChildFlags_Borders);
        std::string f = filter; std::transform(f.begin(), f.end(), f.begin(), ::tolower);
        for (const Joint& j : sc.joints) {
            if (j.owner != 0) continue;
            std::string ln = j.name; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
            if (!f.empty() && ln.find(f) == std::string::npos) continue;
            ImGui::PushID(j.node);
            if (ImGui::Selectable(j.name.c_str(), pick == j.node)) pick = j.node;
            ImGui::PopID();
        }
        ImGui::EndChild();
        const char* shapes[] = { "Circle", "Square", "Cube", "Sphere", "Arrows", "Diamond", "Cross" };
        lCombo("Shape##add", &shape, shapes, 7);
        const char* cons[] = { "None", "Parent (move + turn)", "Orient (turn)", "Point (move)" };
        lCombo("Constraint##add", &con, cons, 4);
        ImGui::BeginDisabled(pick < 0);
        if (ImGui::Button("Add control")) {
            float y0 = 1e30f, y1 = -1e30f;
            for (const Joint& j : sc.joints) if (j.owner == 0) { y0 = std::min(y0, app.nodeWorld[j.node].m[1][3]); y1 = std::max(y1, app.nodeWorld[j.node].m[1][3]); }
            g_rig.sel = addControl(app, pick, con, shape, std::max(0.3f, y1 - y0) * 0.05f);
            app.selKind = App::SelNone; app.selIndex = -1;
        }
        ImGui::EndDisabled();
        endSection();
    }
}

// ---- The selected control: its look, then its attributes (IK / FK, foot roll, space, rotate order)
// The IK control whose attributes a control shows (its own, its FK set's, its pole's, its hand switch's)
static int attrIKOwner(int i) {
    const RigControlX& x = rx(i);
    if (x.kind == 1 || x.kind == 8) return i;
    for (int k = 0; k < (int)g_rig.controls.size(); k++) { const RigControlX& o = rx(k); if ((o.kind == 1 || o.kind == 8) && (o.fk[0] == i || o.fk[1] == i || o.fk[2] == i || g_rig.controls[k].pole == i)) return k; }
    if (x.kind == 9) return handSwitchIK(i);
    return -1;
}
// Maya's Channel Box: an attribute changed with several controls picked changes on all of them (keyed too)
static std::vector<int> attrOthers(int i) {
    std::vector<int> o;
    for (int m : g_rigMulti) if (m != i && m >= 0 && m < (int)g_rig.controls.size() && std::find(o.begin(), o.end(), m) == o.end()) o.push_back(m);
    return o;
}

void rigControlProperties(App& app) {
    Scene& sc = app.scene;
    if (g_rig.sel < 0 || g_rig.sel >= (int)g_rig.controls.size()) return;
    const int i = g_rig.sel;
    RigControl& c = g_rig.controls[i];
    RigControlX& x = rx(i);
    RigLook& lk = rigLook(i);
    lInputText("Name", c.name, sizeof(c.name));
    // the look: what changes here changes on every picked control
    const RigControl cBefore = c;
    const RigLook lkBefore = lk;
    struct LookSync { App& a; int i; RigControl& c; RigLook& lk; const RigControl& cb; const RigLook& lb;
        ~LookSync() {
            for (int m : attrOthers(i)) {
                RigControl& o = g_rig.controls[m]; RigLook& ol = rigLook(m);
                if (c.shape != cb.shape && c.shape != 11) o.shape = c.shape;
                if (c.axis != cb.axis) o.axis = c.axis;
                if (c.size != cb.size && cb.size > 0) o.size *= c.size / cb.size;   // each keeps its own size, scaled alike
                if (std::memcmp(c.color, cb.color, sizeof(c.color)) != 0) std::memcpy(o.color, c.color, sizeof(c.color));
                if (c.visible != cb.visible) o.visible = c.visible;
                if (lk.opacity != lb.opacity) ol.opacity = lk.opacity;
                if (lk.width != lb.width) ol.width = lk.width;
                if (lk.xray != lb.xray) ol.xray = lk.xray;
                for (int k = 0; k < 3; k++) { if (lk.rot[k] != lb.rot[k]) ol.rot[k] = lk.rot[k]; if (lk.scl[k] != lb.scl[k]) ol.scl[k] = lk.scl[k]; }
            }
        } } lookSync{ app, i, c, lk, cBefore, lkBefore };
    if (!attrOthers(i).empty()) ImGui::TextDisabled("%d controls picked: changes apply to all of them", (int)attrOthers(i).size() + 1);
    // Transform, like Maya's Channel Box: the control's own move / turn / scale (0 at the bind pose, thanks to its
    // offset group), in its rotate order. Typing or dragging poses it; Auto key keys what changed.
    {
        const std::string obj = "ctrl:" + std::to_string(i);
        const int ro = chanRotOrder(obj);
        float trs[9]; matrixTRS(c.local, trs, ro);
        static const float z3[3] = { 0, 0, 0 }, o3[3] = { 1, 1, 1 };
        int which = -1;
        if (lDragFloat3R("Translate", trs, z3, 0.002f, -1000.0f, 1000.0f, "%.3f")) which = 0;
        if (lDragFloat3R("Rotate", trs + 3, z3, 0.5f, -36000.0f, 36000.0f, "%.1f")) which = 1;
        if (lDragFloat3R("Scale", trs + 6, o3, 0.01f, 0.001f, 100.0f, "%.3f")) which = 2;
        if (which >= 0) {
            c.local = trsMatrix(trs, ro);
            rigControlWorlds();
            app.timeJumped = true;
            if (app.autoKey) {
                static const char* nm[9] = { "tx", "ty", "tz", "rx", "ry", "rz", "sx", "sy", "sz" };
                for (int q = 0; q < 3; q++) setKey(app, obj + "." + nm[which * 3 + q], app.time);
            }
        }
    }
    // the look (shape, size, colour...) folded: the attributes you animate come first
    if (subFold("Look", false)) {
    const char* shapes[] = { "Circle", "Square", "Box", "Sphere", "Arrows", "Diamond", "Cross", "Target", "Dashed circle", "Curve (drawn)", "Arrow", "Custom (CVs)" };
    {
        int sh = c.shape;
        if (lCombo("Shape", &sh, shapes, 12)) {
            if (sh == 11) ctrlToCVs(i);   // from the shape it was
            else c.shape = sh;
        }
    }
    if (ImGui::Button(g_cvCtrl == i ? "Editing CVs (click when done)" : "Edit CVs", ImVec2(-FLT_MIN, 0))) {
        if (g_cvCtrl == i) { g_cvCtrl = -1; g_cvSel.clear(); }
        else { ctrlToCVs(i); g_cvCtrl = i; g_cvSel.clear(); g_editShape = false; }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Like Maya's Control Vertex mode: click CVs in the viewport (Shift adds), move / turn / scale them\nwith W / E / R. Also on right-click in the viewport. Esc finishes.");
    if (c.shape == 11 && ImGui::SmallButton("Mirror CVs to the other side")) mirrorCVs(i);
    const char* axes[] = { "X", "Y", "Z" };
    lCombo("Facing", &c.axis, axes, 3);
    lSliderFloat("Size", &c.size, 0.002f, 3.0f, "%.3f m", ImGuiSliderFlags_Logarithmic);
    lColor3("Colour", c.color);
    lSliderFloatR("Opacity", &lk.opacity, 1.0f, 0.05f, 1.0f, "%.2f");
    lSliderFloatR("Thickness", &lk.width, 1.0f, 0.25f, 4.0f, "%.2fx");
    {
        // Edit shape: the gizmo reshapes the drawing without moving the pivot or the rig's orientation
        if (g_editShape) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
        if (ImGui::Button(g_editShape ? "Editing shape (click when done)" : "Edit shape", ImVec2(-FLT_MIN, 0))) g_editShape = !g_editShape;
        if (g_editShape) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Move / rotate / scale the control's drawing with the gizmo (W E R).\nIts pivot, orientation and the joint don't move.");
    }
    if (ImGui::TreeNodeEx("Shape transform (move / turn / size the drawing)", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen)) {
        static const float z3[3] = { 0, 0, 0 }, o3[3] = { 1, 1, 1 };
        lDragFloat3R("Shape turn", lk.rot, z3, 0.5f, -360.0f, 360.0f, "%.0f");
        lDragFloat3R("Shape scale", lk.scl, o3, 0.01f, 0.05f, 20.0f, "%.2f");
        lDragFloat3R("Shape offset", lk.off, z3, std::max(0.0005f, c.size * 0.01f), -10.0f, 10.0f, "%.3f");
        ImGui::TreePop();
    }
    {
        int top = lk.xray + 1;
        const char* tops[] = { ctrlDrawnOnTopDefault(i) ? "Auto (on top)" : "Auto (behind meshes)", "Behind meshes", "On top" };
        if (lCombo("Draw", &top, tops, 3)) lk.xray = top - 1;
    }
    lCheckbox("Visible", &c.visible);
    if (ImGui::SmallButton("Same look on its side")) {
        // every control of the same colour family (left / right / centre) takes this one's look
        auto sideOf = [](const float* col) { return col[2] > col[0] + 0.2f ? 1 : col[0] > col[2] + 0.2f && col[1] < 0.6f ? 2 : 0; };
        const int sd = sideOf(c.color);
        for (int k = 0; k < (int)g_rig.controls.size(); k++)
            if (sideOf(g_rig.controls[k].color) == sd) { std::memcpy(g_rig.controls[k].color, c.color, sizeof(c.color)); rigLook(k) = lk; }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Colour, opacity and thickness onto every control of this side");
    }
    // attributes
    int ik = (x.kind == 1 || x.kind == 8) ? i : -1;
    if (ik < 0) for (int k = 0; k < (int)g_rig.controls.size() && ik < 0; k++) { const RigControlX& o = rx(k); if ((o.kind == 1 || o.kind == 8) && (o.fk[0] == i || o.fk[1] == i || o.fk[2] == i || g_rig.controls[k].pole == i)) ik = k; }
    // the hand's switch control: the arm's IK / FK lives here too (like the Maya rig's switch ctrl)
    if (ik < 0 && x.kind == 9) ik = handSwitchIK(i);
    const bool spaces = x.spaces[1] != -1 || x.spaces[2] != -1 || x.spaces[3] != -1;
    curvesPathProperties(app, i);
    subHeading("Attributes");
    if (x.kind == 9) {
        auto handAttr = [&](const char* label, const char* chan, float* v) {
            if (lSliderFloatR(label, v, 0.0f, -10.0f, 10.0f, "%.1f")) {
                app.timeJumped = true;
                if (app.autoKey) setKey(app, "ctrl:" + std::to_string(i) + "." + chan, app.time);
                // both hands (every picked hand control) at once
                const size_t off = (size_t)((char*)v - (char*)&lk);
                for (int m : attrOthers(i)) {
                    if (rx(m).kind != 9) continue;
                    *(float*)((char*)&rigLook(m) + off) = *v;
                    if (app.autoKey) setKey(app, "ctrl:" + std::to_string(m) + "." + chan, app.time);
                }
            }
        };
        handAttr("Fist", "fist", &lk.fist);
        handAttr("Cup", "cup", &lk.cup);
        handAttr("Spread", "spread", &lk.spread);
        handAttr("Relax", "relax", &lk.relax);
        if (ImGui::TreeNodeEx("Each finger", ImGuiTreeNodeFlags_SpanAvailWidth)) {
            handAttr("Thumb curl", "thumbCurl", &lk.fingerCurl[0]);
            handAttr("Index curl", "indexCurl", &lk.fingerCurl[1]);
            handAttr("Middle curl", "middleCurl", &lk.fingerCurl[2]);
            handAttr("Ring curl", "ringCurl", &lk.fingerCurl[3]);
            handAttr("Pinky curl", "pinkyCurl", &lk.fingerCurl[4]);
            ImGui::TreePop();
        }
        bool flip = lk.flipCurl != 0;
        if (lCheckbox("Curl the other way", &flip)) { lk.flipCurl = flip ? 1 : 0; app.timeJumped = true; for (int m : attrOthers(i)) if (rx(m).kind == 9) rigLook(m).flipCurl = lk.flipCurl; }
    }
    std::vector<int> ikOthers;
    for (int m : attrOthers(i)) { const int o = attrIKOwner(m); if (o >= 0 && o != ik && std::find(ikOthers.begin(), ikOthers.end(), o) == ikOthers.end()) ikOthers.push_back(o); }
    auto keyIK = [&](int k, const char* chan) { if (app.autoKey) setKey(app, "ctrl:" + std::to_string(k) + "." + chan, app.time); };
    if (ik >= 0) {
        RigControlX& kx = rx(ik);
        // a switch, like the IK/FK attribute on a Maya rig's settings control
        leftLabel("Mode");
        const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        const bool isIK = kx.ikfk >= 0.5f;
        auto modeBtn = [&](const char* label, bool on) {
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
            bool hit = ImGui::Button(label, ImVec2(bw, 0));
            if (on) ImGui::PopStyleColor();
            return hit;
        };
        // the set not in use hides, so the selection moves to the matching control of the other set. Like a Maya
        // rig, each set keeps its own pose and keys: switching only changes which one drives (Match, below, or
        // "Match when switching" snaps the other set onto the pose)
        auto setMode = [&](int k, float v) {
            const bool keyed = app.autoKey || objectHasKeys(app, "ctrl:" + std::to_string(k));
            rx(k).ikfk = v; if (keyed) setKey(app, "ctrl:" + std::to_string(k) + ".ikfk", app.time);
        };
        if (modeBtn("FK", !isIK) && isIK) {
            if (g_matchOnSwitch) { rbMatchFKtoIK(app, ik); if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); }
            else setMode(ik, 0.0f);
            for (int o : ikOthers) if (rx(o).ikfk >= 0.5f) { if (g_matchOnSwitch) { rbMatchFKtoIK(app, o); keyIK(o, "ikfk"); } else setMode(o, 0.0f); }
            if ((i == ik || i == g_rig.controls[ik].pole) && kx.fk[2] >= 0) g_rig.sel = kx.fk[2];
            app.timeJumped = true;
        }
        ImGui::SameLine();
        if (modeBtn("IK", isIK) && !isIK) {
            if (g_matchOnSwitch) { rbMatchIKtoFK(app, ik); if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); }
            else setMode(ik, 1.0f);
            for (int o : ikOthers) if (rx(o).ikfk < 0.5f) { if (g_matchOnSwitch) { rbMatchIKtoFK(app, o); keyIK(o, "ikfk"); } else setMode(o, 1.0f); }
            if (i != ik && x.kind != 9) g_rig.sel = ik;
            app.timeJumped = true;
        }
        g_labelPending = false;
        helpMarker("Each set keeps its own pose and keys, like a Maya rig - switching only changes which one drives.\nMatch snaps the hidden set onto the pose you see (keyed when animated or Auto key is on).");
        // Match: the hidden set takes the pose you see, the mode stays as it is
        if (ImGui::Button(isIK ? "Match FK to this pose" : "Match IK to this pose", ImVec2(-FLT_MIN, 0))) {
            auto matchOnly = [&](int k) {
                const float keep = rx(k).ikfk;
                if (keep >= 0.5f) rbMatchFKtoIK(app, k); else rbMatchIKtoFK(app, k);
                rx(k).ikfk = keep;
                if (app.autoKey || objectHasKeys(app, "ctrl:" + std::to_string(k))) setKey(app, "ctrl:" + std::to_string(k) + ".ikfk", app.time);
            };
            matchOnly(ik);
            for (int o : ikOthers) matchOnly(o);
            app.timeJumped = true;
        }
        lCheckbox("Match when switching", &g_matchOnSwitch);
        if (lSliderFloat("IK / FK blend", &kx.ikfk, 0.0f, 1.0f, kx.ikfk >= 0.999f ? "IK" : kx.ikfk <= 0.001f ? "FK" : "%.2f")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".ikfk", app.time); for (int o : ikOthers) { rx(o).ikfk = kx.ikfk; keyIK(o, "ikfk"); } }
        {
            RigLook& il = rigLook(ik);
            bool st = il.stretch != 0;
            if (lCheckbox("Stretchy", &st)) { il.stretch = st ? 1 : 0; app.timeJumped = true; for (int o : ikOthers) rigLook(o).stretch = il.stretch; }
            if (lSliderFloatR("Upper length", &il.upperLen, 1.0f, 0.5f, 2.0f, "%.2fx")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".upperLen", app.time); for (int o : ikOthers) { rigLook(o).upperLen = il.upperLen; keyIK(o, "upperLen"); } }
            if (lSliderFloatR("Lower length", &il.lowerLen, 1.0f, 0.5f, 2.0f, "%.2fx")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".lowerLen", app.time); for (int o : ikOthers) { rigLook(o).lowerLen = il.lowerLen; keyIK(o, "lowerLen"); } }
        }
        if (kx.kind == 8) {
            if (lSliderFloatR("Foot roll", &kx.roll, 0.0f, -60.0f, 90.0f, "%.0f deg")) { app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + ".roll", app.time); for (int o : ikOthers) if (rx(o).kind == 8) { rx(o).roll = kx.roll; keyIK(o, "roll"); } }
            helpMarker("Like a Maya reverse foot: 0-30 rolls onto the ball (heel up, toes planted - a foot peel), 30-60 hands over to the tip of the toes, past 60 up on the tip; negative rocks back on the heel. Ball / Toe / Heel roll add on top.");
            RigLook& fl = rigLook(ik);
            auto footAttr = [&](const char* label, const char* chan, float* v, float lo, float hi) {
                if (lSliderFloatR(label, v, 0.0f, lo, hi, "%.0f deg")) {
                    app.timeJumped = true; if (app.autoKey) setKey(app, "ctrl:" + std::to_string(ik) + "." + chan, app.time);
                    const size_t off = (size_t)((char*)v - (char*)&fl);
                    for (int o : ikOthers) if (rx(o).kind == 8) { *(float*)((char*)&rigLook(o) + off) = *v; keyIK(o, chan); }
                }
            };
            footAttr("Ball roll", "ballRoll", &fl.spare2[0], -30.0f, 90.0f);
            footAttr("Toe roll", "toeRoll", &fl.spare2[1], 0.0f, 90.0f);
            footAttr("Heel roll", "heelRoll", &fl.spare2[2], 0.0f, 60.0f);
            footAttr("Bank", "bank", &fl.bank, -60.0f, 60.0f);
            footAttr("Heel twist", "heelTwist", &fl.heelTwist, -90.0f, 90.0f);
            footAttr("Toe twist", "toeTwist", &fl.toeTwist, -90.0f, 90.0f);
            footAttr("Toe tap", "toeTap", &fl.toeTap, -60.0f, 60.0f);
        }
    }
    for (const RigSpineIK& sp : g_spineIKs) {
        if (spineCog(sp) != i) continue;
        RigLook& sl = rigLook(i);
        bool hasFK = false;
        for (int q = 0; q < (int)g_rigX.size(); q++) if (g_rigX[q].sub == 3 && g_rigX[q].kind == 0) hasFK = true;
        int mode = sl.spare2[0] > 0.5f ? 1 : 0;
        if (hasFK) {
            // two buttons, the one in use lit (like the arms' IK / FK): switching carries the pose over
            leftLabel("Spine");
            const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            for (int b = 0; b < 2; b++) {
                if (b) ImGui::SameLine();
                const bool on = mode == b;
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
                if (ImGui::Button(b == 0 ? "IK##spine" : "FK##spine", ImVec2(bw, 0)) && !on) spineSwitch(app, sp, b == 1, g_matchOnSwitch);
                if (on) ImGui::PopStyleColor();
            }
            g_labelPending = false;
            helpMarker("IK: hips, mid and chest bend the spine as a curve. FK: a circle per spine joint turns it joint by joint.\nEach set keeps its own pose and keys - switching only changes which drives. Match snaps the hidden set onto the pose you see.");
            if (ImGui::Button(mode == 0 ? "Match FK to this pose##spm" : "Match IK to this pose##spm", ImVec2(-FLT_MIN, 0))) spineMatch(app, sp, mode == 0);
            lCheckbox("Match when switching##sp", &g_matchOnSwitch);
        } else { leftLabel("Spine"); ImGui::TextDisabled("IK (Rebuild with Spine controls: IK / FK switch)"); g_labelPending = false; }
        bool st = sl.spare2[1] < 0.5f;
        if (mode == 0 && lCheckbox("Spine stretch", &st)) { sl.spare2[1] = st ? 0.0f : 1.0f; app.timeJumped = true; }
        if (mode == 0) helpMarker("Off: the spine keeps its length and stops short of a chest pulled further away.");
        break;
    }
    if (spaces) {
        std::vector<std::string> names;
        std::vector<int> slots;
        for (int k = 0; k < 4; k++) {
            if (k > 0 && x.spaces[k] == -1) continue;
            std::string n = k == 0 ? std::string("Parent") : x.spaces[k] == -2 ? std::string("World") : std::string(g_rig.controls[x.spaces[k]].name);
            names.push_back(n); slots.push_back(k);
        }
        int cur = 0;
        for (size_t k = 0; k < slots.size(); k++) if (slots[k] == std::clamp((int)std::lround(x.space), 0, 3)) cur = (int)k;
        leftLabel("Space");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##space", names[cur].c_str())) {
            for (size_t k = 0; k < names.size(); k++) if (ImGui::Selectable(names[k].c_str(), (int)k == cur)) rbSetSpace(app, i, slots[k]);
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("What it follows. Switching keeps it where it is (Maya's space switch with matching).");
    }
    {
        int ro = std::clamp((int)std::lround(x.pad[3]), 0, 5);
        if (lCombo("Rotate order", &ro, kRotOrderNames, 6)) setRotOrder(app, i, ro);
    }
    if (c.joint >= 0 && c.joint < (int)sc.nodeNames.size() && c.ikUpper < 0) {
        const char* cons[] = { "None", "Parent (move + turn)", "Orient (turn)", "Point (move)" };
        lCombo("Constraint", &c.con, cons, 4);
    }
    if (c.joint >= 0 && c.joint < (int)sc.nodeNames.size()) { leftLabel("Joint"); ImGui::TextDisabled("%s", sc.nodeNames[c.joint].c_str()); g_labelPending = false; }
    if (ImGui::Button("Zero")) {
        // every picked control back to where it was built (and keyed there with Auto key)
        std::vector<int> all = attrOthers(i); all.push_back(i);
        for (int m : all) g_rig.controls[m].local = g_rig.controls[m].bindLocal;
        rigControlWorlds(); app.timeJumped = true;
        if (app.autoKey) for (int m : all) keyObject(app, "ctrl:" + std::to_string(m), -1);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Every picked control back to where it was built (Maya: zero out)");
    ImGui::SameLine();
    if (ImGui::Button("Key (S)")) { keyObject(app, "ctrl:" + std::to_string(i), -1); for (int m : attrOthers(i)) keyObject(app, "ctrl:" + std::to_string(m), -1); }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) { deleteControl(i); app.timeJumped = true; }
}


// Correctives (Maya: the _cor joints' set driven keys): where each one starts and ends its move as its joint bends,
// how far it moves and how much it swells. Edits go to the other side's twin too.
static void correctivesPanel(App& app, int pickedNode) {
    Scene& sc = app.scene;
    if (g_correctives.empty()) { ImGui::TextDisabled("No corrective joints (tick Corrective joints and Rebuild rig)."); return; }
    static int sel = 0;
    static int lastPicked = -1;
    static bool mirror = true;
    if (pickedNode != lastPicked) {
        lastPicked = pickedNode;
        for (int k = 0; k < (int)g_correctives.size(); k++) if (g_correctives[k].node == pickedNode) sel = k;
    }
    sel = std::clamp(sel, 0, (int)g_correctives.size() - 1);
    auto nameOf = [&](int k) { const int n = g_correctives[k].node; return n >= 0 && n < (int)sc.nodeNames.size() ? sc.nodeNames[n] : std::string("?"); };
    if (lBeginCombo("Joint", nameOf(sel).c_str())) {
        for (int k = 0; k < (int)g_correctives.size(); k++) if (ImGui::Selectable(nameOf(k).c_str(), k == sel)) sel = k;
        ImGui::EndCombo();
    }
    helpMarker("Pick a _cor joint here, or in the joint list above.");
    RigCorrective& cr = g_correctives[sel];
    const RigCorrective before = cr;
    const float now = correctiveAngleDeg(sc, app.nodeWorld, cr);
    ImGui::TextDisabled("Bend now: %.0f deg  -  %.0f%% of its move", now, 100.0f * correctiveDrive(sc, app.nodeWorld, cr));
    bool ch = false;
    ch |= lSliderFloatR("Starts at", &cr.spare[0], 0.0f, 0.0f, 170.0f, "%.0f deg");
    helpMarker("Min: below this bend it sits where it was built.");
    ch |= lSliderFloatR("Full at", &cr.maxAngle, 90.0f, 5.0f, 180.0f, "%.0f deg");
    helpMarker("Max: by this bend it has made its whole move (and holds past it).");
    if (ImGui::SmallButton("Starts here")) { cr.spare[0] = std::min(now, cr.maxAngle - 1.0f); ch = true; }
    ImGui::SameLine();
    if (ImGui::SmallButton("Full here")) { cr.maxAngle = std::max(now, cr.spare[0] + 1.0f); ch = true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Pose the limb, then set the range from the bend it's at now");
    float cm[3] = { cr.move[0] * 100.0f, cr.move[1] * 100.0f, cr.move[2] * 100.0f };
    static const float z3[3] = { 0, 0, 0 };
    if (lDragFloat3R("Move (cm)", cm, z3, 0.05f, -30.0f, 30.0f, "%.2f")) { for (int k = 0; k < 3; k++) cr.move[k] = cm[k] / 100.0f; ch = true; }
    helpMarker("At the full bend: out from the body, up, forward (it turns with the bone it rides on).");
    ch |= lSliderFloatR("Bulge", &cr.bulge, 1.0f, 0.5f, 2.0f, "%.2fx");
    helpMarker("How much the skin around it swells (over 1) or shrinks (under 1) at the full bend.");
    ch |= lSliderFloatR("Follow", &cr.follow, cr.mode == 1 ? 0.2f : 0.5f, 0.0f, 1.0f, "%.2f");
    helpMarker(cr.mode == 1 ? "How much it goes with the arm (0: stays on the ribcage, 1: goes with the arm)." : "Share of the joint's turn it takes (0.5: half way, Maya's half-way pivot).");
    if (cr.mode == 0) {
        float pc = cr.push * 100.0f;
        if (lSliderFloatR("Push out (cm)", &pc, 0.0f, -5.0f, 5.0f, "%.2f")) { cr.push = pc / 100.0f; ch = true; }
        helpMarker("Out of the crease per 90 degrees of bend (negative: into it).");
    }
    lCheckbox("Same on the other side", &mirror);
    if (ch) {
        app.timeJumped = true;
        if (mirror) {
            const std::string tw = mirrorJointName(nameOf(sel));
            for (RigCorrective& o : g_correctives) {
                if (&o == &cr || o.node < 0 || o.node >= (int)sc.nodeNames.size() || sc.nodeNames[o.node] != tw) continue;
                o.follow = cr.follow; o.push = cr.push; o.maxAngle = cr.maxAngle; o.bulge = cr.bulge;
                std::memcpy(o.move, cr.move, sizeof(o.move)); o.spare[0] = cr.spare[0];
            }
        }
    }
    (void)before;
}

// The Scene panel's "Rig controls": a tree by parent, with eye toggles; clicking selects the control
void rigControlsTree(App& app) {
    const int n = (int)g_rig.controls.size();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    static std::vector<char> open;
    if ((int)open.size() != n) open.assign(n, 1);
    std::vector<std::vector<int>> kids(n);
    std::vector<int> roots;
    for (int i = 0; i < n; i++) { const int p = g_rig.controls[i].parent; if (p >= 0 && p < n && p != i) kids[p].push_back(i); else roots.push_back(i); }
    const float h = ImGui::GetTextLineHeight() + 4 * dpi;
    std::function<void(int, int)> row = [&](int i, int depth) {
        RigControl& c = g_rig.controls[i];
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorPos();
        const float right = ImGui::GetContentRegionAvail().x;
        const float eyeW = h;
        const bool picked = g_rig.sel == i || rigInMulti(i);
        ImGui::PushStyleColor(ImGuiCol_Header, kOutlinerSel);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, picked ? kOutlinerSelHover : ImVec4(1, 1, 1, 0.06f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, kOutlinerSelHover);
        if (ImGui::Selectable("##r", picked, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(10.0f, right - eyeW), h))) {
            rigPick(i); app.selKind = App::SelNone; app.selIndex = -1; app.multi.clear();
            if (app.gizmoOp == 3) app.gizmoOp = 1;
        }
        ImGui::PopStyleColor(3);
        float x = p.x + kOutlinerStep * dpi + depth * 12 * dpi;
        if (!kids[i].empty()) {
            ImGui::SetCursorPos(ImVec2(x, p.y));
            if (ImGui::InvisibleButton("##fold", ImVec2(10 * dpi, h))) open[i] = !open[i];
            ImVec2 a = ImGui::GetItemRectMin();
            const float cy = a.y + h * 0.5f, s = 3.5f * dpi, cx = a.x + 5 * dpi;
            ImU32 col = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            if (open[i]) ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s, cy - s * 0.5f), ImVec2(cx + s, cy - s * 0.5f), ImVec2(cx, cy + s * 0.6f), col);
            else ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s * 0.5f, cy - s), ImVec2(cx - s * 0.5f, cy + s), ImVec2(cx + s * 0.6f, cy), col);
        }
        x += 12 * dpi;
        // a ring in the control's colour
        {
            ImVec2 base = ImGui::GetWindowPos();
            ImVec2 cc(base.x + x + 5 * dpi - ImGui::GetScrollX(), base.y + p.y + h * 0.5f - ImGui::GetScrollY());
            ImGui::GetWindowDrawList()->AddCircle(cc, 4.5f * dpi, ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], c.visible ? 1.0f : 0.35f)), 16, 2.0f * dpi);
        }
        ImGui::SetCursorPos(ImVec2(x + 16 * dpi, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f));
        if (c.visible) ImGui::TextUnformatted(c.name); else ImGui::TextDisabled("%s", c.name);
        ImGui::SetCursorPos(ImVec2(p.x + right - eyeW, p.y));
        if (iconButton("##vis", c.visible ? Icon_eye : Icon_eye_off, false, c.visible ? "Hide" : "Show", h - 10 * dpi)) c.visible = !c.visible;
        ImGui::SetCursorPos(p);
        ImGui::Dummy(ImVec2(1.0f, h));
        ImGui::PopID();
        if (open[i]) for (int k : kids[i]) row(k, depth + 1);
    };
    if (!g_sceneFilter.empty()) {
        // searching: the matching controls as a flat list
        std::vector<std::vector<int>> none(n);
        kids.swap(none);
        for (int i = 0; i < n; i++) if (!sceneFilterHides(g_rig.controls[i].name)) row(i, 0);
        return;
    }
    for (int r : roots) row(r, 0);
}

static void riggingDisplay(App& app) {
    if (beginSection("Display", false)) {
        lCheckbox("Show joints (J)", &app.settings.showJoints);
        lCheckbox("Joints through the mesh", &app.settings.jointsXRay);
        endSection();
    }
}

// The scene put a new node at atNode and a new joint at atJoint (Scene::addJointNode): every node /
// joint index at or after them moved up one, so the rig, sockets, ragdoll and snapshots follow.
void rigNodesInserted(App& app, int atNode, int atJoint) {
    if (atNode < 0) return;
    auto n = [&](int& v) { if (v >= atNode) v++; };
    for (RigControl& c : g_rig.controls) { n(c.joint); n(c.ikUpper); n(c.ikLower); }
    for (RigControlX& x : g_rigX) {
        n(x.segA); n(x.segB); n(x.joint2);
        if (x.kind == 6 && x.sub >= 0) n(x.sub);
        if (x.kind == 7) { int v = (int)x.pad[1]; n(v); x.pad[1] = (float)v; }
    }
    for (RigTwist& t : g_twists) { n(t.node); n(t.start); n(t.end); }
    for (RigCorrective& c : g_correctives) { n(c.node); n(c.parent); n(c.pivot); n(c.child); }
    for (RigRibbon& r : g_ribbons) for (int& j : r.joints) n(j);
    for (RigSpineIK& sp : g_spineIKs) for (int& j : sp.joints) n(j);
    for (Socket& s : g_sockets) n(s.node);
    curvesNodesInserted(atNode);
    if (atJoint >= 0) for (RagdollJoint& r : g_rd.joints) if (r.joint >= atJoint) r.joint++;
    g_rd.cache.clear();
    auto insertCol = [&](std::vector<Mat4>& W) {
        if ((int)W.size() < atNode) return;
        const int p = atNode < (int)app.scene.nodeParents.size() ? app.scene.nodeParents[atNode] : -1;
        W.insert(W.begin() + atNode, p >= 0 && p < (int)W.size() ? W[p] : Mat4::identity());
    };
    if (!g_rd.startPose.empty()) insertCol(g_rd.startPose);
    insertCol(app.nodeWorld);
    if (!app.prevNodeWorld.empty()) insertCol(app.prevNodeWorld);
    // snapshots keep a pose per node: the new node takes its parent's
    for (App::Snapshot& s : app.snapshots) {
        if (!s.data || (int)s.data->world.size() < atNode) continue;
        auto d = std::make_shared<App::SnapData>(*s.data);
        insertCol(d->world);
        s.data = d;
    }
    g_bendFrame.clear();
}

// One character's rig goes: its controls (and their keys), twists, ribbons and spine IK.
// The other characters' controls keep working: their indices (and keys) are renumbered.
void rigRemoveOwner(App& app, int owner) {
    const Scene& sc = app.scene;
    const int nC = (int)g_rig.controls.size();
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    std::vector<int> map(nC, -1);
    int kept = 0;
    for (int i = 0; i < nC; i++) if (ctrlOwner(i) != owner) map[i] = kept++;
    auto ownerOfNode = [&](int node) { return sc.nodeOwner(node); };
    // ribbons and spines of that character
    std::vector<int> ribMap(g_ribbons.size(), -1);
    {
        std::vector<RigRibbon> keep;
        for (size_t r = 0; r < g_ribbons.size(); r++) {
            const RigRibbon& rb = g_ribbons[r];
            if (!rb.joints.empty() && ownerOfNode(rb.joints[0]) == owner) continue;
            ribMap[r] = (int)keep.size();
            keep.push_back(rb);
        }
        g_ribbons.swap(keep);
    }
    g_twists.erase(std::remove_if(g_twists.begin(), g_twists.end(), [&](const RigTwist& t) { return ownerOfNode(t.node) == owner; }), g_twists.end());
    g_correctives.erase(std::remove_if(g_correctives.begin(), g_correctives.end(), [&](const RigCorrective& c) { return ownerOfNode(c.node) == owner; }), g_correctives.end());
    g_spineIKs.erase(std::remove_if(g_spineIKs.begin(), g_spineIKs.end(), [&](const RigSpineIK& sp) {
        return (!sp.joints.empty() && ownerOfNode(sp.joints[0]) == owner) || (sp.hips >= 0 && sp.hips < nC && map[sp.hips] < 0); }), g_spineIKs.end());
    if (kept == nC) return;
    auto fix = [&](int& r) { if (r >= 0 && r < nC) r = map[r]; };
    std::vector<RigControl> cs;
    std::vector<RigControlX> xs;
    std::vector<RigLook> ls;
    std::vector<Mat4> zs;
    for (int i = 0; i < nC; i++) {
        if (map[i] < 0) continue;
        RigControl c = g_rig.controls[i];
        RigControlX x = g_rigX[i];
        ls.push_back(i < (int)g_rigLook.size() ? g_rigLook[i] : RigLook());
        zs.push_back(ctrlZero(i));
        fix(c.parent); fix(c.pole);
        for (int& f : x.fk) fix(f);
        for (int& s : x.spaces) if (s >= 0) fix(s);
        if (x.ribbon >= 0) x.ribbon = x.ribbon < (int)ribMap.size() ? ribMap[x.ribbon] : -1;
        cs.push_back(c); xs.push_back(x);
    }
    g_rig.controls.swap(cs);
    g_rigX.swap(xs);
    g_rigLook.swap(ls);
    g_ctrlZero.swap(zs);
    for (RigRibbon& rb : g_ribbons) for (int& d : rb.drivers) fix(d);
    for (RigSpineIK& sp : g_spineIKs) { fix(sp.hips); fix(sp.mid); fix(sp.chest); }
    curvesRemapControls(map);
    // keys "ctrl:<i>.<attr>": renumbered, the removed character's dropped
    std::map<std::string, Curve> moved;
    for (auto it = app.curves.begin(); it != app.curves.end();) {
        std::string o, a; splitChan(it->first, o, a);
        if (o.rfind("ctrl:", 0) == 0) {
            const int i = atoi(o.c_str() + 5);
            if (i >= 0 && i < nC && map[i] >= 0) moved["ctrl:" + std::to_string(map[i]) + "." + a] = std::move(it->second);
            it = app.curves.erase(it);
            continue;
        }
        ++it;
    }
    for (auto& kv : moved) app.curves[kv.first] = std::move(kv.second);
    g_rig.sel = -1;
    g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear();
    rigControlWorlds();
}


// Is any of the control (its pivot or a point along its drawing) inside? (box select: Maya picks a curve if any of it is in the box)
bool ctrlTouches(int i, const std::function<bool(const Vec3&)>& inside) {
    if (i < 0 || i >= (int)g_rig.controls.size() || i >= (int)g_ctrlWorld.size()) return false;
    const Mat4& w = g_ctrlWorld[i];
    if (inside(w.translation())) return true;
    const RigControl& c = g_rig.controls[i];
    std::vector<Vec3> seg;
    ctrlSegments(c, seg, i);
    const Mat4 SM = shapeMatrix(rigLook(i));
    for (size_t k = 0; k < seg.size(); k++) if (inside(w.transformPoint(SM.transformPoint(seg[k] * c.size)))) return true;
    return false;
}


// The control's drawing as CVs to edit (shape 11): its lines joined into loops; round shapes become 8-CV
// cubic loops (sized so the curve keeps the shape's radius), shapes with corners keep a CV on each corner
static void ctrlToCVs(int i) {
    if (i < 0 || i >= (int)g_rig.controls.size()) return;
    RigControl& c = g_rig.controls[i];
    if (c.shape == 11 && g_ctrlCVs.count(i)) return;
    RigControl tmp = c;
    const bool round = c.shape == 0 || c.shape == 3 || c.shape == 7 || c.shape == 8;
    if (c.shape == 7 || c.shape == 8 || c.shape == 9) tmp.shape = 0;
    std::vector<Vec3> seg;
    ctrlSegments(tmp, seg, i);
    std::vector<CVLoop> loops;
    auto same = [](const Vec3& a, const Vec3& b) { return length(a - b) < 1e-4f; };
    for (size_t k = 0; k + 1 < seg.size(); k += 2) {
        if (loops.empty() || !same(loops.back().p.back(), seg[k])) { loops.push_back({}); loops.back().p.push_back(seg[k]); }
        loops.back().p.push_back(seg[k + 1]);
    }
    for (CVLoop& L : loops) {
        L.closed = L.p.size() > 2 && same(L.p.front(), L.p.back());
        if (L.closed) L.p.pop_back();
        L.linear = !round;
        if (round && L.closed && L.p.size() > 8) {
            // 8 CVs round the loop, pushed out so the cubic curve through them keeps the radius
            Vec3 ctr(0, 0, 0); for (const Vec3& q : L.p) ctr = ctr + q; ctr = ctr * (1.0f / L.p.size());
            std::vector<Vec3> r;
            for (int k = 0; k < 8; k++) r.push_back(ctr + (L.p[k * L.p.size() / 8] - ctr) * (1.0f / 0.9024f));
            L.p = r;
        }
    }
    if (loops.empty()) { CVLoop L; for (int k = 0; k < 8; k++) { const float a = k * 2 * kPi / 8; L.p.push_back(Vec3(std::cos(a), 0, std::sin(a)) * (1.0f / 0.9024f)); } loops.push_back(L); }
    g_ctrlCVs[i] = loops;
    c.shape = 11;
}

// Editing CVs in the viewport (Maya: right-click > Control Vertex): click a CV (Shift adds), then move / turn /
// scale them with the gizmo (W / E / R). The control, its pivot and the joint stay where they are.
static bool cvEditViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    const int i = g_cvCtrl;
    if (i < 0 || i >= (int)g_rig.controls.size() || i >= (int)g_ctrlWorld.size() || g_rig.controls[i].shape != 11) { g_cvCtrl = -1; return false; }
    auto it = g_ctrlCVs.find(i);
    if (it == g_ctrlCVs.end()) { g_cvCtrl = -1; return false; }
    ImGuiIO& io = ImGui::GetIO();
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const RigControl& c = g_rig.controls[i];
    const Mat4 M = g_ctrlWorld[i] * shapeMatrix(rigLook(i));
    const float sz = std::max(1e-6f, c.size);
    auto toW = [&](const Vec3& p) { return M.transformPoint(p * sz); };
    const Mat4 vp = cam.proj * cam.view;
    auto proj = [&](const Vec3& p, ImVec2& out) {
        const float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        const float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        const float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    auto isSel = [&](int L, int k) { return std::find(g_cvSel.begin(), g_cvSel.end(), std::make_pair(L, k)) != g_cvSel.end(); };
    // the gizmo on the picked CVs (their middle, in the control's axes)
    if (!g_cvSel.empty()) {
        Vec3 ctr(0, 0, 0); int n = 0;
        for (auto [L, k] : g_cvSel) if (L < (int)it->second.size() && k < (int)it->second[L].p.size()) { ctr = ctr + toW(it->second[L].p[k]); n++; }
        if (n) {
            ctr = ctr * (1.0f / n);
            Mat4 g = rotOnly(g_ctrlWorld[i]); g.m[0][3] = ctr.x; g.m[1][3] = ctr.y; g.m[2][3] = ctr.z;
            float view[16], pr[16], m16[16];
            toGL(cam.view, view); toGL(cam.proj, pr); toGL(g, m16);
            const ImGuizmo::OPERATION op = app.gizmoOp == 1 ? ImGuizmo::ROTATE : app.gizmoOp == 2 ? ImGuizmo::SCALE : ImGuizmo::TRANSLATE;
            ImGuizmo::PushID(4545);
            if (ImGuizmo::Manipulate(view, pr, op, ImGuizmo::LOCAL, m16)) {
                const Mat4 d = fromGL(m16) * inverse(g);
                const Mat4 inv = inverse(M);
                for (auto [L, k] : g_cvSel)
                    if (L < (int)it->second.size() && k < (int)it->second[L].p.size())
                        it->second[L].p[k] = inv.transformPoint(d.transformPoint(toW(it->second[L].p[k]))) * (1.0f / sz);
            }
            const bool busy = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
            g_overlayGizmoBusy |= busy;
            ImGuizmo::PopID();
            if (busy) { (void)dl; return true; }
        }
    }
    // the CVs (magenta, picked ones yellow), the hull between them faint
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    int hovL = -1, hovK = -1; float best = 9.0f * dpi;
    for (int L = 0; L < (int)it->second.size(); L++) {
        const CVLoop& lp = it->second[L];
        ImVec2 prev; bool have = false;
        for (int k = 0; k < (int)lp.p.size(); k++) {
            ImVec2 s2;
            if (!proj(toW(lp.p[k]), s2)) { have = false; continue; }
            if (have) fg->AddLine(prev, s2, IM_COL32(200, 120, 220, 70), 1.0f);
            prev = s2; have = true;
            const bool sl = isSel(L, k);
            const float r = 3.5f * dpi;
            fg->AddRectFilled(ImVec2(s2.x - r, s2.y - r), ImVec2(s2.x + r, s2.y + r), sl ? IM_COL32(255, 230, 60, 255) : IM_COL32(220, 80, 230, 255));
            const float d = std::hypot(s2.x - io.MousePos.x, s2.y - io.MousePos.y);
            if (d < best) { best = d; hovL = L; hovK = k; }
        }
    }
    if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hovL >= 0) {
            const auto pk = std::make_pair(hovL, hovK);
            auto f = std::find(g_cvSel.begin(), g_cvSel.end(), pk);
            if (io.KeyCtrl && f != g_cvSel.end()) g_cvSel.erase(f);
            else { if (!io.KeyShift && !io.KeyCtrl) g_cvSel.clear(); if (f == g_cvSel.end()) g_cvSel.push_back(pk); }
        } else if (!io.KeyShift && !io.KeyCtrl) g_cvSel.clear();
        return true;
    }
    if (hovered && ImGui::IsKeyPressed(ImGuiKey_Escape)) { g_cvCtrl = -1; g_cvSel.clear(); return true; }
    if (hovL >= 0 && hovered) ImGui::SetTooltip("CV %d", hovK);
    return hovered;   // while editing CVs, clicks don't pick controls
}

// The same CVs on the other side's control (left <-> right by name): copied as they are in the control's own
// space - its frame is already the mirror of this one's, so the drawing comes out mirrored
static void mirrorCVs(int i) {
    if (i < 0 || i >= (int)g_rig.controls.size() || !g_ctrlCVs.count(i)) return;
    std::string nm = g_rig.controls[i].name;
    for (auto [a, b] : { std::pair<const char*, const char*>{ "_l_", "_r_" }, { "_r_", "_l_" }, { "_l", "_r" }, { "_r", "_l" } }) {
        const size_t at = nm.rfind(a);
        if (at == std::string::npos) continue;
        std::string other = nm; other.replace(at, std::strlen(a), b);
        for (int k = 0; k < (int)g_rig.controls.size(); k++)
            if (k != i && other == g_rig.controls[k].name) {
                g_ctrlCVs[k] = g_ctrlCVs[i];
                g_rig.controls[k].shape = 11;
                rigLook(k).off[0] = rigLook(i).off[0]; rigLook(k).off[1] = rigLook(i).off[1]; rigLook(k).off[2] = rigLook(i).off[2];
                return;
            }
    }
}


// The spine's IK / FK switch (on the COG), matched like the arms': to FK, each FK circle takes the turn its joint
// has now; to IK, the chest goes where the top spine joint is and the mid back to the middle. Keyed when the
// spine is animated or Auto key is on.
// Snap one of the spine's sets onto the pose as it is now. fkSet: the FK circles take each joint's turn and place;
// else the IK chest goes to the top joint and the mid back is solved (a few passes) so the curve meets the joints.
static void spineMatch(App& app, const RigSpineIK& sp, bool fkSet) {
    const int cog = spineCog(sp);
    if (cog < 0) return;
    const Scene& sc = app.scene;
    const std::vector<Mat4> W = app.nodeWorld;   // the pose as it is
    const int nC = (int)g_rig.controls.size();
    std::vector<int> touched;
    rigControlWorlds();
    if (fkSet) {
        for (int j : sp.joints) {
            if (j < 0 || j >= (int)W.size()) continue;
            for (int f = 0; f < nC && f < (int)g_rigX.size(); f++) {
                if (g_rigX[f].sub != 3 || g_rigX[f].kind != 0 || g_rigX[f].joint2 != j) continue;
                Mat4 want = rotOnly(W[j]) * inverse(rotOnly(sc.restWorld(j))) * rotOnly(g_rigX[f].rest);
                const Vec3 p = W[j].translation();   // where the joint is (the IK curve may have stretched it)
                want.m[0][3] = p.x; want.m[1][3] = p.y; want.m[2][3] = p.z;
                g_rig.controls[f].local = inverse(ctrlParentWorld(f)) * want;
                rigControlWorlds();
                touched.push_back(f);
            }
        }
    } else if (!sp.joints.empty()) {
        const float keepMode = rigLook(cog).spare2[0];
        rigLook(cog).spare2[0] = 0.0f;   // evaluate as IK while solving
        const int top = sp.joints.back();
        if (sp.chest >= 0 && sp.chest < nC && top >= 0 && top < (int)W.size()) {
            const Mat4 want = W[top] * inverse(g_rig.controls[sp.chest].offset);
            g_rig.controls[sp.chest].local = inverse(ctrlParentWorld(sp.chest)) * want;
            rigControlWorlds();
            touched.push_back(sp.chest);
        }
        const int mj = sp.joints[sp.joints.size() / 2];
        if (sp.mid >= 0 && sp.mid < nC && mj >= 0 && mj < (int)W.size()) {
            for (int it = 0; it < 12; it++) {
                std::vector<Mat4> W2 = app.nodeWorld;
                rigApply(app, W2);
                const Vec3 err = W[mj].translation() - W2[mj].translation();
                const Mat4 dr = rotOnly(W[mj]) * inverse(rotOnly(W2[mj]));
                Mat4 mw = g_ctrlWorld[sp.mid];
                const Vec3 p = mw.translation() + err;
                mw = dr * rotOnly(mw);
                mw.m[0][3] = p.x; mw.m[1][3] = p.y; mw.m[2][3] = p.z;
                g_rig.controls[sp.mid].local = inverse(ctrlParentWorld(sp.mid)) * mw;
                rigControlWorlds();
                if (length(err) < 1e-5f) break;
            }
            touched.push_back(sp.mid);
        }
        rigLook(cog).spare2[0] = keepMode;
    }
    bool animated = app.autoKey || objectHasKeys(app, "ctrl:" + std::to_string(cog));
    for (int c : touched) if (objectHasKeys(app, "ctrl:" + std::to_string(c))) animated = true;
    if (animated)
        for (int c : touched)
            for (const ChanInfo& ch : objectChannels("ctrl:" + std::to_string(c))) { std::string o, a; splitChan(ch.id, o, a); if (trsIndex(a) >= 0) setKey(app, ch.id, app.time); }
    app.timeJumped = true;
}

// The spine's IK / FK switch (on the COG). Like a Maya rig each set keeps its own pose and keys: switching only
// changes which one drives, unless match is on (then the set switched to takes the pose first).
static void spineSwitch(App& app, const RigSpineIK& sp, bool toFK, bool match) {
    const int cog = spineCog(sp);
    if (cog < 0) return;
    if (match) spineMatch(app, sp, toFK);
    rigLook(cog).spare2[0] = toFK ? 1.0f : 0.0f;
    if (app.autoKey || objectHasKeys(app, "ctrl:" + std::to_string(cog))) setKey(app, "ctrl:" + std::to_string(cog) + ".spineFK", app.time);
    app.timeJumped = true;
}
