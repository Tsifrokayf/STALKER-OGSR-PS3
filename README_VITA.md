# S.T.A.L.K.E.R. OGSR Engine — PlayStation Vita Port (Stage 1)

Нативный порт движка **OGSR Engine** для **PlayStation Vita** (32-bit ARMv7 Cortex-A9 NEON + `vitaGL` + OpenAL Soft + LuaJIT 2.1).

- **Автор порта:** **Tsifrokayf**
- **Благодарности:** `babasha`, `lesad710`, `OGSR Engine Team`, сообщество `VitaSDK` / `vitaGL`

---

## Что реализовано и проверено вживую в Alpha 2 (Vita3K)

1. **Нативный 32-битный порт движка под ARMv7 / newlib (`vitasdk`) — живой запуск Кордона (`l01_escape`)**:
   - Полная сборка `xrCore`, `xrCDB`, `xrParticles`, `xrSound` (OpenAL Soft), `xrXMLParser`, `ode`, `Luabind`, `LuaJIT 2.1` (ARMv7 NEON + C-комментарии + Lua 5.0/5.1 совместимость), `RmlUi`, `xrGame` и `xr_3da` в один нативный `eboot.bin` (~8.2 МБ VPK).
   - Включён **Extended Memory Mode** (`ATTRIBUTE2=12` в `param.sfo`): **296 MB** newlib heap + **2 MB** стек главного потока + **768 KB** стек для каждого рабочего `pthread`/`std::thread` (`--wrap=pthread_create`) + **12 MB** пул RAM `vitaGL` + **96 MB** выделенной CDRAM VRAM.
   - Оптимизация ОЗУ под реальные 512 МБ Vita: отключён 48 МБ фоновый `spawn prefetch`, пропущен полнокартовый рейкаст-бейк `ai_house`, кэш тайлов `xrCDB` ограничен **36 MB** (запекается и стримится с диска `cdbt_*.cdbt`), кэш OpenAL урезан до **4 MB**, дистанция онлайна ALife ограничена **65 м**.
   - Пути X-Ray автоматически привязываются к `ux0:data/stalker_ogsr/` (сохранения, логи `stderr.log`, конфиги и ресурсы).

2. **Облегчённый Potato Forward-рендерер `xrRenderVitaGL` (`vitaGL` / SGX543MP4+)**:
   - Нативное разрешение экрана PS Vita **960×544**, без MSAA, `glErr=0x0`.
   - Аппаратная загрузка **S3TC (`DXT1` / `DXT3` / `DXT5`)** прямо в CDRAM VRAM без CPU-распаковки (все 317 текстур Кордона занимают всего ~18–24 МБ VRAM).
   - Автоматический пропуск старших mip-уровней `.dds` выше `r_vita_tex_max_dim` (по умолчанию **256px**).
   - Декодирование `level` + `level.geom` (с учётом `vBase`, `fsL_SWIS` / `OGF_SWIDATA` LOD-слайсов и X-Ray CW front-face culling) прямо в GPU VBO + динамические модели (`g_SpatialSpace->q_frustum`, Сидорович, сталкеры, оружие, пропы) + `GL_ALPHA_TEST` для решёток, сеток и листвы.
   - Frustum + дистанционная отсечка геометрии (`r_vita_draw_dist = 75m`) и аппаратный линейный туман (`r_vita_fog_start = 32m`, `r_vita_fog_end = 75m`).
   - Встроенный лёгкий счётчик **FPS / DrawCalls / Triangles / Free RAM / TEX VRAM** (`r_vita_fps_overlay 1`).
   - Главное меню RmlUi со статичным фоном Кордона (`intro\intro_l01_escape`) и автоподписью `PS VITA PORT BY TSIFROKAYF`.

3. **Нативное управление PS Vita (`xr_vita_pad.c`)**:
   - **Левый стик**: ходьба (WASD)
   - **Правый стик**: обзор камерой
   - **R / L**: огонь / прицеливание
   - **Крест (×)**: прыжок / подтвердить
   - **Круг (○)**: присесть / отмена
   - **Квадрат (□)**: перезарядка
   - **Треугольник (△)**: использовать (`F`) / говорить
   - **D-Pad**: смена оружия / бинокль / ПДА / быстрые действия
   - **Start / Select**: меню (Esc) / инвентарь (`I`)
   - **Передний тачскрин**: прямой курсор и клики в меню / инвентаре / КПК
   - **Задняя сенсорная панель**: наклоны Q / E и спринт

---

## Установка на PlayStation Vita

1. Скачайте **`STALKER-OGSR-Vita-Tsifrokayf.vpk`** из раздела [Releases](https://github.com/Tsifrokayf/STALKER-OGSR-Vita/releases) и установите его через **VitaShell** (требуется HENkaku / Ensō + плагин `kubridge` / `libshacccg.suprx` в `ur0:data/` для `vitaGL`).
2. Создайте папку на карте памяти:
   ```text
   ux0:data/stalker_ogsr/
   ```
3. Скопируйте туда файлы оригинальной **S.T.A.L.K.E.R.: Тень Чернобыля (1.0006)** (желательно со сжатыми/облегчёнными текстурами для экономии RAM):
   - `gamedata.db0` .. `gamedata.db9` (и `gamedata.dba` .. `gamedata.dbd`, если есть)
   - Папку `gamedata/` (если используете распакованную версию или правки)
   - Файл `fsgame.ltx` скопируется автоматически из `app0:` при первом запуске (при желании можно положить свой).
4. Запустите пузырь **S.T.A.L.K.E.R. OGSR** из LiveArea!

> **Диагностика:** все логи движка и отчёты о памяти пишутся в `ux0:data/stalker_ogsr/stderr.log` и `_appdata_/logs/`.

---

## Консольные команды «картофельной» оптимизации (`user.ltx` / консоль)

| Команда | По умолчанию | Описание |
|---|---|---|
| `r_vita_tex_max_dim` | `256` | Макс. размер текстур (пропуск старших mipmaps `.dds`: `64`, `128`, `256`, `512`) |
| `r_vita_draw_dist` | `75` | Дальность отрисовки статической геометрии (м) |
| `r_vita_fog_start` | `32` | Начало аппаратного тумана (м) |
| `r_vita_fog_end` | `75` | Конец тумана / граница видимости (м) |
| `r_vita_fps_overlay` | `1` | Отображать счётчик FPS / DC / RAM / VRAM (`0` / `1`) |
| `r_vita_wireframe` | `0` | Каркасный режим отладки (`0` / `1`) |

---

## Честный статус Alpha 2 (проверено вживую на Vita3K)

- **Проверено в Vita3K v0.2.1** с полной 5,6 ГБ **S.T.A.L.K.E.R.: Тень Чернобыля**:
  - Главное меню RmlUi: стабильные **60 FPS**, `TEX: 3 MB`, рабочий тачскрин и геймпад, фон Кордона.
  - Загрузка Кордона (`l01_escape`): 16 890 объектов ALife, все 317 текстур (~18–24 МБ VRAM), 7 782 статических и 55 динамических объектов, физика ODE (`CPHWorld` ~1–7 мс/кадр), стабильные **52–60 FPS** в бункере Сидоровича (`p50 < 17 мс`, `glErr=0x0`, >2000 кадров без вылетов и OOM).
- **Что осталось на Stage 2 (план улучшений):**
  - Аппаратный/CPU-скиннинг костей персонажей (сейчас НПС, включая Сидоровича, рендерятся в статичной bind T-позе) и рендер HUD-рук/оружия от 1-го лица.
  - Секторно-портальная отсечка внутри помещений (для ещё большего снижения треугольников на реальном железе SGX543MP4+).
  - Проверка и подстройка раскладки/чувствительности стиков на реальной консоли PS Vita.

---

## Самостоятельная сборка

Через Docker-образ `vitasdk/vitasdk` (или локальный `VITASDK` с пакетами `vitaGL`, `openal-soft`, `luajit`):

```bash
export VITASDK=/usr/local/vitasdk
vdpm refresh 2026.08
vdpm install vitaGL openal-soft luajit
bash scripts/build_vita.sh
```

Готовый пакет появится в `dist/STALKER-OGSR-Vita-Tsifrokayf.vpk`.
Также в репозитории есть готовый GitHub Actions workflow: [ci/build-vita.yml](ci/build-vita.yml) (для автоматической облачной сборки положите его в `.github/workflows/build-vita.yml`).
