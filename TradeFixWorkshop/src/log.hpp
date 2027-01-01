#pragma once
// One line per call, appended to TradeFixV5.log in the game's own log folder.
void log_line(const char* format, ...) __attribute__((format(printf, 1, 2)));
