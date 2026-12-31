#include "udp_bridge.h"
#include "log.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstring>

namespace s4 {

bool UdpBridge::Init() {
    if (m_ready) return true;

    WSADATA wsa{};
    int err = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (err != 0) {
        Log("udp: WSAStartup failed (%d)", err);
        return false;
    }
    m_wsaStarted = true;

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        Log("udp: socket() failed (%d)", WSAGetLastError());
        return false;
    }

    int reuse = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    u_long nonBlocking = 1;
    if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0) {
        Log("udp: ioctlsocket(FIONBIO) failed (%d)", WSAGetLastError());
        closesocket(s);
        return false;
    }

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(kGameUdpPort);

    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        // Fallback to ephemeral port if 29443 is busy; launcher replies to sender address.
        local.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
            Log("udp: bind() failed (%d)", WSAGetLastError());
            closesocket(s);
            return false;
        }
    }

    sockaddr_in bound{};
    int boundLen = sizeof(bound);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        m_boundPort = ntohs(bound.sin_port);
    }

    m_sock = static_cast<uintptr_t>(s);
    m_ready = true;
    Log("udp: ready on 127.0.0.1:%u -> launcher 127.0.0.1:%u",
        static_cast<unsigned>(m_boundPort),
        static_cast<unsigned>(kLauncherUdpPort));
    return true;
}

void UdpBridge::Shutdown() {
    if (m_sock != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(m_sock));
        m_sock = ~uintptr_t(0);
    }
    if (m_wsaStarted) {
        WSACleanup();
        m_wsaStarted = false;
    }
    m_ready = false;
}

void UdpBridge::Poll(uint64_t nowMs) {
    if (!m_ready) return;

    SOCKET s = static_cast<SOCKET>(m_sock);
    uint8_t buf[256];

    for (int i = 0; i < 32; ++i) {
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                         reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK || err == WSAECONNRESET) break;
            break;
        }

        if (n < static_cast<int>(sizeof(LauncherHeader))) continue;

        LauncherHeader hdr{};
        std::memcpy(&hdr, buf, sizeof(hdr));
        if (std::memcmp(hdr.magic, "S4L1", 4) != 0) continue;
        if (hdr.version != kUdpProtoVersion) continue;
        if (hdr.peer_count > kMaxRemotePeers) continue;

        int expected = static_cast<int>(sizeof(LauncherHeader) + hdr.peer_count * sizeof(PeerEntry));
        if (n != expected) continue;

        m_latest.valid = true;
        m_latest.receivedMs = nowMs;
        m_latest.pulse = hdr.pulse;
        m_latest.epoch = hdr.epoch;
        m_latest.active = hdr.active;
        m_latest.models = hdr.models;
        m_latest.dead = hdr.dead;
        m_latest.peerCount = hdr.peer_count;
        if (hdr.peer_count > 0) {
            std::memcpy(m_latest.peers, buf + sizeof(LauncherHeader),
                        hdr.peer_count * sizeof(PeerEntry));
        }
        ++m_rxCount;
    }
}

bool UdpBridge::Send(const GamePacket& pktIn) {
    if (!m_ready) return false;

    GamePacket pkt = pktIn;
    std::memcpy(pkt.magic, "S4G1", 4);
    pkt.version = kUdpProtoVersion;
    pkt.seq = ++m_seq;

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    dst.sin_port = htons(kLauncherUdpPort);

    int sent = sendto(static_cast<SOCKET>(m_sock),
                      reinterpret_cast<const char*>(&pkt),
                      sizeof(pkt),
                      0,
                      reinterpret_cast<const sockaddr*>(&dst),
                      sizeof(dst));
    if (sent == sizeof(pkt)) {
        ++m_txCount;
        return true;
    }
    return false;
}

} // namespace s4
