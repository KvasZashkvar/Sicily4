#include "dxgi_proxy.h"
#include "engine.h"

#include <windows.h>

namespace {

DWORD WINAPI InitWorkerThread(LPVOID) {
    s4::EngineInit();
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        HANDLE th = CreateThread(nullptr, 0, InitWorkerThread, nullptr, 0, nullptr);
        if (th) {
            CloseHandle(th);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        s4::EngineShutdown();
        s4::UnloadRealDxgi();
    }
    return TRUE;
}
