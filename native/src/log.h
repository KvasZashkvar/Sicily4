#pragma once

namespace s4 {

void LogInit();
void LogShutdown();
void Log(const char* fmt, ...);

} // namespace s4
