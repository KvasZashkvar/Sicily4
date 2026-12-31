"""Windows launcher and local bridge for the first Chapter 1 firefight."""
import hashlib
import ipaddress
import os
from pathlib import Path
import re
import secrets
import socket
import subprocess
import sys
import time
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
import winreg
import zipfile

from session import EMPTY, Link, PORT, integer, valid
from steam_link import Steam, SteamSocket

PAYLOAD = Path(__file__).resolve().parent / "payload"
STEAM_DLL = (PAYLOAD.parent / "steam" if getattr(sys, "frozen", False) else PAYLOAD) / "steam_api64.dll"
PROFILE = Path(os.environ["LOCALAPPDATA"]) / "Sicily4"
EXE = "Mafia II Definitive Edition.exe"
BUILD = "52598e65fc2967a88369265b93f75533fc06115f5474616c3a0203308cebe2d3"
GOG = "a994904952a1c48bde08e379473b156efb13b9fcb2b55f7dc72df3c195b984e8"
BUILDS = {BUILD: ("Steam 5172789", "dxgi.dll"), GOG: ("GOG 55637712638006256", "dxgi-gog.dll")}
STATUS = ["Загрузка / нет связи с игрой", "Вне первого боя", "На площади",
          "Ждём противников", "Ошибка Lua: Sicily4/error.txt"]


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def mod_file(name):
    if getattr(sys, "frozen", False):
        with zipfile.ZipFile(PAYLOAD.parent / "Sicily4-files.zip") as bundle:
            return bundle.read(name)
    return (PAYLOAD / name).read_bytes()


def user_value(key, name):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key) as k:
            return os.path.expandvars(winreg.QueryValueEx(k, name)[0])
    except OSError:
        return ""


def game_candidates():
    try:
        yield Path((PROFILE / "game.txt").read_text("utf-8"))
    except (OSError, UnicodeError):
        pass
    local = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve().parent
    yield local / EXE
    yield local / "pc" / EXE
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\GOG.com\Games\1449710114",
                                0, winreg.KEY_READ | view) as key:
                yield Path(winreg.QueryValueEx(key, "path")[0]) / "pc" / EXE
        except OSError:
            pass
    steam = user_value(r"Software\Valve\Steam", "SteamPath")
    libraries = []
    if steam:
        libraries.append(Path(steam))
        try:
            vdf = (Path(steam) / "steamapps/libraryfolders.vdf").read_text("utf-8")
            libraries.extend(Path(s.replace("\\\\", "\\")) for s in re.findall(r'"path"\s+"([^"]+)"', vdf))
        except (OSError, UnicodeError):
            pass
    for root in dict.fromkeys(libraries):
        apps = root / "steamapps"
        try:
            data = (apps / "appmanifest_1030830.acf").read_text("utf-8")
            match = re.search(r'"installdir"\s+"([^"\\/]+)"', data)
            if match:
                yield apps / "common" / match[1] / "pc" / EXE
        except (OSError, UnicodeError):
            pass
        yield from (apps / "common").glob("Mafia*II*/pc/" + EXE)
    for drive in os.listdrives():
        if drive[:1].upper() in ("A", "B"):
            continue
        for base in ("Games", "GOG Games", "Игры", "Program Files (x86)", "Program Files", ""):
            yield from (Path(drive) / base).glob("Mafia*/pc/" + EXE)


def game_path(value):
    path = Path(value.strip().strip('"'))
    if path.name.lower() == "launcher.exe" and path.parent.name.lower() == "mafia2launcher":
        path = path.parent.parent / EXE
    elif path.is_dir() and value.strip():
        path = path / EXE if (path / EXE).is_file() else path / "pc" / EXE
    return path


def find_game():
    fallback = ""
    for path in dict.fromkeys(game_candidates()):
        if path.name.lower() != EXE.lower() or not path.is_file():
            continue
        fallback = fallback or str(path)
        try:
            if digest(path) in BUILDS:
                return str(path)
        except OSError:
            continue
    return fallback


def backup_profile():
    docs = user_value(r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders", "Personal")
    folder = Path(docs or Path.home() / "Documents") / "My Games/Mafia II Definitive Edition"
    target = PROFILE / "before-Sicily4.zip"
    if target.exists() or not folder.is_dir():
        return
    files = [p for p in folder.rglob("*") if p.is_file() and not p.is_symlink()]
    if files:
        with zipfile.ZipFile(target.with_suffix(".tmp"), "w", zipfile.ZIP_DEFLATED) as z:
            for path in files:
                z.write(path, path.relative_to(folder))
        target.with_suffix(".tmp").replace(target)


def launch(exe, expected):
    if expected not in BUILDS or digest(exe) != expected:
        raise ValueError("Файл игры изменился. Закрой лаунчер и проверь версию.")
    if expected == BUILD and len(exe.parents) > 3 and (exe.parents[3] / "appmanifest_1030830.acf").is_file():
        os.startfile("steam://rungameid/1030830")
    else:
        env = {k:v for k,v in os.environ.items() if k.lower() not in ("steamappid","steamgameid","steamoverlaygameid")}
        subprocess.Popen([str(exe)], cwd=exe.parent, env=env)


NETWORKS = [ipaddress.ip_network(s) for s in (
    "26.0.0.0/8", "100.64.0.0/10", "192.168.0.0/16", "10.0.0.0/8", "172.16.0.0/12", "25.0.0.0/8")]


def addresses():
    try:
        ips = [ipaddress.IPv4Address(s) for s in socket.gethostbyname_ex(socket.gethostname())[2]]
    except OSError:
        return []
    return list(dict.fromkeys(str(ip) for net in NETWORKS for ip in ips if ip in net))


def invitation(ip, count):
    if ip not in addresses():
        raise ValueError("Нет адреса локальной сети. Подключись к Wi-Fi, Ethernet или VPN для игры.")
    return f"S4-{count}-{ip}-{secrets.token_hex(10)}"


INVITE_PATTERN = r"S4-([234])-(T[0-9]{17}|[0-9.]{7,15})-([a-f0-9]{20})"


def invite_text(text):
    # Chat apps sometimes replace hyphens or insert invisible separators.
    text = re.sub("[\u200b-\u200f\u2060\ufeff]", "", text)
    text = re.sub(r"\s*[-‐‑‒–—−]\s*", "-", text)
    codes = [m[0] for m in re.finditer(r"(?<![A-Za-z0-9])" + INVITE_PATTERN + r"(?![A-Za-z0-9])", text, re.I)]
    if len(codes) > 1:
        raise ValueError("Скопируй только одно приглашение.")
    if not codes:
        raise ValueError("Код не найден. Скопируй всю строку от S4- до последнего символа.")
    return codes[0]


def parse_invite(text):
    m = re.fullmatch(INVITE_PATTERN, invite_text(text), re.I)
    if m:
        if m[2][0].upper() == "T":
            owner = int(m[2][1:])
            if owner >> 32 != 0x01100001 or not owner & 0xffffffff:
                raise ValueError("Неверный SteamID в приглашении.")
            return owner, bytes.fromhex(m[3]), int(m[1])
        try:
            ip = ipaddress.IPv4Address(m[2])
            if any(ip in net for net in NETWORKS):
                return (str(ip), PORT), bytes.fromhex(m[3]), int(m[1])
        except ValueError:
            pass
    raise ValueError("В приглашении неверный адрес. Проверь сеть хоста.")


def install(exe, remove=False, expected=None):
    if not exe.is_file() or exe.name.lower() != EXE.lower():
        raise ValueError("Укажи файл pc\\" + EXE)
    pc = exe.parent
    mod = pc / "Sicily4"
    build = digest(exe)
    if not remove and (build not in BUILDS or (expected and build != expected)):
        raise ValueError("Нужна сборка Steam 5172789 или GOG 55637712638006256. Файлы игры не изменены.")
    dll = pc / "dxgi.dll"
    if remove:
        # A game update can change the EXE without changing our installed DLL.
        build = next((k for k, (_, file) in BUILDS.items()
                      if dll.is_file() and digest(dll) == hashlib.sha256(mod_file(file)).hexdigest()), BUILD)
    files = [(mod_file("tick.lua"), mod / "tick.lua"), (mod_file(BUILDS[build][1]), dll)]
    if mod.is_symlink() or mod.is_junction() or (mod.exists() and not (mod / "tick.lua").is_file()):
        raise ValueError("Папка pc\\Sicily4 занята. Ничего не изменено.")
    if remove and not (mod / "tick.lua").is_file():
        raise ValueError("Мод не установлен.")
    for src, dst in files:
        if dst.is_symlink() or (dst.exists() and digest(dst) != hashlib.sha256(src).hexdigest()):
            raise ValueError(f"Файл уже занят другим модом или изменён: {dst.name}")
    if remove:
        for _, dst in reversed(files):
            dst.unlink(missing_ok=True)
        for name in ("in.txt", "in.tmp", "out.txt", "error.txt"):
            (mod / name).unlink(missing_ok=True)
        if not any(mod.iterdir()):
            mod.rmdir()
        return
    PROFILE.mkdir(parents=True, exist_ok=True)
    backup_profile()
    (PROFILE / "game.txt").write_text(str(exe), "utf-8")
    mod.mkdir(exist_ok=True)
    created = []
    try:
        for src, dst in files:
            if not dst.exists():
                with dst.open("xb") as f:
                    created.append(dst)
                    f.write(src)
    except OSError:
        for dst in reversed(created):
            dst.unlink(missing_ok=True)
        if not any(mod.iterdir()):
            mod.rmdir()
        raise
    return mod


class Bridge:
    def __init__(self, folder):
        self.folder = folder
        self.output = folder / "out.txt"
        self.stamp = self.output.stat().st_mtime_ns if self.output.exists() else None
        self.last = -100
        self.data = (EMPTY, 0, 0)

    def read(self):
        try:
            stamp = self.output.stat().st_mtime_ns
            if stamp != self.stamp:
                raw = self.output.read_text("ascii")
                tokens = raw.replace(",", ".").split()
                if raw.endswith("\n") and len(tokens) == 10:
                    epoch, status = map(int, tokens[:2])
                    row = [status, *map(float, tokens[2:7]), *map(int, tokens[7:9])]
                    count = int(tokens[9])
                    if valid(row) and integer(epoch, 2**31) and integer(count, 4):
                        self.last, self.stamp = time.monotonic(), stamp
                        self.data = (row, epoch, count)
        except (OSError, ValueError):
            pass
        return self.data if time.monotonic() - self.last < 1.6 else (EMPTY, 0, 0)

    def write(self, slot, snapshot, models):
        epoch, active, dead, rows = snapshot
        peers = [r for i,r in enumerate(rows) if slot != i and active]
        values = [time.monotonic_ns() // 1000000, epoch, active, dead, int(models), len(peers)]
        for i, row in enumerate(rows):
            if i != slot and active:
                values.extend([i+1] + [f"{v:.4f}" for v in row[1:6]])
        tmp = self.folder / "in.tmp"
        try:
            tmp.write_text(" ".join(map(str,values)) + "\n", "ascii")
            tmp.replace(self.folder / "in.txt")
        except PermissionError:
            # The game may briefly hold the previous frame open on Windows.
            pass

    def close(self):
        try:
            (self.folder / "in.txt").unlink(missing_ok=True)
        except OSError:
            pass


class App:
    def __init__(self, win):
        self.win = win
        win.title("Sicily 4   ·   Mafia II: Definitive Edition")
        bg, paper, gold, gray = "#14191c", "#f5edde", "#f2be70", "#b9c4c9"
        win.configure(bg=bg)
        win.resizable(False, False)
        win.protocol("WM_DELETE_WINDOW", self.close)
        self.link = self.bridge = None
        self.steam = None
        self.friend_window = None
        self.is_steam = False
        self.path = tk.StringVar(value=find_game())
        self.models = tk.BooleanVar(value=False)
        self.size = tk.IntVar(value=2)
        self.code = tk.StringVar()
        ips = addresses()
        self.ip = tk.StringVar(value=ips[0] if ips else "")
        style = ttk.Style()
        style.theme_use("clam")
        style.configure(".", font=("Segoe UI", 10), padding=6)
        style.configure("TButton", background="#30393e", foreground=paper, borderwidth=0)
        style.map("TButton", background=[("active","#43525b")])
        style.configure("Go.TButton", font=("Segoe UI Semibold",11), background=gold,
                        foreground=bg, padding=11)
        style.map("Go.TButton", background=[("active","#ffcf88")])
        style.configure("TCheckbutton",background=bg, foreground=paper)
        style.map("TCheckbutton",background=[("active","#30393e")])
        body = tk.Frame(win, bg=bg, padx=26, pady=22)
        body.pack(fill="both")
        def label(parent, text, color=gray, font=("Segoe UI",10), **kwargs):
            item = tk.Label(parent,text=text,fg=color,bg=bg,font=font,justify="left",anchor="w",**kwargs)
            item.pack(fill="x",pady=3)
            return item
        label(body,"MAFIA II    /    DEFINITIVE EDITION",gold,("Segoe UI Semibold",9))
        label(body,"Сицилия",paper,("Georgia",27,"bold"))
        label(body,"Первый бой главы 1   ·   Прототип   ·   Steam или LAN")
        tk.Frame(body,bg="#3d464a",height=1).pack(fill="x",pady=14)
        self.home = tk.Frame(body,bg=bg)
        self.home.pack(fill="x")
        self.game = label(self.home,"",paper,wraplength=490)
        self.pick_game = ttk.Button(self.home,text="Выбрать файл игры…",command=self.browse)
        self.game_label()
        label(self.home,"Мод установится автоматически. Игра запустится, когда все войдут.",wraplength=490)
        self.steam_button = ttk.Button(self.home,text="Подключить Steam  ·  Spacewar",command=self.toggle_steam)
        self.steam_button.pack(fill="x",pady=(10,0))
        self.steam_status = label(self.home,"Для приглашений Steam оба игрока подключают Steam здесь.",wraplength=495)
        self.host_button = ttk.Button(self.home,style="Go.TButton",
                                      command=lambda:self.start(True))
        self.host_button.pack(fill="x",pady=(13,18))
        self.size.trace_add("write", self.title)
        self.title()
        label(self.home,"Есть приглашение от друга?",paper)
        join = tk.Frame(self.home,bg=bg)
        join.pack(fill="x")
        self.entry = ttk.Entry(join, textvariable=self.code, width=42)
        self.entry.pack(side="left",fill="x",expand=True)
        self.entry.bind("<Return>",lambda _:self.start(False))
        self.entry.bind("<Control-KeyPress>",self.invite_key)
        self.entry.bind("<<Paste>>",self.paste)
        self.entry.bind("<Shift-Insert>",self.paste)
        self.context = tk.Menu(self.entry,tearoff=False)
        self.context.add_command(label="Вставить",command=self.paste)
        self.context.add_command(label="Очистить",command=lambda:self.code.set(""))
        self.entry.bind("<Button-3>", lambda e:self.context.tk_popup(e.x_root,e.y_root))
        self.paste_button = ttk.Button(join,text="Вставить",command=self.paste)
        self.paste_button.pack(side="left",padx=5)
        self.join_button = ttk.Button(join,text="Войти",command=lambda:self.start(False))
        self.join_button.pack(side="left")
        self.feedback = label(self.home,"",gray,wraplength=490)
        self.code.trace_add("write",self.validate_invite)
        self.validate_invite()
        self.entry.focus_set()
        self.settings = tk.Frame(self.home,bg=bg)
        self.more = ttk.Button(self.home,text="Настройки и удаление",command=self.expand)
        self.more.pack(fill="x",pady=(20,0))
        label(self.settings,"Путь к игре")
        row = tk.Frame(self.settings,bg=bg)
        row.pack(fill="x")
        ttk.Entry(row,textvariable=self.path,width=44).pack(side="left",fill="x",expand=True)
        ttk.Button(row,text="Обзор…",command=self.browse).pack(side="right")
        label(self.settings,"Сеть хоста                                       Игроков")
        row = tk.Frame(self.settings,bg=bg)
        row.pack(fill="x")
        self.network = ttk.Combobox(row,textvariable=self.ip,values=ips,width=23,state="readonly")
        self.network.pack(side="left")
        ttk.Combobox(row,textvariable=self.size,values=(2,3,4),width=4,state="readonly").pack(side="left",padx=12)
        ttk.Button(row,text="Удалить мод",command=self.remove).pack(side="right")
        self.model_box = ttk.Checkbutton(self.settings,text="Модели друзей через NPC (только Steam, риск сбоя миссии)",
                                         variable=self.models)
        self.model_box.pack(anchor="w",pady=6)
        self.game_label()
        self.room = tk.Frame(body,bg=bg)
        self.heading = label(self.room,"",gold,("Segoe UI Semibold",14))
        self.share = tk.Frame(self.room,bg=bg)
        ttk.Entry(self.share,textvariable=self.code,state="readonly",width=40).pack(side="left",fill="x",expand=True)
        self.copy_button = ttk.Button(self.share,text="Копировать",command=self.copy)
        self.copy_button.pack(side="right",padx=(6,0))
        self.friends_button = ttk.Button(self.room,text="Пригласить друга в Steam",style="Go.TButton",command=self.show_friends)
        self.status = label(self.room,"",paper,height=5,width=60,wraplength=490)
        self.hint = label(self.room,"",wraplength=485,height=3)
        ttk.Button(self.room,text="Выйти из комнаты",command=self.stop).pack(fill="x",pady=(10,0))
        self.update()

    def title(self,*_):
        mode = "Steam" if self.steam else "LAN"
        self.host_button.configure(text=f"Создать комнату {mode} на {self.size.get()} и играть")

    def enable_steam(self):
        if not self.steam:
            self.steam = Steam(STEAM_DLL)
            self.steam_button.configure(text="Отключить Steam и вернуться в LAN")
            self.steam_status.configure(text="Steam подключён. Можно принять приглашение или создать комнату.",fg="#9fe1b6")
            self.network.configure(state="disabled")
            self.title()

    def toggle_steam(self):
        if self.steam:
            self.steam.close()
            self.steam = None
            self.steam_button.configure(text="Подключить Steam  ·  Spacewar")
            self.steam_status.configure(text="Включена локальная сеть. Для игры через Steam подключись снова.",fg="#b9c4c9")
            self.network.configure(state="readonly")
            self.title()
        else:
            try:
                self.enable_steam()
            except OSError as e:
                messagebox.showerror("Steam",str(e))

    def show_friends(self):
        if self.friend_window and self.friend_window.winfo_exists():
            self.friend_window.lift()
            return
        panel = self.friend_window = tk.Toplevel(self.win)
        panel.title("Пригласить друга · Steam")
        panel.transient(self.win)
        panel.configure(bg="#14191c",padx=16,pady=16)
        note = tk.Label(panel,bg="#14191c",fg="#f5edde",wraplength=390,justify="left",
                        text="Попроси друга открыть Sicily4 и подключить Steam перед приглашением.")
        note.pack(fill="x",pady=8)
        listing = tk.Listbox(panel,width=48,height=10,exportselection=False,font=("Segoe UI",10))
        listing.pack(fill="both",expand=True)
        friends = []
        def reload_list():
            friends[:] = self.steam.friend_list()
            listing.delete(0,"end")
            for offline, name, peer in friends:
                listing.insert("end",f"{'Не в сети' if offline else 'В сети'}   ·   {name}   ({peer & 0xffffffff})")
            if not friends:
                note.configure(text="Список друзей пуст. Проверь Steam или обнови список.")
        def send():
            selected = listing.curselection()
            if not selected or not self.link or not self.is_steam:
                return
            _, name, peer = friends[selected[0]]
            try:
                self.steam.invite(peer, self.code.get())
                note.configure(text=f"Steam принял приглашение для {name}. Если оно не придёт, отправь код комнаты.")
            except OSError as e:
                note.configure(text=str(e))
        ttk.Button(panel,text="Пригласить выбранного друга",command=send).pack(fill="x",pady=8)
        ttk.Button(panel,text="Обновить список",command=reload_list).pack(fill="x")
        reload_list()

    def handle_invitation(self, invitation):
        peer, code = invitation
        try:
            owner, _, count = parse_invite(code)
        except ValueError:
            return
        if owner != peer or self.link:
            return
        self.code.set(invite_text(code))
        self.feedback.configure(text=f"Steam: приглашение на {count} игроков принято. Нажми «Войти».",fg="#9fe1b6")
        self.win.deiconify()
        self.win.lift()
        self.join_button.focus_set()

    def game_label(self):
        try:
            build = digest(game_path(self.path.get()))
        except OSError:
            build = None
        if hasattr(self,"model_box"):
            self.model_box.configure(state="normal" if build == BUILD else "disabled")
        if build in BUILDS:
            self.pick_game.pack_forget()
            text = "Игра найдена   ·   " + BUILDS[build][0]
            if build == GOG:
                text += "   ·   без моделей друзей"
        else:
            if not self.pick_game.winfo_manager():
                self.pick_game.pack(fill="x",after=self.game,pady=4)
            text = ("Сборка не поддерживается." if build else "Игра не найдена.") + \
                "\nОткрой папку игры → pc → " + EXE
        self.game.configure(text=text)

    def expand(self):
        if self.settings.winfo_manager():
            self.settings.pack_forget()
            self.more.configure(text="Настройки и удаление")
        else:
            self.network.configure(values=addresses())
            self.settings.pack(fill="x")
            self.more.configure(text="Скрыть настройки")

    def browse(self):
        path = filedialog.askopenfilename(parent=self.win,title="Папка игры → pc → " + EXE,
                                          filetypes=[("Файл игры",(EXE,)),("Программы","*.exe")])
        if path:
            self.path.set(str(game_path(path)))
            self.game_label()
        return path

    def copy(self):
        try:
            self.win.clipboard_clear()
            self.win.clipboard_append(self.code.get())
        except tk.TclError:
            self.copy_button.configure(text="Повторить")
            return
        self.copy_button.configure(text="Скопировано")

    def invite_key(self, event):
        # Windows virtual keys do not depend on the active keyboard layout.
        if event.keycode == 86 or event.keysym.lower() in ("v", "cyrillic_em"):
            return self.paste()
        if event.keycode == 65:
            self.entry.selection_range(0,"end")
            return "break"

    def validate_invite(self,*_):
        text = self.code.get().strip()
        if not text:
            self.feedback.configure(text="Скопируй код S4-… и нажми «Вставить».",fg="#b9c4c9")
            return
        try:
            addr, _, count = parse_invite(text)
            name = "Steam" if isinstance(addr,int) else "LAN"
            self.feedback.configure(text=f"Приглашение {name} на {count} игроков. Нажми «Войти».",fg="#9fe1b6")
        except ValueError as e:
            self.feedback.configure(text=str(e),fg="#ffbc98")

    def paste(self, event=None):
        self.entry.focus_set()
        try:
            text = self.win.clipboard_get()
            code = invite_text(text)
            parse_invite(code)
        except (tk.TclError, ValueError) as e:
            self.code.set("")
            msg = str(e) if isinstance(e,ValueError) else "Нет текста в буфере. Скопируй код и повтори."
            self.feedback.configure(text=msg,fg="#ffbc98")
        else:
            self.code.set(code)
            self.entry.icursor("end")
            self.entry.xview_moveto(0)
        return "break"

    def remove(self):
        if self.link:
            return messagebox.showinfo("Sicily 4","Сначала отключи связь и закрой игру.")
        try:
            install(Path(self.path.get().strip('"')),True)
            messagebox.showinfo("Sicily 4","Мод удалён.")
        except (OSError,ValueError) as e:
            messagebox.showerror("Удаление",str(e))

    def stop(self):
        if self.friend_window and self.friend_window.winfo_exists():
            self.friend_window.destroy()
        self.friend_window = None
        self.friends_button.pack_forget()
        self.is_steam = False
        if self.link:
            self.link.sock.close()
            if self.bridge:
                self.bridge.close()
            self.link = self.bridge = None
        self.room.pack_forget()
        self.home.pack(fill="x")
        self.code.set("")

    def close(self):
        self.stop()
        if self.steam:
            self.steam.close()
        self.win.destroy()

    def start(self, host):
        if self.link:
            return
        try:
            if host and self.steam:
                code = f"S4-{self.size.get()}-T{self.steam.me}-{secrets.token_hex(10)}"
            elif host:
                ips = addresses()
                if ips and self.ip.get() not in ips:
                    self.ip.set(ips[0])
                code = invitation(self.ip.get(), self.size.get())
            else:
                if not self.code.get().strip():
                    self.paste()
                    if not self.code.get():
                        return
                code = invite_text(self.code.get())
            addr, key, self.count = parse_invite(code)
            selected = game_path(self.path.get())
            if not selected.is_file():
                self.path.set(find_game())
                self.game_label()
                if not self.path.get():
                    self.feedback.configure(text="Сначала нажми «Выбрать файл игры…» выше.",fg="#ffbc98")
                    self.pick_game.focus_set()
                    return
                selected = game_path(self.path.get())
            self.exe = selected.resolve()
            self.build = digest(self.exe)
            self.is_steam = isinstance(addr,int)
            transport = None
            if self.is_steam:
                self.enable_steam()
                transport = SteamSocket(self.steam,addr,host)
            self.link = Link(addr, key, host, self.count, transport)
            self.bridge = Bridge(install(self.exe, expected=self.build))
            self.started = False
            self.since = time.monotonic()
            self.launch_error = ""
            self.full_since = None
            self.code.set(code)
            self.home.pack_forget()
            if host:
                self.copy_button.configure(text="Копировать")
                self.share.pack(fill="x",before=self.status,pady=8)
                if self.is_steam:
                    self.friends_button.pack(fill="x",before=self.status,pady=5)
            else:
                self.share.pack_forget()
            self.room.pack(fill="x")
        except (OSError, ValueError, tk.TclError) as e:
            if self.link:
                self.stop()
                if not host:
                    self.code.set(code)
            messagebox.showerror("Не удалось запустить", str(e))

    def refresh(self):
        row, ack, models = self.bridge.read()
        slot, snapshot = self.link.step(row, ack)
        epoch, active, dead, rows = snapshot
        self.bridge.write(slot, snapshot, self.build == BUILD and self.models.get())
        now = time.monotonic()
        if len(rows) == self.count:
            if self.full_since is None:
                self.full_since = now
            if not self.started and now - self.full_since > 1:
                self.started = True
                self.since = now
                if self.bridge.last < 0:
                    try:
                        launch(self.exe, self.build)
                    except (OSError,ValueError) as e:
                        self.launch_error = str(e)
        else:
            self.full_since = None
        mode = "Steam" if self.is_steam else "LAN"
        self.heading.configure(text=f"{mode}   ·   {'Общий бой' if active else 'В комнате'}   ·   {len(rows)} из {self.count}")
        lines = [f"Игрок {i+1}{'  (ты)' if i == slot else ''}    ·    " +
                 (STATUS[r[0]] if self.started or r[0] else "В комнате") for i,r in enumerate(rows)]
        if active:
            lines.append(f"Событий боя: {dead.bit_count()}    ·    Моделей друзей: {models}")
        self.status.configure(text="\n".join(lines) or "Подключение к комнате…")
        if self.is_steam and not epoch:
            hint = "Проверь, что хост в сети и комната открыта. Если хост пересоздал её, нужен новый код." if now-self.since>12 else "Steam соединяет вас с хостом…"
        elif self.is_steam and self.link.room and len(rows) < self.count:
            hint = "Пригласи друга через Steam или передай ему код выше. Игра запустится, когда все подключатся."
        elif not epoch:
            hint = "Проверь, что хост в той же локальной сети или игровом VPN и разрешил UDP 29441." if now-self.since>6 else "Ищем хоста…"
        elif len(rows) < self.count:
            hint = ("Скопируй приглашение выше и отправь друзьям. " if self.link.room else "") + "Игра запустится, когда все войдут."
        elif self.launch_error:
            hint = self.launch_error
        elif self.started and now-self.since>35 and self.bridge.last < 0:
            hint = "Нет сигнала от мода. Если игра не открылась, запусти её обычным способом. Проверь pc\\ScriptHook.log."
        elif active:
            hint = "Команда на площади. Связь включена, оставь это окно открытым."
        else:
            hint = "Выберите главу 1 с начала и дождитесь всех на площади. Лаунчер оставьте открытым."
        self.hint.configure(text=hint)

    def update(self):
        if self.steam:
            invitation = self.steam.pump()
            if invitation and not self.link:
                self.handle_invitation(invitation)
        if self.link:
            try:
                self.refresh()
            except OSError as e:
                self.stop()
                messagebox.showerror("Связь прервана",str(e))
        self.win.after(85,self.update)


if __name__ == "__main__":
    window = tk.Tk()
    App(window)
    window.mainloop()
