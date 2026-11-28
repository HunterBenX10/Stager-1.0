// Bvh.h - bounding volume hierarchy for the path tracer (binned SAH build).
// Children are always stored after their parent, so a back-to-front pass can refit bounds.
#pragma once
#include "Math.h"
#include <algorithm>
#include <cstdint>
#include <numeric>
#include <vector>

struct RtNode { float bmin[3]; uint32_t left; float bmax[3]; uint32_t count; };   // leaf when count > 0

struct Box {
    Vec3 mn{ 1e30f, 1e30f, 1e30f }, mx{ -1e30f, -1e30f, -1e30f };
    void grow(const Vec3& p) { mn = vmin(mn, p); mx = vmax(mx, p); }
    void grow(const Box& b) { mn = vmin(mn, b.mn); mx = vmax(mx, b.mx); }
    float area() const { Vec3 d = mx - mn; if (d.x < 0) return 0; return 2 * (d.x * d.y + d.y * d.z + d.z * d.x); }
};

// tb / cent: bounds and centroid of every triangle. Fills m_rtOrder (leaf order) and nodes.
inline void buildBvh(const std::vector<Box>& tb, const std::vector<Vec3>& cent, std::vector<uint32_t>& m_rtOrder, std::vector<RtNode>& nodes) {
    const size_t NT = tb.size();
    nodes.clear();
    m_rtOrder.resize(NT);
    std::iota(m_rtOrder.begin(), m_rtOrder.end(), 0u);
    nodes.reserve(NT * 2 + 1);
    nodes.push_back(RtNode{});
    struct Task { uint32_t node, first, count; };
    std::vector<Task> stack;
    stack.push_back({ 0, 0, (uint32_t)NT });
    const int BINS = 12;
    while (!stack.empty()) {
        Task tk = stack.back();
        stack.pop_back();
        Box nb, cb;
        for (uint32_t k = 0; k < tk.count; k++) { uint32_t ti = m_rtOrder[tk.first + k]; nb.grow(tb[ti]); cb.grow(cent[ti]); }
        RtNode& nd = nodes[tk.node];
        nd.bmin[0] = nb.mn.x; nd.bmin[1] = nb.mn.y; nd.bmin[2] = nb.mn.z;
        nd.bmax[0] = nb.mx.x; nd.bmax[1] = nb.mx.y; nd.bmax[2] = nb.mx.z;
        if (tk.count <= 4) { nd.left = tk.first; nd.count = tk.count; continue; }
        int bestAxis = -1, bestSplit = 0;
        float bestCost = 1e30f;
        Vec3 ext = cb.mx - cb.mn;
        for (int axis = 0; axis < 3; axis++) {
            float lo = axis == 0 ? cb.mn.x : axis == 1 ? cb.mn.y : cb.mn.z;
            float len = axis == 0 ? ext.x : axis == 1 ? ext.y : ext.z;
            if (len < 1e-9f) continue;
            Box bins[BINS];
            int counts[BINS] = {};
            for (uint32_t k = 0; k < tk.count; k++) {
                uint32_t ti = m_rtOrder[tk.first + k];
                float c = axis == 0 ? cent[ti].x : axis == 1 ? cent[ti].y : cent[ti].z;
                int bi = std::min(BINS - 1, (int)((c - lo) / len * BINS));
                counts[bi]++; bins[bi].grow(tb[ti]);
            }
            float leftArea[BINS], rightArea[BINS];
            int leftCount[BINS], rightCount[BINS];
            Box acc; int cnt = 0;
            for (int i = 0; i < BINS; i++) { acc.grow(bins[i]); cnt += counts[i]; leftArea[i] = acc.area(); leftCount[i] = cnt; }
            acc = Box(); cnt = 0;
            for (int i = BINS - 1; i >= 0; i--) { acc.grow(bins[i]); cnt += counts[i]; rightArea[i] = acc.area(); rightCount[i] = cnt; }
            for (int i = 0; i < BINS - 1; i++) {
                if (leftCount[i] == 0 || rightCount[i + 1] == 0) continue;
                float cost = leftArea[i] * leftCount[i] + rightArea[i + 1] * rightCount[i + 1];
                if (cost < bestCost) { bestCost = cost; bestAxis = axis; bestSplit = i; }
            }
        }
        bool makeLeaf = false, median = false;
        if (bestAxis < 0) { if (tk.count <= 12) makeLeaf = true; else median = true; }   // all centroids equal
        else if (bestCost >= nb.area() * tk.count && tk.count <= 12) makeLeaf = true;   // splitting doesn't pay
        if (makeLeaf) { nd.left = tk.first; nd.count = tk.count; continue; }
        uint32_t mid = tk.first + tk.count / 2;
        if (!median) {
            float lo = bestAxis == 0 ? cb.mn.x : bestAxis == 1 ? cb.mn.y : cb.mn.z;
            float len = bestAxis == 0 ? ext.x : bestAxis == 1 ? ext.y : ext.z;
            auto it = std::partition(m_rtOrder.begin() + tk.first, m_rtOrder.begin() + tk.first + tk.count, [&](uint32_t ti) {
                float c = bestAxis == 0 ? cent[ti].x : bestAxis == 1 ? cent[ti].y : cent[ti].z;
                return std::min(BINS - 1, (int)((c - lo) / len * BINS)) <= bestSplit;
            });
            mid = (uint32_t)(it - m_rtOrder.begin());
            if (mid == tk.first || mid == tk.first + tk.count) mid = tk.first + tk.count / 2;
        }
        uint32_t left = (uint32_t)nodes.size();
        nodes.push_back(RtNode{});
        nodes.push_back(RtNode{});
        nodes[tk.node].left = left;
        nodes[tk.node].count = 0;
        stack.push_back({ left, tk.first, mid - tk.first });
        stack.push_back({ left + 1, mid, tk.first + tk.count - mid });
    }
}
