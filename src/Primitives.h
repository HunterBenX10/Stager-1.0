#pragma once
// Built-in shapes and placeholder props (Add > Shape / Add > Prop).
// Each one is generated as Wavefront OBJ text (quads where possible, UVs, normals) plus a small
// .mtl, then loaded like any other prop file - so smooth preview, wireframe, materials, saving
// and .stage files all work the same. Scenes store them as "builtin:<id>".
// Sizes are in metres, for a ~1.7 m character. Props are placeholders until real assets arrive.
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace prim {

struct V3 { float x = 0, y = 0, z = 0; };
static inline V3 v3(float x, float y, float z) { return V3{ x, y, z }; }
static inline V3 operator+(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 operator-(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 operator*(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 norm(V3 a) { float l = std::sqrt(dot(a, a)); return l > 1e-12f ? a * (1.0f / l) : v3(0, 1, 0); }
static const float PI = 3.14159265f;

// Placement of a part: p' = pos + R * (scale * p), normals with the inverse scale.
struct Xf {
    V3 pos, scale = v3(1, 1, 1);
    float rx = 0, ry = 0, rz = 0;   // degrees, applied Z then Y then X... kept simple: X, then Y, then Z
    V3 rot(V3 p) const {
        float a = rx * PI / 180, b = ry * PI / 180, c = rz * PI / 180;
        p = v3(p.x, p.y * std::cos(a) - p.z * std::sin(a), p.y * std::sin(a) + p.z * std::cos(a));
        p = v3(p.x * std::cos(b) + p.z * std::sin(b), p.y, -p.x * std::sin(b) + p.z * std::cos(b));
        p = v3(p.x * std::cos(c) - p.y * std::sin(c), p.x * std::sin(c) + p.y * std::cos(c), p.z);
        return p;
    }
    V3 point(V3 p) const { return pos + rot(v3(p.x * scale.x, p.y * scale.y, p.z * scale.z)); }
    V3 normal(V3 n) const { return norm(rot(v3(n.x / scale.x, n.y / scale.y, n.z / scale.z))); }
};
static inline Xf at(float x, float y, float z) { Xf t; t.pos = v3(x, y, z); return t; }

struct Obj {
    std::ostringstream o;
    int nv = 0, nt = 0, nn = 0;
    Xf xf;
    void object(const std::string& name) { o << "o " << name << "\n"; }
    void mat(const std::string& name) { o << "usemtl " << name << "\n"; }
    int v(V3 p) { p = xf.point(p); o << "v " << p.x << " " << p.y << " " << p.z << "\n"; return ++nv; }
    int t(float u, float w) { o << "vt " << u << " " << w << "\n"; return ++nt; }
    int n(V3 d) { d = xf.normal(d); o << "vn " << d.x << " " << d.y << " " << d.z << "\n"; return ++nn; }
    void face(const std::vector<int>& vs, const std::vector<int>& ts, const std::vector<int>& ns) {
        o << "f";
        for (size_t i = 0; i < vs.size(); i++) o << " " << vs[i] << "/" << ts[i] << "/" << ns[i];
        o << "\n";
    }

    // Box centred on the origin (hard edges)
    void box(float w, float h, float d) {
        const V3 N[6] = { v3(1, 0, 0), v3(-1, 0, 0), v3(0, 1, 0), v3(0, -1, 0), v3(0, 0, 1), v3(0, 0, -1) };
        for (const V3& f : N) {
            V3 up = std::fabs(f.y) > 0.5f ? v3(0, 0, -1) : v3(0, 1, 0);
            V3 rt = cross(up, f);
            int nn_ = n(f);
            std::vector<int> vs, ts, ns;
            const float c[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
            for (auto& k : c) {
                V3 p = f + rt * k[0] + up * k[1];
                vs.push_back(v(v3(p.x * w * 0.5f, p.y * h * 0.5f, p.z * d * 0.5f)));
                ts.push_back(t((k[0] + 1) * 0.5f, (k[1] + 1) * 0.5f));
                ns.push_back(nn_);
            }
            face(vs, ts, ns);
        }
    }
    // Along +Y from y0 to y1, radius r0 at the bottom and r1 at the top (cone when r1 = 0).
    void cylinder(float r0, float r1, float y0, float y1, int seg, bool capBottom = true, bool capTop = true, int rows = 1) {
        const float h = y1 - y0, slope = (r0 - r1) / (h != 0 ? h : 1);
        std::vector<std::vector<int>> V(rows + 1), T(rows + 1);
        std::vector<int> Nn;
        for (int i = 0; i <= seg; i++) {
            float a = 2 * PI * i / seg;
            Nn.push_back(n(norm(v3(std::sin(a), slope, std::cos(a)))));
        }
        for (int r = 0; r <= rows; r++) {
            float f = (float)r / rows, rad = r0 + (r1 - r0) * f, y = y0 + h * f;
            for (int i = 0; i <= seg; i++) {
                float a = 2 * PI * i / seg;
                V[r].push_back(rad > 1e-6f || r < rows ? v(v3(std::sin(a) * rad, y, std::cos(a) * rad)) : 0);
                T[r].push_back(t((float)i / seg, f));
            }
        }
        int apex = 0;
        if (r1 <= 1e-6f) apex = v(v3(0, y1, 0));
        for (int r = 0; r < rows; r++)
            for (int i = 0; i < seg; i++) {
                if (r == rows - 1 && apex) face({ V[r][i], V[r][i + 1], apex }, { T[r][i], T[r][i + 1], T[r + 1][i] }, { Nn[i], Nn[i + 1], Nn[i] });
                else face({ V[r][i], V[r][i + 1], V[r + 1][i + 1], V[r + 1][i] }, { T[r][i], T[r][i + 1], T[r + 1][i + 1], T[r + 1][i] },
                          { Nn[i], Nn[i + 1], Nn[i + 1], Nn[i] });
            }
        if (capBottom && r0 > 1e-6f) {
            int nd = n(v3(0, -1, 0));
            std::vector<int> vs, ts, ns;
            for (int i = seg - 1; i >= 0; i--) {
                float a = 2 * PI * i / seg;
                vs.push_back(V[0][i]); ts.push_back(t(0.5f + std::sin(a) * 0.5f, 0.5f + std::cos(a) * 0.5f)); ns.push_back(nd);
            }
            face(vs, ts, ns);
        }
        if (capTop && r1 > 1e-6f) {
            int nu = n(v3(0, 1, 0));
            std::vector<int> vs, ts, ns;
            for (int i = 0; i < seg; i++) {
                float a = 2 * PI * i / seg;
                vs.push_back(V[rows][i]); ts.push_back(t(0.5f + std::sin(a) * 0.5f, 0.5f + std::cos(a) * 0.5f)); ns.push_back(nu);
            }
            face(vs, ts, ns);
        }
    }
    void sphere(float r, int seg, int rings) {
        std::vector<std::vector<int>> V(rings + 1), T(rings + 1), N(rings + 1);
        for (int j = 0; j <= rings; j++) {
            float th = PI * j / rings;   // 0 top
            for (int i = 0; i <= seg; i++) {
                float a = 2 * PI * i / seg;
                V3 d = v3(std::sin(th) * std::sin(a), std::cos(th), std::sin(th) * std::cos(a));
                V[j].push_back(v(d * r)); T[j].push_back(t((float)i / seg, 1.0f - (float)j / rings)); N[j].push_back(n(d));
            }
        }
        for (int j = 0; j < rings; j++)
            for (int i = 0; i < seg; i++) {
                if (j == 0) face({ V[0][i], V[1][i], V[1][i + 1] }, { T[0][i], T[1][i], T[1][i + 1] }, { N[0][i], N[1][i], N[1][i + 1] });
                else if (j == rings - 1) face({ V[j][i], V[j + 1][i], V[j][i + 1] }, { T[j][i], T[j + 1][i], T[j][i + 1] }, { N[j][i], N[j + 1][i], N[j][i + 1] });
                else face({ V[j][i], V[j + 1][i], V[j + 1][i + 1], V[j][i + 1] }, { T[j][i], T[j + 1][i], T[j + 1][i + 1], T[j][i + 1] },
                          { N[j][i], N[j + 1][i], N[j + 1][i + 1], N[j][i + 1] });
            }
    }
    // Ring in the XZ plane (around Y)
    void torus(float R, float r, int seg, int segMinor) {
        std::vector<std::vector<int>> V(seg + 1), T(seg + 1), N(seg + 1);
        for (int i = 0; i <= seg; i++) {
            float a = 2 * PI * i / seg;
            V3 c = v3(std::sin(a), 0, std::cos(a));
            for (int k = 0; k <= segMinor; k++) {
                float b = 2 * PI * k / segMinor;
                V3 d = c * std::cos(b) + v3(0, std::sin(b), 0);
                V[i].push_back(v(c * R + d * r)); T[i].push_back(t((float)i / seg, (float)k / segMinor)); N[i].push_back(n(d));
            }
        }
        for (int i = 0; i < seg; i++)
            for (int k = 0; k < segMinor; k++)
                face({ V[i][k], V[i + 1][k], V[i + 1][k + 1], V[i][k + 1] }, { T[i][k], T[i + 1][k], T[i + 1][k + 1], T[i][k + 1] },
                     { N[i][k], N[i + 1][k], N[i + 1][k + 1], N[i][k + 1] });
    }
    void plane(float w, float d, int div) {
        int nu = n(v3(0, 1, 0));
        std::vector<std::vector<int>> V(div + 1), T(div + 1);
        for (int j = 0; j <= div; j++)
            for (int i = 0; i <= div; i++) {
                V[j].push_back(v(v3(-w * 0.5f + w * i / div, 0, d * 0.5f - d * j / div)));
                T[j].push_back(t((float)i / div, (float)j / div));
            }
        for (int j = 0; j < div; j++)
            for (int i = 0; i < div; i++)
                face({ V[j][i], V[j][i + 1], V[j + 1][i + 1], V[j + 1][i] }, { T[j][i], T[j][i + 1], T[j + 1][i + 1], T[j + 1][i] }, { nu, nu, nu, nu });
    }
    // Tube through points (in the XY plane here, for the bow), radius per point, closed rings
    void tube(const std::vector<V3>& pts, const std::vector<float>& rad, int seg) {
        std::vector<std::vector<int>> V(pts.size()), T(pts.size()), N(pts.size());
        for (size_t i = 0; i < pts.size(); i++) {
            V3 dir = norm(pts[std::min(i + 1, pts.size() - 1)] - pts[i > 0 ? i - 1 : 0]);
            V3 side = norm(cross(dir, v3(0, 0, 1)));
            V3 up = cross(side, dir);
            for (int k = 0; k <= seg; k++) {
                float b = 2 * PI * k / seg;
                V3 d = side * std::cos(b) + up * std::sin(b);
                V[i].push_back(v(pts[i] + d * rad[i])); T[i].push_back(t((float)k / seg, (float)i / (pts.size() - 1))); N[i].push_back(n(d));
            }
        }
        for (size_t i = 0; i + 1 < pts.size(); i++)
            for (int k = 0; k < seg; k++)
                face({ V[i][k], V[i + 1][k], V[i + 1][k + 1], V[i][k + 1] }, { T[i][k], T[i + 1][k], T[i + 1][k + 1], T[i][k + 1] },
                     { N[i][k], N[i + 1][k], N[i + 1][k + 1], N[i][k + 1] });
    }
};

struct Entry { const char* id; const char* label; const char* tip; };
static const Entry kShapes[] = {
    { "cube", "Cube", "50 cm cube" },
    { "sphere", "Sphere", "50 cm ball (quads, poles are triangles)" },
    { "cylinder", "Cylinder", "50 cm tall, 25 cm radius" },
    { "cone", "Cone", "50 cm tall" },
    { "torus", "Torus", "Ring, 50 cm across" },
    { "plane", "Plane", "2 x 2 m floor piece, 4 x 4 quads" },
    { "mirrorball", "Mirror ball", "Chrome reference ball (20 cm): shows where the light comes from" },
    { "greyball", "Grey ball", "Matte grey reference ball (20 cm): shows the light's softness and shadow" },
    { "backdrop", "Studio backdrop", "Seamless paper backdrop: a floor that curves up into a wall" },
};
static const Entry kProps[] = {
    { "sword", "Sword", "Placeholder longsword (~1 m), held at the grip" },
    { "knife", "Knife", "Placeholder knife (~30 cm)" },
    { "bo_staff", "Bo staff", "Placeholder staff (1.8 m)" },
    { "bow", "Bow", "Placeholder recurve bow (~1.4 m) with string" },
    { "gun", "Pistol", "Placeholder handgun" },
};

static const char* kMtl =
    "newmtl Default\nKd 0.7 0.7 0.7\nNs 60\nPr 0.5\nPm 0\n"
    "newmtl Steel\nKd 0.78 0.79 0.8\nNs 400\nPr 0.28\nPm 1\n"
    "newmtl Leather\nKd 0.16 0.09 0.06\nNs 40\nPr 0.7\nPm 0\n"
    "newmtl Wood\nKd 0.45 0.29 0.16\nNs 60\nPr 0.6\nPm 0\n"
    "newmtl Brass\nKd 0.85 0.65 0.3\nNs 300\nPr 0.35\nPm 1\n"
    "newmtl Polymer\nKd 0.06 0.06 0.07\nNs 100\nPr 0.5\nPm 0\n"
    "newmtl String\nKd 0.85 0.82 0.74\nNs 30\nPr 0.8\nPm 0\n"
    "newmtl Backdrop\nKd 0.42 0.42 0.42\nNs 10\nPr 0.9\nPm 0\n"
    "newmtl Chrome\nKd 0.95 0.95 0.95\nNs 1000\nPr 0.04\nPm 1\n"
    "newmtl Grey\nKd 0.46 0.46 0.46\nNs 20\nPr 0.75\nPm 0\n";

// Seamless paper backdrop (cyclorama), sized for a ~1.8 m character standing at the origin:
// a floor from the front edge back to a quarter-circle sweep that curves up into a wall behind (-Z).
static void backdrop(Obj& o) {
    const float W = 12.0f, front = 6.0f, back = 3.2f, R = 2.0f, H = 6.5f;
    struct P { float y, z, ny, nz; };
    std::vector<P> prof;
    for (int i = 0; i <= 6; i++) { float z = front - (front - (-back + R)) * i / 6.0f; prof.push_back({ 0, z, 1, 0 }); }
    for (int i = 1; i <= 16; i++) {
        float a = 0.5f * PI * i / 16;
        prof.push_back({ R - R * std::cos(a), -back + R - R * std::sin(a), std::cos(a), std::sin(a) });
    }
    for (int i = 1; i <= 5; i++) prof.push_back({ R + (H - R) * i / 5.0f, -back, 0, 1 });
    std::vector<float> len(prof.size(), 0);
    for (size_t i = 1; i < prof.size(); i++) len[i] = len[i - 1] + std::sqrt((prof[i].y - prof[i - 1].y) * (prof[i].y - prof[i - 1].y) + (prof[i].z - prof[i - 1].z) * (prof[i].z - prof[i - 1].z));
    const int nx = 12;
    std::vector<std::vector<int>> V(prof.size()), T(prof.size());
    std::vector<int> N(prof.size());
    for (size_t j = 0; j < prof.size(); j++) {
        N[j] = o.n(v3(0, prof[j].ny, prof[j].nz));
        for (int i = 0; i <= nx; i++) {
            V[j].push_back(o.v(v3(-W * 0.5f + W * i / nx, prof[j].y, prof[j].z)));
            T[j].push_back(o.t((float)i / nx, len[j] / len.back()));
        }
    }
    for (size_t j = 0; j + 1 < prof.size(); j++)
        for (int i = 0; i < nx; i++)
            o.face({ V[j][i], V[j][i + 1], V[j + 1][i + 1], V[j + 1][i] }, { T[j][i], T[j][i + 1], T[j + 1][i + 1], T[j + 1][i] }, { N[j], N[j], N[j + 1], N[j + 1] });
}

// The blade of a sword or knife: diamond section, tapering to a point. Grip at the origin, blade up +Y.
static void bladed(Obj& o, float gripLen, float guardW, float bladeLen, float bladeW, float bladeT, bool brass) {
    o.object("Grip"); o.mat("Leather");
    o.xf = Xf(); o.cylinder(bladeW * 0.38f, bladeW * 0.36f, -gripLen * 0.5f, gripLen * 0.5f, 10, true, true, 3);
    o.object("Pommel"); o.mat(brass ? "Brass" : "Steel");
    o.xf = at(0, -gripLen * 0.5f - bladeW * 0.3f, 0); o.sphere(bladeW * 0.55f, 12, 8);
    o.object("Guard"); o.mat(brass ? "Brass" : "Steel");
    o.xf = at(0, gripLen * 0.5f + bladeW * 0.15f, 0); o.box(guardW, bladeW * 0.3f, bladeW * 0.6f);
    o.object("Blade"); o.mat("Steel");
    const float base = gripLen * 0.5f + bladeW * 0.3f, tip = bladeLen * 0.12f;
    {   // diamond section (edge, flat, edge, flat), narrowing a little, then a point
        Obj& b = o;
        b.xf = at(0, base, 0);
        const float w = bladeW * 0.5f, th = bladeT * 0.5f, len = bladeLen - tip;
        const V3 ring[4] = { v3(w, 0, 0), v3(0, 0, th), v3(-w, 0, 0), v3(0, 0, -th) };
        const V3 nrm[4] = { norm(v3(th, 0, w)), norm(v3(-th, 0, w)), norm(v3(-th, 0, -w)), norm(v3(th, 0, -w)) };   // face normals between corners
        int bot[4], top[4], apex = b.v(v3(0, len + tip, 0));
        for (int i = 0; i < 4; i++) { bot[i] = b.v(ring[i]); top[i] = b.v(ring[i] * 0.85f + v3(0, len, 0)); }
        int tb = b.t(0, 0), tt = b.t(0, 1), tr = b.t(1, 1), tbr = b.t(1, 0), ta = b.t(0.5f, 1);
        for (int i = 0; i < 4; i++) {
            int j = (i + 1) % 4, nn = b.n(nrm[i]);
            b.face({ bot[i], top[i], top[j], bot[j] }, { tb, tt, tr, tbr }, { nn, nn, nn, nn });
            b.face({ top[i], apex, top[j] }, { tb, ta, tbr }, { nn, nn, nn });
        }
        int nd = b.n(v3(0, -1, 0));
        b.face({ bot[0], bot[1], bot[2], bot[3] }, { tb, tbr, tr, tt }, { nd, nd, nd, nd });
    }
    o.xf = Xf();
}

// OBJ + MTL text for a built-in id ("cube", "sword", ...). False if unknown.
static bool build(const std::string& id, std::string& obj, std::string& mtl) {
    Obj o;
    o.o << "mtllib builtin.mtl\n";
    if (id == "cube") { o.object("Cube"); o.mat("Default"); o.xf = at(0, 0.25f, 0); o.box(0.5f, 0.5f, 0.5f); }
    else if (id == "sphere") { o.object("Sphere"); o.mat("Default"); o.xf = at(0, 0.25f, 0); o.sphere(0.25f, 24, 12); }
    else if (id == "cylinder") { o.object("Cylinder"); o.mat("Default"); o.cylinder(0.25f, 0.25f, 0, 0.5f, 20); }
    else if (id == "cone") { o.object("Cone"); o.mat("Default"); o.cylinder(0.25f, 0.0f, 0, 0.5f, 20, true, false, 2); }
    else if (id == "torus") { o.object("Torus"); o.mat("Default"); o.xf = at(0, 0.07f, 0); o.torus(0.18f, 0.07f, 24, 12); }
    else if (id == "plane") { o.object("Plane"); o.mat("Default"); o.plane(2, 2, 4); }
    else if (id == "mirrorball") { o.object("Mirror ball"); o.mat("Chrome"); o.xf = at(0, 0.1f, 0); o.sphere(0.1f, 32, 16); }
    else if (id == "greyball") { o.object("Grey ball"); o.mat("Grey"); o.xf = at(0, 0.1f, 0); o.sphere(0.1f, 32, 16); }
    else if (id == "backdrop") { o.object("Studio backdrop"); o.mat("Backdrop"); backdrop(o); }
    else if (id == "sword") bladed(o, 0.2f, 0.22f, 0.8f, 0.05f, 0.009f, false);
    else if (id == "knife") bladed(o, 0.11f, 0.06f, 0.19f, 0.03f, 0.006f, false);
    else if (id == "bo_staff") {
        o.object("Staff"); o.mat("Wood"); o.cylinder(0.016f, 0.016f, -0.9f, 0.9f, 12, true, true, 6);
        o.object("Caps"); o.mat("Brass");
        o.cylinder(0.0185f, 0.0185f, -0.9f, -0.84f, 12); o.cylinder(0.0185f, 0.0185f, 0.84f, 0.9f, 12);
    } else if (id == "bow") {
        // Limbs bend away from the archer (-Z), grip at the origin, string on the +Z side
        std::vector<V3> pts; std::vector<float> rad;
        const int N = 24;
        for (int i = 0; i <= N; i++) {
            float s = -1 + 2.0f * i / N, y = s * 0.7f;
            float z = -0.13f * (1 - s * s) + 0.05f * std::pow(std::fabs(s), 6.0f);   // a little recurve at the tips
            pts.push_back(v3(0, y, z));
            rad.push_back(std::fabs(s) < 0.12f ? 0.02f : 0.016f - 0.008f * std::fabs(s));
        }
        // the tube builder works in its own frame; turn it so the curve bends in Z
        o.object("Limbs"); o.mat("Wood");
        {
            std::vector<V3> p2; for (V3 p : pts) p2.push_back(v3(p.z, p.y, 0));   // bend in X (tube frame), then turn
            o.xf = Xf(); o.xf.ry = -90; o.tube(p2, rad, 8); o.xf = Xf();
        }
        o.object("Grip"); o.mat("Leather"); o.xf = at(0, 0, -0.13f); o.cylinder(0.024f, 0.024f, -0.07f, 0.07f, 10); o.xf = Xf();
        o.object("String"); o.mat("String");
        {
            V3 a = pts.front(), b = pts.back();
            o.xf = at(0, 0, a.z); o.cylinder(0.0022f, 0.0022f, a.y, b.y, 6, false, false); o.xf = Xf();
        }
    } else if (id == "gun") {
        // Pistol pointing along +X, grip at the origin
        o.object("Slide"); o.mat("Polymer"); o.xf = at(0.07f, 0.075f, 0); o.box(0.2f, 0.035f, 0.03f);
        o.object("Frame"); o.mat("Polymer"); o.xf = at(0.06f, 0.047f, 0); o.box(0.17f, 0.022f, 0.028f);
        o.object("Grip"); o.mat("Polymer"); o.xf = at(0, -0.01f, 0); o.xf.rz = 12; o.box(0.045f, 0.12f, 0.03f);
        o.object("Barrel"); o.mat("Steel"); o.xf = at(0.17f, 0.078f, 0); o.xf.rz = -90; o.cylinder(0.008f, 0.008f, 0, 0.012f, 12);
        o.object("Trigger guard"); o.mat("Polymer"); o.xf = at(0.045f, 0.022f, 0); o.box(0.05f, 0.006f, 0.012f);
        o.object("Trigger"); o.mat("Steel"); o.xf = at(0.035f, 0.03f, 0); o.xf.rz = 15; o.box(0.006f, 0.022f, 0.006f);
    } else return false;
    obj = o.o.str();
    mtl = kMtl;
    return true;
}

static const char* labelOf(const std::string& id) {
    for (const Entry& e : kShapes) if (id == e.id) return e.label;
    for (const Entry& e : kProps) if (id == e.id) return e.label;
    return "Shape";
}

}   // namespace prim
