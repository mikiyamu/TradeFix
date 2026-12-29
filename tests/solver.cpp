#include "../TradeFix/solver.hpp"
#include <cassert>
#include <cstdio>
#include <random>

int main() {
    std::mt19937 rng(42);
    std::vector<trade::Label> labels;
    std::uint64_t reference = 0;
    for (int run = 0; run < 1000; ++run) {
        // Two equally cheap routes via 1 and 2. A third, more expensive
        // route via 3 refuels and is the only one that reaches 5.
        auto expand = [&](int node, int left, std::vector<trade::Edge>& out) {
            if (node == 0)
                out = {{2, 1, 2}, {1, 1, 2}, {3, 2, 5}, {1, 1, 1}, {2, 1, 2}};
            if (node >= 1 && node <= 3)
                out = {{4, 1, left - 1}, {0, 1, left - 1}};
            if (node == 4)
                out = {{5, 1, left - 2}, {6, 1, -1}};
            std::shuffle(out.begin(), out.end(), rng);
        };
        auto query = [&](int target) {
            int best = trade::solve(7, 0, target, 3, expand, labels);
            if (target == 6) {
                assert(best == -1);
                return;
            }
            assert(best >= 0);
            std::vector<int> path;
            for (int i = best; i != -1; i = labels[i].parent)
                path.push_back(labels[i].node);
            if (target == 4) {
                assert((path == std::vector<int>{4, 1, 0}));
                assert(labels[best].cost == 2 && labels[best].range == 1);
                auto id = trade::route_id(labels, best, 7);
                if (run == 0) reference = id;
                assert(id == reference);
                labels[labels[best].parent].node = 2;
                assert(trade::route_id(labels, best, 7) != id);
            } else {
                assert((path == std::vector<int>{5, 4, 3, 0}));
                assert(labels[best].cost == 4 && labels[best].range == 2);
            }
        };
        query(run % 2 ? 4 : 5);
        query(6);
        query(run % 2 ? 5 : 4);
    }
    std::printf("PASS: 3000 shuffled queries, route=%016llx\n",
                (unsigned long long)reference);
}
