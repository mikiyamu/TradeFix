#pragma once
#include "solver.hpp"

namespace trade {
enum class Tile { other, inland, origin_port, destination_port };

// Retry only after the ordinary search fails. Separate fronts for the two
// interior steps prevent tentative range from escaping to an unrelated edge.
template<class Expand, class Classify>
int solve_harbors(int n, int origin, int target, int initial, Expand expand,
                  Classify classify, std::vector<Label>& labels) {
    constexpr int step = 256;
    enum Phase { regular, out_first, out_second, in_first, in_second, phases };
    std::vector<Edge> raw;
    auto next = [&](int id, int left, std::vector<Edge>& edges) {
        const int node = id % n, phase = id / n;
        raw.clear();
        expand(node, left, raw);
        if (phase == regular) {
            edges = raw;
            const bool outbound = node == origin;
            if (!outbound && classify(node) != Tile::destination_port) return;
            for (auto e : raw) {
                // First step must already have received the engine's 3-step
                // allowance. Never turn a water balance into land range.
                if (e.range != 2*step || classify(e.node) != Tile::inland) continue;
                e.node += n * (outbound ? out_first : in_first);
                edges.push_back(e);
            }
            return;
        }
        for (auto e : raw) {
            if (phase == out_first || phase == in_first) {
                // Only the second inland step is truncated by the Portuguese
                // cap. Keep the original accessibility and movement cost.
                if (left != 2*step || e.range != 0 || classify(e.node) != Tile::inland) continue;
                e.range = step;
                e.node += n * (phase == out_first ? out_second : in_second);
            } else {
                if (left != step || e.range != 0) continue;
                if (phase == out_second ? classify(e.node) != Tile::origin_port
                                        : e.node != target) continue;
            }
            edges.push_back(e);
        }
    };
    int best = solve(phases*n, origin, target, initial, next, labels);
    // The engine and the route checksum must only see real plot indices.
    for (auto& label : labels) label.node %= n;
    return best;
}
} // namespace trade
