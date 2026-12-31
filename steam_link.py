"""Steamworks 1.65 flat C API, Windows & Linux x64. Only the launcher uses test AppID 480."""
import ctypes as c
import hashlib
import os
from pathlib import Path
import sys
import tempfile


DLL_HASH = "e6d9bafb9a41e42fba7b21553db49f8719027af3f0deb23ff86cfc44d60e776d"
SO_HASH = "eb2dd015b84177cf4f4326fe578aab375fd8931bbbd719c7492420d9777007fe"
CHANNEL = 29441
FRIEND = 3
IMMEDIATE = 4
JOIN_REQUESTED = 337
SESSION_REQUEST = 1251
SESSION_FAILED = 1252
AUTO_RESTART = 32
NO_NAGLE = 1
P, I, U64, B, S = c.c_void_p, c.c_int32, c.c_uint64, c.c_bool, c.c_char_p
Identity = c.c_ubyte * 136


class Callback(c.Structure):
    _fields_ = [("user", I), ("kind", I), ("data", P), ("size", I)]


class Message(c.Structure):
    # Prefix of SteamNetworkingMessage_t. Steam owns and releases the rest.
    _fields_ = [("data", P), ("size", I), ("connection", c.c_uint32), ("peer", Identity)]


class Steam:
    def __init__(self, path):
        expected = DLL_HASH if sys.platform == "win32" else SO_HASH
        if c.sizeof(P) != 8 or not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise OSError("Не удалось проверить 64-битную библиотеку Steamworks.")
        self.dll = c.CDLL(str(path.resolve()))
        self.active = False
        self.transport = None
        self._bind()
        error = c.create_string_buffer(1024)
        # Use the SDK sample's development file in a temporary working directory.
        # Never put an AppID file in Mafia II or pass this ID to the game.
        original = Path.cwd()
        with tempfile.TemporaryDirectory(prefix="Sicily4-") as tmp:
            (Path(tmp) / "steam_appid.txt").write_text("480", encoding="ascii")
            try:
                os.chdir(tmp)
                result = self.init(error)
            finally:
                os.chdir(original)
        if result != 0:
            detail = error.value.decode("utf-8", "replace")[:250]
            raise OSError("Запусти Steam и войди в аккаунт. Запускай лаунчер с теми же правами, что и Steam.\n" + detail)
        self.active = True
        try:
            self.user, self.friends, self.net = self.get_user(), self.get_friends(), self.get_net()
            utils, network_utils = self.get_utils(), self.get_network_utils()
            self.pipe = self.get_pipe()
            if not all((self.user, self.friends, self.net, utils, network_utils, self.pipe)):
                raise OSError("Steamworks недоступен. Обнови клиент Steam.")
            if self.app_id(utils) != 480:
                raise OSError("Steam не подтвердил тестовый AppID 480 (Spacewar).")
            self.me = self.steam_id(self.user)
            if not self.me or not self.logged_on(self.user):
                raise OSError("Steam в автономном режиме. Войди в сеть и повтори.")
            self.dispatch_init()
            self.init_relay(network_utils)
        except Exception:
            self.close()
            raise

    def _bind(self):
        def api(name, result, *args):
            fn = getattr(self.dll, "SteamAPI_" + name)
            fn.argtypes, fn.restype = args, result
            return fn
        self.init = api("InitFlat", I, P)
        self.shutdown = api("Shutdown", None)
        self.get_user = api("SteamUser_v023", P)
        self.get_friends = api("SteamFriends_v018", P)
        self.get_utils = api("SteamUtils_v011", P)
        self.get_net = api("SteamNetworkingMessages_SteamAPI_v002", P)
        self.get_network_utils = api("SteamNetworkingUtils_SteamAPI_v004", P)
        self.init_relay = api("ISteamNetworkingUtils_InitRelayNetworkAccess", None, P)
        self.app_id = api("ISteamUtils_GetAppID", c.c_uint32, P)
        self.logged_on = api("ISteamUser_BLoggedOn", B, P)
        self.steam_id = api("ISteamUser_GetSteamID", U64, P)
        self.friend_count = api("ISteamFriends_GetFriendCount", I, P, I)
        self.friend_at = api("ISteamFriends_GetFriendByIndex", U64, P, I, I)
        self.relationship = api("ISteamFriends_GetFriendRelationship", I, P, U64)
        self.persona = api("ISteamFriends_GetFriendPersonaName", S, P, U64)
        self.online = api("ISteamFriends_GetFriendPersonaState", I, P, U64)
        self.invite_user = api("ISteamFriends_InviteUserToGame", B, P, U64, S)
        self.get_pipe = api("GetHSteamPipe", I)
        self.dispatch_init = api("ManualDispatch_Init", None)
        self.run_frame = api("ManualDispatch_RunFrame", None, I)
        self.get_callback = api("ManualDispatch_GetNextCallback", B, I, c.POINTER(Callback))
        self.free_callback = api("ManualDispatch_FreeLastCallback", None, I)
        self.set_id = api("SteamNetworkingIdentity_SetSteamID64", None, P, U64)
        self.get_id = api("SteamNetworkingIdentity_GetSteamID64", U64, P)
        self.accept = api("ISteamNetworkingMessages_AcceptSessionWithUser", B, P, P)
        self.disconnect = api("ISteamNetworkingMessages_CloseSessionWithUser", B, P, P)
        self.transmit = api("ISteamNetworkingMessages_SendMessageToUser", I, P, P, P, c.c_uint32, I, I)
        self.receive = api("ISteamNetworkingMessages_ReceiveMessagesOnChannel", I, P, I, c.POINTER(P), I)
        self.release = api("SteamNetworkingMessage_t_Release", None, P)

    def friend_list(self):
        result = []
        for i in range(self.friend_count(self.friends, IMMEDIATE)):
            peer = self.friend_at(self.friends, i, IMMEDIATE)
            name = (self.persona(self.friends, peer) or b"?").decode("utf-8", "replace")
            result.append((not self.online(self.friends, peer), name, peer))
        return sorted(result, key=lambda item:(item[0], item[1].casefold()))

    def friend(self, peer):
        return peer != self.me and self.relationship(self.friends, peer) == FRIEND

    def invite(self, peer, code):
        if not self.friend(peer) or not self.invite_user(self.friends, peer, code.encode("ascii")):
            raise OSError("Steam не отправил приглашение. Передай код комнаты другу вручную.")

    def pump(self):
        invitation = None
        cb = Callback()
        self.run_frame(self.pipe)
        for _ in range(128):
            if not self.get_callback(self.pipe, c.byref(cb)):
                break
            try:
                if not cb.data:
                    continue
                if cb.kind == JOIN_REQUESTED and cb.size >= 264 and not self.transport:
                    peer = U64.from_address(cb.data).value
                    code = c.string_at(cb.data + 8, 256).split(b"\0", 1)[0]
                    if code.startswith(b"S4-") and code.isascii() and self.friend(peer):
                        invitation = peer, code.decode("ascii")
                elif cb.kind == SESSION_REQUEST and cb.size >= c.sizeof(Identity) and self.transport:
                    peer = self.get_id(cb.data)
                    if self.transport.allowed(peer):
                        self.accept(self.net, cb.data)
                        self.transport.connected.add(peer)
                elif cb.kind == SESSION_FAILED and cb.size >= c.sizeof(Identity) and self.transport:
                    peer = self.get_id(cb.data)
                    self.disconnect(self.net, cb.data)
                    self.transport.connected.discard(peer)
            finally:
                self.free_callback(self.pipe)
        return invitation

    def identity(self, peer):
        result = Identity()
        self.set_id(result, peer)
        return result

    def close(self, exiting=False):
        if self.active:
            if self.transport:
                self.transport.close()
                try:
                    self.run_frame(self.pipe)
                except OSError:
                    pass
            self.active = False
            # Linux steamclient.so can SIGSEGV inside SteamAPI_Shutdown during process teardown
            # when SteamNetworkingMessages sessions were active; skip shutdown on Linux exit.
            if not (exiting and sys.platform != "win32"):
                self.shutdown()


class SteamSocket:
    """Datagram interface for the existing signed Sicily4 room protocol."""
    def __init__(self, steam, owner, host):
        if not steam.logged_on(steam.user):
            raise OSError("Steam отключён. Проверь соединение.")
        if host and owner != steam.me:
            raise ValueError("Неверный владелец комнаты.")
        if not host and not steam.friend(owner):
            raise ValueError("Хост должен быть в друзьях Steam. Нужны два разных аккаунта.")
        self.steam, self.owner, self.host = steam, owner, host
        self.connected = set()
        steam.transport = self
        if not host:
            # Clear any stale P2P session left over from an earlier room attempt.
            steam.disconnect(steam.net, steam.identity(owner))

    def allowed(self, peer):
        return (self.host or peer == self.owner) and self.steam.friend(peer)

    def send(self, packet):
        self.sendto(packet, self.owner)

    def sendto(self, packet, peer):
        s = self.steam
        if not self.allowed(peer):
            return
        result = s.transmit(s.net, s.identity(peer), packet, len(packet), AUTO_RESTART | NO_NAGLE, CHANNEL)
        if result == 1:
            self.connected.add(peer)
        elif result not in (3, 11, 25):  # no connection, invalid state or queue full
            raise OSError(f"Steam P2P: ошибка отправки {result}. Пересоздай комнату.")

    def recvfrom(self, maximum):
        s = self.steam
        ptr = P()
        n = s.receive(s.net, CHANNEL, c.byref(ptr), 1)
        if n < 0:
            raise OSError("Ошибка чтения пакетов Steam P2P.")
        if not n or not ptr.value:
            raise BlockingIOError()
        try:
            msg = Message.from_address(ptr.value)
            peer = s.get_id(msg.peer)
            if not msg.data or not 0 < msg.size <= maximum or not self.allowed(peer):
                return b"", 0
            return c.string_at(msg.data, msg.size), peer
        finally:
            s.release(ptr)

    def close(self):
        for peer in self.connected:
            self.steam.disconnect(self.steam.net, self.steam.identity(peer))
        self.connected.clear()
        self.steam.transport = None
