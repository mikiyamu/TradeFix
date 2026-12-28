// V3 DLL hook for Civ6 trade route pathfinding fix — solver-integration branch.
//
// Root cause (confirmed in-game 2026-12-27): the tile pathfinder
// Pathfinder::Instance::GeneratePath (RVA 0x58000) returns failure (AL==0; the
// full int is -256) for the Portugal row-10 sea crossings (e.g. Lisbon 6,10 ->
// RA_KEDET 11,10) because its cost-only node dominance discards the high-range
// sea branch.  The player query DOES reach GeneratePath (via Trade::Movement::
// TestPath); when it fails the trade route reports NO_PATH.
//
// Fix = write-back rescue (proven in-game): intercept the two `call GeneratePath`
// sites in TestPath; on failure, compute a range-feasible path with a multi-label
// (Pareto cost x range) solver fed by the engine's own CreateChildren oracle,
// write the path's predecessor chain into the node array, point [ctx+0x108] at
// the target node and return AL=1.  CanStartRoute/GetTradeRoutePath/CanStart-
// Operation then report the route available.  Offline proof: solver_pipeline_
// offline.py; emulator oracle: merge_probe.py.
//
// Mechanism (minimal machine code):
//   - A 14-byte cave stub `jmp [rip+wrapper_ptr]` -> C++ wrapper_fn (same ABI as
//     GeneratePath).  Call sites 0x39351a / 0x39345b redirect to it.
//   - A harvest trampoline patched at 0x589b9 (inside LinkChild): when our
//     oracle flag is set it records each child (R14, edge cost EDI, new range
//     [ctx+0x1c8]) into a cave buffer and skips the engine's link (jmp 0x58bc2);
//     otherwise it replays the overwritten instruction and continues.  This lets
//     expand() drive CreateChildren (0x57d40) and read the raw, un-pruned graph.
//
// PHASE 3 (this file): full fix.  On a failed search rescue_handler runs the
// multi-label solver over the engine oracle, writes the real range-feasible path
// into the node array, points [ctx+0x108] at the target and returns AL=1.
//
// Build (MinGW-w64; static runtime so the injected DLL has no libstdc++ dep):
//   g++ -std=c++17 -O2 -Wall -Wextra -shared -s hook.cpp -o TradeFix.dll
//       -lpsapi -static -static-libgcc -static-libstdc++   (one line)

#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <vector>
#include <queue>
#include <tuple>

// --- Target DLL and addresses (version-specific) ---------------------------
// SHA-256: 4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8
// Build 26595377.
static constexpr const char* TARGET_DLL = "GameCore_XP2_FinalRelease.dll";

static constexpr uintptr_t SEARCH_FN       = 0x58000;   // Pathfinder::Instance::GeneratePath
static constexpr uintptr_t CALL_SINGLE     = 0x39351A;  // TestPath(B) -> GeneratePath
static constexpr uintptr_t CALL_BATCH      = 0x39345B;  // TestPath(A) -> GeneratePath
static constexpr uint8_t    CALL_OPCODE    = 0xE8;

static constexpr uintptr_t CREATE_CHILDREN = 0x57D40;   // Pathfinder::Instance::CreateChildren
static constexpr uintptr_t HARVEST_SITE    = 0x589B9;   // movzx eax,[r14+0x34] (5 bytes) in LinkChild
static constexpr uintptr_t HARVEST_CONT    = 0x589BE;   // = HARVEST_SITE + 5 (continue, oracle off)
static constexpr uintptr_t HARVEST_SKIP    = 0x58BC2;   // LinkChild epilogue (skip link, oracle on)

// --- Engine struct offsets -------------------------------------------------
static constexpr int CTX_ORIGIN_X = 0xD0;
static constexpr int CTX_ORIGIN_Y = 0xD4;
static constexpr int CTX_TARGET_X = 0xD8;
static constexpr int CTX_TARGET_Y = 0xDC;
static constexpr int CTX_WIDTH    = 0xC8;
static constexpr int CTX_HEIGHT   = 0xCC;
static constexpr int CTX_RESULT   = 0x108;  // result ResultNode* (read by CopyPath)
static constexpr int CTX_TABLE    = 0x128;  // node column table
static constexpr int CTX_MEMO1    = 0x1B8;  // last-edge memo (reset before each expand)
static constexpr int CTX_MEMO2    = 0x1C0;
static constexpr int CTX_NEWRANGE = 0x1C8;  // child's new remaining range at harvest
// Node (ResultNode) layout.
static constexpr int NODE_PRED     = 0x00;  // predecessor node*
static constexpr int NODE_COSTBASE = 0x1C;  // cost (set 0 before expand)
static constexpr int NODE_RANGE    = 0x28;  // remaining range (256x)
static constexpr int NODE_AUX      = 0x2C;
static constexpr int NODE_X        = 0x30;  // word (m_iX)
static constexpr int NODE_Y        = 0x32;  // word (m_iY)
static constexpr int NODE_STATUS   = 0x34;  // word: m_eListType. 0=open, 1=closed,
                                            // 0xFFFF(-1)=unlisted (the reset sentinel)
static constexpr int NODE_STRIDE   = 0x58;
// GeneratePath's success test (0x583b4) is literally `target.m_eListType == 1`.
// The native reset only re-lists nodes already on m_pOpen/m_pClosed, so our
// write-back nodes are orphans: if we left them m_eListType==1 a later native
// call would short-circuit to "success" and CopyPath would walk a half-clobbered
// chain (observed in-game as plots=3 instead of 7).  We mark them UNLISTED so
// every repeat call re-runs the (buggy) search, fails, and re-enters rescue,
// which rebuilds a complete chain each time.  CopyPath (0x57c60) never reads
// m_eListType -- it only follows m_pParent -- so this does not affect the chain
// we hand back in the same query.
static constexpr int16_t LIST_UNLISTED = -1;   // == 0xFFFF, engine's reset value

// --- Cave layout (offsets are baked into HARVEST_TEMPLATE; do not change) --
static constexpr int OFF_WRAPPER_PTR   = 0x00;  // &wrapper_fn (8)
static constexpr int OFF_WRAPPER_STUB  = 0x08;  // jmp [rip+wrapper_ptr] (6)
static constexpr int OFF_ORACLE_MODE   = 0x10;  // uint8: 1 while our oracle drives CreateChildren
static constexpr int OFF_HARVEST_COUNT = 0x14;  // int32: children recorded this expand
static constexpr int OFF_HARVEST_TRAMP = 0x20;  // harvest trampoline code (78 bytes)
static constexpr int OFF_HARVEST_BUF   = 0x80;  // HarvestEntry[HARVEST_MAX]
static constexpr int HARVEST_MAX       = 16;
static constexpr int CAVE_NEED         = 0x200;

struct HarvestEntry { uint64_t node; int32_t cost; int32_t range; };  // 16 bytes, matches asm

// Harvest trampoline template (verified via capstone, tramp_proto.py).  Two
// E9 rel32 jumps into engine code are fixed up at patch time (offsets 18, 73);
// all other displacements are cave-relative and therefore position-independent.
static const uint8_t HARVEST_TEMPLATE[78] = {
    0x80,0x3D,0xE9,0xFF,0xFF,0xFF,0x00,          // cmp byte [rip+oracle_mode], 0
    0x0F,0x85,0x0A,0x00,0x00,0x00,               // jne .oracle
    0x41,0x0F,0xB7,0x46,0x34,                    // movzx eax, word [r14+0x34]   (original)
    0xE9,0x00,0x00,0x00,0x00,                    // jmp HARVEST_CONT             (fixup @18)
    0x8B,0x05,0xD7,0xFF,0xFF,0xFF,               // mov eax, [rip+harvest_count]
    0x83,0xF8,0x10,                              // cmp eax, HARVEST_MAX
    0x73,0x27,                                   // jae .skip
    0x48,0x8D,0x0D,0x37,0x00,0x00,0x00,          // lea rcx, [rip+harvest_buf]
    0x89,0xC2,                                   // mov edx, eax
    0x48,0xC1,0xE2,0x04,                         // shl rdx, 4
    0x48,0x01,0xD1,                              // add rcx, rdx
    0x4C,0x89,0x31,                              // mov [rcx], r14               (child)
    0x89,0x79,0x08,                              // mov [rcx+8], edi             (edge cost)
    0x8B,0x96,0xC8,0x01,0x00,0x00,               // mov edx, [rsi+0x1C8]         (new range)
    0x89,0x51,0x0C,                              // mov [rcx+0xC], edx
    0xFF,0xC0,                                   // inc eax
    0x89,0x05,0xAB,0xFF,0xFF,0xFF,               // mov [rip+harvest_count], eax
    0xE9,0x00,0x00,0x00,0x00,                    // jmp HARVEST_SKIP             (fixup @73)
};

// --- State -----------------------------------------------------------------
typedef int  (*generatepath_t)(uintptr_t ctx, int ox, int oy, int tx, int ty, int a6, char a7);
typedef void (*createchildren_t)(uintptr_t ctx, uintptr_t node);
static generatepath_t   original_generatepath = nullptr;
static createchildren_t create_children       = nullptr;

static volatile uint8_t* g_oracle_mode   = nullptr;  // cave+OFF_ORACLE_MODE
static volatile int32_t* g_harvest_count = nullptr;  // cave+OFF_HARVEST_COUNT
static HarvestEntry*     g_harvest_buf   = nullptr;  // cave+OFF_HARVEST_BUF

static uint8_t   orig_call_single[5];
static uint8_t   orig_call_batch[5];
static uint8_t   orig_harvest_site[5];
static uint8_t*  cave_start = nullptr;
static uintptr_t base = 0;
static bool      patched = false;
static FILE*     logfp = nullptr;
static HANDLE    wait_thread = nullptr;
static volatile bool shutdown_requested = false;

static volatile long g_calls = 0, g_fail = 0, g_rescue_ok = 0;

// Logging verbosity.  Default 0 = quiet: milestones (load/patch/watchdog), one
// one-line summary every couple of minutes while active, the FIRST rescued
// route as a proof-of-work, and genuine anomalies only -- NO per-call `GP` line
// and NO per-success `solve`/`path` dump, so the log stays small across a long
// session.  Raise it live (the watchdog re-checks every tick, no rebuild) by
// dropping a marker file beside TradeFix.log:
//   TradeFix.verbose -> 2  (every call + every solve + full path; old behaviour)
//   TradeFix.normal  -> 1  (one line per rescued route)
// Delete the marker to go quiet again.
static volatile int g_loglevel = 0;
static bool g_first_ok_logged  = false;
static int  g_last_ox = 0, g_last_oy = 0, g_last_tx = 0, g_last_ty = 0, g_last_steps = 0;
static char g_marker_verbose[MAX_PATH] = {0};
static char g_marker_normal[MAX_PATH]  = {0};

static void logmsg(const char* fmt, ...) {          // always emitted
    if (!logfp) return;
    va_list ap; va_start(ap, fmt); vfprintf(logfp, fmt, ap); va_end(ap);
    fflush(logfp);
}

// Emitted only when the live log level is >= lvl (so quiet mode drops it).
static void vlog(int lvl, const char* fmt, ...) {
    if (!logfp || g_loglevel < lvl) return;
    va_list ap; va_start(ap, fmt); vfprintf(logfp, fmt, ap); va_end(ap);
    fflush(logfp);
}

// Live log level from marker files beside TradeFix.log, so it can be toggled
// mid-session without a rebuild.  No marker => 0 (quiet).
static int current_verbose_level() {
    if (g_marker_verbose[0] &&
        GetFileAttributesA(g_marker_verbose) != INVALID_FILE_ATTRIBUTES) return 2;
    if (g_marker_normal[0] &&
        GetFileAttributesA(g_marker_normal) != INVALID_FILE_ATTRIBUTES) return 1;
    return 0;
}

// --- Oracle: expand one node via the engine, harvest its raw children ------
// Sets the node's remaining range and cost base, resets the last-edge memo,
// drives CreateChildren with the harvest trampoline armed, and copies out the
// recorded (child node, edge cost, new range) tuples.  Returns child count.
static int expand(uintptr_t ctx, uintptr_t node, int left, HarvestEntry* out, int maxout) {
    *(int32_t*)(node + NODE_RANGE)    = left;
    *(int32_t*)(node + NODE_COSTBASE) = 0;
    *(uint64_t*)(ctx + CTX_MEMO1)     = 0;
    *(uint64_t*)(ctx + CTX_MEMO2)     = 0;
    *g_harvest_count = 0;
    *g_oracle_mode   = 1;
    create_children(ctx, node);
    *g_oracle_mode   = 0;
    int n = *g_harvest_count;
    if (n < 0) n = 0;
    if (n > HARVEST_MAX) n = HARVEST_MAX;
    int k = 0;
    for (int i = 0; i < n && k < maxout; i++) out[k++] = g_harvest_buf[i];
    return k;
}

// --- Multi-label solver (PHASE 3) ------------------------------------------
// Port of solve() in solver_pipeline_offline.py.  Dijkstra keyed on cost; keeps
// a Pareto front of (cost, range) per node (a label is dominated iff some kept
// (c,r) has c<=cost and r>=range).  Expands each surviving label via the engine
// oracle.  On success writes the predecessor chain into the node array, points
// [ctx+0x108] at the target node and returns 1.  Returns 0 (decline) otherwise.

struct Label { int node; int cost; int range; int parent; };

static constexpr int SOLVER_MAX_LABELS = 400000;

static int solve_and_writeback(uintptr_t ctx, uintptr_t table, int width, int height,
                               int ox, int oy, int tx, int ty, int init_range) {
    const int N = width * height;
    const int origin_idx = oy * width + ox;
    const int target_idx = ty * width + tx;

    auto node_at = [&](int idx) -> uintptr_t {
        int x = idx % width, y = idx / width;
        uintptr_t col = *(uintptr_t*)(table + 8 * (uintptr_t)x);
        return col ? col + NODE_STRIDE * (uintptr_t)y : 0;
    };

    std::vector<std::vector<std::pair<int,int>>> front(N);   // per node: (cost,range)
    std::vector<Label> labels;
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
    HarvestEntry kids[HARVEST_MAX];
    while (!pq.empty()) {
        int cost, negr, lid;
        std::tie(cost, negr, lid) = pq.top(); pq.pop();
        Label L = labels[lid];
        if (L.cost != cost || L.range != -negr) continue;     // stale
        if (L.node == target_idx) {
            if (best < 0 || L.cost < labels[best].cost) best = lid;
            continue;
        }
        uintptr_t node = node_at(L.node);
        if (!node) continue;
        int n = expand(ctx, node, L.range, kids, HARVEST_MAX);
        for (int i = 0; i < n; i++) {
            int crange = kids[i].range;
            if (crange < 0) continue;
            uintptr_t cnode = kids[i].node;
            int cx = *(uint16_t*)(cnode + NODE_X), cy = *(uint16_t*)(cnode + NODE_Y);
            if (cx < 0 || cy < 0 || cx >= width || cy >= height) continue;
            // Reject a harvested child that is not grid-adjacent to its parent.
            // In the unstable window right after a save-load the node table can
            // momentarily read garbage coords; without this an impossible "child"
            // (e.g. (11,10) off (6,10)) produces a 2-step path that the game then
            // caches as a broken route.  Every real hex neighbour has |dx|<=1 and
            // |dy|<=1, so this never drops a legitimate child.
            {
                int px = L.node % width, py = L.node / width;
                int dx = cx - px, dy = cy - py;
                if (dx < -1 || dx > 1 || dy < -1 || dy > 1) continue;
            }
            int cidx = cy * width + cx;
            int ncost = L.cost + kids[i].cost;
            if (dominated(cidx, ncost, crange)) continue;
            add_front(cidx, ncost, crange);
            if ((int)labels.size() >= SOLVER_MAX_LABELS) { best = -2; break; }
            labels.push_back({cidx, ncost, crange, lid});
            pq.push(std::make_tuple(ncost, -crange, (int)labels.size() - 1));
        }
        if (best == -2) break;
    }

    if (best < 0) {
        if (best == -2)                      // hit the label cap: a real anomaly
            logmsg("solve: LABEL CAP (%d,%d)->(%d,%d) labels=%zu -> declining\n",
                   ox, oy, tx, ty, labels.size());
        else                                 // ordinary unreachable pair: routine
            vlog(2, "solve: no path (%d,%d)->(%d,%d) labels=%zu\n",
                 ox, oy, tx, ty, labels.size());
        return 0;
    }

    // Reconstruct chain target..origin.  Collect indices, detect revisits.
    std::vector<int> chain;
    bool revisit = false;
    for (int lid = best; lid != -1; lid = labels[lid].parent) {
        int idx = labels[lid].node;
        for (int prev : chain) if (prev == idx) { revisit = true; break; }
        chain.push_back(idx);
        if ((int)chain.size() > N + 2) { logmsg("solve: chain too long!\n"); return 0; }
    }
    int steps = (int)chain.size();
    if (revisit) { logmsg("   REVISIT -> declining to avoid corrupt chain\n"); return 0; }
    // Final sanity (insurance behind the per-child guard): every consecutive step
    // grid-adjacent, and enough steps to span origin->target (each move changes
    // x,y by <=1, so moves >= max(|dx|,|dy|)).  Never writes back an impossible path.
    for (int i = 0; i + 1 < steps; i++) {
        int ax = chain[i] % width, ay = chain[i] / width;
        int bx = chain[i + 1] % width, by = chain[i + 1] / width;
        int dx = ax - bx, dy = ay - by;
        if (dx < -1 || dx > 1 || dy < -1 || dy > 1) {
            logmsg("   NON-ADJACENT (%d,%d)-(%d,%d) -> declining\n", ax, ay, bx, by);
            return 0;
        }
    }
    {
        int sx = ox - tx, sy = oy - ty;
        if (sx < 0) sx = -sx;
        if (sy < 0) sy = -sy;
        int need = sx > sy ? sx : sy;
        if (steps - 1 < need) {
            logmsg("   TOO SHORT steps=%d need>=%d -> declining\n", steps, need + 1);
            return 0;
        }
    }

    // Confirmed-good path.  Record it for the periodic summary (always), and log
    // it once as proof-of-work even in quiet mode, then only at level>=1.
    g_last_ox = ox; g_last_oy = oy; g_last_tx = tx; g_last_ty = ty; g_last_steps = steps;
    bool proof = !g_first_ok_logged;
    if (g_loglevel >= 1 || proof) {
        g_first_ok_logged = true;
        logmsg("solve: OK (%d,%d)->(%d,%d) cost=%d steps=%d labels=%zu%s\n",
               ox, oy, tx, ty, labels[best].cost, steps, labels.size(),
               (proof && g_loglevel < 1) ? "  [first rescue; quiet hereafter]" : "");
        char buf[512]; int p = 0;
        for (int i = 0; i < steps && p < 460; i++) {
            int idx = chain[i];
            p += snprintf(buf + p, sizeof(buf) - p, "(%d,%d)", idx % width, idx / width);
        }
        logmsg("   path: %s\n", buf);
    }

    // Write the predecessor chain.
    for (int lid = best; lid != -1; lid = labels[lid].parent) {
        Label& L = labels[lid];
        uintptr_t n = node_at(L.node);
        int plid = labels[lid].parent;
        uintptr_t pred = (plid != -1) ? node_at(labels[plid].node) : 0;
        *(uintptr_t*)(n + NODE_PRED)  = pred;      // toward origin; null at origin
        *(int32_t*)(n + NODE_RANGE)   = L.range;   // remaining range here
        *(int32_t*)(n + NODE_AUX)     = 0;
        *(int16_t*)(n + NODE_STATUS)  = LIST_UNLISTED;  // not 1: see NODE_STATUS note
    }
    *(uintptr_t*)(ctx + CTX_RESULT) = node_at(target_idx);
    return 1;
}

// --- Rescue handler (PHASE 3: solver + write-back) -------------------------
static int rescue_handler(uintptr_t ctx) {
    int ox = *(int*)(ctx + CTX_ORIGIN_X), oy = *(int*)(ctx + CTX_ORIGIN_Y);
    int tx = *(int*)(ctx + CTX_TARGET_X), ty = *(int*)(ctx + CTX_TARGET_Y);
    int w  = *(int*)(ctx + CTX_WIDTH),    h  = *(int*)(ctx + CTX_HEIGHT);
    if (w <= 0 || h <= 0 || (int64_t)w * h > 300000) return 0;
    if (ox < 0 || oy < 0 || tx < 0 || ty < 0 ||
        ox >= w || oy >= h || tx >= w || ty >= h) return 0;
    if (ox == tx && oy == ty) return 0;

    uintptr_t table = *(uintptr_t*)(ctx + CTX_TABLE);
    if (!table) return 0;
    uintptr_t onode = *(uintptr_t*)(table + 8 * (uintptr_t)ox);
    if (!onode) return 0;
    onode += NODE_STRIDE * (uintptr_t)oy;
    int init_range = *(int32_t*)(onode + NODE_RANGE);
    if (init_range <= 0) return 0;

    int r = 0;
    try {
        r = solve_and_writeback(ctx, table, w, h, ox, oy, tx, ty, init_range);
    } catch (...) {
        logmsg("solve: exception\n");
        return 0;
    }
    return r;
}

// --- Failure test: engine signals success in AL (low byte), not the full int.
// Failure returns -256 (0xFFFFFF00) -> al==0; success returns 1.
static inline bool gp_ok(int r) { return (r & 0xFF) != 0; }

// --- C++ wrapper that the cave stub tail-jumps into ------------------------
extern "C" __attribute__((ms_abi))
int wrapper_fn(uintptr_t ctx, int ox, int oy, int tx, int ty, int a6, char a7) {
    g_calls++;
    int r = original_generatepath(ctx, ox, oy, tx, ty, a6, a7);
    vlog(2, "GP (%d,%d)->(%d,%d) r=%d\n", ox, oy, tx, ty, r);   // per-call: verbose only
    if (gp_ok(r)) return r;            // original succeeded — untouched
    g_fail++;
    int rr = rescue_handler(ctx);
    if (rr) { g_rescue_ok++; return rr; }  // rr==1 -> al==1 (success to engine)
    return r;                          // declined: keep engine's failure (al==0)
}

// --- Patch helpers ---------------------------------------------------------
static bool redirect_call(uintptr_t site_abs, uintptr_t target, uint8_t* saved) {
    uint8_t* site = (uint8_t*)site_abs;
    if (site[0] != CALL_OPCODE) return false;
    DWORD old;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(saved, site, 5);
    int32_t rel = (int32_t)(target - (site_abs + 5));
    memcpy(site + 1, &rel, 4);
    DWORD tmp; VirtualProtect(site, 5, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    return true;
}

// Overwrite 5 bytes at site with `jmp rel32` -> target, saving the originals.
static bool write_jmp5(uintptr_t site_abs, uintptr_t target, uint8_t* saved) {
    uint8_t* site = (uint8_t*)site_abs;
    DWORD old;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(saved, site, 5);
    site[0] = 0xE9;
    int32_t rel = (int32_t)(target - (site_abs + 5));
    memcpy(site + 1, &rel, 4);
    DWORD tmp; VirtualProtect(site, 5, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    return true;
}

static void restore_bytes(uintptr_t abs_addr, const uint8_t* saved, size_t n) {
    uint8_t* site = (uint8_t*)abs_addr;
    DWORD old; VirtualProtect(site, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(site, saved, n);
    DWORD tmp; VirtualProtect(site, n, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), site, n);
}

static void* find_cave_in_text(uintptr_t mod_base, size_t need) {
    auto dos = (IMAGE_DOS_HEADER*)mod_base;
    auto nt  = (IMAGE_NT_HEADERS64*)(mod_base + dos->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    DWORD sec_align = nt->OptionalHeader.SectionAlignment;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uintptr_t sec_start = mod_base + sec->VirtualAddress;
        uintptr_t vsize = sec->Misc.VirtualSize;
        uintptr_t aligned = (vsize + sec_align - 1) & ~((uintptr_t)sec_align - 1);
        const uint8_t* p = (const uint8_t*)(sec_start + aligned);
        size_t run = 0;
        while (p > (const uint8_t*)sec_start) {
            p--;
            if (*p == 0xCC || *p == 0x00 || *p == 0x90) {
                if (++run >= need) return (void*)p;
            } else run = 0;
        }
    }
    return nullptr;
}

static bool patch() {
    HMODULE hmod = GetModuleHandleA(TARGET_DLL);
    if (!hmod) { logmsg("ERROR: %s not loaded\n", TARGET_DLL); return false; }
    base = (uintptr_t)hmod;
    vlog(2, "base = %p\n", (void*)base);

    // Verify call sites + harvest site.
    uint8_t* cs = (uint8_t*)(base + CALL_SINGLE);
    uint8_t* cb = (uint8_t*)(base + CALL_BATCH);
    uint8_t* hs = (uint8_t*)(base + HARVEST_SITE);
    if (*cs != CALL_OPCODE || *cb != CALL_OPCODE) {
        logmsg("ERROR: call-site opcode mismatch %02X %02X\n", *cs, *cb); return false;
    }
    static const uint8_t HS_EXPECT[5] = {0x41,0x0F,0xB7,0x46,0x34};
    if (memcmp(hs, HS_EXPECT, 5)) {
        logmsg("ERROR: harvest-site mismatch %02X%02X%02X%02X%02X\n",
               hs[0],hs[1],hs[2],hs[3],hs[4]); return false;
    }

    original_generatepath = (generatepath_t)(base + SEARCH_FN);
    create_children       = (createchildren_t)(base + CREATE_CHILDREN);

    cave_start = (uint8_t*)find_cave_in_text(base, CAVE_NEED);
    if (!cave_start) { logmsg("ERROR: no code cave\n"); return false; }
    vlog(2, "cave = %p\n", cave_start);

    DWORD cave_old;
    if (!VirtualProtect(cave_start, CAVE_NEED, PAGE_EXECUTE_READWRITE, &cave_old)) {
        logmsg("ERROR: VirtualProtect cave\n"); return false;
    }
    memset(cave_start, 0, CAVE_NEED);

    // Wrapper pointer + stub.
    uintptr_t wptr = (uintptr_t)&wrapper_fn;
    memcpy(cave_start + OFF_WRAPPER_PTR, &wptr, 8);
    uintptr_t stub_va = (uintptr_t)cave_start + OFF_WRAPPER_STUB;
    cave_start[OFF_WRAPPER_STUB + 0] = 0xFF;
    cave_start[OFF_WRAPPER_STUB + 1] = 0x25;
    int32_t stub_rel = (int32_t)(((uintptr_t)cave_start + OFF_WRAPPER_PTR) - (stub_va + 6));
    memcpy(cave_start + OFF_WRAPPER_STUB + 2, &stub_rel, 4);

    // C++ views of the cave data.
    g_oracle_mode   = (volatile uint8_t*)(cave_start + OFF_ORACLE_MODE);
    g_harvest_count = (volatile int32_t*)(cave_start + OFF_HARVEST_COUNT);
    g_harvest_buf   = (HarvestEntry*)(cave_start + OFF_HARVEST_BUF);
    *g_oracle_mode = 0; *g_harvest_count = 0;

    // Harvest trampoline.
    uint8_t* tramp = cave_start + OFF_HARVEST_TRAMP;
    uintptr_t tramp_va = (uintptr_t)tramp;
    memcpy(tramp, HARVEST_TEMPLATE, sizeof(HARVEST_TEMPLATE));
    int32_t r1 = (int32_t)((base + HARVEST_CONT) - (tramp_va + 18 + 5));
    memcpy(tramp + 19, &r1, 4);
    int32_t r2 = (int32_t)((base + HARVEST_SKIP) - (tramp_va + 73 + 5));
    memcpy(tramp + 74, &r2, 4);

    FlushInstructionCache(GetCurrentProcess(), cave_start, CAVE_NEED);

    // Redirect both call sites to the wrapper stub.
    if (!redirect_call(base + CALL_SINGLE, stub_va, orig_call_single)) {
        logmsg("ERROR: redirect single\n"); return false;
    }
    if (!redirect_call(base + CALL_BATCH, stub_va, orig_call_batch)) {
        logmsg("ERROR: redirect batch\n");
        restore_bytes(base + CALL_SINGLE, orig_call_single, 5); return false;
    }
    // Patch the harvest site.
    if (!write_jmp5(base + HARVEST_SITE, tramp_va, orig_harvest_site)) {
        logmsg("ERROR: patch harvest site\n");
        restore_bytes(base + CALL_SINGLE, orig_call_single, 5);
        restore_bytes(base + CALL_BATCH, orig_call_batch, 5); return false;
    }

    patched = true;
    logmsg("OK: V3 solver patch applied (PHASE 3 solver)\n");
    vlog(2, "  wrapper_fn=%p  cave stub=%p\n", (void*)wptr, (void*)stub_va);
    vlog(2, "  harvest tramp=%p  site %p->tramp\n", (void*)tramp_va, (void*)(base + HARVEST_SITE));
    vlog(2, "  create_children=%p\n", (void*)(base + CREATE_CHILDREN));
    return true;
}

static void unpatch() {
    if (!patched) return;
    logmsg("stats: calls=%ld fails=%ld rescue_ok=%ld declined=%ld\n",
           g_calls, g_fail, g_rescue_ok, g_fail - g_rescue_ok);
    restore_bytes(base + HARVEST_SITE, orig_harvest_site, 5);
    restore_bytes(base + CALL_BATCH, orig_call_batch, 5);
    restore_bytes(base + CALL_SINGLE, orig_call_single, 5);
    if (cave_start) {
        DWORD old; VirtualProtect(cave_start, CAVE_NEED, PAGE_EXECUTE_READWRITE, &old);
        memset(cave_start, 0, CAVE_NEED);
        DWORD tmp; VirtualProtect(cave_start, CAVE_NEED, old, &tmp);
        FlushInstructionCache(GetCurrentProcess(), cave_start, CAVE_NEED);
        cave_start = nullptr;
    }
    patched = false;
    logmsg("unpatched\n");
}

// Is our patch currently live in the target's .text?  Loading a save re-maps
// GameCore's .text from disk (confirmed 2026-12-27: after a save-load the cave
// is zeroed and all three sites hold their original bytes, with NO unpatch log),
// which silently removes every byte we wrote.  DllMain does not run again, so we
// must notice and re-apply.  This check is cheap and only reads mapped memory.
static bool patch_intact() {
    if (!patched || !cave_start) return false;
    HMODULE h = GetModuleHandleA(TARGET_DLL);
    if (!h || (uintptr_t)h != base) return false;          // module gone / rebased
    if (*(volatile uintptr_t*)(cave_start + OFF_WRAPPER_PTR) != (uintptr_t)&wrapper_fn)
        return false;                                       // cave wiped
    uint8_t* cs = (uint8_t*)(base + CALL_SINGLE);
    if (cs[0] != 0xE8) return false;                        // call-site reverted
    int32_t rel; memcpy(&rel, cs + 1, 4);
    if ((uintptr_t)cs + 5 + rel != (uintptr_t)cave_start + OFF_WRAPPER_STUB)
        return false;                                       // no longer -> our stub
    return true;
}

// Unified wait-for-GameCore + keep-patched watchdog.  Applies the patch as soon
// as GameCore is present, then re-applies it whenever a save-load (or anything
// else) reverts it.  Re-patch is safe: patch_intact() only reports "not intact"
// when the sites hold their ORIGINAL bytes, so patch() re-saves the true
// originals and redirects again; its signature checks make a partial state a
// no-op that we retry on the next tick.
static constexpr DWORD SUMMARY_INTERVAL_MS = 120000;  // heartbeat cadence (2 min)

static DWORD WINAPI patch_thread(LPVOID) {
    logmsg("watchdog: started (keeps patch alive across save-load)\n");
    bool warned = false;
    long reapplies = 0;
    DWORD last_sum = GetTickCount();
    long  last_calls = g_calls;
    while (!shutdown_requested) {
        // Live verbosity toggle (drop/remove a marker file beside the log).
        int lv = current_verbose_level();
        if (lv != g_loglevel) {
            g_loglevel = lv;
            logmsg("watchdog: log level -> %s\n",
                   lv == 2 ? "verbose" : lv == 1 ? "normal" : "quiet");
        }

        HMODULE h = GetModuleHandleA(TARGET_DLL);
        if (h) {
            if (!patch_intact()) {
                if (patched)                                // was applied, now gone
                    logmsg("watchdog: patch reverted (save-load?) -> re-applying (#%ld)\n",
                           ++reapplies);
                patched = false;
                cave_start = nullptr;
                patch();
            }
            warned = false;
        } else if (!warned) {
            logmsg("watchdog: waiting for %s ...\n", TARGET_DLL);
            warned = true;
        }

        // Quiet-mode heartbeat: one compact health line every couple of minutes,
        // and only when there has been activity since the last one (silent when
        // idle).  Verbose mode (2) already logs every call, so skip it there.
        DWORD now = GetTickCount();
        if (now - last_sum >= SUMMARY_INTERVAL_MS) {
            if (g_loglevel < 2 && g_calls != last_calls)
                logmsg("summary: calls=%ld fails=%ld rescued=%ld declined=%ld"
                       " last=(%d,%d)->(%d,%d) steps=%d\n",
                       g_calls, g_fail, g_rescue_ok, g_fail - g_rescue_ok,
                       g_last_ox, g_last_oy, g_last_tx, g_last_ty, g_last_steps);
            last_calls = g_calls;
            last_sum = now;
        }

        for (int i = 0; i < 3 && !shutdown_requested; i++) Sleep(100);  // ~300 ms
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        // Only ever operate inside the game.  The launcher injector has been
        // observed to end up with this DLL mapped into itself (cause unclear;
        // injector.cpp only ever injects into the game) -- there GameCore is
        // absent, so the watchdog would spin forever AND the DLL file would
        // stay locked, blocking rebuilds.  If we are not in the game process,
        // refuse: returning FALSE here unloads us immediately (no DETACH runs),
        // so we never hold the file or a stray thread anywhere else.  This also
        // makes any accidental wrong-process injection a harmless no-op.
        char exe[MAX_PATH] = {0};
        DWORD en = GetModuleFileNameA(nullptr, exe, MAX_PATH);
        for (DWORD i = 0; i < en; i++) exe[i] = (char)tolower((unsigned char)exe[i]);
        if (!strstr(exe, "civilizationvi")) return FALSE;
        char path[MAX_PATH];
        ExpandEnvironmentStringsA(
            "%LOCALAPPDATA%\\Firaxis Games\\Sid Meier's Civilization VI\\Logs\\TradeFix.log",
            path, MAX_PATH);
        logfp = fopen(path, "a");
        ExpandEnvironmentStringsA(
            "%LOCALAPPDATA%\\Firaxis Games\\Sid Meier's Civilization VI\\Logs\\TradeFix.verbose",
            g_marker_verbose, MAX_PATH);
        ExpandEnvironmentStringsA(
            "%LOCALAPPDATA%\\Firaxis Games\\Sid Meier's Civilization VI\\Logs\\TradeFix.normal",
            g_marker_normal, MAX_PATH);
        g_loglevel = current_verbose_level();
        logmsg("--- TradeFix V3 (solver) loaded --- log=%s"
               " (quiet by default; create TradeFix.verbose beside this log for full detail)\n",
               g_loglevel == 2 ? "verbose" : g_loglevel == 1 ? "normal" : "quiet");
        // The watchdog does the first patch too, so startup and re-apply share
        // one code path.
        wait_thread = CreateThread(nullptr, 0, patch_thread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        shutdown_requested = true;
        if (wait_thread) { WaitForSingleObject(wait_thread, 5000); CloseHandle(wait_thread); }
        if (!lpReserved) { unpatch(); logmsg("--- TradeFix V3 unloaded ---\n"); }
        if (logfp) { fclose(logfp); logfp = nullptr; }
    }
    return TRUE;
}
