// The same fix as a GameCore plugin of Civ6DllLoader. When that loader is installed
// (some other Workshop mods bring it) it loads the game's own core itself and skips
// shell.cpp, so the fix has to come in through its plugin interface.
// Interface: https://github.com/sociometry/Civ6DllLoader, docs/ARCHITECTURE.md 3.2-3.4.
#include "game.hpp"
#include "log.hpp"
#include "patch.hpp"

namespace {
struct HookContext {
    std::uint32_t size, version;
    void* (*query)(const char*);
};
constexpr std::uint32_t kGameCorePlugin = 2, kInterfaceVersion = 1;
}  // namespace

extern "C" __declspec(dllexport) std::uint64_t Civ6PluginKind() {
    return kGameCorePlugin | (std::uint64_t)kInterfaceVersion << 32;
}

extern "C" __declspec(dllexport) int OnLoad(const HookContext* context) {
    if (!context || context->size < sizeof *context || context->version != kInterfaceVersion) {
        log_line("inactive: this version of Civ6DllLoader is not supported");
        return 0;
    }
    const HMODULE core = GetModuleHandleW(game::kCoreName);
    return core && patch_install(core);
}

extern "C" __declspec(dllexport) void OnUnload() { patch_remove(); }

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID process_ends) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(self);
    if (reason == DLL_PROCESS_DETACH && !process_ends) patch_remove();
    return TRUE;
}
