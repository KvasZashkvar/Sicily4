#pragma once

#include <cstdint>

namespace s4 {

struct lua_State;

struct SpawnPointers {
    uintptr_t entityManagerPtr = 0;
    uintptr_t activeEmPtr = 0;
    uintptr_t gameModePtr = 0;
    uintptr_t resourceMgrRootPtr = 0;

    uintptr_t entityFactoryFn = 0;
    uintptr_t entityDestroyFn = 0;
    uintptr_t entityAttachWorldFn = 0;
    uintptr_t entitySetNameFn = 0;
    uintptr_t resourceLookupFn = 0;
    uintptr_t playerInitFn = 0;
    uintptr_t createControllerFn = 0;
    uintptr_t createWrapperFn = 0;
    uintptr_t getFrameFactoryFn = 0;
    uintptr_t cloneFrameFn = 0;
    uintptr_t frameSetMatrixFn = 0;
    uintptr_t selectWeaponDirectFn = 0;

    bool Ready() const {
        return entityManagerPtr && activeEmPtr && gameModePtr && resourceMgrRootPtr &&
               entityFactoryFn && entityDestroyFn && entityAttachWorldFn && entitySetNameFn &&
               resourceLookupFn && playerInitFn && createWrapperFn &&
               getFrameFactoryFn && cloneFrameFn && frameSetMatrixFn;
    }
};

struct InterpPeerState {
    bool valid = false;
    uint32_t slot = 0;
    float x = 0.f, y = 0.f, z = 0.f;
    float dx = 0.f, dy = 1.f;
    float speed = 0.f; // horizontal speed in m/s
    uint32_t state = 0;
};

class RemotePlayerManager {
public:
    bool ScanPointers();
    const SpawnPointers& Pointers() const { return m_ptr; }

    // Called once per game-thread tick to detect chapter/checkpoint/scene transitions.
    // Returns true if the scene changed/reloaded since the previous tick.
    bool UpdateSceneState();

    // Feeds a network snapshot for slot 1..4 (called when a new S4L1 pulse arrives).
    void SetTargetSnapshot(uint32_t slot, float x, float y, float z,
                           float dx, float dy, uint32_t state, uint64_t nowMs);

    // Advances per-frame smooth interpolation for all active slots (60 FPS).
    void StepInterpolation(uint64_t nowMs);

    // Reads the current smoothly-interpolated state for slot 1..4.
    bool GetInterpolated(uint32_t slot, InterpPeerState& out) const;

    // Spawns (or returns existing) C_Player2/C_Human2 for slot 1..4 on the game thread.
    // Returns 0 on failure or if scene is not ready.
    uintptr_t EnsurePeer(uint32_t slot);

    // Pushes an existing entity as a standard Illusion Engine Lua wrapper.
    bool PushEntityToLua(lua_State* L, uintptr_t entity);

    // Cleanly destroys a specific slot or all remote peers (only if still in the same live world).
    void DespawnSlot(uint32_t slot, const char* reason);
    void DespawnAll(const char* reason);

    // Directly selects weaponId on C_Human2 inventory (+0xF8) without Lua coroutine dependency.
    bool SelectWeaponDirect(uint32_t slot, int32_t weaponId);

    uint32_t ActiveCount() const;

private:
    struct PeerSlot {
        uintptr_t entity = 0;
        uintptr_t vtable = 0;
        uintptr_t frame = 0;
        uint32_t handle = 0;
        bool inited = false;

        // Per-frame interpolation state
        bool hasTarget = false;
        uint64_t lastSnapMs = 0;
        uint64_t lastStepMs = 0;
        float curX = 0.f, curY = 0.f, curZ = 0.f;
        float curDx = 0.f, curDy = 1.f;
        float tgtX = 0.f, tgtY = 0.f, tgtZ = 0.f;
        float tgtDx = 0.f, tgtDy = 1.f;
        float velX = 0.f, velY = 0.f, velZ = 0.f;
        float speed = 0.f;
        uint32_t state = 0;
    };

    bool IsEntityStillAliveInWorld(const PeerSlot& peer) const;

    SpawnPointers m_ptr{};
    uintptr_t m_worldMode = 0;
    uintptr_t m_worldTemplate = 0;
    uintptr_t m_player1 = 0;
    uintptr_t m_playerVtable = 0;
    PeerSlot m_slots[5]{}; // indexed by slot 1..4
};

} // namespace s4
