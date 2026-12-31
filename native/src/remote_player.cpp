#include "remote_player.h"
#include "log.h"
#include "pattern.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace s4 {

namespace {

constexpr uint8_t kCidHuman = 0x0E;
constexpr uint8_t kCidPlayer = 0x10;
constexpr uint32_t kFlagTemplateOwned = 0x800;

bool IsValidPtr(uintptr_t p) {
    return p > 0x10000ULL && p < 0x00007FFFFFFFFFFFULL;
}

uint64_t Rd64(uintptr_t a) { return *reinterpret_cast<const uint64_t*>(a); }
uint32_t Rd32(uintptr_t a) { return *reinterpret_cast<const uint32_t*>(a); }
uint8_t Rd8(uintptr_t a) { return *reinterpret_cast<const uint8_t*>(a); }

} // namespace

bool RemotePlayerManager::ScanPointers() {
    ModuleRange mod = GetMainModuleRange();

    if (auto r = PatternScan(
            "48 8B 05 ? ? ? ? 48 85 C0 74 11 0F 1F 40 00 39 48 08 74 0B 48 8B 00 48 85 C0 75 F3 33 C0 C3 48 FF 60 18",
            "EntityFactory")) {
        m_ptr.entityFactoryFn = r.addr;
    }

    if (auto r = PatternScan(
            "40 53 48 83 EC 20 48 8B D9 41 B8 02 00 00 00 48 8B 0D ? ? ? ?",
            "Entity::Destroy")) {
        m_ptr.entityDestroyFn = r.addr;
        // Entity::Destroy loads activeEM via RIP-relative mov rcx, [rip+disp32] at +15 (+18 disp)
        m_ptr.activeEmPtr = r.RipRef(18).addr;
        Log("  -> activeEM               = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.activeEmPtr),
            static_cast<unsigned long long>(m_ptr.activeEmPtr - mod.base));
    }

    if (auto r = PatternScan("48 8B 41 78 48 89 51 78 C3", "Entity::AttachWorld")) {
        m_ptr.entityAttachWorldFn = r.addr;
    }

    if (auto r = PatternScan(
            "48 89 5C 24 10 57 48 83 EC 20 48 8B F9 48 8D 4C 24 30 E8 ? ? ? ? 48 8B 0D ? ? ? ? 48 8B D7 48 8B 5C 24 30 4C 8B 47 30",
            "Entity::SetName")) {
        m_ptr.entitySetNameFn = r.addr;
    }

    if (auto r = PatternScan(
            "48 89 5C 24 10 57 48 81 EC 20 02 00 00 4C 8D 4C 24 20 8B FA 4D 2B C8",
            "ResourceMgr::Lookup")) {
        m_ptr.resourceLookupFn = r.addr;
    }

    if (auto r = PatternScan(
            "48 89 5C 24 18 57 48 81 EC 60 02 00 00 48 8B FA 48 8B D9 E8",
            "Player::Init")) {
        m_ptr.playerInitFn = r.addr;
    }

    if (auto r = PatternScan(
            "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 30 48 8B F1 C6 81 18 0F 00 00 01 B9 F0 00 00 00",
            "CreateController")) {
        m_ptr.createControllerFn = r.addr;
    }

    if (auto r = PatternScan(
            "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 85 D2 0F 84 A7 00 00 00 48 8B 05 ? ? ? ? 0F B6 5A 24",
            "CreateWrapper")) {
        m_ptr.createWrapperFn = r.addr;
    }

    if (auto r = PatternScan("48 8B 05 ? ? ? ? 81 F9 70 17 00 00 73 07", "EntityManager_ref")) {
        m_ptr.entityManagerPtr = r.RipRef(3).addr;
        Log("  -> EntityManager          = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.entityManagerPtr),
            static_cast<unsigned long long>(m_ptr.entityManagerPtr - mod.base));
    }

    if (auto r = PatternScan("48 8B 05 ? ? ? ? 48 8B CF 89 70 48 E8", "GameMode_ref")) {
        m_ptr.gameModePtr = r.RipRef(3).addr;
        Log("  -> GameMode               = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.gameModePtr),
            static_cast<unsigned long long>(m_ptr.gameModePtr - mod.base));
    }

    if (auto r = PatternScan("48 8B 05 ? ? ? ? B9 18 00 00 00 48 89 B0 A8", "ResourceMgrRoot_ref")) {
        m_ptr.resourceMgrRootPtr = r.RipRef(3).addr;
        Log("  -> ResourceManagerRoot    = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.resourceMgrRootPtr),
            static_cast<unsigned long long>(m_ptr.resourceMgrRootPtr - mod.base));
    }

    if (auto r = PatternScan(
            "E8 ? ? ? ? BA 02 00 00 00 48 8B C8 4C 8B 00 41 FF 90 38 01 00 00 48 8B C8 48 8B D6 48 8B E8 E8",
            "FrameClone_callsite")) {
        m_ptr.getFrameFactoryFn = r.CallTarget().addr;
        m_ptr.cloneFrameFn = r.Add(32).CallTarget().addr;
        m_ptr.frameSetMatrixFn = r.Add(0x57).CallTarget().addr;
        Log("  -> GetFrameFactory        = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.getFrameFactoryFn),
            static_cast<unsigned long long>(m_ptr.getFrameFactoryFn - mod.base));
        Log("  -> CloneFrame             = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.cloneFrameFn),
            static_cast<unsigned long long>(m_ptr.cloneFrameFn - mod.base));
        Log("  -> Frame::SetMatrix       = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.frameSetMatrixFn),
            static_cast<unsigned long long>(m_ptr.frameSetMatrixFn - mod.base));
    }

    if (auto r = PatternScan(
            "48 8B 0F 8B D3 48 8B 89 F8 00 00 00 E8",
            "SelectWeaponDirect_ref")) {
        m_ptr.selectWeaponDirectFn = r.Add(12).CallTarget().addr;
        Log("  -> SelectWeaponDirect     = 0x%llX (RVA 0x%llX)",
            static_cast<unsigned long long>(m_ptr.selectWeaponDirectFn),
            static_cast<unsigned long long>(m_ptr.selectWeaponDirectFn - mod.base));
    }

    Log("remote_player: scan %s", m_ptr.Ready() ? "COMPLETE (all Stage 2 symbols ready)" : "INCOMPLETE");
    return m_ptr.Ready();
}

bool RemotePlayerManager::UpdateSceneState() {
    if (!m_ptr.Ready()) return false;

    uintptr_t mode = Rd64(m_ptr.gameModePtr);
    uintptr_t player1 = IsValidPtr(mode) ? Rd64(mode + 0x20) : 0;
    uintptr_t worldTemplate = IsValidPtr(mode) ? Rd64(mode + 0x28) : 0;

    bool validScene = IsValidPtr(mode) && IsValidPtr(player1) && IsValidPtr(worldTemplate) &&
                      Rd8(player1 + 0x24) == kCidPlayer &&
                      Rd64(player1 + 0x78) == worldTemplate;

    if (!validScene) {
        if (m_worldTemplate != 0) {
            // World is tearing down or loading; never dereference old entity pointers.
            Log("remote_player: scene unloaded/loading; clearing cached remote slots");
            for (auto& slot : m_slots) slot = {};
            m_worldMode = 0;
            m_worldTemplate = 0;
            m_player1 = 0;
            m_playerVtable = 0;
            return true;
        }
        return false;
    }

    if (mode != m_worldMode || worldTemplate != m_worldTemplate || player1 != m_player1) {
        bool changed = (m_worldTemplate != 0);
        if (changed) {
            Log("remote_player: scene changed (world 0x%llX -> 0x%llX); resetting slots",
                static_cast<unsigned long long>(m_worldTemplate),
                static_cast<unsigned long long>(worldTemplate));
            for (auto& slot : m_slots) slot = {};
        }
        m_worldMode = mode;
        m_worldTemplate = worldTemplate;
        m_player1 = player1;
        m_playerVtable = Rd64(player1);
        return changed;
    }
    return false;
}

void RemotePlayerManager::SetTargetSnapshot(uint32_t slot, float x, float y, float z,
                                            float dx, float dy, uint32_t state, uint64_t nowMs) {
    if (slot < 1 || slot > 4) return;
    PeerSlot& ps = m_slots[slot];

    if (!ps.hasTarget || (nowMs > ps.lastSnapMs && nowMs - ps.lastSnapMs > 1500)) {
        ps.curX = ps.tgtX = x;
        ps.curY = ps.tgtY = y;
        ps.curZ = ps.tgtZ = z;
        ps.curDx = ps.tgtDx = dx;
        ps.curDy = ps.tgtDy = dy;
        ps.velX = ps.velY = ps.velZ = 0.f;
        ps.speed = 0.f;
        ps.state = state;
        ps.lastSnapMs = nowMs;
        ps.lastStepMs = nowMs;
        ps.hasTarget = true;
        return;
    }

    float dt = (nowMs > ps.lastSnapMs) ? (static_cast<float>(nowMs - ps.lastSnapMs) * 0.001f) : 0.f;
    if (dt >= 0.01f && dt <= 0.6f) {
        float vx = (x - ps.tgtX) / dt;
        float vy = (y - ps.tgtY) / dt;
        float vz = (z - ps.tgtZ) / dt;
        float spd = std::sqrt(vx * vx + vy * vy);
        // Ignore teleport spikes (> 15 m/s) in velocity estimation
        if (spd < 15.0f) {
            ps.velX = ps.velX * 0.4f + vx * 0.6f;
            ps.velY = ps.velY * 0.4f + vy * 0.6f;
            ps.velZ = ps.velZ * 0.4f + vz * 0.6f;
            ps.speed = std::sqrt(ps.velX * ps.velX + ps.velY * ps.velY);
        } else {
            ps.velX = ps.velY = ps.velZ = 0.f;
            ps.speed = 0.f;
        }
        ps.lastSnapMs = nowMs;
    }

    ps.tgtX = x;
    ps.tgtY = y;
    ps.tgtZ = z;
    ps.tgtDx = dx;
    ps.tgtDy = dy;
    ps.state = state;
}

void RemotePlayerManager::StepInterpolation(uint64_t nowMs) {
    for (uint32_t slot = 1; slot <= 4; ++slot) {
        PeerSlot& ps = m_slots[slot];
        if (!ps.hasTarget) continue;

        float dt = (nowMs > ps.lastStepMs) ? (static_cast<float>(nowMs - ps.lastStepMs) * 0.001f) : 0.016f;
        if (dt > 0.25f) dt = 0.25f;
        ps.lastStepMs = nowMs;

        // Short dead-reckoning extrapolation up to 120ms between network snapshots
        float age = (nowMs > ps.lastSnapMs) ? (static_cast<float>(nowMs - ps.lastSnapMs) * 0.001f) : 0.f;
        float lead = (age < 0.12f) ? age : 0.12f;
        float predX = ps.tgtX + ps.velX * lead;
        float predY = ps.tgtY + ps.velY * lead;
        float predZ = ps.tgtZ + ps.velZ * lead;

        float ex = predX - ps.curX;
        float ey = predY - ps.curY;
        float ez = predZ - ps.curZ;
        float distSq = ex * ex + ey * ey + ez * ez;

        if (distSq > 16.0f) {
            // > 4m gap: snap directly
            ps.curX = ps.tgtX;
            ps.curY = ps.tgtY;
            ps.curZ = ps.tgtZ;
        } else {
            float alpha = 1.0f - std::exp(-14.0f * dt);
            ps.curX += ex * alpha;
            ps.curY += ey * alpha;
            ps.curZ += ez * alpha;
        }

        // Smooth direction blending
        float dAlpha = 1.0f - std::exp(-16.0f * dt);
        ps.curDx += (ps.tgtDx - ps.curDx) * dAlpha;
        ps.curDy += (ps.tgtDy - ps.curDy) * dAlpha;
        float dLen = std::sqrt(ps.curDx * ps.curDx + ps.curDy * ps.curDy);
        if (dLen > 0.001f) {
            ps.curDx /= dLen;
            ps.curDy /= dLen;
        }

        // Decay speed smoothly if no new snapshot arrived recently
        if (age > 0.20f) {
            ps.speed *= std::exp(-8.0f * dt);
            if (ps.speed < 0.05f) ps.speed = 0.f;
        }
    }
}

bool RemotePlayerManager::GetInterpolated(uint32_t slot, InterpPeerState& out) const {
    if (slot < 1 || slot > 4) return false;
    const PeerSlot& ps = m_slots[slot];
    if (!ps.hasTarget) return false;
    out.valid = true;
    out.slot = slot;
    out.x = ps.curX;
    out.y = ps.curY;
    out.z = ps.curZ;
    out.dx = ps.curDx;
    out.dy = ps.curDy;
    out.speed = ps.speed;
    out.state = ps.state;
    return true;
}

bool RemotePlayerManager::IsEntityStillAliveInWorld(const PeerSlot& peer) const {
    if (!IsValidPtr(peer.entity) || !m_worldTemplate || !peer.vtable || !peer.frame) return false;
    if (Rd64(peer.entity) != peer.vtable) return false;
    if (Rd32(peer.entity + 0x24) != peer.handle) return false;
    if (Rd64(peer.entity + 0x78) != peer.frame) return false;
    return true;
}

uintptr_t RemotePlayerManager::EnsurePeer(uint32_t slot) {
    if (slot < 1 || slot > 4 || !m_ptr.Ready()) return 0;

    UpdateSceneState();
    if (!m_worldMode || !m_worldTemplate || !m_player1 || !m_playerVtable) return 0;

    PeerSlot& ps = m_slots[slot];
    if (ps.entity != 0) {
        if (IsEntityStillAliveInWorld(ps)) {
            return ps.entity;
        }
        Log("remote_player: slot %u entity 0x%llX no longer valid, respawning",
            slot, static_cast<unsigned long long>(ps.entity));
        ps = {};
    }

    // S0: verify EntityManager and SDS wrapper
    uintptr_t em = Rd64(m_ptr.entityManagerPtr);
    uintptr_t activeEm = Rd64(m_ptr.activeEmPtr);
    if (!IsValidPtr(em) || em != activeEm) {
        Log("remote_player: slot %u abort S0 (EM mismatch)", slot);
        return 0;
    }

    uintptr_t wrapper = Rd64(m_worldMode + 8);
    if (!IsValidPtr(wrapper)) {
        Log("remote_player: slot %u abort S0 (SDS wrapper null)", slot);
        return 0;
    }
    uint32_t missionPack = Rd32(wrapper + 0x218);
    uint32_t p1Handle = Rd32(m_player1 + 0x24);
    uint64_t p1NameHash = Rd64(m_player1 + 0x30);

    // S1: EntityFactory(0x0E) -> C_Human2 (independent actor, never touches activePlayer/camera)
    using FactoryFn = uintptr_t(__fastcall*)(int);
    uintptr_t entity = reinterpret_cast<FactoryFn>(m_ptr.entityFactoryFn)(kCidHuman);
    if (!IsValidPtr(entity)) {
        Log("remote_player: slot %u abort S1 (factory returned null)", slot);
        return 0;
    }

    auto abortAndDestroy = [&](const char* stage, const char* why) -> uintptr_t {
        Log("remote_player: slot %u ABORT %s: %s", slot, stage, why);
        uint32_t flags = Rd32(entity + 0x28);
        if ((flags & kFlagTemplateOwned) == 0) {
            using DestroyFn = void(__fastcall*)(uintptr_t);
            reinterpret_cast<DestroyFn>(m_ptr.entityDestroyFn)(entity);
        }
        return 0;
    };

    uintptr_t entityVtable = Rd64(entity);
    if (!IsValidPtr(entityVtable) || Rd8(entity + 0x24) != kCidHuman) {
        return abortAndDestroy("S1", "vtable or cid mismatch");
    }
    uint32_t handle = Rd32(entity + 0x24);
    if (handle == p1Handle) {
        return abortAndDestroy("S1", "duplicate handle with player1");
    }

    // S2: flags = (flags & ~0x40) | 0x10000, NEVER set 0x800
    uint32_t flagsBefore = Rd32(entity + 0x28);
    if (flagsBefore & kFlagTemplateOwned) {
        return abortAndDestroy("S2", "ctor set 0x800 flag");
    }
    *reinterpret_cast<uint32_t*>(entity + 0x28) = (flagsBefore & 0xFFFFFFBFu) | 0x10000u;

    // S3: mission pack id
    *reinterpret_cast<uint32_t*>(entity + 0xA0) = missionPack;

    // S4: unique name via Entity::SetName
    char nameBuf[32];
    std::snprintf(nameBuf, sizeof(nameBuf), "s4_coop_%u", slot);
    using SetNameFn = void(__fastcall*)(uintptr_t, const char*);
    reinterpret_cast<SetNameFn>(m_ptr.entitySetNameFn)(entity, nameBuf);
    uint64_t nameHash = Rd64(entity + 0x30);
    if (nameHash == 0 || nameHash == p1NameHash) {
        return abortAndDestroy("S4", "invalid or colliding name hash");
    }

    // S5: clone a dedicated 3D frame from player1's model so P1's Vito is never stolen or destroyed
    using GetFactoryFn = uintptr_t(__fastcall*)();
    using CreateFrameFn = uintptr_t(__fastcall*)(uintptr_t, int);
    using CloneFrameFn = int(__fastcall*)(uintptr_t, uintptr_t);

    uintptr_t frameFactory = reinterpret_cast<GetFactoryFn>(m_ptr.getFrameFactoryFn)();
    if (!IsValidPtr(frameFactory)) {
        return abortAndDestroy("S5", "frame factory null");
    }
    uintptr_t factoryVt = Rd64(frameFactory);
    uintptr_t newFrame = reinterpret_cast<CreateFrameFn>(Rd64(factoryVt + 0x138))(frameFactory, 2);
    if (!IsValidPtr(newFrame)) {
        return abortAndDestroy("S5", "CreateFrame(2) returned null");
    }
    reinterpret_cast<CloneFrameFn>(m_ptr.cloneFrameFn)(newFrame, m_worldTemplate);

    // Set valid 3x4 identity transform matrix (scale 1,1,1) before GameInit copies it.
    static const float kIdentity3x4[12] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f
    };
    using SetMatrixFn = void(__fastcall*)(uintptr_t, const float*);
    reinterpret_cast<SetMatrixFn>(m_ptr.frameSetMatrixFn)(newFrame, kIdentity3x4);

    using AttachWorldFn = uintptr_t(__fastcall*)(uintptr_t, uintptr_t);
    reinterpret_cast<AttachWorldFn>(m_ptr.entityAttachWorldFn)(entity, newFrame);
    if (Rd64(entity + 0x78) != newFrame) {
        return abortAndDestroy("S5", "cloned frame attach mismatch");
    }

    // S6: lookup Vito model resource (current chapter player model at mode+0x4C, fallback VITPRA)
    uintptr_t resMgrRoot = Rd64(m_ptr.resourceMgrRootPtr);
    uintptr_t resMgr = IsValidPtr(resMgrRoot) ? Rd64(resMgrRoot + 0xA0) : 0;
    if (!IsValidPtr(resMgr)) {
        return abortAndDestroy("S6", "resource manager missing");
    }

    using LookupFn = uintptr_t(__fastcall*)(uintptr_t, int, const char*);
    auto lookup = reinterpret_cast<LookupFn>(m_ptr.resourceLookupFn);
    const char* modelName = reinterpret_cast<const char*>(m_worldMode + 0x4C);
    uintptr_t resource = (modelName && modelName[0]) ? lookup(resMgr, kCidPlayer, modelName) : 0;
    if (!IsValidPtr(resource)) {
        resource = lookup(resMgr, kCidPlayer, "VITPRA");
    }
    if (Rd64(entity + 0xA8) == 0) {
        return abortAndDestroy("S6", "stats block +0xA8 null before Init");
    }

    // S7: virtual Init (vtable+0x18) + GameInit (vtable+0x20) — exact engine sequence from 0x1403EDFE2
    using VirtualInitFn = bool(__fastcall*)(uintptr_t, uintptr_t);
    using VirtualGameInitFn = void(__fastcall*)(uintptr_t);
    auto vInit = reinterpret_cast<VirtualInitFn>(Rd64(entityVtable + 0x18));
    auto vGameInit = reinterpret_cast<VirtualGameInitFn>(Rd64(entityVtable + 0x20));

    bool initOk = vInit(entity, resource);
    if (!initOk) {
        return abortAndDestroy("S7", "virtual Init returned false");
    }
    *reinterpret_cast<uint32_t*>(entity + 0xA0) = missionPack;
    vGameInit(entity);

    // Verify player1 was not disturbed
    if (Rd64(m_worldMode + 0x20) != m_player1) {
        Log("remote_player: WARNING player1 pointer drifted after GameInit!");
    }

    ps.entity = entity;
    ps.vtable = entityVtable;
    ps.frame = Rd64(entity + 0x78);
    ps.handle = handle;
    ps.inited = true;

    const float* m = reinterpret_cast<const float*>(ps.frame + 0x58);
    Log("remote_player: SPAWN OK (C_Human2) slot=%u entity=0x%llX frame=0x%llX (cloned=0x%llX P1=0x%llX) mat=(%.2f,%.2f,%.2f) handle=0x%08X model='%s' res=0x%llX",
        slot,
        static_cast<unsigned long long>(entity),
        static_cast<unsigned long long>(ps.frame),
        static_cast<unsigned long long>(newFrame),
        static_cast<unsigned long long>(m_worldTemplate),
        m[0], m[5], m[10],
        handle,
        (modelName && modelName[0]) ? modelName : "VITPRA",
        static_cast<unsigned long long>(resource));
    Log("remote_player: P1   flags=0x%08X world=0x%llX ai=0x%llX ctrl=0x%llX f168=0x%llX f2e8=0x%llX f3b0=0x%llX",
        Rd32(m_player1 + 0x28),
        static_cast<unsigned long long>(Rd64(m_player1 + 0x78)),
        static_cast<unsigned long long>(Rd64(m_player1 + 0xF0)),
        static_cast<unsigned long long>(Rd64(m_player1 + 0xF10)),
        static_cast<unsigned long long>(Rd64(m_player1 + 0x168)),
        static_cast<unsigned long long>(Rd64(m_player1 + 0x2E8)),
        static_cast<unsigned long long>(Rd64(m_player1 + 0x3B0)));
    Log("remote_player: P2   flags=0x%08X world=0x%llX ai=0x%llX ctrl=0x%llX f168=0x%llX f2e8=0x%llX f3b0=0x%llX",
        Rd32(entity + 0x28),
        static_cast<unsigned long long>(Rd64(entity + 0x78)),
        static_cast<unsigned long long>(Rd64(entity + 0xF0)),
        static_cast<unsigned long long>(Rd64(entity + 0xF10)),
        static_cast<unsigned long long>(Rd64(entity + 0x168)),
        static_cast<unsigned long long>(Rd64(entity + 0x2E8)),
        static_cast<unsigned long long>(Rd64(entity + 0x3B0)));
    return entity;
}

bool RemotePlayerManager::PushEntityToLua(lua_State* L, uintptr_t entity) {
    if (!L || !IsValidPtr(entity) || !m_ptr.createWrapperFn) return false;

    using CreateWrapperFn = uintptr_t(__fastcall*)(uintptr_t, uintptr_t);
    using PushLuaFn = uintptr_t(__fastcall*)(uintptr_t, lua_State*, int32_t, int32_t);

    uintptr_t wrapper = reinterpret_cast<CreateWrapperFn>(m_ptr.createWrapperFn)(0, entity);
    if (!IsValidPtr(wrapper)) return false;

    ++*reinterpret_cast<int32_t*>(wrapper + 8);
    uintptr_t vtable = Rd64(wrapper);
    auto pushLua = *reinterpret_cast<PushLuaFn*>(vtable + 0x20);
    pushLua(wrapper, L, 0, 1);
    return true;
}

void RemotePlayerManager::DespawnSlot(uint32_t slot, const char* reason) {
    if (slot < 1 || slot > 4) return;
    PeerSlot& ps = m_slots[slot];
    if (!ps.entity) return;

    UpdateSceneState();
    if (IsEntityStillAliveInWorld(ps) && m_ptr.entityDestroyFn) {
        uint32_t flags = Rd32(ps.entity + 0x28);
        if ((flags & kFlagTemplateOwned) == 0) {
            Log("remote_player: DESPAWN slot=%u entity=0x%llX reason='%s'",
                slot, static_cast<unsigned long long>(ps.entity), reason ? reason : "");
            using DestroyFn = void(__fastcall*)(uintptr_t);
            reinterpret_cast<DestroyFn>(m_ptr.entityDestroyFn)(ps.entity);
        } else {
            Log("remote_player: REFUSED despawn slot=%u (0x800 flag set)", slot);
        }
    }
    ps = {};
}

void RemotePlayerManager::DespawnAll(const char* reason) {
    for (uint32_t slot = 1; slot <= 4; ++slot) {
        if (m_slots[slot].entity) {
            DespawnSlot(slot, reason);
        }
    }
}

bool RemotePlayerManager::SelectWeaponDirect(uint32_t slot, int32_t weaponId) {
    if (slot < 1 || slot > 4 || !m_ptr.selectWeaponDirectFn) return false;
    const PeerSlot& ps = m_slots[slot];
    if (!IsEntityStillAliveInWorld(ps)) return false;

    uintptr_t inv = Rd64(ps.entity + 0xF8);
    if (!IsValidPtr(inv)) return false;

    using SelectWpnFn = void(__fastcall*)(uintptr_t, int32_t);
    reinterpret_cast<SelectWpnFn>(m_ptr.selectWeaponDirectFn)(inv, weaponId);
    return true;
}

uint32_t RemotePlayerManager::ActiveCount() const {
    uint32_t n = 0;
    for (uint32_t slot = 1; slot <= 4; ++slot) {
        if (m_slots[slot].entity) ++n;
    }
    return n;
}

} // namespace s4
