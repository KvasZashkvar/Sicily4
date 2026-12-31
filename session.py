"""Four slots, one host. All traffic is numeric, authenticated and idempotent."""
from dataclasses import dataclass
import hashlib
import hmac
import json
import math
import secrets
import socket
import time

PORT = 29441
EMPTY = [0, 0, 0, 0, 0, 0, 0, 0, 0]
LIMIT = 2**24


def integer(n, limit=2**53):
    return type(n) is int and 0 <= n < limit


def valid(row):
    return (type(row) is list and len(row) in (8, 9) and integer(row[0], 5)
            and all(type(v) in (int, float) and -20000 <= v <= 20000 for v in row[1:6])
            and all(abs(v) <= 1.01 for v in row[4:6])
            and integer(row[6], LIMIT) and integer(row[7], LIMIT)
            and (len(row) == 8 or integer(row[8], 256)))


def normalize(row):
    return row if len(row) == 9 else [*row, 0]


def encode(key, data):
    body = json.dumps(data, separators=(",", ":"), allow_nan=False).encode("ascii")
    return hmac.digest(key, body, hashlib.sha256) + body


def decode(key, packet):
    if len(packet) < 35 or len(packet) > 1400:
        return None
    mac, body = packet[:32], packet[32:]
    if not hmac.compare_digest(mac, hmac.digest(key, body, hashlib.sha256)):
        return None
    try:
        obj = json.loads(body.decode("ascii"))
        if type(obj) is list and len(obj) == 6 and all(integer(n) for n in obj[:5]):
            return obj
    except (ValueError, RecursionError):
        pass
    return None


@dataclass
class Peer:
    addr: tuple | int
    seq: int
    seen: float
    epoch: int
    row: list


class Room:
    def __init__(self, count=4):
        self.count = count
        self.peers = {}
        self.seq = 0
        self.reset()

    def reset(self):
        self.epoch = secrets.randbelow(2**31 - 1) + 1
        self.active = False
        self.dead = 0
        self.shared = 0

    def receive(self, msg, addr, now):
        if not msg:
            return
        kind, client, seq, epoch, _, row = msg
        if kind != 1 or not client or not valid(row):
            return
        if client in self.peers:
            old = self.peers[client]
            if old.addr != addr or seq <= old.seq:
                return
        elif len(self.peers) >= self.count - 1 or any(p.addr == addr for p in self.peers.values()):
            return
        self.peers[client] = Peer(addr, seq, now, epoch, normalize(row))

    def step(self, local, epoch, now):
        self.seq += 1
        for client, p in list(self.peers.items()):
            if now - p.seen > 5:
                del self.peers[client]
        rows = [normalize(local)] + [p.row if now - p.seen < 2 else EMPTY for p in self.peers.values()]
        ready = (len(rows) == self.count and epoch == self.epoch
                 and all(p.epoch == self.epoch for p in self.peers.values())
                 and all(r[0] == 2 for r in rows))
        if self.active and not ready:
            self.reset()
        if ready:
            common = LIMIT - 1
            for r in rows:
                common &= r[6]
            if not self.active and common and all(math.dist(r[1:4], local[1:4]) < 80 for r in rows):
                self.active = True
            if self.active:
                # Only enemies seen alive by every participant in this attempt.
                self.shared |= common
                for r in rows:
                    self.dead |= r[7] & self.shared
        return [self.epoch, int(self.active), self.dead, rows]


class Link:
    def __init__(self, address, key, host, count=4, transport=None):
        self.key = key
        self.sock = transport
        self.client = secrets.randbits(48) or 1
        self.seq = self.last = 0
        self.seen = -100
        self.snapshot = [0, 0, 0, []]
        self.room = Room(count) if host else None
        if transport is None:
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.sock.setblocking(False)
            try:
                if host:
                    self.sock.bind(address)
                else:
                    self.sock.connect(address)
            except OSError:
                self.sock.close()
                raise

    def step(self, local, epoch):
        now = time.monotonic()
        self.seq += 1
        if not self.room:
            try:
                self.sock.send(encode(self.key, [1, self.client, self.seq, epoch, 0, local]))
            except (BlockingIOError, ConnectionResetError):
                pass
        for _ in range(64):
            try:
                packet, addr = self.sock.recvfrom(2048)
            except (BlockingIOError, ConnectionResetError):
                break
            except OSError as e:
                if getattr(e, "winerror", None) == 10040:
                    continue
                raise
            msg = decode(self.key, packet)
            if self.room:
                self.room.receive(msg, addr, now)
            elif msg:
                kind, client, seq, remote_epoch, slot, data = msg
                if (kind == 2 and client == self.client and seq > self.last
                        and type(data) is list and len(data) == 3 and integer(data[0], 2)
                        and integer(data[1], LIMIT) and type(data[2]) is list
                        and 1 <= slot < len(data[2]) <= 4 and all(map(valid, data[2]))):
                    self.last, self.seen = seq, now
                    self.snapshot = [remote_epoch, data[0], data[1], [normalize(r) for r in data[2]]]
                    self.slot = slot
        if self.room:
            snapshot = self.room.step(local, epoch, now)
            for i, (client, p) in enumerate(self.room.peers.items(), 1):
                data = [2, client, self.seq, snapshot[0], i, snapshot[1:]]
                try:
                    self.sock.sendto(encode(self.key, data), p.addr)
                except (BlockingIOError, ConnectionResetError):
                    pass
            return 0, snapshot
        if now - self.seen > 2:
            return 0, [0, 0, 0, []]
        return self.slot, self.snapshot
