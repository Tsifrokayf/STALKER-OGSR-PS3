<h1 align="center">S.T.A.L.K.E.R. OGSR — PlayStation 3 Edition</h1>

<p align="center">
  <b>Нативный порт движка OGSR («S.T.A.L.K.E.R.: Тень Чернобыля») на PlayStation 3</b><br>
  Cell Broadband Engine PPU 64-bit Big-Endian · NVIDIA RSX 720p Hardware Shaders · PSL1GHT · DualShock 3 + USB Mouse
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-PlayStation%203%20Cell%20PPU-003791?style=flat-square" alt="PS3 Cell PPU">
  <img src="https://img.shields.io/badge/Renderer-RSX%20720p%20Hardware%20Shaders-1E88E5?style=flat-square" alt="RSX">
  <img src="https://img.shields.io/badge/SDK-PSL1GHT-2E7D32?style=flat-square" alt="PSL1GHT">
  <img src="https://img.shields.io/badge/Title%20ID-STLK00003-37474F?style=flat-square" alt="STLK00003">
  <img src="https://img.shields.io/badge/status-v1.0%20Alpha%201%20(60%20FPS)-brightgreen?style=flat-square" alt="Alpha 1">
</p>

<p align="center">
  <a href="https://github.com/Tsifrokayf"><img src="https://img.shields.io/badge/автор-Tsifrokayf-181717?style=flat-square&logo=github&logoColor=white" alt="Author: Tsifrokayf"></a>
  <a href="https://github.com/Tsifrokayf/STALKER-OGSR-PS3/releases"><img src="https://img.shields.io/badge/Скачать-STALKER--OGSR--PS3--Tsifrokayf.pkg-F57C00?style=flat-square" alt="Download PKG"></a>
</p>

<p align="center">
  <a href="#русский"><b>Русский</b></a> · <a href="#установка-и-запуск"><b>Установка PKG</b></a> · <a href="#управление"><b>Управление</b></a> · <a href="#сборка-из-исходников"><b>Сборка</b></a> · <a href="#english"><b>English</b></a>
</p>

---

## Русский

**S.T.A.L.K.E.R. OGSR — PlayStation 3 Edition** — полноценный нативный порт движка **OGSR** («S.T.A.L.K.E.R.: Тень Чернобыля») для игровой консоли **Sony PlayStation 3** (CFW / HEN) и эмулятора **RPCS3**.

Порт собран с открытым SDK **PSL1GHT** под архитектуру **PowerPC64 Big-Endian (Cell PPU)** и использует собственный аппаратный рендерер **`xrRenderRSX`** с шейдерами, скомпилированными `rsx-cgc` напрямую под видеочип **NVIDIA RSX**.

### Ключевые особенности порта

| Подсистема | Реализация для PlayStation 3 |
|---|---|
| **Рендерер `xrRenderRSX`** | Нативный аппаратный форвардный рендер **1280×720 HD** на шейдерах `ui.vcg`/`ui.fcg` и `world.vcg`/`world.fcg` (`rsx-cgc`), прямая загрузка сжатых текстур **S3TC (DXT1/DXT3/DXT5)** в GDDR3 VRAM, 100% геометрия уровня (`level.geom`), макро-текстура земли **2048×2048** + микро-детализация, запечённые лайтмапы, скайбоксы, альфа-тест, скелетный скиннинг NPC/оружия и атмосферный туман |
| **Память PS3 (209 МБ XDR + 234 МБ GDDR3)** | Объединённый пул памяти (**GDDR3 Spillover**): аллокации `>= 2 КБ` (движок, Lua 5.1.5, архивы `.db`, кэш CDB) и аварийный резерв `malloc`/`calloc`/`realloc`/`operator new` автоматически используют свободную GDDR3 VRAM (`0xC0000000`), а на время загрузки `level.geom` и `.dds` перелив ставится на паузу; чтение файлов в VRAM идёт через стековый XDR bounce-буфер (100% совместимость с CellOS LV2) |
| **Big-Endian (PowerPC64)** | Потоковое чтение Little-Endian форматов X-Ray на Big-Endian процессоре (`all.spawn`, `NET_Packet`, `CGameGraph`, `CLevelGraph`, `level.gct`, `level.cform`, `level.geom`, `OGF`/`OMF`, `DDS`, `ef_pattern`, `xrServer_Objects*`, `xr_endian.h`) + портированная **Lua 5.1.5** с защитой `luabind` |
| **Оптимизации CellOS LV2** | Убран busy-spin семафоров PSL1GHT; zero-syscall атомарные `pthread_mutex_*` (с рекурсией), `pthread_rwlock_*` и `pthread_cond_*` прямо внутри 64-битных дескрипторов — число `sys_semaphore_create` снижено с **10.7 млн до 8**, полностью устранены утечки памяти и лимит ядра LV2 |
| **Интерфейс и управление** | Интерфейс на **RmlUi** (меню, HUD, инвентарь, торговля, диалоги, КПК), нативная поддержка **DualShock 3 / Sixaxis** и **USB-мыши PS3** (`ioMouseInit` / `ioMouseGetDataList` — работает и на реальной PS3, и в RPCS3) |
| **Производительность (RPCS3 + FW 4.93)** | Главное меню: **60 FPS**; 3D-бункер Сидоровича и Кордон (720p): **60 FPS** (`VB=31.6 МБ + IB=18.4 МБ`, анимированный Сидорович, 32 сталкера, физика ODE); Инвентарь RmlUi: **57–60 FPS** |

---

### Установка и запуск

> Для игры требуется ваша легальная копия **«S.T.A.L.K.E.R.: Тень Чернобыля» (1.0006)**. Игровые ресурсы в репозитории не распространяются.

#### 1. Подготовка игровых файлов
Скопируйте в папку `/dev_hdd0/stalker_ogsr/`:
- Архивы `gamedata.db0` … `gamedata.dbd` из оригинальной игры «Тень Чернобыля» (1.0006)
- Папку `gamedata/` из директории [Game/](Game/) этого репозитория (интерфейс RmlUi и конфиги OGSR)
- Файл [fsgame.ltx](ogsr_engine/cmake/ps3_pkg/fsgame.ltx)

Сохранения, скриншоты и логи создаются в `/dev_hdd0/stalker_ogsr/_appdata_/`.

#### 2. Реальная PlayStation 3 (CFW / HEN)
1. Скачайте **`STALKER-OGSR-PS3-Tsifrokayf.pkg`** из [Releases](https://github.com/Tsifrokayf/STALKER-OGSR-PS3/releases).
2. Скопируйте `.pkg` на USB (FAT32) или в `/dev_hdd0/packages/` и установите через **Package Manager -> Install Package Files**.
3. Загрузите ресурсы игры в `/dev_hdd0/stalker_ogsr/` (по FTP / multiMAN / webMAN).
4. Запустите **S.T.A.L.K.E.R. OGSR (Tsifrokayf)** (`STLK00003`) из XMB.

#### 3. Эмулятор RPCS3 (ПК)
1. Установите официальную прошивку PS3 (`PS3UPDAT.PUP`): `File -> Install Firmware`.
2. Установите **`STALKER-OGSR-PS3-Tsifrokayf.pkg`**: `File -> Install Packages/Raps/Edats`.
3. Скопируйте ресурсы игры в `<RPCS3>/dev_hdd0/stalker_ogsr/`.
4. Рекомендуемые настройки RPCS3:
   - **CPU -> PPU Decoder:** `Recompiler (LLVM)` (первый запуск соберёт кэш ~2 мин, далее старт за ~7 сек и 60 FPS)
   - **GPU -> Renderer:** `Vulkan`, разрешение `1280×720`
   - **I/O -> Mouse Handler:** `Basic` (в окне игры нажмите **`Ctrl + M`** для захвата мыши в 3D-обзоре)
   - **Pads:** геймпад (DualShock / DualSense / Xbox) или клавиатура (`WASD` = левый стик, `X/C/V/Z` = кнопки; используйте **английскую раскладку EN**)

---

### Управление

| DualShock 3 / Sixaxis | В игре | В меню / инвентаре / диалогах |
|---|---|---|
| **Левый стик** | Движение (WASD) | Навигация |
| **Правый стик / USB-мышь** | Обзор камеры | Курсор |
| **R2 / ЛКМ** | Огонь | Клик / Выбор |
| **L2 / ПКМ** | Прицеливание | Контекстное меню |
| **Крест (×)** | Прыжок | Подтвердить |
| **Круг (○)** | Присесть / Глубокий присед | Назад / Отмена |
| **Треугольник (△)** | Использовать / Говорить | Подтвердить |
| **Квадрат (□)** | Перезарядка / Смена патронов (удержание) | Действие |
| **L1 / R1** | Наклон влево / вправо | Вкладки |
| **L1 + △** | Колесо оружия | — |
| **L3 / R3** | Спринт / Присед | — |
| **D-Pad** | Быстрые слоты F1–F4 | Навигация |
| **Start** | Пауза (удержание: быстрое сохранение) | Закрыть меню |
| **Select** | Инвентарь (удержание: КПК) | Закрыть инвентарь / КПК |

---

### Сборка из исходников

Требуется тулчейн **ps3toolchain / PSL1GHT** ([ps3dev/ps3dev](https://github.com/ps3dev/ps3dev/releases)), `cmake`, `ninja`:

```bash
export PS3DEV=/path/to/ps3dev
export PSL1GHT=$PS3DEV
export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH

# 1. Конфигурация и сборка (1280x720 RSX + Cell PPU)
cmake -S ogsr_engine -B build_ps3 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=ogsr_engine/cmake/toolchain-ps3.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DOGSR_PS3=ON -DOGSR_WITH_GNS=OFF
ninja -C build_ps3 -j2 xr_3da

# 2. sprxlinker ОБЯЗАТЕЛЬНО перед strip и make_self_npdrm!
cp build_ps3/xr_3da/xr_3da /tmp/xr_3da_sprx.elf
sprxlinker /tmp/xr_3da_sprx.elf
powerpc64-ps3-elf-strip -o /tmp/xr_3da_stripped.elf /tmp/xr_3da_sprx.elf

# 3. Подпись EBOOT.BIN и упаковка PKG (STLK00003)
mkdir -p pkg_stage/USRDIR
cp ogsr_engine/cmake/ps3_pkg/ICON0.PNG ogsr_engine/cmake/ps3_pkg/PIC1.PNG pkg_stage/
cp ogsr_engine/cmake/ps3_pkg/fsgame.ltx pkg_stage/USRDIR/
sfo --title "S.T.A.L.K.E.R. OGSR (Tsifrokayf)" --appid "STLK00003" \
  -f ogsr_engine/cmake/ps3_pkg/sfo.xml pkg_stage/PARAM.SFO
make_self_npdrm /tmp/xr_3da_stripped.elf pkg_stage/USRDIR/EBOOT.BIN \
  UP0001-STLK00003_00-STALKEROGSRPS300
pkg --contentid UP0001-STLK00003_00-STALKEROGSRPS300 pkg_stage STALKER-OGSR-PS3-Tsifrokayf.pkg
package_finalize STALKER-OGSR-PS3-Tsifrokayf.pkg
```

### Структура проекта PS3

```text
ogsr_engine/
  Layers/xrRenderRSX/        Нативный рендерер RSX + Cg-шейдеры (ui/world)
  cmake/toolchain-ps3.cmake  Кросс-компиляция PowerPC64 Cell PPU + PSL1GHT
  cmake/ps3_compat/          LV2-шимы (zero-syscall mutex/rwlock/cond, unified malloc/free, lv2_ogsr.ld)
  cmake/ps3_pkg/             Ресурсы PKG (ICON0.PNG, PIC1.PNG, sfo.xml, fsgame.ltx)
  xr_3da/ps3/                Драйвер DualShock 3 / Sixaxis + USB-мышь (ioPad / ioMouse)
  xrCore/xr_endian.h         Потоковые Big-Endian утилиты для форматов X-Ray
3rd_party/Src/lua51/         Стандартная Lua 5.1.5 с поддержкой Big-Endian и GDDR3 spillover
Game/                        Ресурсы OGSR и RmlUi (gamedata)
README_PS3.md                Подробная техническая документация порта PS3
```

---

## English

**S.T.A.L.K.E.R. OGSR — PlayStation 3 Edition** is a native port of the **OGSR Engine** (*S.T.A.L.K.E.R.: Shadow of Chernobyl*) for **Sony PlayStation 3 (CFW / HEN)** and the **RPCS3** emulator.

Built with the open-source **PSL1GHT** SDK for **PowerPC64 Big-Endian (Cell PPU)** and featuring a custom **`xrRenderRSX`** forward renderer powered by `rsx-cgc` hardware shaders on the **NVIDIA RSX**.

### Highlights

- **Native `xrRenderRSX` Renderer (1280×720 HD):** hardware RSX shaders (`rsx-cgc`), native **S3TC (DXT1/DXT3/DXT5)** textures in GDDR3 VRAM, 100% level geometry (`level.geom`), 2048×2048 terrain macro-textures + detail, baked lightmaps, skyboxes, alpha-tested fences/foliage, skeletal skinning, and atmospheric fog.
- **Unified PS3 Memory Pool (209 MB XDR + 234 MB GDDR3):** automatic GDDR3 VRAM spillover (`>= 2 KB` + XDR-OOM fallback for `malloc`/`calloc`/`realloc`/`operator new` and Lua 5.1.5), spillover pause during `level.geom`/DDS uploads, stack bounce buffers for CellOS LV2 filesystem I/O, and tiled CDB collision streaming.
- **Full 64-bit Big-Endian Support:** runtime endian conversion for X-Ray binary formats (`all.spawn`, `NET_Packet`, `CGameGraph`, `CLevelGraph`, `level.cform`, `level.geom`, `OGF`/`OMF`, `DDS`, `xrServer_Objects*`) and Big-Endian **Lua 5.1.5**.
- **CellOS LV2 Kernel Optimizations:** zero-syscall atomic `pthread_mutex_*`, `pthread_rwlock_*`, and `pthread_cond_*` wrappers (`sys_semaphore_create` reduced from **10.7M to 8**) and blocking semaphore wait.
- **Controls & UI:** full **RmlUi** HUD, inventory, trading, dialogs, and PDA with **DualShock 3 / Sixaxis** and native **PS3 USB Mouse** support (`ioMouse` — works on real PS3 hardware and in RPCS3 with `I/O -> Mouse: Basic`, press `Ctrl+M` to capture cursor).
- **Verified Live in RPCS3 (FW 4.93, PPU LLVM):** **60 FPS** in Main Menu and Sidorovich's bunker 3D (720p), **57–60 FPS** in RmlUi Inventory.

### Quick Start

1. Download **`STALKER-OGSR-PS3-Tsifrokayf.pkg`** (`STLK00003`) from [Releases](https://github.com/Tsifrokayf/STALKER-OGSR-PS3/releases) and install on PS3 (Package Manager) or RPCS3 (`File -> Install Packages`).
2. Copy your legal *S.T.A.L.K.E.R.: Shadow of Chernobyl (1.0006)* archives (`gamedata.db0`…`gamedata.dbd`), the `gamedata/` folder from `Game/`, and `ogsr_engine/cmake/ps3_pkg/fsgame.ltx` into `/dev_hdd0/stalker_ogsr/`.
3. Detailed guide & build instructions: [README_PS3.md](README_PS3.md).

---

### Автор и благодарности / Author & Credits

- **Автор порта / Port Author:** **Tsifrokayf**
- **Благодарности / Credits:** [babasha](https://github.com/babasha), [lesad710](https://github.com/lesad710), [OGSR Engine Team](https://github.com/OGSR/OGSR-Engine), [OpenXRay](https://github.com/OpenXRay/xray-16), [RmlUi](https://github.com/mikke89/RmlUi) и сообществу **PSL1GHT / ps3dev**.
- **Лицензия / License:** основано на исходниках X-Ray (GSC Game World), распространяется по [LICENSE.md](LICENSE.md) (**только некоммерческое использование / non-commercial use only**). Ресурсы игры в репозитории не содержатся.
