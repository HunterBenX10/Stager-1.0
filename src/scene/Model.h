#pragma once
#include <array>
// Modeling: an editable polygon mesh (points + n-sided faces, quads stay quads) with Maya-style
// operations - extrude, bridge, insert edge loop, delete, merge, fill hole, flip, relax - and UV
// projections / layout. Stager's render Mesh is converted to it when you enter component mode and
// rebuilt from it after every edit (normals, tangents, triangles, wireframe of the polygons).
#include "Scene.h"
#include <vector>
#include <set>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mdl {

struct Corner { int p = 0; float uv[2] = { 0, 0 }; };
struct Face { std::vector<Corner> c; int mat = 0; };

struct EditMesh {
    std::vector<Vec3> P;          // welded points
    std::vector<Vertex> tmpl;     // per point: bones / weights / colour carried through edits
    std::vector<Face> F;
    int colorSets = 0;            // painted colour sets (cloth / smear), per point
    std::vector<float> pcolor;    // P.size() * colorSets * 4
    float hardAngle = 60.0f;      // normals: sharper than this between faces = a hard edge
};

inline uint64_t ekey(int a, int b) { if (a > b) std::swap(a, b); return ((uint64_t)(uint32_t)a << 32) | (uint32_t)b; }
inline int ekA(uint64_t k) { return (int)(k >> 32); }
inline int ekB(uint64_t k) { return (int)(k & 0xffffffffu); }

inline Vec3 faceNormal(const EditMesh& m, const Face& f) {   // Newell
    Vec3 n(0, 0, 0);
    for (size_t i = 0; i < f.c.size(); i++) {
        const Vec3& a = m.P[f.c[i].p]; const Vec3& b = m.P[f.c[(i + 1) % f.c.size()].p];
        n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y);
    }
    return normalize(n);
}
inline Vec3 faceCenter(const EditMesh& m, const Face& f) {
    Vec3 c(0, 0, 0);
    for (const Corner& k : f.c) c += m.P[k.p];
    return f.c.empty() ? c : c * (1.0f / f.c.size());
}
// edge -> the faces using it
inline std::unordered_map<uint64_t, std::vector<int>> edgeFaces(const EditMesh& m) {
    std::unordered_map<uint64_t, std::vector<int>> r;
    for (int f = 0; f < (int)m.F.size(); f++) {
        const auto& c = m.F[f].c;
        for (size_t i = 0; i < c.size(); i++) r[ekey(c[i].p, c[(i + 1) % c.size()].p)].push_back(f);
    }
    return r;
}
inline std::vector<uint64_t> allEdges(const EditMesh& m) {
    std::set<uint64_t> s;
    for (const Face& f : m.F) for (size_t i = 0; i < f.c.size(); i++) s.insert(ekey(f.c[i].p, f.c[(i + 1) % f.c.size()].p));
    return std::vector<uint64_t>(s.begin(), s.end());
}
// The corner of face f at point p (-1 if not on it)
inline int cornerOf(const Face& f, int p) { for (int i = 0; i < (int)f.c.size(); i++) if (f.c[i].p == p) return i; return -1; }

// Drops faces with fewer than 3 distinct corners, then points nothing uses. Returns old->new point map.
inline std::vector<int> compact(EditMesh& m) {
    std::vector<Face> F2;
    for (Face& f : m.F) {
        std::vector<Corner> c;
        for (const Corner& k : f.c) if (c.empty() || c.back().p != k.p) c.push_back(k);
        while (c.size() > 1 && c.front().p == c.back().p) c.pop_back();
        if (c.size() >= 3) { f.c = c; F2.push_back(f); }
    }
    m.F.swap(F2);
    std::vector<int> used(m.P.size(), -1), remap(m.P.size(), -1);
    for (const Face& f : m.F) for (const Corner& k : f.c) used[k.p] = 1;
    std::vector<Vec3> P2; std::vector<Vertex> T2; std::vector<float> C2;
    const size_t cs = (size_t)m.colorSets * 4;
    for (size_t i = 0; i < m.P.size(); i++) if (used[i] > 0) {
        remap[i] = (int)P2.size(); P2.push_back(m.P[i]);
        if (i < m.tmpl.size()) T2.push_back(m.tmpl[i]);
        if (cs && (i + 1) * cs <= m.pcolor.size()) C2.insert(C2.end(), m.pcolor.begin() + i * cs, m.pcolor.begin() + (i + 1) * cs);
    }
    for (Face& f : m.F) for (Corner& k : f.c) k.p = remap[k.p];
    m.P.swap(P2); m.tmpl.swap(T2); m.pcolor.swap(C2);
    return remap;
}
inline int addPoint(EditMesh& m, const Vec3& p, int like) {
    m.P.push_back(p);
    if (like >= 0 && like < (int)m.tmpl.size()) m.tmpl.push_back(m.tmpl[like]);
    else { Vertex v{}; v.weights[0] = 1; m.tmpl.push_back(v); }
    const size_t cs = (size_t)m.colorSets * 4;
    if (cs) for (size_t k = 0; k < cs; k++) m.pcolor.push_back(like >= 0 && (like + 1) * cs <= m.pcolor.size() ? m.pcolor[like * cs + k] : 1.0f);
    return (int)m.P.size() - 1;
}

// Extrude faces (Maya: Edit Mesh > Extrude). keepTogether: the region moves as one (shared
// side walls only on its border); otherwise each face gets its own walls. Moves the new faces along
// their normals by offset. Returns the indices of the extruded (cap) faces.
inline std::vector<int> extrudeFaces(EditMesh& m, const std::set<int>& faces, float offset, bool keepTogether = true) {
    std::vector<int> caps;
    if (faces.empty()) return caps;
    std::vector<std::set<int>> groups;
    if (keepTogether) groups.push_back(faces); else for (int f : faces) groups.push_back({ f });
    for (const std::set<int>& g : groups) {
        // edges used by exactly one face of the group = its border
        std::map<uint64_t, int> count;
        for (int f : g) { const auto& c = m.F[f].c; for (size_t i = 0; i < c.size(); i++) count[ekey(c[i].p, c[(i + 1) % c.size()].p)]++; }
        // new point per point of the group, moved along the averaged normal
        std::map<int, int> copy;
        std::map<int, Vec3> nsum;
        for (int f : g) { Vec3 n = faceNormal(m, m.F[f]); for (const Corner& k : m.F[f].c) nsum[k.p] += n; }
        for (auto& kv : nsum) {
            Vec3 n = normalize(kv.second);
            copy[kv.first] = addPoint(m, m.P[kv.first] + n * offset, kv.first);
        }
        std::vector<Face> sides;
        for (int f : g) {
            Face& fc = m.F[f];
            const size_t n = fc.c.size();
            for (size_t i = 0; i < n; i++) {
                const Corner a = fc.c[i], b = fc.c[(i + 1) % n];
                if (count[ekey(a.p, b.p)] != 1) continue;
                Face s; s.mat = fc.mat;   // the wall: a -> b on the old border, then up to the new points
                Corner a2 = a, b2 = b; a2.p = copy[a.p]; b2.p = copy[b.p];
                s.c = { a, b, b2, a2 };
                sides.push_back(s);
            }
        }
        for (int f : g) { for (Corner& k : m.F[f].c) k.p = copy[k.p]; caps.push_back(f); }
        for (Face& s : sides) m.F.push_back(s);
    }
    return caps;
}

// Border loops / chains made of the given edges: each is an ordered list of points following the
// winding of the face that owns each edge (a -> b inside that face).
inline std::vector<std::vector<int>> borderChains(const EditMesh& m, const std::set<uint64_t>& edges, std::vector<bool>* closed = nullptr) {
    auto ef = edgeFaces(m);
    std::map<int, int> next;   // a -> b for border edges, in face winding
    for (uint64_t e : edges) {
        auto it = ef.find(e);
        if (it == ef.end() || it->second.size() != 1) continue;
        const Face& f = m.F[it->second[0]];
        for (size_t i = 0; i < f.c.size(); i++) {
            int a = f.c[i].p, b = f.c[(i + 1) % f.c.size()].p;
            if (ekey(a, b) == e) next[a] = b;
        }
    }
    std::map<int, int> prev;
    for (auto& kv : next) prev[kv.second] = kv.first;
    std::set<int> done;
    std::vector<std::vector<int>> out;
    if (closed) closed->clear();
    for (auto& kv : next) {   // open chains first (start where nothing comes in)
        if (done.count(kv.first) || prev.count(kv.first)) continue;
        std::vector<int> ch; int p = kv.first;
        while (true) { ch.push_back(p); done.insert(p); auto it = next.find(p); if (it == next.end() || done.count(it->second)) { if (it != next.end()) ch.push_back(it->second); break; } p = it->second; }
        out.push_back(ch); if (closed) closed->push_back(false);
    }
    for (auto& kv : next) {
        if (done.count(kv.first)) continue;
        std::vector<int> ch; int p = kv.first;
        while (!done.count(p)) { ch.push_back(p); done.insert(p); auto it = next.find(p); if (it == next.end()) break; p = it->second; }
        out.push_back(ch); if (closed) closed->push_back(true);
    }
    return out;
}
// UV of point p as seen from the faces around it (the first one found)
inline void pointUV(const EditMesh& m, int p, float uv[2]) {
    uv[0] = uv[1] = 0;
    for (const Face& f : m.F) for (const Corner& k : f.c) if (k.p == p) { uv[0] = k.uv[0]; uv[1] = k.uv[1]; return; }
}

// Bridge (Maya: Edit Mesh > Bridge): two border loops / chains of the selected edges, joined
// with quads (divisions: extra rings in between). Returns how many faces it made (0: needs two
// borders with the same number of points).
inline int bridge(EditMesh& m, const std::set<uint64_t>& edges, int divisions = 0) {
    std::vector<bool> closed;
    auto ch = borderChains(m, edges, &closed);
    if (ch.size() != 2 || closed[0] != closed[1]) return 0;
    std::vector<int> A = ch[0], B = ch[1];
    if (A.size() != B.size() || A.size() < 2) return 0;
    const bool loop = closed[0];
    const int n = (int)A.size();
    // B runs the other way (so the new faces wind like their neighbours); pick the best start
    std::reverse(B.begin(), B.end());
    int bestOff = 0; float best = 1e30f;
    for (int off = 0; off < (loop ? n : 1); off++) {
        float d = 0;
        for (int i = 0; i < n; i++) d += length(m.P[A[i]] - m.P[B[(i + off) % n]]);
        if (d < best) { best = d; bestOff = off; }
    }
    std::vector<int> Bm(n);
    for (int i = 0; i < n; i++) Bm[i] = B[(i + bestOff) % n];
    // rings between them
    std::vector<std::vector<int>> rings = { A };
    for (int d = 1; d <= divisions; d++) {
        float t = (float)d / (divisions + 1);
        std::vector<int> r(n);
        for (int i = 0; i < n; i++) r[i] = addPoint(m, m.P[A[i]] + (m.P[Bm[i]] - m.P[A[i]]) * t, A[i]);
        rings.push_back(r);
    }
    rings.push_back(Bm);
    int made = 0;
    const int segs = loop ? n : n - 1;
    for (size_t r = 0; r + 1 < rings.size(); r++)
        for (int i = 0; i < segs; i++) {
            int a0 = rings[r][i], a1 = rings[r][(i + 1) % n], b0 = rings[r + 1][i], b1 = rings[r + 1][(i + 1) % n];
            Face f;
            Corner c;
            c.p = a1; pointUV(m, a1, c.uv); f.c.push_back(c);
            c.p = a0; pointUV(m, a0, c.uv); f.c.push_back(c);
            c.p = b0; pointUV(m, b0, c.uv); f.c.push_back(c);
            c.p = b1; pointUV(m, b1, c.uv); f.c.push_back(c);
            m.F.push_back(f);
            made++;
        }
    return made;
}

// Two faces selected: take them out and bridge the holes they leave
inline int bridgeFaces(EditMesh& m, const std::set<int>& faces, int divisions = 0) {
    if (faces.size() != 2) return 0;
    std::set<uint64_t> edges;
    for (int f : faces) { const auto& c = m.F[f].c; for (size_t i = 0; i < c.size(); i++) edges.insert(ekey(c[i].p, c[(i + 1) % c.size()].p)); }
    std::vector<Face> keep;
    for (int f = 0; f < (int)m.F.size(); f++) if (!faces.count(f)) keep.push_back(m.F[f]);
    std::vector<Face> was = m.F;
    m.F.swap(keep);
    int made = bridge(m, edges, divisions);
    if (!made) m.F.swap(was);
    return made;
}

// Insert edge loop (Maya: Mesh Tools > Insert Edge Loop) across the quad ring through edge
// (a, b), at t along each ring edge. Returns the new points (the loop).
inline std::vector<int> insertEdgeLoop(EditMesh& m, int a, int b, float t = 0.5f) {
    auto ef = edgeFaces(m);
    // oriented ring edges: start -> end, all "parallel"
    std::map<uint64_t, std::pair<int, int>> ring;
    std::set<int> ringFaces;
    auto walk = [&](int s, int e) {
        int fromFace = -1;
        while (true) {
            uint64_t k = ekey(s, e);
            if (ring.count(k) && fromFace >= 0) break;   // came all the way round
            ring[k] = { s, e };
            auto it = ef.find(k);
            if (it == ef.end()) break;
            int nf = -1;
            for (int f : it->second) if (f != fromFace && !ringFaces.count(f)) { nf = f; break; }
            if (nf < 0) break;
            const Face& f = m.F[nf];
            if (f.c.size() != 4) break;   // stop at triangles / n-gons (the point goes into them)
            ringFaces.insert(nf);
            int is = cornerOf(f, s), ie = cornerOf(f, e);
            // the opposite edge of the quad: parallel to s -> e
            int os, oe;
            if ((is + 1) % 4 == ie) { os = f.c[(is + 3) % 4].p; oe = f.c[(ie + 1) % 4].p; }
            else { os = f.c[(is + 1) % 4].p; oe = f.c[(ie + 3) % 4].p; }
            fromFace = nf;
            s = os; e = oe;
        }
    };
    walk(a, b);
    walk(b, a);   // the other way (oriented b -> a: swap back below)
    // keep one orientation per edge consistent with the first walk: edges added by the second walk
    // run b -> a style, so flip their t
    std::map<uint64_t, int> newPt;
    std::vector<int> loop;
    for (auto& kv : ring) {
        int s = kv.second.first, e = kv.second.second;
        int p = addPoint(m, m.P[s] + (m.P[e] - m.P[s]) * t, t < 0.5f ? s : e);
        newPt[kv.first] = p;
        loop.push_back(p);
    }
    // put the new points into every face along those edges; split the ring quads in two
    std::vector<Face> out;
    for (int fi = 0; fi < (int)m.F.size(); fi++) {
        const Face& f = m.F[fi];
        Face g; g.mat = f.mat;
        std::vector<int> ins;   // positions of inserted corners in g
        for (size_t i = 0; i < f.c.size(); i++) {
            const Corner& c0 = f.c[i]; const Corner& c1 = f.c[(i + 1) % f.c.size()];
            g.c.push_back(c0);
            auto it = newPt.find(ekey(c0.p, c1.p));
            if (it != newPt.end()) {
                const auto& se = ring[it->first];
                float tt = (se.first == c0.p) ? t : 1.0f - t;
                Corner n; n.p = it->second;
                n.uv[0] = c0.uv[0] + (c1.uv[0] - c0.uv[0]) * tt; n.uv[1] = c0.uv[1] + (c1.uv[1] - c0.uv[1]) * tt;
                ins.push_back((int)g.c.size());
                g.c.push_back(n);
            }
        }
        if (ringFaces.count(fi) && ins.size() == 2) {
            int i = ins[0], j = ins[1];
            Face A, B; A.mat = B.mat = f.mat;
            for (int k = i; k != j; k = (k + 1) % (int)g.c.size()) A.c.push_back(g.c[k]);
            A.c.push_back(g.c[j]);
            for (int k = j; k != i; k = (k + 1) % (int)g.c.size()) B.c.push_back(g.c[k]);
            B.c.push_back(g.c[i]);
            out.push_back(A); out.push_back(B);
        } else out.push_back(g);
    }
    m.F.swap(out);
    return loop;
}

// Delete
inline void deleteFaces(EditMesh& m, const std::set<int>& faces) {
    std::vector<Face> k;
    for (int f = 0; f < (int)m.F.size(); f++) if (!faces.count(f)) k.push_back(m.F[f]);
    m.F.swap(k);
    compact(m);
}
inline void deletePoints(EditMesh& m, const std::set<int>& pts) {
    std::set<int> faces;
    for (int f = 0; f < (int)m.F.size(); f++) for (const Corner& c : m.F[f].c) if (pts.count(c.p)) { faces.insert(f); break; }
    deleteFaces(m, faces);
}
// Delete edges (dissolve): the two faces on each edge become one; points left in a straight run go too
inline void dissolveEdges(EditMesh& m, const std::set<uint64_t>& edges) {
    for (uint64_t e : edges) {
        int a = ekA(e), b = ekB(e);
        int fa = -1, fb = -1;
        for (int f = 0; f < (int)m.F.size(); f++) {
            const auto& c = m.F[f].c;
            for (size_t i = 0; i < c.size(); i++) {
                int p = c[i].p, q = c[(i + 1) % c.size()].p;
                if (p == a && q == b) fa = f;
                if (p == b && q == a) fb = f;
            }
        }
        if (fa < 0 || fb < 0 || fa == fb) continue;
        auto rot = [](const std::vector<Corner>& c, int start) { std::vector<Corner> r; for (size_t i = 0; i < c.size(); i++) r.push_back(c[(start + i) % c.size()]); return r; };
        std::vector<Corner> A = rot(m.F[fa].c, cornerOf(m.F[fa], b));   // b ... a
        std::vector<Corner> B = rot(m.F[fb].c, cornerOf(m.F[fb], a));   // a ... b
        std::vector<Corner> merged = A;                                   // b .. a, then B's inside
        for (size_t i = 1; i + 1 < B.size(); i++) merged.push_back(B[i]);
        m.F[fa].c = merged;
        m.F.erase(m.F.begin() + fb);
    }
    // points now in the middle of a straight edge run (valence 2): out of their faces
    std::map<int, std::set<int>> nb;
    for (const Face& f : m.F) for (size_t i = 0; i < f.c.size(); i++) { int p = f.c[i].p, q = f.c[(i + 1) % f.c.size()].p; nb[p].insert(q); nb[q].insert(p); }
    std::set<int> drop;
    for (uint64_t e : edges) for (int p : { ekA(e), ekB(e) }) if (nb[p].size() == 2) drop.insert(p);
    for (Face& f : m.F) { std::vector<Corner> c; for (const Corner& k : f.c) if (!drop.count(k.p)) c.push_back(k); f.c = c; }
    compact(m);
}

// Merge (to their centre), and merge by distance
inline void mergePoints(EditMesh& m, const std::set<int>& pts) {
    if (pts.size() < 2) return;
    Vec3 c(0, 0, 0);
    for (int p : pts) c += m.P[p];
    c = c * (1.0f / pts.size());
    int keep = *pts.begin();
    m.P[keep] = c;
    for (Face& f : m.F) for (Corner& k : f.c) if (pts.count(k.p)) k.p = keep;
    compact(m);
}
inline int mergeByDistance(EditMesh& m, const std::set<int>& pts, float dist) {
    std::vector<int> list(pts.begin(), pts.end());
    std::vector<int> to(m.P.size());
    for (size_t i = 0; i < to.size(); i++) to[i] = (int)i;
    int merged = 0;
    for (size_t i = 0; i < list.size(); i++) {
        if (to[list[i]] != list[i]) continue;
        for (size_t j = i + 1; j < list.size(); j++)
            if (to[list[j]] == list[j] && length(m.P[list[i]] - m.P[list[j]]) <= dist) { to[list[j]] = list[i]; merged++; }
    }
    for (Face& f : m.F) for (Corner& k : f.c) k.p = to[k.p];
    compact(m);
    return merged;
}

// Fill hole: each border loop touching the selection becomes a face
inline int fillHoles(EditMesh& m, const std::set<int>& pts) {
    std::set<uint64_t> border;
    auto ef = edgeFaces(m);
    for (auto& kv : ef) if (kv.second.size() == 1 && (pts.empty() || pts.count(ekA(kv.first)) || pts.count(ekB(kv.first)))) border.insert(kv.first);
    std::vector<bool> closed;
    auto ch = borderChains(m, border, &closed);
    int made = 0;
    for (size_t i = 0; i < ch.size(); i++) {
        if (!closed[i] || ch[i].size() < 3) continue;
        Face f;
        for (int k = (int)ch[i].size() - 1; k >= 0; k--) { Corner c; c.p = ch[i][k]; pointUV(m, c.p, c.uv); f.c.push_back(c); }
        m.F.push_back(f);
        made++;
    }
    return made;
}
inline void flipFaces(EditMesh& m, const std::set<int>& faces) { for (int f : faces) std::reverse(m.F[f].c.begin(), m.F[f].c.end()); }

// Relax / average: points move toward the middle of their neighbours (border points stay)
inline void relax(EditMesh& m, const std::set<int>& pts, int iterations = 3, float amount = 0.5f) {
    std::map<int, std::set<int>> nb;
    for (const Face& f : m.F) for (size_t i = 0; i < f.c.size(); i++) { int p = f.c[i].p, q = f.c[(i + 1) % f.c.size()].p; nb[p].insert(q); nb[q].insert(p); }
    auto ef = edgeFaces(m);
    std::set<int> border;
    for (auto& kv : ef) if (kv.second.size() == 1) { border.insert(ekA(kv.first)); border.insert(ekB(kv.first)); }
    for (int it = 0; it < iterations; it++) {
        std::vector<Vec3> np = m.P;
        for (int p : pts) {
            if (border.count(p) || nb[p].empty()) continue;
            Vec3 c(0, 0, 0);
            for (int q : nb[p]) c += m.P[q];
            c = c * (1.0f / nb[p].size());
            np[p] = m.P[p] + (c - m.P[p]) * amount;
        }
        m.P.swap(np);
    }
}

// Selection helpers
inline std::set<int> pointsOfFaces(const EditMesh& m, const std::set<int>& faces) { std::set<int> s; for (int f : faces) for (const Corner& c : m.F[f].c) s.insert(c.p); return s; }
inline std::set<int> pointsOfEdges(const std::set<uint64_t>& e) { std::set<int> s; for (uint64_t k : e) { s.insert(ekA(k)); s.insert(ekB(k)); } return s; }
// Grow (Maya >): add the faces / points touching the selection
inline std::set<int> growPoints(const EditMesh& m, const std::set<int>& pts) {
    std::set<int> r = pts;
    for (const Face& f : m.F) { bool touch = false; for (const Corner& c : f.c) if (pts.count(c.p)) { touch = true; break; } if (touch) for (const Corner& c : f.c) r.insert(c.p); }
    return r;
}
// Edge loop through edge (a, b): continue straight through points with 4 edges (Maya double-click)
inline std::set<uint64_t> edgeLoop(const EditMesh& m, int a, int b) {
    std::map<int, std::vector<int>> nb;
    for (const Face& f : m.F) for (size_t i = 0; i < f.c.size(); i++) { int p = f.c[i].p, q = f.c[(i + 1) % f.c.size()].p; nb[p].push_back(q); nb[q].push_back(p); }
    for (auto& kv : nb) { std::sort(kv.second.begin(), kv.second.end()); kv.second.erase(std::unique(kv.second.begin(), kv.second.end()), kv.second.end()); }
    // faces around each edge, to find the edge "across" at a 4-valence point
    auto ef = edgeFaces(m);
    std::set<uint64_t> out;
    out.insert(ekey(a, b));
    auto step = [&](int from, int at) {
        while (nb[at].size() == 4) {
            // the next edge shares no face with (from, at)
            std::set<int> fs(ef[ekey(from, at)].begin(), ef[ekey(from, at)].end());
            int nxt = -1;
            for (int q : nb[at]) {
                if (q == from) continue;
                bool shares = false;
                for (int f : ef[ekey(at, q)]) if (fs.count(f)) shares = true;
                if (!shares) { nxt = q; break; }
            }
            if (nxt < 0 || out.count(ekey(at, nxt))) break;
            out.insert(ekey(at, nxt));
            from = at; at = nxt;
        }
    };
    step(a, b);
    step(b, a);
    return out;
}

// UVs. Projections set each corner's UV from its point (in the mesh's own space).
// axis 0 X, 1 Y, 2 Z
inline void planarUV(EditMesh& m, const std::set<int>& faces, int axis) {
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (int f : faces) for (const Corner& c : m.F[f].c) { const Vec3& p = m.P[c.p]; lo = Vec3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)); hi = Vec3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)); }
    Vec3 sz = hi - lo;
    float s = std::max({ axis == 0 ? 0.0f : sz.x, axis == 1 ? 0.0f : sz.y, axis == 2 ? 0.0f : sz.z, 1e-6f });
    for (int f : faces) for (Corner& c : m.F[f].c) {
        const Vec3& p = m.P[c.p];
        float u = axis == 0 ? p.z - lo.z : p.x - lo.x, v = axis == 1 ? p.z - lo.z : p.y - lo.y;
        if (axis == 0) u = hi.z - p.z;
        c.uv[0] = u / s; c.uv[1] = 1.0f - v / s;
    }
}
inline void cylindricalUV(EditMesh& m, const std::set<int>& faces) {
    Vec3 c(0, 0, 0); int n = 0; float y0 = 1e30f, y1 = -1e30f;
    for (int f : faces) for (const Corner& k : m.F[f].c) { c += m.P[k.p]; n++; y0 = std::min(y0, m.P[k.p].y); y1 = std::max(y1, m.P[k.p].y); }
    if (!n) return;
    c = c * (1.0f / n);
    const float h = std::max(1e-6f, y1 - y0);
    for (int f : faces) {
        Face& fc = m.F[f];
        float us[64]; size_t cn = std::min<size_t>(fc.c.size(), 64);
        for (size_t i = 0; i < cn; i++) { const Vec3& p = m.P[fc.c[i].p]; us[i] = (std::atan2(p.x - c.x, p.z - c.z) / 6.2831853f) + 0.5f; }
        // a face across the seam: keep it in one piece
        float mx = *std::max_element(us, us + cn), mn = *std::min_element(us, us + cn);
        if (mx - mn > 0.5f) for (size_t i = 0; i < cn; i++) if (us[i] < 0.5f) us[i] += 1.0f;
        for (size_t i = 0; i < cn; i++) { fc.c[i].uv[0] = us[i]; fc.c[i].uv[1] = 1.0f - (m.P[fc.c[i].p].y - y0) / h; }
    }
}
inline void sphericalUV(EditMesh& m, const std::set<int>& faces) {
    Vec3 c(0, 0, 0); int n = 0;
    for (int f : faces) for (const Corner& k : m.F[f].c) { c += m.P[k.p]; n++; }
    if (!n) return;
    c = c * (1.0f / n);
    for (int f : faces) {
        Face& fc = m.F[f];
        float us[64]; size_t cn = std::min<size_t>(fc.c.size(), 64);
        for (size_t i = 0; i < cn; i++) {
            Vec3 d = normalize(m.P[fc.c[i].p] - c);
            us[i] = std::atan2(d.x, d.z) / 6.2831853f + 0.5f;
            fc.c[i].uv[1] = 0.5f - std::asin(std::clamp(d.y, -1.0f, 1.0f)) / 3.14159265f;
        }
        float mx = *std::max_element(us, us + cn), mn = *std::min_element(us, us + cn);
        if (mx - mn > 0.5f) for (size_t i = 0; i < cn; i++) if (us[i] < 0.5f) us[i] += 1.0f;
        for (size_t i = 0; i < cn; i++) fc.c[i].uv[0] = us[i];
    }
}
// UV shells: faces joined by edges whose two sides have the same UVs
inline std::vector<int> uvShells(const EditMesh& m, int& count) {
    std::vector<int> shell(m.F.size(), -1);
    std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> ec;   // edge -> (face, corner)
    for (int f = 0; f < (int)m.F.size(); f++) for (int i = 0; i < (int)m.F[f].c.size(); i++) ec[ekey(m.F[f].c[i].p, m.F[f].c[(i + 1) % m.F[f].c.size()].p)].push_back({ f, i });
    auto same = [](const Corner& a, const Corner& b) { return std::fabs(a.uv[0] - b.uv[0]) < 1e-5f && std::fabs(a.uv[1] - b.uv[1]) < 1e-5f; };
    count = 0;
    for (int s = 0; s < (int)m.F.size(); s++) {
        if (shell[s] >= 0) continue;
        std::vector<int> st = { s };
        shell[s] = count;
        while (!st.empty()) {
            int f = st.back(); st.pop_back();
            const auto& c = m.F[f].c;
            for (int i = 0; i < (int)c.size(); i++) {
                const Corner& a = c[i]; const Corner& b = c[(i + 1) % c.size()];
                for (auto& fc : ec[ekey(a.p, b.p)]) {
                    if (shell[fc.first] >= 0) continue;
                    const auto& o = m.F[fc.first].c;
                    const Corner& oa = o[fc.second]; const Corner& ob = o[(fc.second + 1) % o.size()];
                    bool join = (oa.p == b.p && same(oa, b) && same(ob, a)) || (oa.p == a.p && same(oa, a) && same(ob, b));
                    if (join) { shell[fc.first] = count; st.push_back(fc.first); }
                }
            }
        }
        count++;
    }
    return shell;
}
// Automatic (box): every face takes the projection of its main axis, joined by shells
inline void automaticUV(EditMesh& m, const std::set<int>& faces) {
    std::set<int> g[3];
    for (int f : faces) { Vec3 n = faceNormal(m, m.F[f]); Vec3 a(std::fabs(n.x), std::fabs(n.y), std::fabs(n.z)); g[a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2].insert(f); }
    // split each axis group by side, so the two sides don't overlap
    for (int ax = 0; ax < 3; ax++) {
        std::set<int> pos, neg;
        for (int f : g[ax]) { Vec3 n = faceNormal(m, m.F[f]); float v = ax == 0 ? n.x : ax == 1 ? n.y : n.z; (v >= 0 ? pos : neg).insert(f); }
        // planar projection by distance (no 0-1 fit yet), mirrored on the back so it reads the right way
        for (int side = 0; side < 2; side++)
            for (int f : side ? neg : pos) for (Corner& c : m.F[f].c) {
                const Vec3& p = m.P[c.p];
                float u = ax == 0 ? p.z : p.x, v = ax == 1 ? p.z : p.y;
                if ((ax == 0) == (side == 0)) u = -u;
                if (ax == 1 && side) v = -v;
                c.uv[0] = u; c.uv[1] = -v;
            }
    }
}
// Layout (Maya: Layout): shells packed side by side into the 0-1 square, same texel density
inline void layoutUV(EditMesh& m, const std::set<int>& faces, float gap = 0.01f) {
    int count = 0;
    std::vector<int> shell = uvShells(m, count);
    struct Box { int id; float x0, y0, x1, y1; };
    std::vector<Box> boxes;
    std::map<int, int> idx;
    for (int f : faces) {
        int s = shell[f];
        if (!idx.count(s)) { idx[s] = (int)boxes.size(); boxes.push_back({ s, 1e30f, 1e30f, -1e30f, -1e30f }); }
        Box& b = boxes[idx[s]];
        for (const Corner& c : m.F[f].c) { b.x0 = std::min(b.x0, c.uv[0]); b.y0 = std::min(b.y0, c.uv[1]); b.x1 = std::max(b.x1, c.uv[0]); b.y1 = std::max(b.y1, c.uv[1]); }
    }
    if (boxes.empty()) return;
    // shelf packing at unit scale, then scale it all to fit
    std::vector<int> order(boxes.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return boxes[a].y1 - boxes[a].y0 > boxes[b].y1 - boxes[b].y0; });
    float area = 0;
    for (const Box& b : boxes) area += (b.x1 - b.x0 + gap) * (b.y1 - b.y0 + gap);
    const float rowW = std::sqrt(std::max(area, 1e-12f)) * 1.1f;
    float x = 0, y = 0, rowH = 0, usedW = 0;
    std::vector<std::pair<float, float>> place(boxes.size());
    for (int i : order) {
        float w = boxes[i].x1 - boxes[i].x0, h = boxes[i].y1 - boxes[i].y0;
        if (x > 0 && x + w > rowW) { x = 0; y += rowH + gap; rowH = 0; }
        place[i] = { x, y };
        x += w + gap; rowH = std::max(rowH, h); usedW = std::max(usedW, x);
    }
    const float total = std::max(usedW, y + rowH);
    const float sc = total > 0 ? (1.0f - gap) / total : 1.0f;
    for (int f : faces) {
        const Box& b = boxes[idx[shell[f]]];
        auto pl = place[idx[shell[f]]];
        for (Corner& c : m.F[f].c) { c.uv[0] = (c.uv[0] - b.x0 + pl.first) * sc + gap * 0.5f; c.uv[1] = (c.uv[1] - b.y0 + pl.second) * sc + gap * 0.5f; }
    }
}
// Relax UVs: interior UV points of each shell move toward their neighbours' average (borders stay)
// A pinned UV point (Maya: Pin UVs): its point index and UV, rounded like relaxUV's keys
using UVPin = std::array<int, 3>;
inline UVPin uvPinKey(int p, const float* uv) { return UVPin{ p, (int)std::lround(uv[0] * 1e5f), (int)std::lround(uv[1] * 1e5f) }; }
inline void relaxUV(EditMesh& m, const std::set<int>& faces, int iterations = 10, const std::set<UVPin>* pins = nullptr, bool fixBorders = true) {
    // a UV point = (point, uv) shared by corners of joined faces
    struct Key2 { int p; int u, v; bool operator<(const Key2& o) const { return std::tie(p, u, v) < std::tie(o.p, o.u, o.v); } };
    auto key = [](const Corner& c) { return Key2{ c.p, (int)std::lround(c.uv[0] * 1e5f), (int)std::lround(c.uv[1] * 1e5f) }; };
    std::map<Key2, int> id;
    std::vector<std::pair<float, float>> uv;
    std::vector<std::vector<int>> cornerId(m.F.size());
    for (int f : faces) for (const Corner& c : m.F[f].c) { auto k = key(c); if (!id.count(k)) { id[k] = (int)uv.size(); uv.push_back({ c.uv[0], c.uv[1] }); } cornerId[f].push_back(id[k]); }
    std::vector<std::set<int>> nb(uv.size());
    std::map<std::pair<int, int>, int> edgeUse;
    for (int f : faces) { auto& ci = cornerId[f]; for (size_t i = 0; i < ci.size(); i++) { int a = ci[i], b = ci[(i + 1) % ci.size()]; nb[a].insert(b); nb[b].insert(a); edgeUse[{ std::min(a, b), std::max(a, b) }]++; } }
    std::vector<bool> border(uv.size(), false);
    for (auto& kv : edgeUse) if (kv.second == 1) { border[kv.first.first] = border[kv.first.second] = true; }
    if (!fixBorders) std::fill(border.begin(), border.end(), false);
    // pinned UVs stay where they are (as a border does)
    if (pins && !pins->empty()) for (auto& kv : id) if (pins->count(UVPin{ kv.first.p, kv.first.u, kv.first.v })) border[kv.second] = true;
    for (int it = 0; it < iterations; it++) {
        auto n2 = uv;
        for (size_t i = 0; i < uv.size(); i++) {
            if (border[i] || nb[i].empty()) continue;
            float x = 0, y = 0;
            for (int q : nb[i]) { x += uv[q].first; y += uv[q].second; }
            n2[i] = { x / nb[i].size(), y / nb[i].size() };
        }
        uv.swap(n2);
    }
    for (int f : faces) for (size_t i = 0; i < m.F[f].c.size(); i++) { m.F[f].c[i].uv[0] = uv[cornerId[f][i]].first; m.F[f].c[i].uv[1] = uv[cornerId[f][i]].second; }
}

// More UV tools (Maya's UV Toolkit)
inline float uvArea(const Face& f) {   // signed-free area of the face in UV space
    float a = 0;
    for (size_t i = 1; i + 1 < f.c.size(); i++) {
        const float* p = f.c[0].uv; const float* q = f.c[i].uv; const float* r = f.c[i + 1].uv;
        a += std::fabs((q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1])) * 0.5f;
    }
    return a;
}
inline float worldArea(const EditMesh& m, const Face& f) {
    float a = 0;
    for (size_t i = 1; i + 1 < f.c.size(); i++) a += length(cross(m.P[f.c[i].p] - m.P[f.c[0].p], m.P[f.c[i + 1].p] - m.P[f.c[0].p])) * 0.5f;
    return a;
}
// texel density, in pixels per metre, for a texture `texSize` wide
inline float texelDensity(const EditMesh& m, const std::set<int>& faces, int texSize) {
    double ua = 0, wa = 0;
    for (int f : faces) { ua += uvArea(m.F[f]); wa += worldArea(m, m.F[f]); }
    return wa > 1e-12 ? (float)(std::sqrt(ua / wa) * texSize) : 0.0f;
}
// scale each shell (about its own centre) so it has that density
inline void setTexelDensity(EditMesh& m, const std::set<int>& faces, float density, int texSize) {
    int n = 0; std::vector<int> shell = uvShells(m, n);
    std::map<int, std::set<int>> by;
    for (int f : faces) by[shell[f]].insert(f);
    for (auto& kv : by) {
        float cur = texelDensity(m, kv.second, texSize);
        if (cur <= 0) continue;
        float s = density / cur, cx = 0, cy = 0; int k = 0;
        for (int f : kv.second) for (const Corner& c : m.F[f].c) { cx += c.uv[0]; cy += c.uv[1]; k++; }
        cx /= std::max(1, k); cy /= std::max(1, k);
        for (int f : kv.second) for (Corner& c : m.F[f].c) { c.uv[0] = cx + (c.uv[0] - cx) * s; c.uv[1] = cy + (c.uv[1] - cy) * s; }
    }
}
// rotate each shell to the angle that gives it the smallest box (Maya's "Orient shells")
inline void orientShells(EditMesh& m, const std::set<int>& faces) {
    int n = 0; std::vector<int> shell = uvShells(m, n);
    std::map<int, std::set<int>> by;
    for (int f : faces) by[shell[f]].insert(f);
    for (auto& kv : by) {
        float cx = 0, cy = 0; int k = 0;
        for (int f : kv.second) for (const Corner& c : m.F[f].c) { cx += c.uv[0]; cy += c.uv[1]; k++; }
        cx /= std::max(1, k); cy /= std::max(1, k);
        float best = 1e30f, bestA = 0;
        for (int d = 0; d < 90; d += 3) {
            float a = d * 3.14159265f / 180, ca = std::cos(a), sa = std::sin(a);
            float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
            for (int f : kv.second) for (const Corner& c : m.F[f].c) { float x = (c.uv[0] - cx) * ca - (c.uv[1] - cy) * sa, y = (c.uv[0] - cx) * sa + (c.uv[1] - cy) * ca; x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
            float area = (x1 - x0) * (y1 - y0);
            if (area < best - 1e-9f) { best = area; bestA = a; }
        }
        float ca = std::cos(bestA), sa = std::sin(bestA);
        for (int f : kv.second) for (Corner& c : m.F[f].c) { float x = c.uv[0] - cx, y = c.uv[1] - cy; c.uv[0] = cx + x * ca - y * sa; c.uv[1] = cy + x * sa + y * ca; }
    }
}
// Layout with Maya-like settings: padding between shells, keep their relative size, a target UDIM tile
// arrange: 0 pack (both ways), 1 in a row along U, 2 in a column along V (Maya's layout direction)
inline void layoutUVEx(EditMesh& m, const std::set<int>& faces, float shellPad, float tilePad, bool rotate, int tileU, int tileV, bool keepSize, int arrange = 0) {
    if (rotate) orientShells(m, faces);
    if (!keepSize) {   // equalise texel density first so shells pack by their real size
        float d = texelDensity(m, faces, 1024);
        if (d > 0) setTexelDensity(m, faces, d, 1024);
    }
    if (arrange == 0) layoutUV(m, faces, std::max(0.0f, shellPad));
    else {
        // one line of shells, side by side along U (or stacked along V), then scaled as one to fit the tile
        int n = 0; std::vector<int> shell = uvShells(m, n);
        std::map<int, std::vector<int>> by;
        for (int f : faces) by[shell[f]].push_back(f);
        float at = 0, cross = 0;
        for (auto& kv : by) {
            float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
            for (int f : kv.second) for (const Corner& c : m.F[f].c) { x0 = std::min(x0, c.uv[0]); x1 = std::max(x1, c.uv[0]); y0 = std::min(y0, c.uv[1]); y1 = std::max(y1, c.uv[1]); }
            const float w = x1 - x0, h = y1 - y0;
            for (int f : kv.second) for (Corner& c : m.F[f].c) {
                if (arrange == 1) { c.uv[0] += at - x0; c.uv[1] -= y0; }
                else { c.uv[0] -= x0; c.uv[1] += at - y0; }
            }
            at += (arrange == 1 ? w : h) + shellPad;
            cross = std::max(cross, arrange == 1 ? h : w);
        }
        const float len = std::max(1e-6f, at - shellPad);
        const float s = 1.0f / std::max(len, cross);
        for (int f : faces) for (Corner& c : m.F[f].c) { c.uv[0] *= s; c.uv[1] *= s; }
    }
    // squeeze into the tile with its padding, then move to the tile
    const float s = 1.0f - 2 * tilePad;
    for (int f : faces) for (Corner& c : m.F[f].c) { c.uv[0] = tilePad + c.uv[0] * s + tileU; c.uv[1] = tilePad + c.uv[1] * s - tileV; }
}
// Cut UVs along edges: the faces on each side become separate shells (they keep their place)
inline int cutUVEdges(EditMesh& m, const std::set<uint64_t>& edges) {
    if (edges.empty()) return 0;
    int n0 = 0; std::vector<int> shell0 = uvShells(m, n0);
    // flood within each shell, not crossing the cut edges
    std::unordered_map<uint64_t, std::vector<int>> ef = edgeFaces(m);
    std::vector<int> part(m.F.size(), -1);
    int parts = 0;
    for (int s = 0; s < (int)m.F.size(); s++) {
        if (part[s] >= 0) continue;
        std::vector<int> st = { s }; part[s] = parts;
        while (!st.empty()) {
            int f = st.back(); st.pop_back();
            const auto& c = m.F[f].c;
            for (size_t i = 0; i < c.size(); i++) {
                uint64_t k = ekey(c[i].p, c[(i + 1) % c.size()].p);
                if (edges.count(k)) continue;
                for (int g : ef[k]) if (part[g] < 0 && shell0[g] == shell0[f]) { part[g] = parts; st.push_back(g); }
            }
        }
        parts++;
    }
    // every part after the first of its shell moves a hair so its UVs no longer match (invisible, but cut)
    std::map<int, int> firstPart; std::map<int, int> rank;
    int cuts = 0;
    for (int f = 0; f < (int)m.F.size(); f++) {
        int sh = shell0[f];
        if (!firstPart.count(sh)) firstPart[sh] = part[f];
        if (part[f] == firstPart[sh]) continue;
        if (!rank.count(part[f])) { rank[part[f]] = (int)rank.size() + 1; cuts++; }
        const float d = 3e-5f * rank[part[f]];
        for (Corner& c : m.F[f].c) { c.uv[0] += d; c.uv[1] += d; }
    }
    return cuts;
}
// Move and sew: along each selected edge, the second shell is moved / rotated / scaled onto the first, then stitched
inline int sewUVEdges(EditMesh& m, const std::set<uint64_t>& edges) {
    int sewn = 0;
    for (int pass = 0; pass < 8; pass++) {
        int n = 0; std::vector<int> shell = uvShells(m, n);
        std::unordered_map<uint64_t, std::vector<int>> ef = edgeFaces(m);
        bool did = false;
        for (uint64_t k : edges) {
            auto it = ef.find(k);
            if (it == ef.end() || it->second.size() != 2) continue;
            int fa = it->second[0], fb = it->second[1];
            if (shell[fa] == shell[fb]) continue;
            // the smaller shell moves
            int na = 0, nb = 0;
            for (int f = 0; f < (int)m.F.size(); f++) { if (shell[f] == shell[fa]) na++; if (shell[f] == shell[fb]) nb++; }
            if (nb > na) std::swap(fa, fb);
            const int pa = ekA(k), pb = ekB(k);
            int ia = cornerOf(m.F[fa], pa), ib = cornerOf(m.F[fa], pb), ja = cornerOf(m.F[fb], pa), jb = cornerOf(m.F[fb], pb);
            if (ia < 0 || ib < 0 || ja < 0 || jb < 0) continue;
            const float* A0 = m.F[fa].c[ia].uv; const float* A1 = m.F[fa].c[ib].uv;
            float B0[2] = { m.F[fb].c[ja].uv[0], m.F[fb].c[ja].uv[1] }, B1[2] = { m.F[fb].c[jb].uv[0], m.F[fb].c[jb].uv[1] };
            // similarity B -> A (as complex numbers: z' = A0 + (z - B0) * (A1-A0)/(B1-B0))
            float bx = B1[0] - B0[0], by = B1[1] - B0[1], ax = A1[0] - A0[0], ay = A1[1] - A0[1];
            float den = bx * bx + by * by;
            if (den < 1e-14f) continue;
            float rr = (ax * bx + ay * by) / den, ri = (ay * bx - ax * by) / den;
            const float a0x = A0[0], a0y = A0[1];
            const int sb = shell[fb];
            for (int f = 0; f < (int)m.F.size(); f++) if (shell[f] == sb) for (Corner& c : m.F[f].c) {
                float x = c.uv[0] - B0[0], y = c.uv[1] - B0[1];
                c.uv[0] = a0x + x * rr - y * ri; c.uv[1] = a0y + x * ri + y * rr;
            }
            // snap every corner of the moved shell on a selected edge to the other side's UV
            for (uint64_t e2 : edges) {
                auto i2 = ef.find(e2);
                if (i2 == ef.end() || i2->second.size() != 2) continue;
                int g0 = i2->second[0], g1 = i2->second[1];
                if (shell[g1] == sb) std::swap(g0, g1);
                if (shell[g0] != sb || shell[g1] == sb) continue;
                for (int p : { ekA(e2), ekB(e2) }) {
                    int ci = cornerOf(m.F[g1], p); if (ci < 0) continue;
                    float u = m.F[g1].c[ci].uv[0], v = m.F[g1].c[ci].uv[1];
                    for (int f = 0; f < (int)m.F.size(); f++) if (shell[f] == sb) { int cj = cornerOf(m.F[f], p); if (cj >= 0 && std::fabs(m.F[f].c[cj].uv[0] - u) < 1e-3f && std::fabs(m.F[f].c[cj].uv[1] - v) < 1e-3f) { m.F[f].c[cj].uv[0] = u; m.F[f].c[cj].uv[1] = v; } }
                }
            }
            sewn++; did = true;
            break;   // shells changed: recompute
        }
        if (!did) break;
    }
    return sewn;
}
// Straighten / align selected UV corners onto a line (Maya's Align: 0 min U, 1 max U, 2 min V, 3 max V, 4 avg U, 5 avg V)
inline void alignUV(EditMesh& m, const std::set<std::pair<int, int>>& sel, int mode) {
    if (sel.empty()) return;
    float mn[2] = { 1e30f, 1e30f }, mx[2] = { -1e30f, -1e30f }, av[2] = { 0, 0 };
    for (auto& s : sel) for (int a = 0; a < 2; a++) { float v = m.F[s.first].c[s.second].uv[a]; mn[a] = std::min(mn[a], v); mx[a] = std::max(mx[a], v); av[a] += v / sel.size(); }
    const int axis = (mode == 0 || mode == 1 || mode == 4) ? 0 : 1;
    const float t = mode == 0 ? mn[0] : mode == 1 ? mx[0] : mode == 2 ? mn[1] : mode == 3 ? mx[1] : av[axis];
    for (auto& s : sel) m.F[s.first].c[s.second].uv[axis] = t;
}

// Render mesh <-> edit mesh
inline EditMesh fromMesh(const Mesh& src) {
    EditMesh m;
    const size_t nv = src.vertices.size();
    // weld: the mesh's control points (FBX), else equal positions
    std::vector<int> vp(nv, -1);
    if (src.controlPoint.size() == nv) {
        std::unordered_map<uint32_t, int> cp;
        for (size_t v = 0; v < nv; v++) {
            auto it = cp.find(src.controlPoint[v]);
            if (it == cp.end()) { int p = (int)m.P.size(); cp[src.controlPoint[v]] = p; m.P.push_back(Vec3(src.vertices[v].pos[0], src.vertices[v].pos[1], src.vertices[v].pos[2])); m.tmpl.push_back(src.vertices[v]); vp[v] = p; }
            else vp[v] = it->second;
        }
    } else {
        std::map<std::tuple<int, int, int>, int> pos;
        for (size_t v = 0; v < nv; v++) {
            auto k = std::make_tuple((int)std::lround(src.vertices[v].pos[0] * 1e5f), (int)std::lround(src.vertices[v].pos[1] * 1e5f), (int)std::lround(src.vertices[v].pos[2] * 1e5f));
            auto it = pos.find(k);
            if (it == pos.end()) { int p = (int)m.P.size(); pos[k] = p; m.P.push_back(Vec3(src.vertices[v].pos[0], src.vertices[v].pos[1], src.vertices[v].pos[2])); m.tmpl.push_back(src.vertices[v]); vp[v] = p; }
            else vp[v] = it->second;
        }
    }
    // hard edges: only if the file splits normals somewhere (same point and UV, different normal);
    // otherwise everything stays smooth like it was
    {
        bool hard = false;
        std::unordered_map<uint64_t, size_t> seen;
        for (size_t v = 0; v < nv && !hard; v++) {
            uint64_t k = ((uint64_t)(uint32_t)vp[v] << 32) ^ ((uint64_t)(uint32_t)std::lround(src.vertices[v].uv[0] * 4096) * 2654435761u) ^ (uint64_t)(uint32_t)std::lround(src.vertices[v].uv[1] * 4096);
            auto it = seen.find(k);
            if (it == seen.end()) { seen[k] = v; continue; }
            const Vertex& a = src.vertices[it->second]; const Vertex& b = src.vertices[v];
            if (a.nrm[0] * b.nrm[0] + a.nrm[1] * b.nrm[1] + a.nrm[2] * b.nrm[2] < 0.98f) hard = true;
        }
        m.hardAngle = hard ? 60.0f : 180.0f;
    }
    const size_t sets = src.colorSetNames.size();
    if (sets && src.colors.size() == nv * sets * 4) {
        m.colorSets = (int)sets;
        m.pcolor.assign(m.P.size() * sets * 4, 1.0f);
        for (size_t v = 0; v < nv; v++) for (size_t k = 0; k < sets * 4; k++) m.pcolor[vp[v] * sets * 4 + k] = src.colors[v * sets * 4 + k];
    }
    auto matOfTri = [&](uint32_t tri) { for (const MeshPart& pt : src.parts) if (tri * 3 >= pt.indexStart && tri * 3 < pt.indexStart + pt.indexCount) return pt.material; return src.parts.empty() ? 0 : src.parts[0].material; };
    auto corner = [&](uint32_t v) { Corner c; c.p = vp[v]; c.uv[0] = src.vertices[v].uv[0]; c.uv[1] = src.vertices[v].uv[1]; return c; };
    if (!src.faceSizes.empty() && src.faceVerts.size() >= src.faceSizes.size() * 3 && src.faceFirstTri.size() == src.faceSizes.size()) {
        size_t at = 0;
        for (size_t f = 0; f < src.faceSizes.size(); f++) {
            Face fc;
            fc.mat = matOfTri(src.faceFirstTri[f]);
            for (uint32_t k = 0; k < src.faceSizes[f] && at < src.faceVerts.size(); k++, at++) if (src.faceVerts[at] < nv) fc.c.push_back(corner(src.faceVerts[at]));
            if (fc.c.size() >= 3) m.F.push_back(fc);
        }
    } else
        for (size_t t = 0; t + 2 < src.indices.size(); t += 3) {
            Face fc; fc.mat = matOfTri((uint32_t)(t / 3));
            for (int k = 0; k < 3; k++) fc.c.push_back(corner(src.indices[t + k]));
            m.F.push_back(fc);
        }
    return m;
}
// Builds the render mesh: vertices split where UVs or hard edges differ, triangles (fan) grouped
// by material, polygon outlines for the wireframe, normals and tangents.
inline void toMesh(const EditMesh& m, Mesh& dst) {
    std::vector<Vec3> fn(m.F.size());
    for (size_t f = 0; f < m.F.size(); f++) fn[f] = faceNormal(m, m.F[f]);
    std::vector<std::vector<int>> pf(m.P.size());
    for (size_t f = 0; f < m.F.size(); f++) for (const Corner& c : m.F[f].c) pf[c.p].push_back((int)f);
    const float cosHard = std::cos(m.hardAngle * 3.14159265f / 180.0f);
    struct VK { int p; int u, v; int nx, ny, nz; bool operator==(const VK& o) const { return p == o.p && u == o.u && v == o.v && nx == o.nx && ny == o.ny && nz == o.nz; } };
    struct VH { size_t operator()(const VK& k) const { return ((size_t)k.p * 73856093u) ^ ((size_t)k.u * 19349663u) ^ ((size_t)k.v * 83492791u) ^ ((size_t)(k.nx + k.ny * 7 + k.nz * 13)); } };
    std::unordered_map<VK, uint32_t, VH> vmap;
    std::vector<Vertex> V;
    std::vector<uint32_t> cp;
    std::vector<std::vector<uint32_t>> faceV(m.F.size());
    for (size_t f = 0; f < m.F.size(); f++) {
        for (const Corner& c : m.F[f].c) {
            Vec3 n(0, 0, 0);
            for (int g : pf[c.p]) if (dot(fn[g], fn[f]) >= cosHard) n += fn[g];
            n = normalize(n);
            VK k{ c.p, (int)std::lround(c.uv[0] * 1e5f), (int)std::lround(c.uv[1] * 1e5f), (int)std::lround(n.x * 1e3f), (int)std::lround(n.y * 1e3f), (int)std::lround(n.z * 1e3f) };
            auto it = vmap.find(k);
            uint32_t vi;
            if (it == vmap.end()) {
                Vertex v = c.p < (int)m.tmpl.size() ? m.tmpl[c.p] : Vertex{};
                v.pos[0] = m.P[c.p].x; v.pos[1] = m.P[c.p].y; v.pos[2] = m.P[c.p].z;
                v.nrm[0] = n.x; v.nrm[1] = n.y; v.nrm[2] = n.z;
                v.uv[0] = c.uv[0]; v.uv[1] = c.uv[1];
                vi = (uint32_t)V.size(); V.push_back(v); cp.push_back((uint32_t)c.p); vmap[k] = vi;
            } else vi = it->second;
            faceV[f].push_back(vi);
        }
    }
    // triangles by material
    std::map<int, std::vector<int>> byMat;
    for (size_t f = 0; f < m.F.size(); f++) byMat[m.F[f].mat].push_back((int)f);
    std::vector<uint32_t> I, FS, FV, FT;
    std::vector<MeshPart> parts;
    std::set<uint64_t> wire;
    for (auto& g : byMat) {
        MeshPart part; part.indexStart = (uint32_t)I.size(); part.material = g.first;
        for (int f : g.second) {
            const auto& fv = faceV[f];
            FS.push_back((uint32_t)fv.size()); FT.push_back((uint32_t)(I.size() / 3));
            for (uint32_t v : fv) FV.push_back(v);
            for (size_t k = 1; k + 1 < fv.size(); k++) { I.push_back(fv[0]); I.push_back(fv[k]); I.push_back(fv[k + 1]); }
            for (size_t k = 0; k < fv.size(); k++) { uint32_t a = fv[k], b = fv[(k + 1) % fv.size()]; wire.insert(a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a)); }
        }
        part.indexCount = (uint32_t)I.size() - part.indexStart;
        if (part.indexCount) parts.push_back(part);
    }
    meshComputeTangents(V, I);
    const size_t sets = (size_t)m.colorSets;
    std::vector<float> colors;
    if (sets && m.pcolor.size() == m.P.size() * sets * 4) {
        colors.resize(V.size() * sets * 4);
        for (size_t v = 0; v < V.size(); v++) for (size_t k = 0; k < sets * 4; k++) colors[v * sets * 4 + k] = m.pcolor[cp[v] * sets * 4 + k];
    }
    dst.vertices.swap(V); dst.indices.swap(I); dst.parts.swap(parts);
    dst.faceSizes.swap(FS); dst.faceVerts.swap(FV); dst.faceFirstTri.swap(FT);
    dst.controlPoint.swap(cp);
    dst.colors.swap(colors);
    if (dst.colors.empty()) dst.colorSetNames.clear();
    dst.baseWireIndices.clear();
    dst.wireIndices.clear();
    for (uint64_t e : wire) { dst.wireIndices.push_back((uint32_t)(e >> 32)); dst.wireIndices.push_back((uint32_t)(e & 0xffffffffu)); }
    dst.baseWireIndices = dst.wireIndices;
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (const Vertex& v : dst.vertices) { lo = Vec3(std::min(lo.x, v.pos[0]), std::min(lo.y, v.pos[1]), std::min(lo.z, v.pos[2])); hi = Vec3(std::max(hi.x, v.pos[0]), std::max(hi.y, v.pos[1]), std::max(hi.z, v.pos[2])); }
    if (dst.vertices.empty()) lo = hi = Vec3(0, 0, 0);
    dst.localMin = lo; dst.localMax = hi;
    dst.subdivApplied = 0;
    dst.baseVertices.clear(); dst.baseIndices.clear(); dst.baseParts.clear(); dst.baseColors.clear(); dst.baseControlPoint.clear();
}

}
