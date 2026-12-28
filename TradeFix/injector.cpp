// injector.exe — auto-inject TradeFix.dll into Civilization VI (no Python).
//
// Use as a Steam launch option (one-time setup):
//     "D:\...\TradeFix\injector.exe" %command%
// Steam then runs: injector.exe <game launch command>.  The injector launches
// that command, waits for GameCore_XP2_FinalRelease.dll to load, injects
// TradeFix.dll (found next to this exe), and stays alive until the game exits
// (so Steam's "running" state and overlay behave normally).
//
// Manual mode (game already running, or you start it yourself):
//     injector.exe --wait
// It finds the running Civilization VI process, injects once, and exits.
//
// Injection timing is not critical: TradeFix's watchdog re-applies the patch on
// every save-load, so a single successful injection per game session is enough.
//
// Build (MinGW-w64; -mwindows = no console window during the whole session):
//     g++ -std=c++17 -O2 -s -mwindows injector.cpp -o injector.exe
//
// Diagnostics go to injector.log next to this exe (there is no console).

#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cctype>

static const char* TRADEFIX_DLL_NAME = "TradeFix.dll";
static const char* GAMECORE_DLL      = "GameCore_XP2_FinalRelease.dll";

static FILE* g_log = nullptr;
static void logln(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

// Directory this exe lives in (with trailing backslash), e.g. D:\...\TradeFix\ .
static std::string exe_dir() {
    char buf[MAX_PATH]; GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string s(buf);
    size_t slash = s.find_last_of('\\');
    return (slash == std::string::npos) ? std::string() : s.substr(0, slash + 1);
}

// Find a running process whose exe name contains "civilizationvi" (catches
// CivilizationVI_DX12.exe / CivilizationVI_DX11.exe / the launcher's child).
static DWORD find_civ6() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 pe{}; pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32First(snap, &pe)) {
        do {
            std::string name = pe.szExeFile;
            for (char& c : name) c = (char)tolower((unsigned char)c);
            if (name.find("civilizationvi") != std::string::npos) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool module_loaded(DWORD pid, const char* dll_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32 me{}; me.dwSize = sizeof(me);
    bool found = false;
    if (Module32First(snap, &me)) {
        do {
            if (_stricmp(me.szModule, dll_name) == 0) { found = true; break; }
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

// Classic CreateRemoteThread(LoadLibraryA) injection. Returns true on success.
static bool inject(DWORD pid, const std::string& dll_path) {
    HANDLE hp = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hp) { logln("OpenProcess failed (%lu)", GetLastError()); return false; }
    bool ok = false;
    size_t n = dll_path.size() + 1;
    void* rm = VirtualAllocEx(hp, nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (rm) {
        SIZE_T wrote = 0;
        if (WriteProcessMemory(hp, rm, dll_path.c_str(), n, &wrote) && wrote == n) {
            HMODULE hk = GetModuleHandleA("kernel32.dll");
            auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(hk, "LoadLibraryA");
            HANDLE ht = CreateRemoteThread(hp, nullptr, 0, load, rm, 0, nullptr);
            if (ht) {
                WaitForSingleObject(ht, 15000);
                DWORD code = 0; GetExitCodeThread(ht, &code);   // HMODULE low 32 bits
                ok = (code != 0);
                CloseHandle(ht);
            } else logln("CreateRemoteThread failed (%lu)", GetLastError());
        } else logln("WriteProcessMemory failed (%lu)", GetLastError());
        VirtualFreeEx(hp, rm, 0, MEM_RELEASE);
    } else logln("VirtualAllocEx failed (%lu)", GetLastError());
    CloseHandle(hp);
    return ok;
}

// Return the command line with our own argv[0] stripped, preserving the rest
// verbatim (so the game's own quoting/args survive). Respects a quoted argv[0].
static std::wstring strip_self(const std::wstring& full) {
    size_t i = 0, n = full.size();
    while (i < n && (full[i] == L' ' || full[i] == L'\t')) i++;
    if (i < n && full[i] == L'"') {                 // quoted exe path
        i++; while (i < n && full[i] != L'"') i++;
        if (i < n) i++;                              // skip closing quote
    } else {
        while (i < n && full[i] != L' ' && full[i] != L'\t') i++;
    }
    while (i < n && (full[i] == L' ' || full[i] == L'\t')) i++;
    return full.substr(i);
}

// Directory of the game exe named at the start of `cmd` (for CWD), or "".
static std::wstring cmd_exe_dir(const std::wstring& cmd) {
    size_t i = 0, n = cmd.size(); std::wstring exe;
    while (i < n && (cmd[i] == L' ' || cmd[i] == L'\t')) i++;
    if (i < n && cmd[i] == L'"') { i++; while (i < n && cmd[i] != L'"') exe += cmd[i++]; }
    else { while (i < n && cmd[i] != L' ' && cmd[i] != L'\t') exe += cmd[i++]; }
    size_t slash = exe.find_last_of(L'\\');
    return (slash == std::wstring::npos) ? std::wstring() : exe.substr(0, slash);
}

int main() {
    std::string dir = exe_dir();
    g_log = fopen((dir + "injector.log").c_str(), "w");
    logln("--- TradeFix injector ---");

    std::string dll = dir + TRADEFIX_DLL_NAME;
    if (GetFileAttributesA(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        logln("ERROR: %s not found next to injector.exe", dll.c_str());
        return 1;
    }

    // Parse the command line: everything after our own exe name is the game
    // launch command (Steam %command%), unless it is just "--wait".
    std::wstring rest = strip_self(GetCommandLineW());
    bool wait_only = (rest == L"--wait" || rest.rfind(L"--wait", 0) == 0);
    bool launched = false;

    if (!wait_only && !rest.empty()) {
        std::wstring cwd = cmd_exe_dir(rest);
        std::wstring mutableCmd = rest;              // CreateProcessW may modify it
        STARTUPINFOW si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        logln("launching game command...");
        if (CreateProcessW(nullptr, &mutableCmd[0], nullptr, nullptr, FALSE, 0,
                           nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
            launched = true;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);                // we wait on the game PID, not this
        } else {
            logln("CreateProcess failed (%lu) — will still try to find a running game", GetLastError());
        }
    } else {
        logln("manual mode: waiting for a running Civilization VI");
    }

    // Wait for the Civ6 process (up to 180s; a launcher dialog can delay it).
    DWORD pid = 0;
    for (int i = 0; i < 180 && !pid; i++) { pid = find_civ6(); if (!pid) Sleep(1000); }
    if (!pid) { logln("ERROR: Civilization VI process not found"); return 1; }
    logln("found Civ6 PID %lu", pid);

    if (module_loaded(pid, TRADEFIX_DLL_NAME)) {
        logln("TradeFix.dll already loaded — nothing to do");
    } else {
        // Wait for GameCore to load (its code is what we patch).
        logln("waiting for %s ...", GAMECORE_DLL);
        bool gc = false;
        for (int i = 0; i < 300; i++) {
            if (module_loaded(pid, GAMECORE_DLL)) { gc = true; break; }
            if (find_civ6() != pid) { logln("game exited before GameCore loaded"); return 1; }
            Sleep(1000);
        }
        if (!gc) { logln("ERROR: %s not loaded after 300s", GAMECORE_DLL); return 1; }
        Sleep(2000);                                  // let GameCore finish init
        logln("injecting %s ...", dll.c_str());
        if (inject(pid, dll)) logln("injected OK (watchdog now keeps the patch alive)");
        else { logln("ERROR: injection failed"); return 1; }
    }

    // If we launched the game, stay alive until it exits so Steam is happy.
    if (launched) {
        HANDLE hg = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (hg) { logln("waiting for game to exit..."); WaitForSingleObject(hg, INFINITE); CloseHandle(hg); }
        logln("game exited");
    }
    return 0;
}
