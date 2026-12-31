#include "dxgi_proxy.h"
#include "log.h"

#include <cstdint>

namespace s4 {

namespace {

using GenericDxgiFn = intptr_t(__stdcall*)(
    uintptr_t, uintptr_t, uintptr_t, uintptr_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t);

INIT_ONCE g_dxgiInitOnce = INIT_ONCE_STATIC_INIT;
HMODULE g_realDxgi = nullptr;

#define DXGI_EXPORT_LIST(X) \
    X(ApplyCompatResolutionQuirking) \
    X(CompatString) \
    X(CompatValue) \
    X(CreateDXGIFactory) \
    X(CreateDXGIFactory1) \
    X(CreateDXGIFactory2) \
    X(DXGID3D10CreateDevice) \
    X(DXGID3D10CreateLayeredDevice) \
    X(DXGID3D10GetLayeredDeviceSize) \
    X(DXGID3D10RegisterLayers) \
    X(DXGIDeclareAdapterRemovalSupport) \
    X(DXGIDisableVBlankVirtualization) \
    X(DXGIDumpJournal) \
    X(DXGIGetDebugInterface1) \
    X(DXGIReportAdapterConfiguration) \
    X(PIXBeginCapture) \
    X(PIXEndCapture) \
    X(PIXGetCaptureState) \
    X(SetAppCompatStringPointer) \
    X(UpdateHMDEmulationStatus)

struct RealDxgiTable {
#define DECL_FIELD(name) GenericDxgiFn p_##name = nullptr;
    DXGI_EXPORT_LIST(DECL_FIELD)
#undef DECL_FIELD
};

RealDxgiTable g_fn{};

BOOL CALLBACK InitRealDxgiCallback(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysDir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len == 0 || len + 12 >= MAX_PATH) {
        Log("dxgi proxy: GetSystemDirectoryW failed (err=%lu)", GetLastError());
        return TRUE;
    }

    wchar_t fullPath[MAX_PATH] = {};
    lstrcpynW(fullPath, sysDir, MAX_PATH);
    if (fullPath[len - 1] != L'\\') {
        lstrcatW(fullPath, L"\\");
    }
    lstrcatW(fullPath, L"dxgi.dll");

    g_realDxgi = LoadLibraryW(fullPath);
    if (!g_realDxgi) {
        Log("dxgi proxy: LoadLibraryW(System32\\dxgi.dll) failed (err=%lu)", GetLastError());
        return TRUE;
    }

    int resolvedCount = 0;
#define LOAD_FN(name) \
    g_fn.p_##name = reinterpret_cast<GenericDxgiFn>( \
        reinterpret_cast<void*>(GetProcAddress(g_realDxgi, #name))); \
    if (g_fn.p_##name) ++resolvedCount;
    DXGI_EXPORT_LIST(LOAD_FN)
#undef LOAD_FN

    Log("dxgi proxy: loaded real System32\\dxgi.dll at 0x%llX (%d/20 exports resolved)",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_realDxgi)),
        resolvedCount);
    return TRUE;
}

} // namespace

bool EnsureRealDxgiLoaded() {
    InitOnceExecuteOnce(&g_dxgiInitOnce, InitRealDxgiCallback, nullptr, nullptr);
    return g_realDxgi != nullptr;
}

void UnloadRealDxgi() {
    // Do not FreeLibrary inside DLL_PROCESS_DETACH during process exit; OS reclaims it safely.
    g_realDxgi = nullptr;
}

} // namespace s4

#define DEFINE_DXGI_PROXY(name) \
extern "C" intptr_t __stdcall name( \
    uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, \
    uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) { \
    if (!s4::EnsureRealDxgiLoaded() || !s4::g_fn.p_##name) { \
        return static_cast<intptr_t>(E_NOTIMPL); \
    } \
    return s4::g_fn.p_##name(a1, a2, a3, a4, a5, a6, a7, a8); \
}

DXGI_EXPORT_LIST(DEFINE_DXGI_PROXY)
#undef DEFINE_DXGI_PROXY
