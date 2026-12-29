#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <tuple>
#include <vector>

namespace trade {
struct Edge { int node, cost, range; };
struct Label { int node, cost, range, parent; };
constexpr int SOLVER_MAX_LABELS = 400000;

// Return a label index, -1 for unreachable or -2 for the label limit.
// The caller supplies valid node indices and nonnegative Dijkstra costs.
template<class Expand>
int solve(int N, int origin_idx, int target_idx, int init_range,
          Expand expand, std::vector<Label>& labels) {
    labels.clear();
    std::vector<std::vector<std::pair<int,int>>> front(N);   // per node: (cost,range)
    labels.reserve(4096);
    labels.push_back({origin_idx, 0, init_range, -1});
    front[origin_idx].push_back({0, init_range});

    typedef std::tuple<int,int,int> PQE;  // (cost, -range, label_id)
    std::priority_queue<PQE, std::vector<PQE>, std::greater<PQE>> pq;
    pq.push(std::make_tuple(0, -init_range, 0));

    auto dominated = [&](int node, int cost, int rng) {
        for (auto& cr : front[node]) if (cr.first <= cost && cr.second >= rng) return true;
        return false;
    };
    auto add_front = [&](int node, int cost, int rng) {
        auto& f = front[node];
        size_t w = 0;
        for (size_t i = 0; i < f.size(); i++)
            if (!(cost <= f[i].first && rng >= f[i].second)) f[w++] = f[i];
        f.resize(w);
        f.push_back({cost, rng});
    };

    int best = -1;
    std::vector<Edge> edges;
    while (!pq.empty()) {
        int cost, negr, lid;
        std::tie(cost, negr, lid) = pq.top(); pq.pop();
        Label L = labels[lid];
        if (L.cost != cost || L.range != -negr) continue;     // stale
        if (L.node == target_idx) {
            if (best < 0 || L.cost < labels[best].cost) best = lid;
            continue;
        }
        edges.clear();
        expand(L.node, L.range, edges);
        // Label IDs break heap ties. Assign them independently of engine order.
        std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
            if (a.node != b.node) return a.node < b.node;
            if (a.cost != b.cost) return a.cost < b.cost;
            return a.range > b.range;
        });
        for (const Edge& edge : edges) {
            if (edge.range < 0 || edge.cost < 0 ||
                edge.cost > (std::numeric_limits<int>::max)() - L.cost) continue;
            int cidx = edge.node, crange = edge.range;
            int ncost = L.cost + edge.cost;
            if (dominated(cidx, ncost, crange)) continue;
            add_front(cidx, ncost, crange);
            if ((int)labels.size() >= SOLVER_MAX_LABELS) { best = -2; break; }
            labels.push_back({cidx, ncost, crange, lid});
            pq.push(std::make_tuple(ncost, -crange, (int)labels.size() - 1));
        }
        if (best == -2) break;
    }

    return best;
}

// Diagnostic checksum over the entire target-to-origin chain, including range.
// Fixed byte order so the trace does not depend on pointer size or structure padding.
inline std::uint64_t route_id(const std::vector<Label>& labels, int best, int width) {
    std::uint64_t id = 14695981039346656037ULL;
    auto add = [&](std::uint32_t value) {
        for (int i = 0; i < 4; ++i, value >>= 8)
            id = (id ^ (value & 255u)) * 1099511628211ULL;
    };
    add(width);
    for (int i = best; i >= 0; i = labels[i].parent) {
        add(labels[i].node);
        add(labels[i].cost);
        add(labels[i].range);
    }
    return id;
}
} // namespace trade
