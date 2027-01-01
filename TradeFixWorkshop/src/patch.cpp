#include "patch.hpp"
#include "game.hpp"
#include "log.hpp"
#include "rescue.hpp"
#include <cstring>
#include <vector>

namespace {
unsigned char* patched;  // the core we changed, if any

bool write(unsigned char* to, const void* bytes, std::size_t size) {
    DWORD before;
    if (!VirtualProtect(to, size, PAGE_EXECUTE_READWRITE, &before)) return false;
    std::memcpy(to, bytes, size);
    VirtualProtect(to, size, before, &before);
    FlushInstructionCache(GetCurrentProcess(), to, size);
    return true;
}

bool known_header(const unsigned char* core) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(core);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(core + dos->e_lfanew);
    return dos->e_magic == IMAGE_DOS_SIGNATURE && nt->Signature == IMAGE_NT_SIGNATURE &&
           nt->FileHeader.TimeDateStamp == game::kTimestamp &&
           nt->OptionalHeader.SizeOfImage >= game::kChecked[2].end;
}

// Compares all code the fix relies on, treating the edits of V4 as if undone.
bool known_code(const unsigned char* core, bool& has_v4) {
    std::uint64_t hash = 14695981039346656037ULL;  // FNV-1a
    for (const auto& range : game::kChecked) {
        std::vector<unsigned char> code(core + range.begin, core + range.end);
        for (const auto& edit : game::kV4Edits) {
            if (edit.at < range.begin || edit.at >= range.end) continue;
            unsigned char* const at = &code[edit.at - range.begin];
            if (std::memcmp(at, edit.v4, sizeof edit.v4)) continue;
            std::memcpy(at, edit.original, sizeof edit.original);
            has_v4 = true;
        }
        for (unsigned char byte : code) hash = (hash ^ byte) * 1099511628211ULL;
    }
    return hash == game::kCheckedHash;
}

bool write_calls(unsigned char* core, std::uint32_t to) {
    for (std::uint32_t at : game::kTradeCalls) {
        const std::int32_t distance = (std::int32_t)(to - (at + 5));
        if (!write(core + at + 1, &distance, 4)) return false;
    }
    return true;
}
}  // namespace

bool patch_install(HMODULE module) {
    unsigned char* const core = reinterpret_cast<unsigned char*>(module);
    if (patched) return patched == core;
    bool has_v4 = false;
    if (!known_header(core) || !known_code(core, has_v4)) {
        log_line("inactive: this GameCore is not the version TradeFix was made for, "
                 "trade routes work as in the original game");
        return false;
    }
    if (has_v4) {
        for (const auto& edit : game::kV4Edits)
            if (!write(core + edit.at, edit.original, sizeof edit.original)) return false;
        log_line("note: the core on disk still has the TradeFix V4 patch, using V5 instead");
    }
    // mov rax, rescue_generate_path; jmp rax
    unsigned char jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
    static_assert(sizeof jump <= game::kPaddingSize);
    const auto handler = &rescue_generate_path;
    std::memcpy(jump + 2, &handler, sizeof handler);
    rescue_attach(core);
    patched = core;
    if (!write(core + game::kPadding, jump, sizeof jump) || !write_calls(core, game::kPadding)) {
        log_line("inactive: Windows refused the change (error %lu)", GetLastError());
        patch_remove();
        return false;
    }
    log_line("active: trade route fix is on");
    return true;
}

void patch_remove() {
    if (!patched) return;
    if (reinterpret_cast<unsigned char*>(GetModuleHandleW(game::kCoreName)) != patched) {
        patched = nullptr;  // the core went away first, nothing to restore
        return;
    }
    unsigned char padding[game::kPaddingSize];
    std::memset(padding, 0xCC, sizeof padding);
    write_calls(patched, game::kGeneratePath);
    write(patched + game::kPadding, padding, sizeof padding);
    patched = nullptr;
    rescue_log_statistics();
}
