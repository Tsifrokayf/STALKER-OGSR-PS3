# S.T.A.L.K.E.R. OGSR Engine — PlayStation 3 Edition

**Автор порта:** **Tsifrokayf**
**Благодарности:** **babasha**, **lesad710**, **OGSR Engine Team**, **OpenXRay**, **RmlUi**, **PSL1GHT / ps3toolchain**

Нативный порт движка **OGSR** («S.T.A.L.K.E.R.: Тень Чернобыля») на **PlayStation 3 (Cell Broadband Engine PPU 64-bit Big-Endian + NVIDIA RSX Reality Synthesizer)**, собранный с открытым SDK **PSL1GHT** и аппаратными шейдерами RSX (`rsx-cgc`).

---

## Что реализовано и проверено

- **Нативный рендер `xrRenderRSX` (1280×720 HD):**
  - Аппаратные вершинные и фрагментные шейдеры RSX (`ui.vcg`/`ui.fcg`, `world.vcg`/`world.fcg`), скомпилированные `rsx-cgc`.
  - Прямая загрузка сжатых текстур **S3TC (DXT1 / DXT3 / DXT5)** с mip-цепочками, трилинейной и анизотропной фильтрацией в GDDR3 VRAM.
  - Запечённые X-Ray лайтмапы, макро-текстура земли **2048×2048** + тайловая микро-детализация `detail_grnd_grass`, скайбоксы, альфа-тест (сетки/листва), скелетный скиннинг NPC и оружия, атмосферный туман.
  - Обход багов `rsxSetVertexProgramConstants` в PSL1GHT через `rsxLoadVertexProgramParameterBlock` с 16-байтовым выравниванием.
- **Архитектура под память PS3 (209 МБ XDR + 234 МБ GDDR3):**
  - **Объединённый пул памяти (GDDR3 Spillover):** аллокации `>= 2 КБ` (движок и Lua 5.1.5), файлы из `.db`-архивов (`all.spawn`, `level.ai`, `level.cform`), loose-файлы (`CVirtualFileReader`), кэш CDB и аварийный резерв `malloc`/`calloc`/`realloc`/`operator new` автоматически размещаются в свободной видеопамяти RSX GDDR3 (`0xC0000000`), а на время загрузки `level.geom` и `.dds` перелив ставится на паузу (`xr_ps3_vram_spill_pause`), гарантируя 100% полную геометрию уровня (`VB=31.6 МБ + IB=18.4 МБ`).
  - Полный комплект обёрток `__wrap_malloc` / `__wrap_calloc` / `__wrap_realloc` / `__wrap_free` (ни одна библиотека не вернёт `ENOMEM` и не уронит `_free_r` на VRAM-указателе) и чтение файлов в RSX VRAM через стековый 16 КБ XDR bounce-буфер.
  - Тайловый стриминг коллизий CDB (`64 м` тайлы, лимит 4 МБ с LRU-выгрузкой на HDD), компактные 128×128 лайтмапы, 2×2 МБ scratch-кольцо и кэш звука `xrSound`.
- **Полная поддержка Big-Endian (PowerPC64 Cell PPU):**
  - Потоковое преобразование Little-Endian данных X-Ray (`all.spawn`, `NET_Packet`, `CGameGraph`, `CLevelGraph`, `level.gct`, `level.cform`, `level.geom`, `OGF`/`OMF`, `DDS`, `ef_pattern`, `xrServer_Objects*`, `object_loader`/`object_saver`, `xr_endian.h`).
  - Стандартная **Lua 5.1.5** с поддержкой Big-Endian + защита `lua_getinfo` от `userdata`-конструкторов `luabind`.
- **Оптимизации ядра CellOS LV2:**
  - Убран busy-spin семафоров в PSL1GHT (`__wrap_pte_osSemaphoreCancellablePend` -> блокирующий `sys_semaphore_wait`).
  - Zero-syscall атомарные реализации `pthread_mutex_*` (с рекурсией), `pthread_rwlock_*` и `pthread_cond_*` прямо внутри 64-битных дескрипторов — число `sys_semaphore_create` снижено с **10.7 млн до 8**, полностью устранены утечки XDR RAM и лимит ядра LV2.
- **Интерфейс RmlUi + DualShock 3 / Sixaxis + нативная USB-мышь PS3:**
  - Полная навигация по главному меню, выбору сложности, инвентарю, торговле, диалогам и КПК с геймпада **и мыши** (`ioMouseInit`/`ioMouseGetDataList` — обзор камеры, ЛКМ/ПКМ/СКМ, колёсико и курсор в меню/инвентаре работают на реальной PS3 с USB-мышью и в RPCS3 при `I/O -> Mouse: Basic`).
  - HUD-телеметрия в реальном времени (`FPS`, draw calls, треугольники, свободная XDR RAM и GDDR3 VRAM, объём текстур).
- **Проверено в живом тесте (RPCS3 + PS3 Firmware 4.93, 1280×720):**
  - Главное меню: стабильные **60 FPS** (`RAM: 138M free, VRAM: 203M free`).
  - Новая игра / загрузка `all.sav` (16 853 объекта ALife, 8 641 точка спавна, 595 499 нод AI-сетки, 11 538 визуалов Кордона, полная геометрия `VB=31.6 МБ + IB=18.4 МБ`).
  - Живой 3D-рендер бункера Сидоровича и Кордона: **60 FPS** под PPU LLVM Recompiler (`DC:63–68`, `TRI:35–37K`), анимированный Сидорович, 32 сталкера, физика ODE, инвентарь RmlUi (**57–60 FPS**), стабильное прохождение волны ALife-респауна.

---

## Управление (DualShock 3 / Sixaxis)

| Кнопка / Стик | В игре | В меню / инвентаре / диалогах |
|---|---|---|
| **Левый стик** | Движение (WASD) | Навигация по пунктам |
| **Правый стик** | Обзор камеры | Прокрутка / курсор |
| **Крест (×)** | Прыжок | Подтвердить / Выбрать |
| **Круг (○)** | Присесть / Глубокий присед | Назад / Отмена |
| **Треугольник (△)** | Использовать / Говорить | Подтвердить |
| **Квадрат (□)** | Перезарядка / Патроны | Действие с предметом |
| **R2 / L2** | Огонь / Прицеливание | — |
| **L1 / R1** | Наклон влево / вправо | Переключение вкладок |
| **L1 + △** | Колесо оружия | — |
| **L3 / R3** | Спринт / Присед | — |
| **Крестовина (D-Pad)** | Быстрые слоты F1–F4 | Навигация |
| **Start** | Пауза / Меню (удержание: быстрое сохранение) | Закрыть меню |
| **Select** | Инвентарь (удержание: КПК) | Закрыть инвентарь / КПК |

---

## Установка и запуск

### 1. Подготовка файлов игры (требуется ваша легальная копия «S.T.A.L.K.E.R.: Тень Чернобыля»)
Скопируйте файлы ресурсов игры в директорию `/dev_hdd0/stalker_ogsr/`:
- Архивы `gamedata.db0` … `gamedata.dbd` из оригинальной «Тень Чернобыля» (1.0006)
- Папку `gamedata/` с ресурсами OGSR (из папки `Game/` этого репозитория — включая RmlUi-экраны и конфиги)
- Файл `fsgame.ltx` (также лежит в `ogsr_engine/cmake/ps3_pkg/fsgame.ltx`)

Сохранения и логи пишутся в `/dev_hdd0/stalker_ogsr/_appdata_/`.

### 2. Установка на реальную PlayStation 3 (CFW / HEN)
1. Скачайте **`STALKER-OGSR-PS3-Tsifrokayf.pkg`** из раздела [Releases](https://github.com/Tsifrokayf/STALKER-OGSR-PS3/releases).
2. Скопируйте `.pkg` на USB-накопитель (FAT32) или в `/dev_hdd0/packages/`.
3. Установите через **Package Manager -> Install Package Files**.
4. Перенесите ресурсы игры по FTP / multiMAN / webMAN в `/dev_hdd0/stalker_ogsr/`.
5. Запустите **S.T.A.L.K.E.R. OGSR (Tsifrokayf)** (`STLK00003`) из XMB.

### 3. Запуск в эмуляторе RPCS3 (ПК)
1. Установите официальную прошивку PS3 (`PS3UPDAT.PUP`) через `File -> Install Firmware`.
2. Установите **`STALKER-OGSR-PS3-Tsifrokayf.pkg`** через `File -> Install Packages/Raps/Edats`.
3. Скопируйте ресурсы игры в `<RPCS3>/dev_hdd0/stalker_ogsr/`.
4. В настройках RPCS3 рекомендуется:
   - **CPU -> PPU Decoder:** `Recompiler (LLVM)` (первый запуск скомпилирует PPU-кэш ~2 мин, далее старт за ~7 сек и 45–60 FPS)
   - **GPU -> Renderer:** `Vulkan`, разрешение `1280×720`
   - **Pads & Mouse:** геймпад (DualShock / Xbox / DualSense) или клавиатура (`X` = ×, `C` = ○, `V` = △, `Z` = □, `WASD` = левый стик; используйте **английскую раскладку EN**) + **мышь** (`Configuration -> I/O -> Mouse Handler: Basic`; нажмите **`Ctrl+M`** в окне RPCS3 для захвата курсора в 3D-обзоре)

---

## Сборка из исходников (macOS / Linux с ps3toolchain + PSL1GHT)

```bash
export PS3DEV=/path/to/ps3dev
export PSL1GHT=$PS3DEV
export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH

# 1. Конфигурация и сборка
cmake -S ogsr_engine -B build_ps3 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=ogsr_engine/cmake/toolchain-ps3.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build_ps3 --target xr_3da -j2

# 2. ВАЖНО: sprxlinker ОБЯЗАТЕЛЬНО перед strip и make_self_npdrm!
cp build_ps3/xr_3da/xr_3da /tmp/xr_3da_sprx.elf
sprxlinker /tmp/xr_3da_sprx.elf
powerpc64-ps3-elf-strip -o /tmp/xr_3da_stripped.elf /tmp/xr_3da_sprx.elf

# 3. Подпись EBOOT.BIN и упаковка PKG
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

---

## Лицензия и благодарности

- Код движка основан на исходниках X-Ray (GSC Game World) и распространяется на условиях [LICENSE.md](LICENSE.md) (**только некоммерческое использование**). Ресурсы игры в репозитории не распространяются.
- **Автор порта:** **Tsifrokayf**
- **Общие благодарности:** [babasha](https://github.com/babasha), [lesad710](https://github.com/lesad710), команде [OGSR Engine](https://github.com/OGSR/OGSR-Engine), OpenXRay, RmlUi и сообществу PSL1GHT / ps3dev.
