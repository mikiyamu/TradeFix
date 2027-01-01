#include "log.hpp"
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <string>

static HANDLE open_log() {
    wchar_t root[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    if (!n || n >= MAX_PATH) return INVALID_HANDLE_VALUE;
    for (const wchar_t* game : {L"Sid Meier's Civilization VI",
                                L"Sid Meier's Civilization VI (Epic)"}) {
        const std::wstring path =
            std::wstring(root) + L"\\Firaxis Games\\" + game + L"\\Logs\\TradeFixV5.log";
        const HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) return file;
    }
    return INVALID_HANDLE_VALUE;
}

void log_line(const char* format, ...) {
    char text[1024];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = std::snprintf(text, sizeof text, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    const int body = std::vsnprintf(text + n, sizeof text - n - 2, format, args);
    va_end(args);
    if (body < 0) return;
    n += body < (int)sizeof text - n - 2 ? body : (int)sizeof text - n - 3;
    text[n++] = '\r';
    text[n++] = '\n';
    // Opened per line: lines are rare, and the handle can never outlive the DLL.
    const HANDLE file = open_log();
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(file, text, n, &written, nullptr);  // one append, so threads do not mix lines
    CloseHandle(file);
}
