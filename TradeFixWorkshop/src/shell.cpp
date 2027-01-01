// The DLL the game loads as the Gathering Storm core (Config/TradeFixV5_GameCore.sql).
// It loads the real core from the game folder, applies the fix to it in memory and
// passes everything on. The game unloads and loads its core again for every new or
// loaded game, which brings us back here each time.
#include "log.hpp"
#include "patch.hpp"
#include "game.hpp"
#include <string>

namespace {
using Create = void* (*)(void*, void*, void*, void*);
using Destroy = void* (*)(void*, void*, void*, void*);
HMODULE core;
Create create;
Destroy destroy;

// <game>\Base\Binaries\Win64Steam\CivilizationVI.exe -> <game>\DLC\Expansion2\...
std::wstring core_path() {
    std::wstring folder(32768, L'\0');
    folder.resize(GetModuleFileNameW(nullptr, &folder[0], (DWORD)folder.size()));
    for (std::size_t end; (end = folder.find_last_of(L'\\')) != std::wstring::npos;) {
        folder.resize(end);
        const std::wstring path = folder + L"\\DLC\\Expansion2\\Binaries\\Win64\\" + game::kCoreName;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
    }
    return {};
}

bool load_core() {
    const std::wstring path = core_path();
    if (!path.empty()) core = LoadLibraryW(path.c_str());
    const DWORD error = GetLastError();
    if (core) {
        create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(core, "DllCreateGameContext")));
        destroy = reinterpret_cast<Destroy>(reinterpret_cast<void*>(GetProcAddress(core, "DllDestroyGameContext")));
        if (create && destroy) return true;
        FreeLibrary(core);
        core = nullptr;
    }
    log_line("error: cannot load the game's own GameCore (error %lu)", error);
    MessageBoxW(nullptr,
                L"TradeFix 找不到或无法加载游戏自带的 GameCore_XP2_FinalRelease.dll。\n"
                L"请在 Steam 中验证游戏文件，或在“额外内容”里停用 TradeFix。\n\n"
                L"TradeFix cannot load the game's own GameCore_XP2_FinalRelease.dll.\n"
                L"Verify the game files in Steam, or disable TradeFix in Additional Content.",
                L"TradeFix", MB_OK | MB_ICONERROR);
    return false;
}
}  // namespace

extern "C" __declspec(dllexport) void* DllCreateGameContext(void* a, void* b, void* c, void* d) {
    if (!core) {
        if (!load_core()) return nullptr;
        patch_install(core);
    }
    return create(a, b, c, d);
}

extern "C" __declspec(dllexport) void* DllDestroyGameContext(void* a, void* b, void* c, void* d) {
    if (!core) return nullptr;
    void* const result = destroy(a, b, c, d);
    patch_remove();
    FreeLibrary(core);
    core = nullptr;
    return result;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID process_ends) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(self);
    // Unloaded without DllDestroyGameContext: never leave a jump into freed memory.
    if (reason == DLL_PROCESS_DETACH && !process_ends) patch_remove();
    return TRUE;
}
