#pragma once
#include <cstdint>

// Called in place of the engine's GeneratePath by the two trade-route callers.
// Runs the original search first and only steps in when that finds nothing.
void rescue_attach(unsigned char* core);
int rescue_generate_path(void* search, int from_x, int from_y, int to_x, int to_y,
                         int flags, char keep_lists);
void rescue_log_statistics();
