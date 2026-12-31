#pragma once

#include <windows.h>

namespace s4 {

// Lazily loads the real System32\dxgi.dll outside DllMain and resolves all exports.
bool EnsureRealDxgiLoaded();
void UnloadRealDxgi();

} // namespace s4
