#pragma once
// Keyframed attributes: one curve per animated value (camera yaw, a light's intensity, a mesh's X...).
// Keys use Hermite segments like Maya's graph editor; the tangent type of a key shapes both of its sides.
#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstdint>

enum KeyTangent : uint8_t { TanAuto = 0, TanLinear = 1, TanStep = 2, TanFlat = 3, TanFree = 4 };

struct Key {
    double t = 0;             // seconds
    float v = 0;
    uint8_t tangent = TanAuto;
    uint8_t selected = 0;     // in the graph editor
    uint8_t pad[2] = {};
    float inSlope = 0, outSlope = 0;   // value per second (TanFree keeps what you set; the others are worked out)
    float inWeight = 0, outWeight = 0; // weighted curves: handle length in seconds (0 = a third of the segment)
};
// The 0.16 layout (no weights), for reading older scenes
struct KeyV1 { double t; float v; uint8_t tangent, selected, pad[2]; float inSlope, outSlope; };

// handle lengths (seconds) of a weighted curve: what the key says, or a third of the segment; kept inside it
inline double outW(const Key& k, double h) { double w = k.outWeight > 0 ? k.outWeight : h / 3; return std::min(w, h * 0.999); }
inline double inW(const Key& k, double h) { double w = k.inWeight > 0 ? k.inWeight : h / 3; return std::min(w, h * 0.999); }

struct Curve {
    std::vector<Key> keys;    // sorted by time
    bool weighted = false;    // Maya's weighted tangents: handle length shapes the ease too

    int find(double t, double eps = 1e-4) const {
        for (size_t i = 0; i < keys.size(); i++) if (std::fabs(keys[i].t - t) < eps) return (int)i;
        return -1;
    }
    void sort() { std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.t < b.t; }); }
    // Adds or replaces the key at t. New keys get `tangent`; an existing key keeps its own.
    int setKey(double t, float v, uint8_t tangent = TanAuto) {
        int i = find(t);
        if (i >= 0) { keys[i].v = v; }
        else { Key k; k.t = t; k.v = v; k.tangent = tangent; keys.push_back(k); sort(); i = find(t); }
        update();
        return i;
    }
    // Slopes from the tangent types (auto: smooth, but never overshooting its neighbours).
    void update() {
        const size_t n = keys.size();
        for (size_t i = 0; i < n; i++) {
            Key& k = keys[i];
            const bool hasP = i > 0, hasN = i + 1 < n;
            const double dtP = hasP ? keys[i].t - keys[i - 1].t : 0, dtN = hasN ? keys[i + 1].t - keys[i].t : 0;
            const float sP = hasP && dtP > 0 ? float((k.v - keys[i - 1].v) / dtP) : 0.0f;
            const float sN = hasN && dtN > 0 ? float((keys[i + 1].v - k.v) / dtN) : 0.0f;
            switch (k.tangent) {
            case TanLinear: k.inSlope = hasP ? sP : sN; k.outSlope = hasN ? sN : sP; break;
            case TanFlat: case TanStep: k.inSlope = k.outSlope = 0; break;
            case TanFree: break;
            default: {   // auto (clamped, like Maya's "auto")
                float s = 0;
                if (hasP && hasN) {
                    if ((sP > 0 && sN > 0) || (sP < 0 && sN < 0)) {
                        s = float((keys[i + 1].v - keys[i - 1].v) / (keys[i + 1].t - keys[i - 1].t));
                        // no overshoot: keep each side's Hermite inside its neighbours (Fritsch-Carlson)
                        const float lim = 3.0f * std::min(std::fabs(sP), std::fabs(sN));
                        if (std::fabs(s) > lim) s = s > 0 ? lim : -lim;
                    }   // a peak or a valley: flat
                }
                k.inSlope = k.outSlope = s;
            }
            }
        }
    }
    float eval(double t) const {
        if (keys.empty()) return 0.0f;
        if (t <= keys.front().t) return keys.front().v;
        if (t >= keys.back().t) return keys.back().v;
        size_t i = 1;
        while (i < keys.size() && keys[i].t < t) i++;
        const Key& a = keys[i - 1];
        const Key& b = keys[i];
        const double h = b.t - a.t;
        if (h <= 0) return b.v;
        if (a.tangent == TanStep) return a.v;
        const double s = (t - a.t) / h, s2 = s * s, s3 = s2 * s;
        if (a.tangent == TanLinear && b.tangent == TanLinear) return float(a.v + (b.v - a.v) * s);
        if (weighted) {   // cubic Bezier in (time, value): find u where its time is t, then its value
            const double w0 = outW(a, h), w1 = inW(b, h);
            const double x0 = a.t, x1 = a.t + w0, x2 = b.t - w1, x3 = b.t;
            const double y0 = a.v, y1 = a.v + a.outSlope * w0, y2 = b.v - b.inSlope * w1, y3 = b.v;
            auto bez = [](double p0, double p1, double p2, double p3, double u) { double m = 1 - u; return m * m * m * p0 + 3 * m * m * u * p1 + 3 * m * u * u * p2 + u * u * u * p3; };
            double lo = 0, hi = 1, u = s;
            for (int it = 0; it < 40; it++) {   // time is monotonic (handles stay inside the segment): bisection
                double x = bez(x0, x1, x2, x3, u);
                if (std::fabs(x - t) < 1e-7) break;
                if (x < t) lo = u; else hi = u;
                u = 0.5 * (lo + hi);
            }
            return float(bez(y0, y1, y2, y3, u));
        }
        const double h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
        return float(h00 * a.v + h10 * h * a.outSlope + h01 * b.v + h11 * h * b.inSlope);
    }
};

// Every animated value in a scene, by channel id ("cam.yaw", "mesh:3.tx", "studio:0.intensity"...)
using CurveSet = std::map<std::string, Curve>;
