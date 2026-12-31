#include "engine.h"
#include "log.h"
#include "pattern.h"
#include "remote_player.h"
#include "udp_bridge.h"

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace s4 {

namespace {

using lua_CFunction = int32_t(__cdecl*)(lua_State*);
using luaL_loadbuffer_t = int32_t(__cdecl*)(lua_State*, const char*, size_t, const char*, const char*);
using lua_pcall_t = int32_t(__cdecl*)(lua_State*, int32_t, int32_t, int32_t);
using lua_tostring_t = const char*(__cdecl*)(lua_State*, int32_t, uintptr_t*);
using lua_isstring_t = uint32_t(__cdecl*)(lua_State*, int32_t);
using lua_pushcclosure_t = void(__cdecl*)(lua_State*, lua_CFunction, int32_t);
using lua_setfield_t = void(__cdecl*)(lua_State*, int32_t, const char*);

constexpr int32_t kLuaGlobalsIndex = -10002;
constexpr uint64_t kTickIntervalMs = 16; // ~60 Hz game-thread tick

// Resolved engine pointers
uintptr_t g_scriptMachineManagerPtr = 0;
luaL_loadbuffer_t g_luaLoadBuffer = nullptr;
lua_pcall_t g_luaPcall = nullptr;
lua_tostring_t g_luaToString = nullptr;
lua_isstring_t g_luaIsString = nullptr;
lua_pushcclosure_t g_luaPushCClosure = nullptr;
lua_setfield_t g_luaSetField = nullptr;

// Optional entity pointers (pattern-scanned via RemotePlayerManager)
uintptr_t g_entityManagerPtr = 0;
uintptr_t g_createWrapperFn = 0;

UdpBridge g_udp;
RemotePlayerManager g_remotePlayers;
volatile LONG g_shuttingDown = 0;
bool g_detourInstalled = false;
bool g_inTick = false;
lua_State* g_registeredState = nullptr;
int g_tickFailures = 0;
bool g_loggedTickStart = false;
uint64_t g_nextTickMs = 0;
uint64_t g_nextDiagLogMs = 0;
uint64_t g_pcallCount = 0;
uint64_t g_mainStatePcallCount = 0;
uint64_t g_tickCount = 0;
uint32_t g_lastAppliedPulse = 0;
DWORD g_mainScriptThreadId = 0;

uint64_t NowMs() {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<uint64_t>((now.QuadPart * 1000ULL) / static_cast<uint64_t>(freq.QuadPart));
}

bool IsValidUserPtr(uintptr_t ptr) {
    return ptr > 0x10000ULL && ptr < 0x00007FFFFFFFFFFFULL;
}

lua_State* GetMainLuaState() {
    if (!g_scriptMachineManagerPtr) return nullptr;
    uintptr_t mgr = *reinterpret_cast<uintptr_t*>(g_scriptMachineManagerPtr);
    if (!IsValidUserPtr(mgr)) return nullptr;

    uintptr_t table = *reinterpret_cast<uintptr_t*>(mgr + 8);
    if (!IsValidUserPtr(table)) return nullptr;

    uintptr_t entries = *reinterpret_cast<uintptr_t*>(table);
    if (!IsValidUserPtr(entries)) return nullptr;

    uintptr_t machine0 = *reinterpret_cast<uintptr_t*>(entries);
    if (!IsValidUserPtr(machine0)) return nullptr;

    uintptr_t state = *reinterpret_cast<uintptr_t*>(machine0 + 0x70);
    if (!IsValidUserPtr(state)) return nullptr;

    return reinterpret_cast<lua_State*>(state);
}

// Native Lua C-function: sicily4_send("epoch status x y z dx dy seen down models state")
int32_t __cdecl LuaSicily4Send(lua_State* L) {
    if (!L || !g_luaIsString || !g_luaToString) return 0;
    if (!g_luaIsString(L, 1)) return 0;

    const char* text = g_luaToString(L, 1, nullptr);
    if (!text) return 0;

    unsigned long epoch = 0, status = 0, seen = 0, down = 0, models = 0, state = 0;
    float x = 0.f, y = 0.f, z = 0.f, dx = 0.f, dy = 0.f;
    int parsed = std::sscanf(text, "%lu %lu %f %f %f %f %f %lu %lu %lu %lu",
                             &epoch, &status, &x, &y, &z, &dx, &dy,
                             &seen, &down, &models, &state);
    if (parsed < 10) return 0;

    GamePacket pkt{};
    pkt.epoch = static_cast<uint32_t>(epoch);
    pkt.status = static_cast<uint32_t>(status);
    pkt.x = x;
    pkt.y = y;
    pkt.z = z;
    pkt.dx = dx;
    pkt.dy = dy;
    pkt.seen = static_cast<uint32_t>(seen);
    pkt.down = static_cast<uint32_t>(down);
    pkt.models = static_cast<uint16_t>(models & 0xFFFF);
    pkt.state = static_cast<uint16_t>(state & 0xFFFF);

    // Instant local firing detection via LMB when game window is foreground and holding a firearm
    if ((pkt.state & 63) > 1) {
        HWND fg = GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg && GetWindowThreadProcessId(fg, &fgPid) && fgPid == GetCurrentProcessId()) {
            if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
                pkt.state |= 64;
            }
        }
    }

    g_udp.Send(pkt);
    return 0;
}

// Native Lua C-function: coopWrapEntity(cid, ordinal) for Stage 1 compatibility
int32_t __cdecl LuaCoopWrapEntity(lua_State* L) {
    if (!L || !g_luaToString || !g_entityManagerPtr || !g_createWrapperFn) return 0;

    const char* cidText = g_luaToString(L, 1, nullptr);
    const char* ordText = g_luaToString(L, 2, nullptr);
    if (!cidText || !ordText) return 0;

    char* end = nullptr;
    unsigned long cid = std::strtoul(cidText, &end, 0);
    if (end == cidText || !end || *end != '\0' || cid > 255) return 0;

    end = nullptr;
    unsigned long ordinal = std::strtoul(ordText, &end, 10);
    if (end == ordText || !end || *end != '\0' || ordinal == 0 || ordinal > 65535) return 0;

    uintptr_t em = *reinterpret_cast<uintptr_t*>(g_entityManagerPtr);
    if (!IsValidUserPtr(em)) return 0;

    uintptr_t table = em + 8;
    auto* buckets = *reinterpret_cast<int16_t**>(table);
    auto* chains = *reinterpret_cast<uint8_t**>(table + 8);
    auto* entities = reinterpret_cast<uintptr_t*>(table) + 6;
    if (!buckets || !chains) return 0;

    uintptr_t chosen = 0;
    uint32_t seen = 0;
    uint32_t iter = 0;
    for (int b = 0; b < 4096; ++b) {
        int idx = buckets[b];
        int guard = 0;
        while (idx >= 0) {
            if (idx > 0x400000 || ++guard > 200000 || ++iter > 4000000) return 0;
            uintptr_t entity = entities[idx];
            if (IsValidUserPtr(entity) &&
                *reinterpret_cast<uint8_t*>(entity + 0x24) == static_cast<uint8_t>(cid)) {
                if (++seen == ordinal) {
                    chosen = entity;
                    break;
                }
            }
            idx = *reinterpret_cast<int16_t*>(chains + static_cast<uint64_t>(idx) * 8 + 4);
        }
        if (chosen) break;
    }

    if (!chosen) return 0;

    using CreateWrapperFn = uintptr_t(__fastcall*)(uintptr_t, uintptr_t);
    using PushLuaFn = uintptr_t(__fastcall*)(uintptr_t, lua_State*, int32_t, int32_t);

    auto createWrapper = reinterpret_cast<CreateWrapperFn>(g_createWrapperFn);
    uintptr_t wrapper = createWrapper(0, chosen);
    if (!IsValidUserPtr(wrapper)) return 0;

    ++*reinterpret_cast<int32_t*>(wrapper + 8);
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(wrapper);
    auto pushLua = *reinterpret_cast<PushLuaFn*>(vtable + 0x20);
    pushLua(wrapper, L, 0, 1);
    return 1;
}

// Native Lua C-function: sicily4_spawn_peer(slot) -> returns wrapped C_Player2 or nil
int32_t __cdecl LuaSicily4SpawnPeer(lua_State* L) {
    if (!L || !g_luaToString) return 0;
    const char* slotText = g_luaToString(L, 1, nullptr);
    if (!slotText) return 0;

    char* end = nullptr;
    unsigned long slot = std::strtoul(slotText, &end, 10);
    if (end == slotText || !end || *end != '\0' || slot < 1 || slot > 4) return 0;

    uintptr_t entity = g_remotePlayers.EnsurePeer(static_cast<uint32_t>(slot));
    if (!entity) return 0;

    return g_remotePlayers.PushEntityToLua(L, entity) ? 1 : 0;
}

// Native Lua C-function: sicily4_despawn_peers()
int32_t __cdecl LuaSicily4DespawnPeers(lua_State* L) {
    (void)L;
    g_remotePlayers.DespawnAll("lua_release");
    return 0;
}

// Native Lua C-function: sicily4_select_weapon(slot, weaponId)
int32_t __cdecl LuaSicily4SelectWeapon(lua_State* L) {
    if (!L || !g_luaToString) return 0;
    const char* slotText = g_luaToString(L, 1, nullptr);
    const char* wpnText = g_luaToString(L, 2, nullptr);
    if (!slotText || !wpnText) return 0;

    char* end = nullptr;
    unsigned long slot = std::strtoul(slotText, &end, 10);
    if (end == slotText || !end || *end != '\0' || slot < 1 || slot > 4) return 0;

    end = nullptr;
    long wpn = std::strtol(wpnText, &end, 10);
    if (end == wpnText || !end || *end != '\0' || wpn < 0 || wpn > 63) return 0;

    g_remotePlayers.SelectWeaponDirect(static_cast<uint32_t>(slot), static_cast<int32_t>(wpn));
    return 0;
}

void RegisterLuaBindings(lua_State* L) {
    if (!L || !g_luaPushCClosure || !g_luaSetField) return;
    g_luaPushCClosure(L, LuaSicily4Send, 0);
    g_luaSetField(L, kLuaGlobalsIndex, "sicily4_send");
    if (g_remotePlayers.Pointers().Ready()) {
        g_luaPushCClosure(L, LuaSicily4SpawnPeer, 0);
        g_luaSetField(L, kLuaGlobalsIndex, "sicily4_spawn_peer");
        g_luaPushCClosure(L, LuaSicily4DespawnPeers, 0);
        g_luaSetField(L, kLuaGlobalsIndex, "sicily4_despawn_peers");
        g_luaPushCClosure(L, LuaSicily4SelectWeapon, 0);
        g_luaSetField(L, kLuaGlobalsIndex, "sicily4_select_weapon");
    }
    if (g_entityManagerPtr && g_createWrapperFn) {
        g_luaPushCClosure(L, LuaCoopWrapEntity, 0);
        g_luaSetField(L, kLuaGlobalsIndex, "coopWrapEntity");
    }
}

bool ExecuteLuaChunk(lua_State* L, const char* code, size_t len) {
    if (!L || !g_luaLoadBuffer || !g_luaPcall) return false;
    int32_t loadRes = g_luaLoadBuffer(L, code, len, "@sicily4", nullptr);
    if (loadRes != 0) {
        const char* err = g_luaToString ? g_luaToString(L, -1, nullptr) : nullptr;
        Log("lua load failed (%d): %s", loadRes, err ? err : "<no message>");
        return false;
    }
    int32_t callRes = g_luaPcall(L, 0, 0, 0);
    if (callRes != 0) {
        const char* err = g_luaToString ? g_luaToString(L, -1, nullptr) : nullptr;
        Log("lua pcall failed (%d): %s", callRes, err ? err : "<no message>");
        return false;
    }
    return true;
}

void RunFrameTick(lua_State* L, uint64_t nowMs) {
    if (!g_udp.IsReady()) {
        g_udp.Init();
    }
    g_udp.Poll(nowMs);
    if (g_remotePlayers.UpdateSceneState()) {
        // Force re-registering native Lua bindings because the engine often
        // recreates lua_State at the exact same heap address across scene loads.
        g_registeredState = nullptr;
    }

    DWORD attrs = GetFileAttributesA("Sicily4/tick.lua");
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return;
    }

    if (g_tickFailures >= 3) return;

    if (g_registeredState != L) {
        RegisterLuaBindings(L);
        g_registeredState = L;
        g_tickFailures = 0;
        Log("lua bindings registered for state 0x%llX",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(L)));
    }

    if (!g_loggedTickStart) {
        Log("frame hook: starting 60Hz tick (Sicily4/tick.lua)");
        g_loggedTickStart = true;
    }

    const LauncherSnapshot& snap = g_udp.Latest();
    const bool fresh = snap.valid && (nowMs - snap.receivedMs < 1800);

    if (fresh && snap.pulse != g_lastAppliedPulse) {
        g_lastAppliedPulse = snap.pulse;
        for (uint16_t i = 0; i < snap.peerCount && i < kMaxRemotePeers; ++i) {
            const PeerEntry& p = snap.peers[i];
            g_remotePlayers.SetTargetSnapshot(p.slot, p.x, p.y, p.z, p.dx, p.dy, p.state, nowMs);
        }
    }
    g_remotePlayers.StepInterpolation(nowMs);

    char chunk[1280];
    int pos = 0;
    if (fresh) {
        pos = std::snprintf(
            chunk, sizeof(chunk),
            "if not Sicily4Tick then assert(loadfile('Sicily4/tick.lua'))() end;"
            "if Sicily4Tick then Sicily4Tick(%u,%u,%u,%u,%u,{",
            snap.pulse, snap.epoch,
            static_cast<unsigned>(snap.active),
            snap.dead,
            static_cast<unsigned>(snap.models));
        for (uint16_t i = 0; i < snap.peerCount && i < kMaxRemotePeers; ++i) {
            const PeerEntry& p = snap.peers[i];
            InterpPeerState ip{};
            float outX = p.x, outY = p.y, outZ = p.z, outDx = p.dx, outDy = p.dy, outSpd = 0.f;
            if (g_remotePlayers.GetInterpolated(p.slot, ip)) {
                outX = ip.x; outY = ip.y; outZ = ip.z;
                outDx = ip.dx; outDy = ip.dy; outSpd = ip.speed;
            }
            pos += std::snprintf(
                chunk + pos, sizeof(chunk) - static_cast<size_t>(pos),
                "%s%u,%.4f,%.4f,%.4f,%.4f,%.4f,%u,%.3f",
                (i > 0 ? "," : ""),
                p.slot, outX, outY, outZ, outDx, outDy, p.state, outSpd);
        }
        pos += std::snprintf(chunk + pos, sizeof(chunk) - static_cast<size_t>(pos), "}) end");
    } else {
        pos = std::snprintf(
            chunk, sizeof(chunk),
            "if not Sicily4Tick then assert(loadfile('Sicily4/tick.lua'))() end;"
            "if Sicily4Tick then Sicily4Tick(0,0,0,0,0,{}) end");
    }

    if (pos <= 0 || static_cast<size_t>(pos) >= sizeof(chunk)) return;

    uint64_t txBefore = g_udp.TxCount();
    if (ExecuteLuaChunk(L, chunk, static_cast<size_t>(pos))) {
        g_tickFailures = 0;
        if (g_udp.TxCount() == txBefore) {
            // lua_State was recreated at the exact same address (e.g. checkpoint restart);
            // sicily4_send was nil so nothing was transmitted — re-register immediately.
            RegisterLuaBindings(L);
        }
    } else {
        if (g_tickFailures == 0 && L == GetMainLuaState()) {
            // Engine can recreate lua_State at the exact same address; re-register bindings once.
            Log("frame hook: first Lua failure; re-registering native bindings");
            RegisterLuaBindings(L);
            g_tickFailures = 1;
            return;
        }
        ++g_tickFailures;
        if (g_tickFailures >= 3) {
            Log("frame hook: disabled after 3 consecutive Lua failures");
        }
    }
}

void PumpGameThreadTick(lua_State* mainL) {
    uint64_t nowMs = NowMs();
    if (nowMs < g_nextTickMs) return;
    g_nextTickMs = nowMs + kTickIntervalMs;
    g_inTick = true;
    RunFrameTick(mainL, nowMs);
    g_inTick = false;
    ++g_tickCount;

    if (nowMs >= g_nextDiagLogMs) {
        g_nextDiagLogMs = nowMs + 30000;
        Log("diag: pcalls=%llu main=%llu ticks=%llu udp_tx=%llu udp_rx=%llu",
            static_cast<unsigned long long>(g_pcallCount),
            static_cast<unsigned long long>(g_mainStatePcallCount),
            static_cast<unsigned long long>(g_tickCount),
            static_cast<unsigned long long>(g_udp.TxCount()),
            static_cast<unsigned long long>(g_udp.RxCount()));
    }
}

int32_t __cdecl GamePcallDetour(lua_State* L, int32_t nargs, int32_t nresults, int32_t errfunc) {
    ++g_pcallCount;

    if (!g_shuttingDown && L && !g_inTick) {
        lua_State* mainL = GetMainLuaState();
        if (mainL) {
            DWORD tid = GetCurrentThreadId();
            if (L == mainL) {
                ++g_mainStatePcallCount;
                if (g_mainScriptThreadId != tid) {
                    g_mainScriptThreadId = tid;
                    Log("frame hook: locked main script thread id=%lu", static_cast<unsigned long>(tid));
                }
            }
            if (tid == g_mainScriptThreadId) {
                PumpGameThreadTick(mainL);
            }
        }
    }

    return g_luaPcall(L, nargs, nresults, errfunc);
}

bool InstallPcallDetour() {
    // Verified 22-byte prologue of lua_pcall on Steam 5172789 and GOG 55637712638006256:
    //   mov [rsp+8], rbx / push rdi / sub rsp, 0x40 /
    //   mov edi, r8d / mov r11d, edx / mov rbx, rcx / test r9d, r9d
    static const uint8_t kExpectedPrologue[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08,
        0x57,
        0x48, 0x83, 0xEC, 0x40,
        0x41, 0x8B, 0xF8,
        0x44, 0x8B, 0xDA,
        0x48, 0x8B, 0xD9,
        0x45, 0x85, 0xC9
    };
    constexpr size_t kPrologueLen = sizeof(kExpectedPrologue);

    auto* target = reinterpret_cast<uint8_t*>(g_luaPcall);
    if (!target || std::memcmp(target, kExpectedPrologue, kPrologueLen) != 0) {
        Log("detour: lua_pcall prologue mismatch, refusing to patch");
        return false;
    }

    auto* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) {
        Log("detour: VirtualAlloc failed (err=%lu)", GetLastError());
        return false;
    }

    std::memcpy(tramp, target, kPrologueLen);
    tramp[kPrologueLen] = 0x48;
    tramp[kPrologueLen + 1] = 0xB8;
    *reinterpret_cast<uintptr_t*>(tramp + kPrologueLen + 2) =
        reinterpret_cast<uintptr_t>(target) + kPrologueLen;
    tramp[kPrologueLen + 10] = 0xFF;
    tramp[kPrologueLen + 11] = 0xE0;

    uint8_t patch[12] = {0x48, 0xB8};
    *reinterpret_cast<void**>(patch + 2) = reinterpret_cast<void*>(&GamePcallDetour);
    patch[10] = 0xFF;
    patch[11] = 0xE0;

    DWORD oldProtect = 0;
    if (!VirtualProtect(target, kPrologueLen, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        Log("detour: VirtualProtect failed (err=%lu)", GetLastError());
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    std::memcpy(target, patch, sizeof(patch));
    VirtualProtect(target, kPrologueLen, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), target, kPrologueLen);

    g_luaPcall = reinterpret_cast<lua_pcall_t>(tramp);
    g_detourInstalled = true;
    Log("detour: lua_pcall 60Hz game-thread hook installed (trampoline=0x%llX)",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(tramp)));
    return true;
}

bool ScanCorePatterns() {
    ModuleRange mod = GetMainModuleRange();
    Log("module: base=0x%llX size=0x%llX",
        static_cast<unsigned long long>(mod.base),
        static_cast<unsigned long long>(mod.size));

    if (auto r = PatternScan("48 89 05 ? ? ? ? 80 78", "g_scriptMachineManager")) {
        g_scriptMachineManagerPtr = r.RipRef(3).addr;
        Log("  -> g_scriptMachineManager = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(g_scriptMachineManagerPtr),
            static_cast<unsigned long long>(g_scriptMachineManagerPtr - mod.base));
    }

    if (auto r = PatternScan("E8 ? ? ? ? 85 C0 0F 45 FF", "lua_pcall")) {
        g_luaPcall = r.CallTarget().As<lua_pcall_t>();
        Log("  -> lua_pcall              = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_luaPcall)),
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_luaPcall) - mod.base));
    }

    if (auto r = PatternScan("E8 ? ? ? ? 48 8B 4F ? 85 C0 0F 85", "lua_loadBuffer")) {
        g_luaLoadBuffer = r.CallTarget().As<luaL_loadbuffer_t>();
        Log("  -> lua_loadBuffer         = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_luaLoadBuffer)),
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_luaLoadBuffer) - mod.base));
    }

    if (auto r = PatternScan("E8 ? ? ? ? 48 8B D8 4C 8B CE", "lua_tostring")) {
        g_luaToString = r.CallTarget().As<lua_tostring_t>();
    }

    if (auto r = PatternScan("E8 ? ? ? ? 49 8B CE 85 C0 75", "lua_isstring")) {
        g_luaIsString = r.CallTarget().As<lua_isstring_t>();
    }

    if (auto r = PatternScan("E8 ? ? ? ? 4D 8B 06 41 8B D7", "lua_pushcclosure")) {
        g_luaPushCClosure = r.CallTarget().As<lua_pushcclosure_t>();
    }

    if (auto r = PatternScan("E8 ? ? ? ? 8B 56 ? 85 D2", "lua_setfield")) {
        g_luaSetField = r.CallTarget().As<lua_setfield_t>();
    }

    // Pattern-scan all Stage 2 spawn/entity pointers (no hardcoded RVAs)
    if (g_remotePlayers.ScanPointers()) {
        g_entityManagerPtr = g_remotePlayers.Pointers().entityManagerPtr;
        g_createWrapperFn = g_remotePlayers.Pointers().createWrapperFn;
    }

    return g_scriptMachineManagerPtr && g_luaPcall && g_luaLoadBuffer &&
           g_luaToString && g_luaIsString && g_luaPushCClosure && g_luaSetField;
}

} // namespace

void EngineInit() {
    LogInit();
    Log("=== Sicily4 native dxgi.dll (Stage 1: LoadLibraryW proxy + 60Hz hook + UDP bridge) ===");

    bool scanned = false;
    for (int attempt = 0; attempt < 10 && !g_shuttingDown; ++attempt) {
        scanned = ScanCorePatterns();
        if (scanned) break;
        Sleep(100);
    }

    if (!scanned) {
        Log("engine: required Lua patterns not found; hook stays disabled");
        return;
    }

    g_udp.Init();
    g_nextDiagLogMs = NowMs() + 5000;
    InstallPcallDetour();
}

void EngineShutdown() {
    InterlockedExchange(&g_shuttingDown, 1);
    g_udp.Shutdown();
    Log("engine: shutdown (pcalls=%llu ticks=%llu udp_tx=%llu udp_rx=%llu)",
        static_cast<unsigned long long>(g_pcallCount),
        static_cast<unsigned long long>(g_tickCount),
        static_cast<unsigned long long>(g_udp.TxCount()),
        static_cast<unsigned long long>(g_udp.RxCount()));
    LogShutdown();
}

} // namespace s4
