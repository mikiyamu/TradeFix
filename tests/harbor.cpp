// Drive the production solver against a line of XP2 distance callbacks.
#include "../TradeFix/harbor.hpp"
#include <cassert>
#include <iostream>
#include <string>

int main() {
    std::string route;
    while (std::cin >> route) {
        const int n = (int)route.size();
        auto classify = [&](int i) {
            switch (route.at(i)) {
                case 'A': return trade::Tile::origin_port;
                case 'H': return trade::Tile::destination_port;
                case 'D': case 'L': return trade::Tile::inland;
                default: return trade::Tile::other;
            }
        };
        auto expand = [&](int i, int left, std::vector<trade::Edge>& out) {
            assert(i >= 0 && i < n-1 && left%256 == 0);
            std::cout << "step " << i << " " << left/256 << std::endl;
            int result;
            if (!(std::cin >> result)) std::abort();
            if (result >= 0) out.push_back({i+1, 150, result*256});
        };
        std::vector<trade::Label> labels;
        int best = trade::solve(n,0,n-1,768,expand,labels);
        if (best == -1)
            best = trade::solve_harbors(n,0,n-1,768,expand,classify,labels);
        assert(best != -2);
        std::cout << "result";
        int node = n-1;
        for (int id=best; id>=0; id=labels[id].parent) {
            assert(labels[id].node == node-- && labels[id].cost == labels[id].node*150);
            std::cout << " " << labels[id].range/256;
        }
        assert(best<0 || node==-1);
        std::cout << std::endl;
    }
}
