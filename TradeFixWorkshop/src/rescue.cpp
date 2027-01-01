// The actual fix. The engine keeps one way to reach each tile, the cheapest, even
// if it arrives with too little movement left to finish the trade route. When its
// search fails, search again keeping every useful (cost, movement left) pair per
// tile, then hand the result back in the engine's own path format.
//
// The engine runs several trade searches at once on worker threads, each with its
// own search object. Foldback routes also retain one buffer per search.
#include "rescue.hpp"
#include "../../TradeFix/harbor.hpp"
#include "../../TradeFix/solver.hpp"
#include "game.hpp"
#include "log.hpp"
#include <windows.h>
#include <atomic>
#include <climits>
#include <cstring>
#include <map>

using game::Node;

namespace {
constexpr int kTile = 256;          // movement used by one tile
constexpr int kProbe = 1 << 24;     // more movement than any route can have
constexpr int kLoggedRoutes = 200;  // per loaded core, keeps the log small

unsigned char* core;
std::atomic<long> searches, failures, rescued, declined, logged;
std::atomic<long long> ticks, slowest;

// Both TestPath callers own their search until CopyPath returns. Different
// searches may run concurrently. Insertion never invalidates another entry.
std::map<void*, std::vector<Node>> chains;
SRWLOCK chain_lock = SRWLOCK_INIT;
Node* visit_nodes(void* search, std::size_t count) {
    AcquireSRWLockExclusive(&chain_lock);
    struct Unlock { ~Unlock() { ReleaseSRWLockExclusive(&chain_lock); } } unlock;
    auto& nodes = chains[search];
    nodes.resize(count);
    return nodes.data();
}

template<class T> T& field(void* object, int offset) {
    return *reinterpret_cast<T*>(static_cast<char*>(object) + offset);
}
template<class F> F function(std::uint32_t at) { return reinterpret_cast<F>(core + at); }

// Asks the game's own callbacks about single steps. They get scratch nodes, so the
// engine's node table stays untouched while we search.
class Rules {
public:
    const int width, height;

    explicit Rules(void* search)
        : width(field<int>(search, game::kWidth)), height(field<int>(search, game::kHeight)),
          search_(search), wrap_x_(field<char>(search, game::kWrapX)),
          wrap_y_(field<char>(search, game::kWrapY)) {
        std::memcpy(saved_, &field<char>(search, game::kMemoFrom), sizeof saved_);
    }
    ~Rules() { std::memcpy(&field<char>(search_, game::kMemoFrom), saved_, sizeof saved_); }
    Rules(const Rules&) = delete;

    // The tile at these coordinates, which may lie across the map edge, or -1.
    int tile(int x, int y) const {
        if (wrap_x_) x = (x % width + width) % width;
        if (wrap_y_) y = (y % height + height) % height;
        return x < 0 || y < 0 || x >= width || y >= height ? -1 : y * width + x;
    }

    // Calls visit for every neighbor and every exit of a mountain tunnel.
    template<class Visit> void around(int from, Visit visit) {
        static constexpr int dx[] = {0, 1, 1, 0, -1, -1}, dy[] = {1, 0, -1, -1, 0, 1};
        const int x = from % width, y = from / width;
        for (int i = 0; i < 6; ++i) {
            const int row = wrap_y_ ? (y + dy[i] + height) % height : y + dy[i];
            const int to = tile(x - (y >> 1) + dx[i] + (row >> 1), row);
            if (to >= 0) visit(to);
        }
        using Count = int (*)(void*, const Node*, void*);
        using Exit = void (*)(void*, const Node*, int, int*, int*, void*);
        const auto count = field<Count>(search_, game::kCount);
        const auto exit = field<Exit>(search_, game::kExit);
        if (!count || !exit) return;
        Node node{};
        node.x = x;
        node.y = y;
        const int n = count(field<void*>(search_, game::kCountSelf), &node, search_);
        for (int i = 0; i < n; ++i) {
            int to_x = -1, to_y = -1;
            exit(field<void*>(search_, game::kExitSelf), &node, i, &to_x, &to_y, search_);
            if (to_x >= 0 && to_y >= 0 && to_x < width && to_y < height) visit(to_y * width + to_x);
        }
    }

    // Movement left after this step, or -1 if it is not allowed.
    int enter(int from, int to, int left) {
        using Valid = int (*)(void*, const Node*, Node*, int, void*, void*);
        from_ = to_ = Node{};
        from_.x = from % width;
        from_.y = from / width;
        from_.range = left;
        to_.x = to % width;
        to_.y = to / width;
        // The engine remembers its last step by address. Ours are always the same two.
        field<void*>(search_, game::kMemoFrom) = nullptr;
        field<void*>(search_, game::kMemoTo) = nullptr;
        const bool allowed = field<Valid>(search_, game::kValid)(
            field<void*>(search_, game::kValidSelf), &from_, &to_, 0, field<void*>(search_, game::kUser), search_);
        return allowed ? field<int>(search_, game::kRangeLeft) : -1;
    }
    // About the last allowed step: did it start at a harbor, city or trading post that
    // refills the movement left, and what does it cost.
    bool refilled() const { return field<char>(search_, game::kRefilled); }
    int cost() {
        using Cost = const int* (*)(void*, int*, const Node*, const Node*, int, void*, void*);
        int result = 0;
        return *field<Cost>(search_, game::kCost)(field<void*>(search_, game::kCostSelf), &result, &from_, &to_,
                                                  0, field<void*>(search_, game::kUser), search_);
    }

private:
    void* search_;
    bool wrap_x_, wrap_y_;
    char saved_[game::kScratchSize];
    Node from_, to_;
};

// Can any goal be reached at all, whatever it costs? Most failed searches are hopeless
// and end here, which spares them the full search below. More movement left is never
// worse, so the highest value per tile is all we need.
bool reachable(Rules& rules, const std::vector<int>& starts, const std::vector<int>& goals,
               int initial, bool refills_everywhere) {
    std::vector<int> most(rules.width * rules.height, -1);
    std::vector<std::vector<int>> waiting;  // tiles by movement left, highest last
    auto level = [](int left) { return (std::size_t)std::min(left / kTile, 999); };  // mods may allow millions
    auto arrive = [&](int tile, int left) {
        if (left <= most[tile]) return;
        most[tile] = left;
        if (level(left) >= waiting.size()) waiting.resize(level(left) + 1);
        waiting[level(left)].push_back(tile);
    };
    for (int start : starts) arrive(start, start == starts[0] ? initial : 0);
    while (!waiting.empty()) {
        if (waiting.back().empty()) {
            waiting.pop_back();
            continue;
        }
        const int from = waiting.back().back(), left = most[from];
        waiting.back().pop_back();
        if (level(left) + 1 != waiting.size()) continue;  // came back with more since
        bool may_refill = true;  // until one step shows that this tile does not
        rules.around(from, [&](int to) {
            if (!may_refill && most[to] >= left - kTile) return;
            const int after = rules.enter(from, to, left);
            if (after < 0) return;
            may_refill = rules.refilled() || !refills_everywhere;
            arrive(to, after);
        });
        for (int goal : goals)
            if (most[goal] >= 0) return true;
    }
    return false;
}

// All allowed steps, each asked about once per search. That is enough: in the checked
// build (0x3921C0) the movement left after a step is either refilled to a fixed amount,
// or the old amount, possibly capped to one tile, minus one tile. Access and price do
// not depend on it.
class Steps {
public:
    explicit Steps(Rules& rules)
        : rules_(rules), first_(rules.width * rules.height, -1), last_(rules.width * rules.height) {}

    void append(int from, int left, std::vector<trade::Edge>& edges) {
        if (first_[from] < 0) explore(from);
        for (int i = first_[from]; i < last_[from]; ++i) {
            const Step& step = steps_[i];
            const int range = step.refill >= 0 ? step.refill : std::min(left, step.cap) - kTile;
            if (range >= 0) edges.push_back({step.to, step.cost, range});
        }
    }
    bool understood() const { return understood_; }

private:
    struct Step { int to, cost, cap, refill; };

    void explore(int from) {
        first_[from] = (int)steps_.size();
        rules_.around(from, [&](int to) {
            const int left = rules_.enter(from, to, kProbe);
            if (left < 0) return;
            Step step{to, rules_.cost(), INT_MAX, -1};
            if (rules_.refilled()) step.refill = left;
            else if (left == 0) step.cap = kTile;
            else if (left != kProbe - kTile) understood_ = false;
            steps_.push_back(step);
        });
        last_[from] = (int)steps_.size();
    }

    Rules& rules_;
    bool understood_ = true;
    std::vector<int> first_, last_;
    std::vector<Step> steps_;
};

// Which role a tile plays for the harbor rule, seen the way the engine's own range
// callback does: plot -> district that lets traders embark -> city that owns it.
trade::Tile harbor_role(int x, int y, int from_x, int from_y, int to_x, int to_y) {
    using trade::Tile;
    using Get = char* (*)(void*);
    struct Reference { std::int16_t player, kind; std::int32_t id; };
    void* const map = function<void* (*)()>(game::kGetMap)();
    if (!map) return Tile::other;
    const int at[] = {x, y};
    void* const plot = field<char* (**)(void*, const int*)>(map, 0)[0x50 / 8](map, at);
    if (!plot) return Tile::other;
    char* const data = field<Get*>(plot, 0)[0x30 / 8](plot);
    if (!data) return Tile::other;
    const bool water = function<bool (*)(void*)>(game::kPlotIsWater)(plot);
    const Tile plain = water ? Tile::other : Tile::inland;
    const Reference reference{field<std::int8_t>(data, 0x1C), 3, field<std::int32_t>(data, 0x10)};
    if (reference.id == -1) return plain;
    if (reference.player < 0) return Tile::other;
    void* const district = function<char* (*)(const Reference*)>(game::kFindDistrict)(&reference);
    if (!district) return Tile::other;
    char* const info = function<Get>(game::kDistrictInfo)(district);
    if (!info) return Tile::other;
    const bool embarks = field<std::uint8_t>(info, 0xE1) & 0x80;
    if (!embarks) return plain;
    if (!water) return Tile::other;  // city centers and the like
    char* const city = function<Get>(game::kDistrictCity)(district);
    if (!city) return Tile::other;
    const int city_x = field<int>(city, 0xC0), city_y = field<int>(city, 0xC4);
    if (city_x == from_x && city_y == from_y) return Tile::origin_port;
    if (city_x == to_x && city_y == to_y) return Tile::destination_port;
    return Tile::other;
}

// The search has just failed. Returns true after storing a path of our own in it.
bool rescue(void* search) {
    const int width = field<int>(search, game::kWidth), height = field<int>(search, game::kHeight);
    const int from_x = field<int>(search, game::kOriginX), from_y = field<int>(search, game::kOriginY);
    const int to_x = field<int>(search, game::kTargetX), to_y = field<int>(search, game::kTargetY);
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < width && y < height; };
    if (width <= 0 || height <= 0 || (long long)width * height > 300000) return false;
    if (!inside(from_x, from_y) || !inside(to_x, to_y)) return false;
    if (from_x == to_x && from_y == to_y) return false;
    if (field<char>(search, game::kAborted)) return false;
    Node** const columns = field<Node**>(search, game::kColumns);
    if (!columns) return false;
    for (int x = 0; x < width; ++x)
        if (!columns[x]) return false;

    const int tiles = width * height;
    const int origin = from_y * width + from_x, target = to_y * width + to_x;
    const int initial = columns[from_x][from_y].range;
    if (initial <= 0) return false;

    // Portugal's international routes may only use three land tiles at a stretch. Let
    // them cross between a city and its own harbor in the third ring, in both directions.
    const int land = field<int>(search, game::kLandRange), water = field<int>(search, game::kWaterRange);
    const int arrival = field<int>(search, game::kArrivalRange);
    const bool harbor_rule = !field<char>(search, game::kAnyLand) && field<int>(search, game::kInitialRange) == 3 &&
                             land == 3 && water >= 45 && arrival == 3 && initial == 3 * kTile;
    Rules rules(search);
    std::vector<int> starts{origin}, goals{target};
    std::vector<trade::Tile> roles;
    if (harbor_rule) {
        roles.assign(tiles, trade::Tile::other);
        for (int city : {origin, target})
            for (int dy = -3; dy <= 3; ++dy)
                for (int dx = -3; dx <= 3; ++dx) {
                    const int tile = rules.tile(city % width + dx, city / width + dy);
                    if (tile < 0 || tile == origin || tile == target) continue;
                    roles[tile] = harbor_role(tile % width, tile / width, from_x, from_y, to_x, to_y);
                    if (roles[tile] == trade::Tile::origin_port) starts.push_back(tile);
                    if (roles[tile] == trade::Tile::destination_port) goals.push_back(tile);
                }
    }
    if (!reachable(rules, starts, goals, initial, std::min({land, water, arrival}) > 0)) return false;

    Steps steps(rules);
    auto expand = [&](int tile, int left, std::vector<trade::Edge>& edges) { steps.append(tile, left, edges); };
    std::vector<trade::Label> labels;
    int best = trade::solve(tiles, origin, target, initial, expand, labels);
    const bool harbor = best == -1 && harbor_rule;
    auto classify = [&](int tile) { return roles[tile]; };
    if (harbor)
        best = trade::solve_harbors(tiles, origin, target, initial, expand, classify, labels);
    if (best < 0 || !steps.understood()) return false;

    // The normal writeback has only one node per plot.
    std::vector<int> route;
    std::vector<bool> seen(tiles);
    bool repeated = false;
    for (int i = best; i >= 0; i = labels[i].parent) {
        const int tile = labels[i].node;
        const Node& node = columns[tile % width][tile / width];
        if (node.x != tile % width || node.y != tile / width) return false;
        repeated |= seen[tile];
        seen[tile] = true;
        route.push_back(i);
    }
    Node* visits = nullptr;
    if (repeated) visits = visit_nodes(search, route.size());
    Node* last = nullptr;
    for (std::size_t i = route.size(); i-- > 0;) {  // from the origin to the target
        const trade::Label& label = labels[route[i]];
        Node& node = visits ? visits[i] : columns[label.node % width][label.node / width];
        if (visits) {
            node.x = label.node % width;
            node.y = label.node / width;
        }
        node.parent = last;
        node.range = label.range;
        node.extra = 0;
        last = &node;
    }
    // The engine copies this chain right after we return. Its open and closed lists
    // are left as they were, so its own cleanup before the next search still works.
    field<Node*>(search, game::kResult) = last;

    if (logged++ < kLoggedRoutes)
        log_line("found (%d,%d)->(%d,%d) tiles=%d cost=%d%s%s route=%016llx", from_x, from_y, to_x, to_y,
                 (int)route.size(), labels[best].cost, harbor ? " harbor" : "", repeated ? " foldback" : "",
                 (unsigned long long)trade::route_id(labels, best, width));
    return true;
}

long long now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
}  // namespace

void rescue_attach(unsigned char* module) {
    chains.clear();
    core = module;
    searches = failures = rescued = declined = logged = 0;
    ticks = slowest = 0;
}

int rescue_generate_path(void* search, int from_x, int from_y, int to_x, int to_y,
                         int flags, char keep_lists) {
    using GeneratePath = int (*)(void*, int, int, int, int, int, char);
    ++searches;
    const int result = function<GeneratePath>(game::kGeneratePath)(
        search, from_x, from_y, to_x, to_y, flags, keep_lists);
    if (result & 0xFF) return result;  // success is reported in the low byte only
    ++failures;
    const long long start = now();
    bool found = false;
    try {
        found = rescue(search);
    } catch (...) {  // out of memory: keep the engine's answer
    }
    const long long spent = now() - start;
    ticks += spent;
    for (long long old = slowest; spent > old && !slowest.compare_exchange_weak(old, spent);) {}
    ++(found ? rescued : declined);
    return found ? 1 : result;
}

void rescue_log_statistics() {
    LARGE_INTEGER rate;
    QueryPerformanceFrequency(&rate);
    log_line("statistics: searches=%ld failed=%ld found=%ld unreachable=%ld time=%.1fms slowest=%.2fms",
             searches.load(), failures.load(), rescued.load(), declined.load(),
             ticks.load() * 1000.0 / rate.QuadPart, slowest.load() * 1000.0 / rate.QuadPart);
}
