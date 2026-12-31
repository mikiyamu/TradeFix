// V4.0.0 DLL hook for Civ6 trade route pathfinding fix — solver-integration branch.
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
#include "solver.hpp"
#include "harbor.hpp"

// --- Target DLL and addresses (version-specific) ---------------------------
// SHA-256: 4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8
// Build 26595377.
static constexpr const char* TARGET_DLL = "GameCore_XP2_FinalRelease.dll";

static constexpr uintptr_t SEARCH_FN       = 0x58000;   // Pathfinder::Instance::GeneratePath
static constexpr uintptr_t CREATE_CHILDREN = 0x57D40;   // Pathfinder::Instance::CreateChildren
// The two trade call sites (0x39351A/0x39345B) and the harvest site (0x589B9,
// with continue=0x589BE / skip-link=0x58BC2) are redirected into the cave by
// the on-disk patch (TradeFix/filepatch.py), not by this DLL.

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
// Per-expansion ctx scratch band [CTX_MEMO1 .. CTX_MEMO1+CTX_SCRATCH_LEN): both
// edge memos (0x1B8,0x1C0) and the new-range slot (0x1C8).  CreateChildren writes
// only inside this band (verified against the real engine), so snapshotting and
// restoring it around each expand leaves ctx byte-for-byte unchanged.
static constexpr int CTX_SCRATCH_LEN = 0x20;  // covers 0x1B8..0x1D7
// Node (ResultNode) layout.
static constexpr int NODE_PRED     = 0x00;  // predecessor node*
static constexpr int NODE_COSTBASE = 0x1C;  // cost (set 0 before expand)
static constexpr int NODE_RANGE    = 0x28;  // remaining range (256x)
static constexpr int NODE_AUX      = 0x2C;
static constexpr int NODE_X        = 0x30;  // word (m_iX)
static constexpr int NODE_Y        = 0x32;  // word (m_iY)
static constexpr int NODE_STATUS   = 0x34;  // word: m_eListType. 0=open, 1=closed,
                                            // 0xFFFF(-1)=unlisted (the reset sentinel)
static constexpr int NODE_FLAGS    = 0x50;  // byte: trade-accessibility memo; the
                                            // engine ORs bit 1 (`or [rdi+0x50],2` at
                                            // RVA 0x39313B) on EVERY neighbour it
                                            // evaluates.  On an orphan (un-listed)
                                            // child this bit is never reset, so a
                                            // stale value from a prior rescue poisons
                                            // the next vanilla search -> expand()
                                            // must restore it (see expand()).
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

// --- Cave layout (the .tfix section added by TradeFix/filepatch.py) --------
// The DLL no longer builds the cave; the on-disk patch does.  These offsets
// MUST match filepatch.py.  At load the DLL only reads/writes the data slots
// below and lets the baked self-resolving stub find wrapper_fn.
static constexpr uintptr_t CAVE_RVA    = 0xC60000;  // .tfix VA (base-relative)
static constexpr int OFF_WRAPPER_PTR   = 0x000;  // qword: resolved &wrapper_fn (0 = unresolved)
static constexpr int OFF_ORACLE_MODE   = 0x008;  // uint8: 1 while our oracle drives CreateChildren
static constexpr int OFF_HARVEST_COUNT = 0x00C;  // int32: children recorded this expand
static constexpr int OFF_HARVEST_BUF   = 0x200;  // HarvestEntry[HARVEST_MAX]
static constexpr int HARVEST_MAX       = 16;

struct HarvestEntry { uint64_t node; int32_t cost; int32_t range; };  // 16 bytes, matches asm

// --- State -----------------------------------------------------------------
typedef int  (*generatepath_t)(uintptr_t ctx, int ox, int oy, int tx, int ty, int a6, char a7);
typedef void (*createchildren_t)(uintptr_t ctx, uintptr_t node);
static generatepath_t   original_generatepath = nullptr;
static createchildren_t create_children       = nullptr;

static volatile uint8_t* g_oracle_mode   = nullptr;  // cave+OFF_ORACLE_MODE
static volatile int32_t* g_harvest_count = nullptr;  // cave+OFF_HARVEST_COUNT
static HarvestEntry*     g_harvest_buf   = nullptr;  // cave+OFF_HARVEST_BUF

static uintptr_t base = 0;
static bool         g_active = false;   // true once ensure_wired() has wired pointers
static volatile long g_wired = 0;       // once-guard for lazy wiring
static FILE*     logfp = nullptr;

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

// Live log level, re-read from the marker files periodically.  Civ wipes its
// Logs folder on launch, so a marker dropped BEFORE launch does not survive to
// DLL-attach; this lets the marker be dropped AFTER loading into the game and
// still take effect (the attach-time g_loglevel snapshot is informational only).
static int current_verbose_level();           // fwd decl (defined below)
static int live_loglevel() {
    static volatile int cached = -1;
    static volatile DWORD next = 0;
    DWORD now = GetTickCount();
    if (cached < 0 || (int)(now - next) >= 0) {  // signed diff tolerates wrap
        cached = current_verbose_level();
        next = now + 500;                        // re-check at most ~2x/sec
    }
    return cached;
}

// Emitted only when the live log level is >= lvl (so quiet mode drops it).
static void vlog(int lvl, const char* fmt, ...) {
    if (!logfp || live_loglevel() < lvl) return;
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
// Drives CreateChildren with the harvest trampoline armed and copies out the
// recorded (child node, edge cost, new range) tuples.  Returns child count.
//
// SIDE-EFFECT-FREE.  CreateChildren prices each of the up to 6 hex neighbours
// through the engine's trade-accessibility callback, which sets a memo bit in
// NODE_FLAGS (node+0x50) on EVERY candidate it looks at -- including neighbours
// that are not harvested (impassable water, off the trade graph, ...).  In
// oracle mode the child is never linked onto m_pOpen/m_pClosed, so the engine's
// own reset loop (which only re-lists listed nodes) never clears that bit.  A
// later vanilla GeneratePath then reads the stale bit and mis-evaluates the
// node.  Hundreds of DECLINED background rescues (the trade UI scans every
// no-route city pair) accumulate this dirt until a main-route vanilla query
// flips to FAIL or returns a bent path -- exactly the in-game "绕路"/detour that
// only appears with the patch on.  Expanding also writes the source node's
// range/costbase and the ctx edge-memo/new-range scratch.
//
// So we snapshot the source node AND its full 3x3 neighbourhood -- a superset of
// the 6 hex neighbours, parity-independent, and crucially covering the
// non-harvested neighbours too -- plus the ctx scratch band, and restore them
// after harvesting.  A rescue (even a declined one that expands many nodes) then
// leaves the shared node array and ctx byte-for-byte as the engine left them.
// Proven to leave zero residue against the real engine offline
// (scratchpad verify_fix.py over merge_probe's CreateChildren oracle).
static int expand(uintptr_t ctx, uintptr_t node, int left, HarvestEntry* out, int maxout,
                  uintptr_t table, int width, int height, int srcx, int srcy) {
    struct NodeSave { uintptr_t addr; uint8_t bytes[NODE_STRIDE]; };
    NodeSave saved[9];
    int ns = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int nx = srcx + dx, ny = srcy + dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
            uintptr_t col = *(uintptr_t*)(table + 8 * (uintptr_t)nx);
            if (!col) continue;
            saved[ns].addr = col + NODE_STRIDE * (uintptr_t)ny;
            memcpy(saved[ns].bytes, (const void*)saved[ns].addr, NODE_STRIDE);
            ns++;
        }
    uint8_t ctxsave[CTX_SCRATCH_LEN];
    memcpy(ctxsave, (const void*)(ctx + CTX_MEMO1), sizeof(ctxsave));

    // Inputs the engine needs to price this expansion (undone by the restore).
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

    // Restore every byte the expansion touched (harvest is already copied out).
    for (int i = 0; i < ns; i++)
        memcpy((void*)saved[i].addr, saved[i].bytes, NODE_STRIDE);
    memcpy((void*)(ctx + CTX_MEMO1), ctxsave, sizeof(ctxsave));
    return k;
}

// --- Hex adjacency (odd-row offset) ----------------------------------------
// Civ VI stores plots in an odd-row offset hex grid (odd rows shifted +x).
// Each plot has exactly 6 neighbours, NOT the 8 that |dx|<=1 && |dy|<=1 admits:
//   dy==0            : E/W            -> dx in {+1,-1}
//   dy==+/-1, ay even: NW/SW,NE?/SE? -> dx in { 0,-1}
//   dy==+/-1, ay odd : ...           -> dx in { 0,+1}
// The two "wrong-parity" diagonals (e.g. (6,4)->(7,3): ay=4 even, dx=+1,dy=-1)
// are NOT hex neighbours, yet the old |dx|,|dy|<=1 guard let them through.  That
// is how an off-by-one-row garbage coord read during the post-load unstable
// window slipped into a written-back route.  Rejecting it forces the solver
// through the real neighbour instead.
// PARITY CAUTION: if the (ay&1) direction is inverted, every diagonal neighbour
// is dropped and all diagonal rescues decline (loud, not silent).  Verify on a
// map whose correct rescue path contains diagonal steps (Portugal harbor rings)
// before trusting this on diagonal routes.
static inline bool hex_adjacent(int ax, int ay, int bx, int by) {
    int dx = bx - ax, dy = by - ay;
    if (dy == 0) return dx == 1 || dx == -1;          // E / W
    if (dy == 1 || dy == -1) {
        int diag = (ay & 1) ? 1 : -1;                 // even row: {0,-1}; odd row: {0,+1}
        return dx == 0 || dx == diag;
    }
    return false;
}

// XP2 build 26595377. Mirror the plot -> TradeEmbark district -> owning
// city lookup used by the trade range callback. City ownership is per city,
// not per player. A water tile alone never establishes a harbor.
static trade::Tile endpoint_tile(int x, int y, int ox, int oy, int tx, int ty) {
    using Tile = trade::Tile;
    using Getter = uintptr_t (*)(uintptr_t);
    using Lookup = uintptr_t (*)(uintptr_t, const int*);
    struct DistrictRef { int16_t player, kind; int32_t id; };
    static_assert(sizeof(DistrictRef)==8);
    const auto world = reinterpret_cast<uintptr_t (*)()>(base + 0x44d40)();
    if (!world) return Tile::other;
    const int xy[] = {x,y};
    const auto plot = (*reinterpret_cast<Lookup**>(world))[0x50/8](world,xy);
    if (!plot) return Tile::other;
    const auto data = (*reinterpret_cast<Getter**>(plot))[0x30/8](plot);
    if (!data) return Tile::other;
    const bool water = reinterpret_cast<bool (*)(uintptr_t)>(base + 0x60820)(plot);
    const DistrictRef ref{*reinterpret_cast<int8_t*>(data+0x1c), 3,
                          *reinterpret_cast<int32_t*>(data+0x10)};
    if (ref.id == -1) return water ? Tile::other : Tile::inland;
    if (ref.player < 0 || ref.player >= 65) return Tile::other;
    const auto district = reinterpret_cast<uintptr_t (*)(const DistrictRef*)>(
        base + 0x43030)(&ref);
    if (!district) return Tile::other;
    const auto info = reinterpret_cast<Getter>(base + 0x1916c0)(district);
    if (!info) return Tile::other;
    if (!(*reinterpret_cast<uint8_t*>(info+0xe1) & 0x80))
        return water ? Tile::other : Tile::inland;
    if (!water) return Tile::other; // excludes city centers and trading posts
    const auto city = reinterpret_cast<Getter>(base + 0x191570)(district);
    if (!city) return Tile::other;
    const int cx = *reinterpret_cast<int*>(city+0xc0);
    const int cy = *reinterpret_cast<int*>(city+0xc4);
    if (cx==ox && cy==oy) return Tile::origin_port;
    if (cx==tx && cy==ty) return Tile::destination_port;
    return Tile::other;
}

// --- Multi-label solver (PHASE 3) ------------------------------------------
// Port of solve() in solver_pipeline_offline.py.  Dijkstra keyed on cost; keeps
// a Pareto front of (cost, range) per node (a label is dominated iff some kept
// (c,r) has c<=cost and r>=range).  Expands each surviving label via the engine
// oracle.  On success writes the predecessor chain into the node array, points
// [ctx+0x108] at the target node and returns 1.  Returns 0 (decline) otherwise.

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

    auto neighbours = [&](int idx, int left, std::vector<trade::Edge>& edges) {
        HarvestEntry kids[HARVEST_MAX];
        uintptr_t node = node_at(idx);
        if (!node) return;
        int n = expand(ctx, node, left, kids, HARVEST_MAX,
                       table, width, height, idx % width, idx / width);
        for (int i = 0; i < n; i++) {
            int crange = kids[i].range;
            if (crange < 0) continue;
            uintptr_t cnode = kids[i].node;
            int cx = *(uint16_t*)(cnode + NODE_X), cy = *(uint16_t*)(cnode + NODE_Y);
            if (cx < 0 || cy < 0 || cx >= width || cy >= height) continue;
            // Reject a harvested child that is not a hex neighbour of its parent.
            // In the unstable window right after a save-load the node table can
            // momentarily read garbage coords; without this an impossible "child"
            // (e.g. (11,10) off (6,10), or an off-by-one-row (7,3) off (6,4))
            // produces a bent path the game then caches as a broken route.  A
            // true hex neighbour passes hex_adjacent(), so this never drops a
            // legitimate child; it does drop the wrong-parity diagonals that the
            // old |dx|,|dy|<=1 guard admitted.
            {
                int px = idx % width, py = idx / width;
                if (!hex_adjacent(px, py, cx, cy)) {
                    // Always log: fires only on garbage (a non-hex "neighbour"),
                    // so it is rare and high-signal even in quiet mode.
                    logmsg("   reject non-hex child (%d,%d) off (%d,%d)\n", cx, cy, px, py);
                    continue;
                }
            }
            int cidx = cy * width + cx;
            // Coordinate self-consistency (root-cause guard for the post-load
            // unstable window): the node the oracle handed us (cnode) must be the
            // very node the table holds at (cx,cy).  When a node's stored (x,y) is
            // misread a row low -- the (7,4)-read-as-(7,3) glitch -- cnode is the
            // (7,4) node but node_at((7,3)) addresses a different slot, so they
            // differ and we drop the misread child instead of routing through a
            // phantom tile.  In a settled table the oracle's child for (cx,cy) IS
            // node_at(cidx), so this never drops a legitimate child.  Parity-free.
            if (node_at(cidx) != cnode) {
                logmsg("   reject inconsistent child (%d,%d) off (%d,%d) "
                       "(cnode=%p table=%p)\n", cx, cy, idx % width, idx / width,
                       (void*)cnode, (void*)node_at(cidx));
                continue;
            }
            edges.push_back({cidx, kids[i].cost, crange});
        }
    };
    std::vector<trade::Label> labels;
    int best = trade::solve(N, origin_idx, target_idx, init_range, neighbours, labels);
    // Match the XP2 Portuguese international range profile, not normal
    // domestic routes. Keep all original distance settings intact.
    bool harbor_retry = false;
    if (best == -1 && !*reinterpret_cast<uint8_t*>(ctx+0x1a2) &&
        *reinterpret_cast<int*>(ctx+0x1a4)==3 && *reinterpret_cast<int*>(ctx+0x1a8)==3 &&
        *reinterpret_cast<int*>(ctx+0x1ac)>=45 && *reinterpret_cast<int*>(ctx+0x1b0)==3 &&
        init_range==3*256) {
        // Only inspect reached tiles near the endpoints. Keep the cache local
        // to one search so reassignment of harbor ownership is visible.
        std::vector<int8_t> cache(N,-1);
        auto classify = [&](int i) {
            if (i==origin_idx || i==target_idx) return trade::Tile::other;
            const int x=i%width, y=i/width;
            if ((abs(x-ox)>3 || abs(y-oy)>3) && (abs(x-tx)>3 || abs(y-ty)>3))
                return trade::Tile::other;
            if (cache[i]<0) cache[i]=static_cast<int8_t>(endpoint_tile(x,y,ox,oy,tx,ty));
            return static_cast<trade::Tile>(cache[i]);
        };
        best = trade::solve_harbors(N,origin_idx,target_idx,init_range,neighbours,classify,labels);
        harbor_retry = best>=0;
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
    // is a true hex neighbour, and enough steps to span origin->target (each move
    // changes x,y by <=1, so moves >= max(|dx|,|dy|)).  Never writes back an
    // impossible path, including the wrong-parity diagonals the old check missed.
    for (int i = 0; i + 1 < steps; i++) {
        int ax = chain[i] % width, ay = chain[i] / width;
        int bx = chain[i + 1] % width, by = chain[i + 1] / width;
        if (!hex_adjacent(ax, ay, bx, by)) {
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

    // During the unstable window right after a save-load the node column table
    // can be only partially initialised, so a column pointer reads back null and
    // node_at() returns 0 -- a write-back would then store through address 0x0
    // (seen as an access violation while loading a save).  The old build dodged
    // this only because its watchdog had not re-applied the patch yet during
    // that window; the on-disk patch is always live, so guard it explicitly:
    // if ANY node on the chain is not backed by a real node, decline (hand back
    // the engine's own failure) rather than writing through null.  A later query
    // on a settled table rescues normally.
    for (int i = 0; i < steps; i++) {
        if (!node_at(chain[i])) {
            logmsg("   NULL NODE (%d,%d) (unstable load window?) -> declining\n",
                   chain[i] % width, chain[i] / width);
            return 0;
        }
    }

    // Confirmed-good path.  Record it for the periodic summary (always), and log
    // it once as proof-of-work even in quiet mode, then only at level>=1.
    g_last_ox = ox; g_last_oy = oy; g_last_tx = tx; g_last_ty = ty; g_last_steps = steps;
    int lvl = live_loglevel();
    bool proof = !g_first_ok_logged;
    if (harbor_retry) logmsg("harbor: endpoint transfer (%d,%d)->(%d,%d)\n",ox,oy,tx,ty);
    if (lvl >= 1 || proof || harbor_retry) {
        g_first_ok_logged = true;
        logmsg("solve: OK (%d,%d)->(%d,%d) cost=%d steps=%d labels=%zu route=%016llx%s\n",
               ox, oy, tx, ty, labels[best].cost, steps, labels.size(),
               (unsigned long long)trade::route_id(labels, best, width),
               (proof && lvl < 1) ? "  [first rescue; quiet hereafter]" : "");
        char buf[512]; int p = 0;
        for (int i = 0; i < steps && p < 460; i++) {
            int idx = chain[i];
            p += snprintf(buf + p, sizeof(buf) - p, "(%d,%d)", idx % width, idx / width);
        }
        logmsg("   path: %s\n", buf);
    }

    // Write the predecessor chain.
    for (int lid = best; lid != -1; lid = labels[lid].parent) {
        trade::Label& L = labels[lid];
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
    // Early-out if the target column is not populated yet: during the unstable
    // window right after a save-load the table is only partially built, and
    // there is no point driving the solver (CreateChildren) over it.  The
    // write-back is guarded too (see solve_and_writeback), this just avoids the
    // work and narrows the exposure.
    if (!*(uintptr_t*)(table + 8 * (uintptr_t)tx)) return 0;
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

// --- Lazy wiring -----------------------------------------------------------
// Wire the DLL's pointers to the live GameCore.  Done on the FIRST trade query,
// NOT in DllMain: the injector may load us at the main menu, before
// GameCore_XP2_FinalRelease.dll even exists in the process (it loads when a
// Gathering Storm game starts).  By the time the baked cave stub tail-jumps
// into wrapper_fn we are inside a trade query, so GameCore is guaranteed loaded
// and its cave mapped.  Idempotent; the stub sets the cave's wrapper_ptr itself.
static void ensure_wired() {
    if (g_wired) return;
    HMODULE hmod = GetModuleHandleA(TARGET_DLL);
    if (!hmod) return;                  // not loaded yet (should not happen here)
    base = (uintptr_t)hmod;
    uint8_t* cave = (uint8_t*)(base + CAVE_RVA);
    g_oracle_mode   = (volatile uint8_t*)(cave + OFF_ORACLE_MODE);
    g_harvest_count = (volatile int32_t*)(cave + OFF_HARVEST_COUNT);
    g_harvest_buf   = (HarvestEntry*)(cave + OFF_HARVEST_BUF);
    create_children       = (createchildren_t)(base + CREATE_CHILDREN);
    original_generatepath = (generatepath_t)(base + SEARCH_FN);  // set last: wrapper reads it
    g_active = true;
    g_wired  = 1;
    logmsg("OK: TradeFix wired (on-disk patch; base=%p cave+0x%llX; no watchdog)\n",
           (void*)base, (unsigned long long)CAVE_RVA);
}

// --- C++ wrapper that the cave stub tail-jumps into ------------------------
extern "C" __declspec(dllexport) __attribute__((ms_abi))
int wrapper_fn(uintptr_t ctx, int ox, int oy, int tx, int ty, int a6, char a7) {
    ensure_wired();
    if (!original_generatepath) return 0;   // could not wire -> safe NO_PATH, never deref null
    g_calls++;
    int r = original_generatepath(ctx, ox, oy, tx, ty, a6, a7);
    // Diagnostic: log every long-haul (trade-corridor) GeneratePath call always-on
    // so we can see whether an active route's GetTradeRoutePath actually reaches
    // GeneratePath or is served from the precomputed trade graph (GetPathToCity)
    // and never gets here.  Local/short calls stay verbose-only to limit volume.
    {
        int dxx = tx - ox, dyy = ty - oy;
        if (dxx < 0) dxx = -dxx;
        if (dyy < 0) dyy = -dyy;
        if (dxx + dyy >= 4)
            logmsg("GP (%d,%d)->(%d,%d) r=%d %s\n", ox, oy, tx, ty, r,
                   gp_ok(r) ? "ok" : "FAIL");
        else
            vlog(2, "GP (%d,%d)->(%d,%d) r=%d\n", ox, oy, tx, ty, r);
    }
    if (gp_ok(r)) return r;            // original succeeded — untouched
    g_fail++;
    int rr = rescue_handler(ctx);
    if (rr) { g_rescue_ok++; return rr; }  // rr==1 -> al==1 (success to engine)
    return r;                          // declined: keep engine's failure (al==0)
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        // Only ever operate inside the game.  The launcher injector has been
        // observed to end up with this DLL mapped into itself (cause unclear;
        // injector.cpp only ever injects into the game) -- there GameCore is
        // absent.  If we are not in the game process, refuse: returning FALSE
        // here unloads us immediately (no DETACH runs), so a stray wrong-process
        // injection is a harmless no-op and never holds the file.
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
        logmsg("--- TradeFix V4.0.0 (solver, on-disk patch) loaded --- log=%s"
               " (wiring deferred to first trade query)\n",
               g_loglevel == 2 ? "verbose" : g_loglevel == 1 ? "normal" : "quiet");
        // Do NOT wire here: we may be injected at the main menu, before
        // GameCore_XP2_FinalRelease.dll is even loaded (it loads when a
        // Gathering Storm game starts).  The file patch does the interception;
        // ensure_wired() wires our pointers on the first trade query, when
        // GameCore is guaranteed present.  No thread, no watchdog.
    } else if (reason == DLL_PROCESS_DETACH) {
        // On an explicit FreeLibrary (not process teardown) our code is about to
        // be unmapped; clear the cached pointer so the baked stub re-resolves
        // and, finding us gone, cleanly falls back to the original GeneratePath
        // instead of jumping into freed memory.  During process teardown
        // (lpReserved != NULL) the image is going away anyway, so skip it.
        if (!lpReserved && g_active) {
            *(volatile uintptr_t*)(base + CAVE_RVA + OFF_WRAPPER_PTR) = 0;
            logmsg("--- TradeFix V4.0.0 unloaded (wrapper_ptr cleared) ---\n");
        }
        logmsg("stats: calls=%ld fails=%ld rescue_ok=%ld declined=%ld\n",
               g_calls, g_fail, g_rescue_ok, g_fail - g_rescue_ok);
        if (logfp) { fclose(logfp); logfp = nullptr; }
    }
    return TRUE;
}
