# S.T.A.L.K.E.R. OGSR Engine — PlayStation Vita Port (Stage 1)

Нативный порт движка **OGSR Engine** для **PlayStation Vita** (32-bit ARMv7 Cortex-A9 NEON + `vitaGL` + OpenAL Soft + LuaJIT 2.1).

- **Автор порта:** **Tsifrokayf**
- **Благодарности:** `babasha`, `lesad710`, `OGSR Engine Team`, сообщество `VitaSDK` / `vitaGL`

---

## Что реализовано в Stage 1 (Alpha 1)

1. **Нативный 32-битный порт движка под ARMv7 / newlib (`vitasdk`)**:
   - Полная сборка `xrCore`, `xrCDB`, `xrParticles`, `xrSound` (OpenAL Soft), `xrXMLParser`, `ode`, `Luabind`, `LuaJIT 2.1` (ARMv7 NEON), `RmlUi`, `xrGame` и `xr_3da` в один нативный `eboot.bin`.
   - Включён **Extended Memory Mode** (`ATTRIBUTE2=12` в `param.sfo`) + выделено 200 MB newlib heap (`_newlib_heap_size_user`) + 24 MB пул `vitaGL` + 128 MB выделенной CDRAM VRAM.
   - Пути X-Ray автоматически привязываются к `ux0:data/stalker_ogsr/` (сохранения, логи `stderr.log`, конфиги и ресурсы).

2. **Облегчённый Potato Forward-рендерер `xrRenderVitaGL` (`vitaGL` / SGX543MP4+)**:
   - Нативное разрешение экрана PS Vita **960×544**, без MSAA.
   - Аппаратная загрузка **S3TC (`DXT1` / `DXT3` / `DXT5`)** прямо в CDRAM VRAM без CPU-распаковки.
   - Автоматический пропуск старших mip-уровней `.dds` выше `r_vita_tex_max_dim` (по умолчанию **256px** — снижает потребление памяти в 16–64 раза!).
   - Декодирование `level` + `level.geom` в компактные 24-байтные вершины `VitaVert` прямо в GPU VBO с немедленным освобождением CPU-буферов.
   - Frustum + дистанционная отсечка геометрии (`r_vita_draw_dist = 75m`) и аппаратный линейный туман (`r_vita_fog_start = 32m`, `r_vita_fog_end = 75m`).
   - Встроенный лёгкий счётчик **FPS / DrawCalls / Triangles / Free RAM / Free VRAM** в верхнем левом углу экрана (`r_vita_fps_overlay 1`).
   - Экран-подсказка при отсутствии игровых файлов в `ux0:data/stalker_ogsr/`.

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

## Честный статус Stage 1 (Alpha 1)

- Это **первый скомпилированный и упакованный нативный `.vpk`**, собранный на реальном `vitasdk` + `vitaGL`.
- На живой PS Vita (512 MB общей LPDDR2 RAM, из которых доступно ~330 MB даже в Extended Memory Mode) тяжёлые локации и моды могут упираться в ОЗУ при загрузке полного графа спавна (`all.spawn`), коллизий `xrCDB` и скининга `IKinematics`.
- Данная сборка предназначена для **первичного запуска на реальной PS Vita / Vita3K**, снятия реальных логов памяти (`stderr.log`) и последующих итераций (Stage 2: аппаратный скиннинг персонажей, сжатие CDB/аудио-стриминг и профилирование под конкретные локации ТЧ).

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
