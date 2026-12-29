// V4-dev DLL hook for Civ6 trade route pathfinding fix — solver-integration branch.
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
        int n = expand(ctx, node, left, kids, HARVEST_MAX);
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
                int px = idx % width, py = idx / width;
                int dx = cx - px, dy = cy - py;
                if (dx < -1 || dx > 1 || dy < -1 || dy > 1) continue;
            }
            int cidx = cy * width + cx;
            edges.push_back({cidx, kids[i].cost, crange});
        }
    };
    std::vector<trade::Label> labels;
    int best = trade::solve(N, origin_idx, target_idx, init_range, neighbours, labels);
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
    bool proof = !g_first_ok_logged;
    if (g_loglevel >= 1 || proof) {
        g_first_ok_logged = true;
        logmsg("solve: OK (%d,%d)->(%d,%d) cost=%d steps=%d labels=%zu route=%016llx%s\n",
               ox, oy, tx, ty, labels[best].cost, steps, labels.size(),
               (unsigned long long)trade::route_id(labels, best, width),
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
    vlog(2, "GP (%d,%d)->(%d,%d) r=%d\n", ox, oy, tx, ty, r);   // per-call: verbose only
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
        logmsg("--- TradeFix V4-dev (solver, on-disk patch) loaded --- log=%s"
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
            logmsg("--- TradeFix V4-dev unloaded (wrapper_ptr cleared) ---\n");
        }
        logmsg("stats: calls=%ld fails=%ld rescue_ok=%ld declined=%ld\n",
               g_calls, g_fail, g_rescue_ok, g_fail - g_rescue_ok);
        if (logfp) { fclose(logfp); logfp = nullptr; }
    }
    return TRUE;
}
