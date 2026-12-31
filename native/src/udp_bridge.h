#pragma once

#include <cstdint>

namespace s4 {

constexpr uint16_t kLauncherUdpPort = 29442;
constexpr uint16_t kGameUdpPort = 29443;
constexpr uint16_t kUdpProtoVersion = 1;
constexpr uint32_t kMaxRemotePeers = 3;

#pragma pack(push, 1)

// Game DLL -> Launcher (52 bytes)
struct GamePacket {
    char magic[4];      // "S4G1"
    uint16_t version;   // 1
    uint16_t flags;     // 0
    uint32_t seq;
    uint32_t epoch;
    uint32_t status;    // 0..4
    float x;
    float y;
    float z;
    float dx;
    float dy;
    uint32_t seen;
    uint32_t down;
    uint16_t models;
    uint16_t state;     // weapon (0..63) | firing (64) | crouch (128)
};

// Remote peer entry inside LauncherPacket (28 bytes)
struct PeerEntry {
    uint32_t slot;      // 1..4
    float x;
    float y;
    float z;
    float dx;
    float dy;
    uint32_t state;
};

// Launcher -> Game DLL header (24 bytes)
struct LauncherHeader {
    char magic[4];      // "S4L1"
    uint16_t version;   // 1
    uint16_t peer_count;// 0..3
    uint32_t pulse;
    uint32_t epoch;
    uint8_t active;
    uint8_t models;
    uint16_t reserved;
    uint32_t dead;
};

#pragma pack(pop)

static_assert(sizeof(GamePacket) == 52, "GamePacket must be 52 bytes");
static_assert(sizeof(PeerEntry) == 28, "PeerEntry must be 28 bytes");
static_assert(sizeof(LauncherHeader) == 24, "LauncherHeader must be 24 bytes");

struct LauncherSnapshot {
    bool valid = false;
    uint64_t receivedMs = 0;
    uint32_t pulse = 0;
    uint32_t epoch = 0;
    uint8_t active = 0;
    uint8_t models = 0;
    uint32_t dead = 0;
    uint16_t peerCount = 0;
    PeerEntry peers[kMaxRemotePeers]{};
};

class UdpBridge {
public:
    bool Init();
    void Shutdown();

    // Non-blocking drain of all pending S4L1 packets; keeps the latest valid snapshot.
    void Poll(uint64_t nowMs);

    // Sends a 48-byte S4G1 packet to 127.0.0.1:29442.
    bool Send(const GamePacket& pkt);

    const LauncherSnapshot& Latest() const { return m_latest; }
    uint64_t TxCount() const { return m_txCount; }
    uint64_t RxCount() const { return m_rxCount; }
    uint16_t BoundPort() const { return m_boundPort; }
    bool IsReady() const { return m_ready; }

private:
    uintptr_t m_sock = ~uintptr_t(0);
    bool m_wsaStarted = false;
    bool m_ready = false;
    uint16_t m_boundPort = 0;
    uint32_t m_seq = 0;
    uint64_t m_txCount = 0;
    uint64_t m_rxCount = 0;
    LauncherSnapshot m_latest{};
};

} // namespace s4
