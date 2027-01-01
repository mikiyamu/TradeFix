// Runs the finished V5 DLLs against the player's own Gathering Storm core without the
// game. The core's real search and trade callbacks run natively on random maps. Only
// the lookups into a loaded game (map, plots, districts, tunnels) are replaced.
//
//   engine.exe shell  <shell dll> active|inactive
//   engine.exe plugin <plugin dll> <core dll>
//   engine.exe search <shell dll> <first seed> <maps> [speed]
//
// Started by tests/engine.py, which prepares the folder layout of the game.
#include "../TradeFixWorkshop/src/rescue.cpp"
#include <cstdio>
#include <random>
#include <thread>

#define CHECK(ok, ...) \
    do { if (!(ok)) { std::printf("FAILED line %d: %s\n  ", __LINE__, #ok); \
                      std::printf(__VA_ARGS__); std::puts(""); std::exit(1); } } while (0)

void log_line(const char*, ...) {}  // for the copy of rescue.cpp in this program

// What the game program offers to its core.
extern "C" {
__declspec(dllexport) void* EXP_GetEmptyBasicString() { static int text[32]; return text + 16; }
__declspec(dllexport) void* EXP_GetLogEventCallback() { return nullptr; }
__declspec(dllexport) void* EXP_GetTempHeap() { static char heap[4096]; return heap; }
__declspec(dllexport) std::uint64_t EXP_GetTelemetrySessionHash() { return 1; }
}

// ---------------------------------------------------------------- a small world
struct Plot; struct Data; struct Map;
struct Table { void **begin, **end; };
struct District { char a[0xF0]; int type; char b[0x20]; };
struct DistrictInfo { char a[0x1C]; unsigned hash; char b[0xC1]; unsigned char flags; char c[0x40]; };
struct City { char a[0xC0]; int x, y; char b[0xE88 - 0xC8]; bool post; };
struct Data { void** calls; char a[8]; int district; short domains; char b[6]; signed char owner; char c[0x23]; };
struct Plot {
    void** calls; char a[0x20]; short x, y, terrain; char b[0xC]; char flags; char c; short feature;
    char d[9]; signed char road; char e[8];
    Data data; int cost; bool two_domains;
};
static_assert(offsetof(DistrictInfo, flags) == 0xE1 && offsetof(Data, district) == 0x10 &&
              offsetof(Data, domains) == 0x14 && offsetof(Data, owner) == 0x1C);
static_assert(offsetof(Plot, x) == 0x28 && offsetof(Plot, terrain) == 0x2C && offsetof(Plot, flags) == 0x3A &&
              offsetof(Plot, feature) == 0x3C && offsetof(Plot, road) == 0x47);
struct Tunnel { char a[0x50]; int *begin, *end; char b[0x78]; };
static_assert(sizeof(Tunnel) == 0xD8);
struct Tunnels { char a[0x18]; int width; char b[4]; unsigned short *begin, *end; char c[0x10]; Tunnel* list; };
struct Map { void** calls; char a[0x20]; int width, height; char b[0x10]; bool wrap_x, wrap_y; char c[0x40]; };
static_assert(offsetof(Map, width) == 0x28 && offsetof(Map, wrap_x) == 0x40);

enum { kCenter, kHarbor, kCanal };
constexpr unsigned kCenterHash = 0x8A32007D;  // what the core compares against

struct World {
    Map map{};
    std::vector<Plot> plots;
    std::vector<District> districts;   // index = id
    std::vector<int> owner_city;       // city of each district
    std::vector<City> cities;
    std::vector<unsigned char> revealed;
    std::vector<unsigned short> tunnel_at;
    std::vector<Tunnel> tunnel_list;
    std::vector<std::vector<int>> exits;
    Tunnels tunnels{};
    // short_land without portugal: other rules, as from a mod, where the harbor rule must stay out
    bool portugal = false, short_land = false, sees_all = false, embarks = true, at_war[64]{};
    int road_bonus = -1;
    int index(int x, int y) const { return y * map.width + x; }
} world;

DistrictInfo district_info[3]{};
void* district_rows[3] = {&district_info[0], &district_info[1], &district_info[2]};
char terrain_info[0x100];
void* terrain_rows[17];
Table district_table{district_rows, district_rows + 3}, terrain_table{terrain_rows, terrain_rows + 17};
char wonder_info[0x100];
void* feature_rows[1] = {wonder_info};
Table feature_table{feature_rows, feature_rows + 1};

Plot* plot_at(int x, int y) {
    if (x < 0 || y < 0 || x >= world.map.width || y >= world.map.height) return nullptr;
    return &world.plots[world.index(x, y)];
}
Plot* map_plot(Map*, const int* at) { return plot_at(at[0], at[1]); }
Plot* map_plot_xy(Map*, int x, int y) { return plot_at(x, y); }
int plot_cost(Plot* p) { return p->cost; }
Data* plot_data(Plot* p) { return &p->data; }
bool plot_two_domains(Plot* p) { return p->two_domains; }
struct Reference { short player, kind; int id; };
District* district_of(const Reference* r) {
    return r->id < 0 ? nullptr : &world.districts[r->id];
}
District* data_district(Data*, const Reference* r) { return district_of(r); }
City* city_of(District* d) { return &world.cities[world.owner_city[d - world.districts.data()]]; }
bool has_post(char* at, int) { return reinterpret_cast<City*>(at - 0xE88)->post; }
Map* get_map() { return &world.map; }
Table* get_districts() { return &district_table; }
Table* get_terrains() { return &terrain_table; }
Table* get_features() { return &feature_table; }
Tunnels* get_tunnels() { return &world.tunnels; }
void* no_log_channel(void*, unsigned) { return nullptr; }

void* map_calls[32]; void* plot_calls[32]; void* data_calls[4];

// Values the game would set for the acting player, see 0x392EF0.
void prepare_search(void*, void*, void* s) {
    static struct { char a[0x138]; unsigned char* revealed; } sight;
    sight.revealed = world.revealed.data();
    field<int>(s, 0x180) = field<int>(s, 0x380);
    field<void*>(s, 0x198) = &sight;
    field<bool>(s, 0x1A0) = false;
    field<bool>(s, 0x1A1) = world.embarks;
    field<bool>(s, 0x1A2) = !world.short_land;
    field<bool>(s, 0x1A3) = world.sees_all;
    field<int>(s, 0x1A4) = field<int>(s, 0x1A8) = world.short_land ? 3 : 15;
    field<int>(s, 0x1AC) = world.portugal ? 45 : 30;
    field<int>(s, 0x1B0) = 3;
    field<int>(s, 0x1B4) = world.road_bonus;
    field<void*>(s, 0x1B8) = field<void*>(s, 0x1C0) = nullptr;
    field<int>(s, 0x1C8) = -256;
    field<char>(s, 0x1CC) = 0;
    std::memcpy(&field<char>(s, 0x1CD), world.at_war, 64);
}

int distance(int ax, int ay, int bx, int by, int width, bool wrap) {
    auto hex = [](int x0, int y0, int x1, int y1) {
        const int dy = y1 - y0, dx = (x1 - (y1 >> 1)) - (x0 - (y0 >> 1));
        return std::max({std::abs(dx), std::abs(dy), std::abs(dx + dy)});
    };
    int d = hex(ax, ay, bx, by);
    if (wrap) d = std::min({d, hex(ax, ay, bx + width, by), hex(ax, ay, bx - width, by)});
    return d;
}

void make_world(unsigned seed, int width, int height, int city_count) {
    std::mt19937 rng(seed);
    auto roll = [&](int n) { return (int)(rng() % n); };
    world = World{};
    Map& map = world.map;
    map.calls = map_calls;
    map.width = width;
    map.height = height;
    map.wrap_x = roll(2);
    const int people = roll(5);
    world.portugal = people < 2;
    world.short_land = people < 3;
    world.sees_all = roll(4) == 0;
    world.embarks = roll(8) != 0;
    world.road_bonus = roll(3) ? -1 : 0;
    for (int p = 1; p < 4; ++p) world.at_war[p] = roll(8) == 0;
    const int tiles = width * height;
    // Land and sea: random, then smoothed a few times.
    std::vector<char> land(tiles);
    const int share = 40 + roll(30);
    for (char& t : land) t = roll(100) < share;
    for (int pass = 1 + roll(4); pass > 0; --pass) {
        auto old = land;
        for (int i = 0; i < tiles; ++i) {
            int same = 0, all = 0;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const int x = (i % width + dx + width) % width, y = i / width + dy;
                if (y < 0 || y >= height) continue;
                ++all; same += old[y * width + x];
            }
            land[i] = same * 2 > all ? 1 : same * 2 < all ? 0 : old[i];
        }
    }
    world.plots.assign(tiles, Plot{});
    world.revealed.assign(tiles, 1);
    std::vector<int> mountains;
    for (int i = 0; i < tiles; ++i) {
        Plot& p = world.plots[i];
        p.calls = plot_calls;
        p.x = i % width; p.y = i / width;
        p.terrain = land[i] ? 3 * roll(5) + roll(2) : 15 + roll(2);
        if (land[i] && roll(15) == 0) { p.terrain = 3 * roll(5) + 2; mountains.push_back(i); }
        p.feature = roll(250) ? -1 : 0;
        p.road = land[i] && roll(5) == 0 ? roll(2) : -1;
        p.flags = roll(120) ? 0 : 8;  // impassable
        p.cost = 1 + roll(3);
        p.data.calls = data_calls;
        p.data.district = -1;
        p.data.owner = -1;
        world.revealed[i] = roll(100) != 0;
    }
    // Mountain tunnels join two or three mountains.
    world.tunnel_at.assign(tiles, 0);
    for (int n = (int)mountains.size() / 6; n > 0; --n) {
        std::vector<int> ends;
        for (int k = 2 + roll(2); k > 0; --k) {
            const int m = mountains[roll((int)mountains.size())];
            if (!world.tunnel_at[m] && std::find(ends.begin(), ends.end(), m) == ends.end()) ends.push_back(m);
        }
        if (ends.size() < 2) continue;
        for (int m : ends) {
            std::vector<int> others;
            for (int o : ends) if (o != m) others.push_back(o);
            world.exits.push_back(others);
            world.tunnel_at[m] = (unsigned short)world.exits.size();
        }
    }
    world.tunnel_list.assign(world.exits.size() + 1, Tunnel{});
    for (std::size_t i = 0; i < world.exits.size(); ++i) {
        world.tunnel_list[i].begin = world.exits[i].data();
        world.tunnel_list[i].end = world.exits[i].data() + world.exits[i].size();
    }
    world.tunnels.width = width;
    world.tunnels.begin = world.tunnel_at.data();
    world.tunnels.end = world.tunnel_at.data() + tiles;
    world.tunnels.list = world.tunnel_list.data();
    // Districts: a = water only, dual = both domains.
    auto add = [&](int tile, int type, int city, int owner) {
        Plot& p = world.plots[tile];
        District d{};
        d.type = type;
        p.data.district = (int)world.districts.size();
        p.data.owner = (signed char)owner;
        p.flags = 0;
        p.feature = -1;
        world.districts.push_back(d);
        world.owner_city.push_back(city);
    };
    auto beside_water = [&](int tile) {
        int n = 0;
        for (int i = 0; i < tiles; ++i)
            n += !land[i] && distance(tile % width, tile / width, i % width, i / width, width, map.wrap_x) == 1;
        return n;
    };
    for (int tries = city_count * 40; tries > 0 && (int)world.cities.size() < city_count; --tries) {
        const int tile = roll(tiles), x = tile % width, y = tile / width;
        if (!land[tile] || world.plots[tile].terrain % 3 == 2) continue;
        bool room = world.plots[tile].data.district < 0;
        for (const City& c : world.cities) room &= distance(x, y, c.x, c.y, width, map.wrap_x) > 3;
        if (!room) continue;
        City city{};
        city.x = x; city.y = y; city.post = roll(2);
        const int id = (int)world.cities.size(), owner = roll(4);
        world.cities.push_back(city);
        add(tile, kCenter, id, owner);
        world.plots[tile].two_domains = true;
        world.plots[tile].data.domains = beside_water(tile) ? 5 : 4;
        std::vector<int> coast;
        for (int i = 0; i < tiles; ++i)
            if (!land[i] && world.plots[i].data.district < 0 &&
                distance(x, y, i % width, i / width, width, map.wrap_x) <= 3) coast.push_back(i);
        if (!coast.empty() && roll(4)) add(coast[roll((int)coast.size())], kHarbor, id, owner);
        for (int i = 0; i < tiles; ++i)
            if (land[i] && world.plots[i].data.district < 0 && world.plots[i].terrain % 3 != 2 && roll(4) == 0 &&
                distance(x, y, i % width, i / width, width, map.wrap_x) <= 3 && beside_water(i)) {
                add(i, kCanal, id, owner);
                world.plots[i].two_domains = true;
                world.plots[i].data.domains = 5;
                break;
            }
    }
}

// ---------------------------------------------------------------- the real core
struct Manager { Map* map; void **begin, **end, **capacity; int count; };
struct Step { int range, extra, zero; short x, y; };
struct Path { Step* steps; unsigned capacity, pad; unsigned count; char rest[28]; };
struct Query { int from[2], to[2]; };
struct Answer {
    bool ok = false;
    std::vector<std::array<int, 3>> steps;  // tile, range, extra from the target to the origin
    bool operator==(const Answer& o) const { return ok == o.ok && steps == o.steps; }
};

void replace(std::uint32_t at, const void* by) {
    unsigned char jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
    std::memcpy(jump + 2, &by, 8);
    DWORD old;
    CHECK(VirtualProtect(core + at, 12, PAGE_EXECUTE_READWRITE, &old), "protect %x", at);
    std::memcpy(core + at, jump, 12);
    VirtualProtect(core + at, 12, old, &old);
    FlushInstructionCache(GetCurrentProcess(), core + at, 12);
}

template<class F> const void* address(F* f) { return reinterpret_cast<const void*>(f); }

void attach_world() {
    map_calls[0x50 / 8] = map_calls[0x80 / 8] = (void*)address(map_plot);
    map_calls[0x88 / 8] = (void*)address(map_plot_xy);
    plot_calls[0x18 / 8] = (void*)address(plot_cost);
    plot_calls[0x30 / 8] = (void*)address(plot_data);
    plot_calls[0x40 / 8] = (void*)address(plot_two_domains);
    data_calls[1] = (void*)address(data_district);
    district_info[kCenter].hash = kCenterHash;
    district_info[kCenter].flags = district_info[kHarbor].flags = 0x80;
    for (void*& row : terrain_rows) row = terrain_info;
    *reinterpret_cast<int*>(wonder_info + 0x2C) = 1;
    static void* logger_calls[16];  // the core announces new search objects in its log
    static void** logger = logger_calls;
    logger_calls[0x50 / 8] = (void*)address(no_log_channel);
    field<void*>(core, 0xB8AA90) = &logger;
    replace(0x044D40, address(get_map));
    replace(0x0526D0, address(get_map));
    replace(0x063B30, address(get_tunnels));
    replace(0x7D0920, address(get_districts));
    replace(0x7D19E0, address(get_terrains));
    replace(0x7D0AE0, address(get_features));
    replace(0x043030, address(district_of));
    replace(0x191570, address(city_of));
    replace(0x14E090, address(has_post));
}

Manager& pool() { return *reinterpret_cast<Manager*>(core + 0xB8E2E8); }
void make_searches(Manager& m, int count) {  // the core's own constructor of search objects
    m.count = count;
    function<void (*)(Manager*, Map*)>(0x392460)(&m, &world.map);
    CHECK(m.end - m.begin == count, "%d searches", (int)(m.end - m.begin));
    for (void** s = m.begin; s != m.end; ++s) {
        CHECK(field<void*>(*s, game::kValid) == core + 0x393100 && field<void*>(*s, game::kCost) == core + 0x392D30 &&
              field<void*>(*s, game::kCount) == core + 0x3930B0, "unexpected callbacks");
        field<const void*>(*s, 0xA8) = address(prepare_search);
    }
}

Answer read(const Path& path, bool ok) {
    Answer a;
    a.ok = ok;
    if (ok) for (unsigned i = 0; i < path.count; ++i)
        a.steps.push_back({world.index(path.steps[i].x, path.steps[i].y), path.steps[i].range, path.steps[i].extra});
    return a;
}
void drop(Path& path) { if (path.steps) function<void (*)(void*)>(0x990950)(path.steps); path = Path{}; }

// The unmodified search, called directly.
Answer original(void* search, const Query& q) {
    field<int>(search, 0x380) = 0;
    const int r = function<int (*)(void*, int, int, int, int, int, char)>(game::kGeneratePath)(
        search, q.from[0], q.from[1], q.to[0], q.to[1], 0, 0);
    Path path{};
    if (r & 0xFF) function<void (*)(void*, Path*)>(0x57C60)(field<void*>(search, game::kResult), &path);
    Answer a = read(path, r & 0xFF);
    drop(path);
    return a;
}
// The two functions the game calls, which the DLL under test has redirected.
Answer through_pool(const Query& q) {
    Path path{};
    const bool ok = function<bool (*)(int, const int*, const int*, int, Path*)>(0x393490)(0, q.from, q.to, 0, &path);
    Answer a = read(path, ok);
    drop(path);
    return a;
}
Answer with_search(void* search, const Query& q) {
    Path path{};
    const bool ok = function<bool (*)(void*, int, const int*, const int*, int, Path*)>(0x393420)(
        search, 0, q.from, q.to, 0, &path);
    Answer a = read(path, ok);
    drop(path);
    return a;
}

// Points a search object at this query with empty lists, as before its first step.
void prepare(void* search, const Query& q) {
    original(search, q);
    for (int list : {0xF0, 0x100}) {
        for (Node* n = field<Node*>(search, list); n;) {
            Node* next = field<Node*>(n, 8);
            std::memset(n, 0, 0x30);
            field<short>(n, 0x34) = -1;
            field<short>(n, 0x4A) = 0;
            n = next;
        }
        field<void*>(search, list) = nullptr;
    }
    field<void*>(search, 0xF8) = nullptr;
}

// Every step out of a tile according to the core's own CreateChildren.
void real_steps(void* search, int tile, int left, std::vector<trade::Edge>& edges) {
    Node** columns = field<Node**>(search, game::kColumns);
    const int width = world.map.width;
    Node& node = columns[tile % width][tile / width];
    node.range = left;
    field<int>(&node, 0x1C) = 0;
    field<void*>(search, game::kMemoFrom) = field<void*>(search, game::kMemoTo) = nullptr;
    function<void (*)(void*, Node*)>(0x57D40)(search, &node);
    for (Node* open = field<Node*>(search, 0xF0); open;) {
        edges.push_back({world.index(open->x, open->y), field<int>(open, 0x1C), open->range});
        Node* next = field<Node*>(open, 8);
        std::memset(open, 0, 0x30);
        field<short>(open, 0x34) = -1;
        field<short>(open, 0x4A) = 0;
        open = next;
    }
    field<void*>(search, 0xF0) = field<void*>(search, 0xF8) = nullptr;
    field<short>(&node, 0x4A) = 0;
}

// Independent replay with uncached CreateChildren edges, including repeated visits.
Answer reference(void* search, const Query& q, bool& harbor, long& repeats) {
    prepare(search, q);
    const int width = world.map.width, tiles = width * world.map.height;
    const int from = world.index(q.from[0], q.from[1]), to = world.index(q.to[0], q.to[1]);
    const int initial = (world.short_land ? 3 : 15) * 256;
    auto expand = [&](int tile, int left, std::vector<trade::Edge>& e) { real_steps(search, tile, left, e); };
    std::vector<trade::Label> labels;
    int best = trade::solve(tiles, from, to, initial, expand, labels);
    harbor = false;
    auto classify = [&](int tile) {
        const Plot& p = world.plots[tile];
        const bool water = p.terrain >= 15;
        if (tile == from || tile == to) return trade::Tile::other;
        const int id = p.data.district;
        if (id < 0 || world.districts[id].type == kCanal)
            return water ? trade::Tile::other : trade::Tile::inland;
        if (world.districts[id].type != kHarbor) return trade::Tile::other;
        const City& c = world.cities[world.owner_city[id]];
        const int city = world.index(c.x, c.y);
        return city == from ? trade::Tile::origin_port : city == to ? trade::Tile::destination_port
                                                                    : trade::Tile::other;
    };
    if (best == -1 && world.portugal) {
        best = trade::solve_harbors(tiles, from, to, initial, expand, classify, labels);
        harbor = best >= 0;
    }
    Answer full;
    full.ok = best >= 0;
    std::vector<bool> visited(tiles);
    bool repeated = false;
    for (int i = best; i >= 0; i = labels[i].parent) {
        repeated |= visited[labels[i].node];
        visited[labels[i].node] = true;
        full.steps.push_back({labels[i].node, labels[i].range, 0});
    }
    repeats += repeated;
    return full;
}

// The cached step model of rescue.cpp against the core, for every tile and range.
long check_steps(void* search, const Query& q) {
    prepare(search, q);
    Rules rules(search);
    Steps steps(rules);
    auto sorted = [](std::vector<trade::Edge>& e) {
        std::vector<std::array<int, 3>> r;
        for (auto& x : e) r.push_back({x.node, x.cost, x.range});
        std::sort(r.begin(), r.end());
        // A tunnel may lead to a neighbor. The core then links that tile only once.
        r.erase(std::unique(r.begin(), r.end()), r.end());
        return r;
    };
    const int origin = world.index(q.from[0], q.from[1]);
    long compared = 0;
    for (int tile = 0; tile < world.map.width * world.map.height; ++tile) {
        if (tile == origin) continue;  // the core resets the range of the origin on its own
        for (int left : {0, 1, 2, 3, 15, 29, 45}) {
            std::vector<trade::Edge> want, have;
            real_steps(search, tile, left * 256, want);
            steps.append(tile, left * 256, have);
            auto a = sorted(want), b = sorted(have);
            CHECK(a == b, "tile %d left %d: core %d steps, V5 %d", tile, left, (int)a.size(), (int)b.size());
            compared += (long)a.size();
        }
    }
    CHECK(steps.understood(), "unknown range rule");
    return compared;
}

// ---------------------------------------------------------------- the DLLs under test
struct Shell {
    HMODULE module;
    void* (*create)();
    void (*destroy)(void*);
    void* context;
};
Shell open_shell(const wchar_t* path) {  // what the game's LoadDLL does
    Shell s{};
    s.module = LoadLibraryW(path);
    CHECK(s.module, "cannot load the shell, error %lu", GetLastError());
    s.create = reinterpret_cast<void* (*)()>(reinterpret_cast<void*>(GetProcAddress(s.module, "DllCreateGameContext")));
    s.destroy = reinterpret_cast<void (*)(void*)>(reinterpret_cast<void*>(GetProcAddress(s.module, "DllDestroyGameContext")));
    CHECK(s.create && s.destroy, "missing exports");
    CHECK(!GetModuleHandleW(game::kCoreName), "the core is loaded too early");
    s.context = s.create();
    CHECK(s.context, "no game context");
    core = reinterpret_cast<unsigned char*>(GetModuleHandleW(game::kCoreName));
    CHECK(core, "the core is not loaded");
    return s;
}
void close_shell(Shell& s) {  // what the game's UnloadDLL does
    s.destroy(s.context);
    CHECK(!GetModuleHandleW(game::kCoreName), "the core stays loaded");
    FreeLibrary(s.module);
    CHECK(!GetModuleHandleW(L"GameCore_XP2_TradeFix_FinalRelease.dll"), "the shell stays loaded");
}
bool redirected() {
    bool all = true, any = false;
    for (std::uint32_t at : game::kTradeCalls) {
        int to;
        std::memcpy(&to, core + at + 1, 4);
        const bool here = at + 5 + to == game::kPadding;
        all &= here; any |= here;
    }
    CHECK(all == any, "half patched");
    return all;
}
std::uint64_t code_hash() {
    std::uint64_t h = 14695981039346656037ULL;
    for (auto r : game::kChecked)
        for (std::uint32_t i = r.begin; i < r.end; ++i) h = (h ^ core[i]) * 1099511628211ULL;
    return h;
}

void test_shell(const wchar_t* path, bool expect_active) {
    for (int round = 0; round < 4; ++round) {
        Shell s = open_shell(path);
        CHECK(redirected() == expect_active, "active=%d in round %d", redirected(), round);
        // Hold the core so that its code can be looked at after the shell let go of it.
        HMODULE held = LoadLibraryW(game::kCoreName);
        s.destroy(s.context);
        CHECK(!redirected(), "jump left behind");
        if (expect_active) CHECK(code_hash() == game::kCheckedHash, "code not restored");
        FreeLibrary(held);
        CHECK(!GetModuleHandleW(game::kCoreName), "the core stays loaded");
        FreeLibrary(s.module);
    }
    std::printf("PASS: shell loaded and unloaded 4 times, fix %s\n", expect_active ? "active" : "inactive");
}

void test_plugin(const wchar_t* path, const wchar_t* core_path) {
    for (int round = 0; round < 3; ++round) {
        const HMODULE module = LoadLibraryW(core_path);
        CHECK(module, "cannot load the core, error %lu", GetLastError());
        core = reinterpret_cast<unsigned char*>(module);
        const HMODULE plugin = LoadLibraryW(path);
        CHECK(plugin, "cannot load the plugin");
        auto get = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(plugin, name)); };
        const auto kind = reinterpret_cast<std::uint64_t (*)()>(get("Civ6PluginKind"));
        const auto load = reinterpret_cast<int (*)(const void*)>(get("OnLoad"));
        const auto unload = reinterpret_cast<void (*)()>(get("OnUnload"));
        CHECK(kind && load && unload, "missing exports");
        CHECK((std::uint32_t)kind() == 2 && kind() >> 32 == 1, "wrong plugin kind");
        struct { std::uint32_t size, version; void* query; } context{16, 1, nullptr}, old{1, 1, nullptr};
        CHECK(!load(&old) && !redirected(), "accepted an incompatible loader");
        CHECK(load(&context) && redirected(), "not active");
        if (round < 2) {
            unload();
            CHECK(!redirected() && code_hash() == game::kCheckedHash, "code not restored");
            FreeLibrary(module);
        } else {
            FreeLibrary(module);  // loader gave up on the plugin: freed after the core
        }
        CHECK(!GetModuleHandleW(game::kCoreName), "the core stays loaded");
        FreeLibrary(plugin);
    }
    std::puts("PASS: plugin interface, 3 rounds");
}

// The two southern corridors of TradeLab_Rome_Revisit, in one search pool.
void test_foldback(const wchar_t* path) {
    Shell shell = open_shell(path);
    CHECK(redirected(), "foldback DLL inactive");
    attach_world();
    make_world(1, 44, 26, 0);
    world.short_land = world.portugal = false;
    world.sees_all = world.embarks = true;
    world.road_bonus = -1;
    std::fill(world.tunnel_at.begin(), world.tunnel_at.end(), 0);
    for (Plot& p : world.plots) {
        p.flags = 8;
        p.terrain = 2;
        p.feature = p.road = -1;
        p.cost = 1;
    }
    auto open = [](int x, int y, bool city = false, bool hill = false) {
        Plot& p = *plot_at(x, y);
        p.flags = 0;
        p.terrain = hill ? 1 : 0;
        p.cost = hill ? 3 : 1;
        p.road = hill ? -1 : 0;
        if (!city) return;
        City c{};
        c.x = x; c.y = y; c.post = true;
        p.two_domains = true;
        p.data.domains = 4;
        p.data.owner = 0;
        p.data.district = (int)world.districts.size();
        world.owner_city.push_back((int)world.cities.size());
        world.cities.push_back(c);
        world.districts.push_back(District{});
    };
    for (int y : {6, 12}) {
        for (int x = 6; x <= 9; ++x) open(x, y, x == 6);
        open(8, y+1, false, true);
        open(9, y+1, true);
        for (int x = 9; x <= 21; ++x) open(x, y-1, y == 12 && x == 21);
    }
    open(21, 6, false, true);
    open(22, 6, true);
    for (int x = 22; x <= 29; ++x) open(x, 4, x == 29);
    Manager own{};
    make_searches(own, 1);
    make_searches(pool(), 4);
    void* mine = own.begin[0];
    Query cases[] = {{{6,12},{21,11}}, {{6,6},{29,4}}};
    for (int k = 0; k < 2; ++k) {
        const Query& q = cases[k];
        CHECK(!original(mine, q).ok, "expected original miss %d", k);
        bool harbor = false;
        long repeats = 0;
        Answer want = reference(mine, q, harbor, repeats);
        CHECK(want.ok && repeats == 1 && want.steps.size() == (k ? 29u : 19u), "bad reference %d", k);
        Answer actual = through_pool(q);
        CHECK(actual == want && with_search(mine, q) == want, "copy mismatch %d", k);
        std::vector<int> path;
        for (auto step = actual.steps.rbegin(); step != actual.steps.rend(); ++step)
            path.push_back((*step)[0]);
        alignas(16) char record[0x220]{};
        field<char>(record, 0x138) = field<char>(record, 0x1C8) = 1;
        field<int*>(record, 0x180) = path.data();
        field<int*>(record, 0x188) = path.data() + path.size();
        const auto advance = function<int (*)(void*)>(0x3836C0);
        for (int lap = 0; lap < 2; ++lap) {
            for (int i = 1; i < (int)path.size(); ++i)
                CHECK(advance(record) == path[i] && field<int>(record, 0x1B0) == i, "outbound step %d", i);
            for (int i = (int)path.size()-2; i >= 0; --i)
                CHECK(advance(record) == path[i] && field<int>(record, 0x1B0) == i, "return step %d", i);
        }
        std::reverse(want.steps.begin(), want.steps.end());
        CHECK(want.steps[3][0] == want.steps[5][0] && want.steps[3][1] == 12*256 &&
              want.steps[5][1] == 14*256, "first crossing");
        if (k) CHECK(want.steps[18][0] == want.steps[20][0] && want.steps[18][1] == 256 &&
                     want.steps[20][1] == 14*256, "second crossing");
        std::printf("PASS: Rome %d visits:", (int)want.steps.size());
        for (auto step : want.steps) std::printf(" %d", step[0]);
        std::puts("");
    }
    pool() = Manager{};
    close_shell(shell);
}

void test_search(const wchar_t* path, unsigned seed, int maps, bool speed) {
    Shell shell = open_shell(path);
    CHECK(redirected(), "the fix is not active");
    attach_world();
    long queries = 0, same = 0, found = 0, harbors = 0, wrapped = 0, tunnels = 0, none = 0, compared = 0;
    long repeats = 0;
    Manager own{};
    for (int n = 0; n < maps; ++n) {
        std::mt19937 rng(seed + n);
        const int width = speed ? 106 : 12 + rng() % 40, height = speed ? 66 : 10 + rng() % 30;
        make_world(seed + n, width, height, speed ? 40 : 5 + rng() % 10);
        if (speed) { world.portugal = world.short_land = n % 2; world.embarks = world.sees_all = true; }
        make_searches(own, 1);
        make_searches(pool(), 4);
        void* const mine = own.begin[0];
        std::vector<Query> all;
        for (const City& a : world.cities) for (const City& b : world.cities)
            if (&a != &b) all.push_back({{a.x, a.y}, {b.x, b.y}});
        if (all.empty()) continue;
        if (speed) {
            // Time added by V5 to searches the core has given up on.
            std::shuffle(all.begin(), all.end(), rng);
            LARGE_INTEGER rate;
            QueryPerformanceFrequency(&rate);
            long long core_time[2]{}, extra[2]{}, worst[2]{};
            int count[2]{};
            for (const Query& q : all) {
                if (count[0] + count[1] == 300) break;
                long long t = now();
                if (original(mine, q).ok) continue;
                const long long alone = now() - t;
                t = now();
                const bool ok = with_search(mine, q).ok;
                const long long added = std::max(0LL, now() - t - alone);
                ++count[ok]; core_time[ok] += alone; extra[ok] += added;
                worst[ok] = std::max(worst[ok], added);
            }
            auto ms = [&](long long ticks, int n) { return ticks * 1e3 / rate.QuadPart / std::max(n, 1); };
            for (int ok : {0, 1})
                std::printf("%s %s: %3d searches, core %.2f ms, V5 adds %.2f ms, at most %.2f ms\n",
                            world.portugal ? "Portugal" : "normal  ", ok ? "found again" : "no route   ", count[ok],
                            ms(core_time[ok], count[ok]), ms(extra[ok], count[ok]), ms(worst[ok], 1));
            continue;
        }
        compared += check_steps(mine, all[0]);
        std::vector<Answer> want;
        for (const Query& q : all) {
            Answer base = original(mine, q);
            bool harbor = false;
            if (base.ok) ++same;
            else {
                base = reference(mine, q, harbor, repeats);
                ++(base.ok ? found : none);
                harbors += harbor && base.ok;
                for (std::size_t i = 1; base.ok && i < base.steps.size(); ++i) {
                    const int a = base.steps[i - 1][0], b = base.steps[i][0];
                    if (distance(a % width, a / width, b % width, b / width, width, false) > 1) {
                        const bool seam = distance(a % width, a / width, b % width, b / width, width, true) == 1;
                        ++(seam ? wrapped : tunnels);
                        break;
                    }
                }
            }
            want.push_back(base);
        }
        queries += (long)all.size();
        for (int pass = 0; pass < 2; ++pass)  // twice: an answer must not influence later ones
            for (std::size_t i = 0; i < all.size(); ++i) {
                const Answer a = pass ? with_search(pool().begin[0], all[i]) : through_pool(all[i]);
                CHECK(a == want[i], "map %u query %d pass %d: ok %d/%d, tiles %d/%d", seed + n, (int)i, pass,
                      a.ok, want[i].ok, (int)a.steps.size(), (int)want[i].steps.size());
            }
        for (std::size_t i = 0; i < all.size(); ++i)  // and not the unmodified search either
            CHECK(original(pool().begin[0], all[i]) == original(mine, all[i]), "residue on map %u", seed + n);
        // All at once, as the game's worker threads do.
        std::vector<std::thread> threads;
        std::atomic<int> wrong{0};
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([&, t] {
                for (std::size_t k = 0; k < all.size(); ++k) {
                    const std::size_t i = (k * 7 + t * 13) % all.size();
                    if (!(through_pool(all[i]) == want[i])) ++wrong;
                }
            });
        for (auto& t : threads) t.join();
        CHECK(!wrong, "%d different answers with 8 threads on map %u", wrong.load(), seed + n);
    }
    if (!speed) {
        std::printf("Routes with repeated plots: %ld\n", repeats);
        std::printf("PASS: %d maps, %ld steps equal to CreateChildren, %ld queries: %ld as before, %ld found again "
                    "(%ld by the harbor rule, %ld across the map edge, %ld through tunnels), %ld without a route\n",
                    maps, compared, queries, same, found, harbors, wrapped, tunnels, none);
        CHECK(same && found && harbors && wrapped && tunnels && none, "a case was never exercised");
    }
    // The searches belong to this program's world, the core must not free them.
    pool() = Manager{};
    close_shell(shell);
}

LONG WINAPI report_crash(EXCEPTION_POINTERS* e) {
    const auto at = reinterpret_cast<std::uintptr_t>(e->ExceptionRecord->ExceptionAddress);
    std::printf("CRASH %08lx at %p (core+%llx, program+%llx)\n", e->ExceptionRecord->ExceptionCode, (void*)at,
                (unsigned long long)(at - reinterpret_cast<std::uintptr_t>(core)),
                (unsigned long long)(at - reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))));
    const auto* stack = reinterpret_cast<std::uintptr_t*>(e->ContextRecord->Rsp);
    for (int i = 0, shown = 0; i < 200 && shown < 8; ++i) {
        const std::uintptr_t offset = stack[i] - reinterpret_cast<std::uintptr_t>(core);
        if (offset > 0x1000 && offset < 0x9B7000) { std::printf("  core+%llx\n", (unsigned long long)offset); ++shown; }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetUnhandledExceptionFilter(report_crash);
    CHECK(argc >= 4, "see the top of this file");
    const std::wstring mode = argv[1];
    if (mode == L"foldback") { test_foldback(argv[2]); return 0; }
    if (mode == L"shell") test_shell(argv[2], std::wstring(argv[3]) == L"active");
    else if (mode == L"plugin") test_plugin(argv[2], argv[3]);
    else test_search(argv[2], (unsigned)_wtoi(argv[3]), argc > 4 ? _wtoi(argv[4]) : 1, argc > 5);
    return 0;
}
