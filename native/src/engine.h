#pragma once

namespace s4 {

// Starts background initialization (pattern scan, lua_pcall detour, UDP bridge).
// Must be called from a worker thread, NOT inside DllMain.
void EngineInit();
void EngineShutdown();

} // namespace s4
