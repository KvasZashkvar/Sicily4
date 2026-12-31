# Sicily4 — План перехода на движковый C++ кооп (Mafia II: DE)

Документ-бриф для следующей сессии разработки. Содержит текущее состояние проекта, проверенные факты об окружении и движке, а также поэтапный план реализации коопа напрямую внутри C++ DLL.

---

## 1. Окружение и пути на машине

- **Репозиторий:** `/home/im4x/.gemini/antigravity/scratch/Sicily4` (ветка `main`, открывать как активный workspace)
- **Установленная игра (GOG `55637712638006256`):** `/home/im4x/Games/Mafia2DE`
  - Исполняемый файл: `/home/im4x/Games/Mafia2DE/pc/Mafia II Definitive Edition.exe`
  - SHA-256: `a994904952a1c48bde08e379473b156efb13b9fcb2b55f7dc72df3c195b984e8`
  - Префикс Proton: `/home/im4x/Games/Mafia2DE/proton-pfx`
  - Скрипт запуска: `/home/im4x/Games/Mafia2DE/launch-proton.sh` (`Proton - Experimental`, `WINEDLLOVERRIDES="dxgi=n,b"`)
- **ОС:** Linux (Fedora Silverblue / Bazzite), Python 3 + Tkinter 9.0, `luajit`, `objdump`, `readelf`, `nm`, `podman`, `brew`.
- **Кросс-сборка Windows `Sicily4.exe` с Linux:**
  - Кэшированный Windows x64 Python 3.12.8 + Tk + PyInstaller: `/home/im4x/.cache/winpy312` (префикс `/home/im4x/.cache/winpy-pfx`).
  - Готовые сборки для друга копируются в `/home/im4x/Downloads/Sicily4.exe` и `/home/im4x/Downloads/Sicily4.zip`.
- **Важное требование:** всегда поддерживать **обе платформы — Windows x64 и Linux x64 (Proton)** в единой кодовой базе.

---

## 2. Что уже сделано и подтверждено тестами

1. **Кроссплатформенный лаунчер и транспорт (Windows + Linux):**
   - `Sicily4.py` портирован на нативный Linux с сохранением 100% совместимости с Windows.
   - `steam_link.py` работает нативно на Windows (`payload/steam_api64.dll`) и Linux (`payload/libsteam_api.so` из `Steamworks.NET Standalone 2025.165.0`, AppID 480 / Spacewar).
   - Исправлены две реальные проблемы Steam P2P:
     - добавлена обработка `SESSION_FAILED (1252)` + очистка зависших сессий при переподключении + флаг `NO_NAGLE`;
     - устранён SIGSEGV внутри Linux `steamclient.so` при `SteamAPI_Shutdown()` во время закрытия окна (`exiting=True`).
   - Живой тест между Linux (Proton) и другом на Windows через Steam P2P прошёл успешно: пакеты ходят, координаты и оружие синхронизируются.

2. **Проблемы старого Lua-подхода (почему меняем архитектуру):**
   - Файловый мост `in.txt`/`out.txt` (60–100 мс) слишком грубый и медленный для плавного коопа.
   - Перехват случайных NPC (`sicMan1` / `human`) конфликтует с AI-мозгом миссии (`DesireMainScript`): NPC бежит на месте, не принимает скин `ChangeModel("vitarmy")`, не достаёт оружие в руки и не воспроизводит стрельбу.
   - У `dxgi.dll` из исходного `ScriptHook` статические PE-форвардеры `\\.\GLOBALROOT\SystemRoot\System32\dxgi.dll.*` ломаются в Wine/Proton 11 (сейчас временно обходятся патчем на `dxgi_real.*` + симлинком в префиксе — в новой C++ DLL это нужно заменить на полноценный `LoadLibraryW`-прокси).

---

## 3. Отревершенные адреса и факты о движке (Illusion Engine, x64)

Проверено по `payload/ScriptHook-source.zip` (`LuaFunctions.cpp`) и бинарнику GOG `55637712638006256`:

| Символ / Назначение | RVA (Steam `5172789`) | Статус на GOG `55637712638006256` |
|---|---|---|
| `g_scriptMachineManager` | `0x1CB1238` | Совпадает (подтверждено в `ScriptHook.log`) |
| `EntityManager` (`em_ptr`) | `0x1CAF788` | Совпадает (5+ RIP-ссылок в `.text`) |
| `activeEM` | `0x1CAE1D8` | Совпадает |
| `GameMode` (`mode`) | `0x1CAF798` | Проверить при старте Этапа 2 |
| `activePlayer` | `0x1CA1DE0` | В GOG нет прямых RIP-ссылок — брать через `mode+0x20` или паттерн-скан! |
| `ResourceManagerRoot` | `0x1CAF760` | Проверить при старте Этапа 2 |
| `lua_pcall` | `0x5CB600` | Совпадает (`ScriptHook.log`) |
| `lua_loadBuffer` | `0x5CD470` | Совпадает (`ScriptHook.log`) |
| `CreateWrapper(0, entity)` | `0x10CDC90` | Совпадает байт-в-байт |
| `EntityFactory(int cid)` | `0x3A4DE0` | `cid=0x10` (`C_Player2`), `cid=0x0E` (`C_Human2`) — проверить на GOG |
| `Entity::SetName` | `0x3B9570` | Проверить на GOG |
| `Entity::AttachWorldTemplate` | `0x3B91B0` | Проверить на GOG |
| `ResourceMgr::Lookup` | `0x3E9350` | Проверить на GOG |
| `Player::Init(entity, res)` | `0xDAC9C0` | Проверить на GOG |
| `CreateController(entity, type)` | `0xE003F0` | Пишет `entity+0xF10` (input controller); AI controller на `entity+0xF0` |
| `AI-mode switch` | `0xE1E2A0` | Требует `entity+0xF10 != 0` |

> **Принцип для C++ кода:** вместо жёстких RVA-констант переводить все адреса на **сигнатурный поиск (pattern scan)** при загрузке DLL, чтобы один и тот же `dxgi.dll` работал и на Steam `5172789`, и на GOG `55637712638006256`.

---

## 4. Поэтапный план разработки C++ движкового коопа

### Этап 1 — Чистый C++ проект `dxgi.dll` + 60 FPS хук + локальный сокет
**Цель:** отказаться от `in.txt`/`out.txt` и старого `ScriptHook`, получить собственную собираемую с Linux и Windows C++17 DLL.

- [x] Создать каталог `native/` (C++17 + CMake/скрипт сборки) с двумя целями:
  - кросс-сборка на Linux через `podman` (`mingw-w64` / `x86_64-w64-mingw32-g++`) для мгновенных тестов в Proton;
  - сборка на Windows (MSVC / MinGW) — общая для обоих релизов.
- [x] Реализовать **правильный `dxgi.dll` прокси** через `GetSystemDirectoryW` + `LoadLibraryW` + `GetProcAddress` (без `\\.\GLOBALROOT\...`), работающий одинаково на Windows и Wine/Proton без симлинков.
- [x] Поставить безопасный **кадровый игровой хук** (обновление в главном потоке движка — `lua_pcall` детур с привязкой к главному скрипт-потоку `g_mainScriptThreadId`, без гонок потоков).
- [x] Заменить файловый мост `in.txt`/`out.txt` на **локальный UDP-сокет (`127.0.0.1`)** между `dxgi.dll` (Winsock2) и `Sicily4.py` (бинарный протокол `S4G1`/`S4L1`). Лаунчер `Sicily4.py` по-прежнему отвечает за UI, комнаты, Steam P2P и LAN.
- [x] Добавить встроенное диагностическое логирование (`pc/Sicily4/engine.log`) и проверку всех паттернов на Steam и GOG.

**Критерий готовности Этапа 1:** игра запускается с новой C++ `dxgi.dll` на Proton и Windows без симлинка `dxgi_real.dll`, DLL шлёт координаты локального игрока в `Sicily4.py` по localhost UDP на 30–60 Гц с нулевыми ошибками.

---

### Этап 2 — Реверс и спавн полноценного удалённого персонажа (Remote Player)
**Цель:** спавнить в движке отдельного персонажа с моделью Вито (или выбранного скина из загруженного SDS), не трогая сюжетных NPC.

- [x] Проверить и перенести на паттерн-скан функции спавна из `LuaFunctions.cpp` (`EntityFactory`, `Entity::Destroy`, `SetName`, `AttachWorldTemplate`, `ResourceMgr::Lookup`, `Player::Init`, `CreateController`, `CreateWrapper`, `EntityManager`, `activeEM`, `GameMode`, `ResourceManagerRoot`, `GetFrameFactory`, `CloneFrame`, `Frame::SetMatrix`).
- [x] Определить оптимальный класс удалённого игрока в Illusion Engine:
  - выбран **вариант А**: независимый `C_Human2` (`cid=0x0E`) с **клонированным 3D-фреймом** (`GetFrameFactory` → `CreateFrame(2)` → `CloneFrame` → `Frame::SetMatrix(identity)`), ресурсом текущей модели Вито (`mode+0x4C`, `VITVOP`), движковой активацией `vtable+0x18` (`Init`) + `vtable+0x20` (`C_Human2::GameInit`) + `Activate()` — не трогает `activePlayer`, камеру и 3D-модель локального Вито, не связан со скриптами миссии.
- [x] Сделать безопасный жизненный цикл удалённого игрока: создание при входе в геймплей, автосброс и перерегистрация Lua-биндингов при смене сцены/главы/чекпоинта (включая переиспользование `lua_State` по тому же адресу), чистое удаление через `Entity::Destroy` при выходе из комнаты (подтверждено живым визуальным тестом, 0 ошибок).

**Критерий готовности Этапа 2:** при подключении друга рядом спавнится отдельный персонаж с моделью Вито, не конфликтующий с миссией, не убегающий от выстрелов и не крашащий игру при рестарте главы.

---

### Этап 3 — Кадровая синхронизация движения, интерполяция и анимации
**Цель:** убрать «бег на месте» и рывки, получить плавное движение и естественные анимации.

- [x] Найти в памяти `C_Frame` (`entity+0x78`) 3×4 матрицу трансформации (`+0x58`, позиция на `+0x64/+0x74/+0x84`) и состояния движения/стойки.
- [x] Реализовать **интерполяцию, экстраполяцию и расчёт скорости (м/с) в C++** (`RemotePlayerManager::SetTargetSnapshot` / `StepInterpolation`).
- [x] Управлять анимацией ходьбы/бега/спринта/стойки/приседания на собственном `C_Human2` Вито через `MoveVec` (`WALK`/`RUN`/`SPRINT`), `Stop`, `TurnAtDir`, `SetStealthMove` и `ScriptControl(true)` + `SetReactions(false,false,false)` (подтверждено живым тестом — клон Вито плавно ходит и стреляет).

**Критерий готовности Этапа 3:** друг плавно ходит, бегает, приседает, поворачивается и останавливается без скольжения и бега на месте.

---

### Этап 4 — Оружие, прицеливание и стрельба
**Цель:** видеть оружие в руках, прицеливание, вспышки/звуки выстрелов и попадания.

- [x] Отреверсить сигнатуры `Aim(bool)`, `AimAt(entity_or_nil, vec3, bool)` и `ShootAt(entity_or_nil, vec3, duration_sec)` в бинарнике игры; добавить чтение направления камеры игрока для точного прицеливания и троттлинг `InventorySelect` для плавной анимации доставания оружия.
- [x] На удалённом `C_Human2` Вито выдавать и экипировать точное оружие (`InventoryAddWeapon` + `InventorySelect`), наводить прицел (`AimAt(nil, aimVec, true)`), вести управляемый огонь (`ShootAt(nil, aimVec, 0.25)`), прекращать огонь (`Aim(false)`) и убирать оружие (`InventoryHolster`) — подтверждено живым тестом (`AimAt=true ShootAt=true`, 0 ошибок).
- [x] Синхронизация убийств врагов работает через битовые маски `seen`/`down` (обобщение за пределы главы 1 — в Этапе 5).

**Критерий готовности Этапа 4:** когда друг достаёт оружие, целится и стреляет — у тебя видна его пушка, анимация стрельбы, выстрелы и реакция врагов.

---

### Этап 5 — Мир, враги, машины и выход за пределы главы 1
**Цель:** полноценная совместная игра в любой главе и Free Ride.

- [ ] Убрать привязку к актёрам площади главы 1 (`corporal`/`itSoldier1..24`) — универсальная синхронизация ближайших врагов через `EntityManager` по хешу/имени/GUID.
- [ ] Синхронизация машин (`C_Car`: позиция, поворот, скорость, поворот колёс, посадка/высадка, режим водителя и пассажира).
- [ ] Автоматическая сборка релизов (Windows `Sicily4.exe` + Linux) и очистка временных костылей (`dxgi-gog.dll`, `in.txt`/`out.txt`).

---

## 5. С чего начать следующую сессию

1. Открыть `/home/im4x/.gemini/antigravity/scratch/Sicily4` как активный workspace.
2. Зафиксировать текущие рабочие правки лаунчера/Linux-порта в git-коммит (чтобы была чистая точка отката перед переписыванием DLL на C++).
3. Сразу приступать к **Этапу 1**:
   - проверить контейнер `podman` с `mingw64-gcc-c++` для сборки x64 Windows `dxgi.dll`;
   - написать чистый `LoadLibraryW` `dxgi.dll` прокси + pattern scanner + localhost UDP мост + кадровый тик;
   - проверить загрузку в `/home/im4x/Games/Mafia2DE` под Proton без симлинка `dxgi_real.dll`.
