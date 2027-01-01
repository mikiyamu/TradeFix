#pragma once
#include <windows.h>

// Redirects the trade-route searches of a loaded Gathering Storm core to the fix, in
// memory only. Returns false, with a line in the log, when this is not the exact core
// the fix was written for. That core then runs unchanged.
bool patch_install(HMODULE core);

// Puts the original bytes back. Call before the core or this DLL is unloaded.
void patch_remove();
