# S.T.A.L.K.E.R. OGSR — Нативный порт для Android (ARM64 / Vulkan)

Нативный порт движка **OGSR** (`S.T.A.L.K.E.R.: Тень Чернобыля` и моды на базе OGSR Engine) под **Android `arm64-v8a`**, построенный на базе форвардного Vulkan-рендера [`babasha/OGSR-2`](https://github.com/babasha/OGSR-2) с доработками для мобильных GPU, полноценным Android-лаунчером и восстановленными RmlUi-экранами.

---

## Что реализовано

### 1. Нативный движок (`libmain.so` + `libSDL2.so`, `arm64-v8a`)
- **Настоящий OGSR Engine (C++20)**: `xrCore`, `xrCDB`, `xrParticles`, `xrSound` (OpenAL Soft / OpenSL ES), `LuaJIT 2.1` (ARM64), `Luabind`, `ODE`, `libsquashfs` (поддержка `.db*`, `.sq_*`, `.xdb*`, `.xsq*`), `zstd`, `lz4`, `lzo`, `mimalloc`, `RmlUi 6.2` + `FreeType`.
- **Форвардный Vulkan 1.3 рендер** (`Layers/xrRenderVulkan`) с 264 предкомпилированными `.spv` шейдерами и динамической загрузкой Vulkan 1.2/1.3 entry points (`vk_android_entry.cpp`) поверх API 29.
- **Фоллбэк текстур BC1–BC7 для мобильных GPU (`bcdec`)**:
  - В `HW_Vulkan.cpp` добавлено корректное определение и включение `textureCompressionBC` / `textureCompressionASTC_LDR`.
  - Если мобильный GPU (ARM Mali, PowerVR, часть Adreno) не поддерживает аппаратный `textureCompressionBC` или конкретный формат (BC4/BC5/BC6H/BC7), `vk_texture.cpp` автоматически декодирует 2D-текстуры (после `mipSkip`!) и кубмапы неба на CPU через `bcdec` в `RGBA8`/`R8`/`RG8`/`RGBA16F`, с честным учётом VRAM в `TextureStreamer`.
- **16 КБ выравнивание ELF** (`-Wl,-z,max-page-size=16384`) для совместимости с Android 15/16 на ARM64.
- **Передача рабочей директории** из лаунчера через переменную окружения `OGSR_GAME_PATH` (`xr_3da/x_ray.cpp`).

### 2. Встроенный оверлей ресурсов (`android_overlay/` → `assets/ogsr_overlay/`)
Распаковывается автоматически при первом запуске (и обновляется при обновлении APK, не перезаписывая существующий пользовательский `fsgame.ltx`):
- **264 SPIR-V шейдера** (`gamedata/shaders/*.spv`).
- **Кириллический шрифт-атлас** `gamedata/textures/ui/fonts/rml_roboto.{dds,ini}` (Roboto Medium, Apache-2.0) + безопасный фоллбэк на `letterica18`/`arial14` в `XrayFontEngine`.
- **Все 11 RmlUi-экранов** (`gamedata/config/ui_rml/`): `main_menu`, `loading`, `hud`, `wheel`, `inventory`, `carbody`, `trade`, `talk`, `pda`, `level_change`, `touch`, `touch_close`.
- **Пресеты Vulkan** (`rspec_vk_switch.ltx`, `rspec_vk_minimum.ltx`, `rspec_vk_low.ltx`, `rspec_vk_default.ltx`, `rspec_vk_high.ltx`, `rspec_vk_extreme.ltx`) и `actor_legs.ltx`.

### 3. Android-приложение (`com.ogsr.online`)
- **`LauncherActivity`**:
  - Диагностика устройства (модель, RAM, версия Vulkan) и проверка игровых архивов (`.db*`, `.sq_*`, `gamedata/`).
  - Папка игры по умолчанию: **`/storage/emulated/0/OGSR`** (корень внутренней памяти), также можно указать свой путь или переключиться на `/Android/data/com.ogsr.online/files`.
  - Потоковый **импорт ZIP-архивов / модов** через Android SAF (`ZipImporter`).
  - Настройки графики: пресет Vulkan (по умолчанию `Switch / Mobile`), масштаб рендера (`50%–100%`), лимит FPS (`30/60/90/120/∞`), звук OpenAL, `-nointro`, `-vk_validation`, произвольные аргументы.
  - Просмотр логов движка (`stderr.log` и `_appdata_/logs/xray_*.log`) прямо из лаунчера.
- **Три режима управления**:
  1. **RmlUi встроенный** (плавающий стик, контекстная кнопка действия, колесо оружия).
  2. **Классический настраиваемый оверлей** (`TouchOverlayView` + интерактивный drag-and-drop редактор `ControlLayoutEditorActivity`, вдохновлённый `lesad710/openxray-android`).
  3. **Геймпад / клавиатура** (Bluetooth/USB Xbox/DualSense/Switch через `xr_android_pad.cpp`).

---

## Требования к устройству

- **Android 10+** (API 29+), **ARM64 (`arm64-v8a`)**.
- GPU с поддержкой **Vulkan 1.3** (`dynamicRendering`, `synchronization2`, `bufferDeviceAddress`, `timelineSemaphore`), например Snapdragon 8 Gen 1/2/3/Elite, Dimensity 9000+, Tensor G2+, Exynos Xclipse.
- Рекомендуется **6–8+ ГБ ОЗУ** (для тяжёлых OGSR-модов — 8–12 ГБ).
- **Игровые данные в APK не входят** — нужны легальные архивы «S.T.A.L.K.E.R.: Тень Чернобыля» (`gamedata.db0..dbb`) и/или выбранного OGSR-мода.

---

## Установка на телефон

1. Установите собранный APK:
   ```bash
   adb install -r dist/ogsr-android-arm64.apk
   ```
2. Скопируйте файлы игры (`gamedata.db*`, `.sq_*`, `mods/`, `gamedata/`):
   - **Вариант А (по умолчанию — корень памяти `/sdcard/OGSR`):**
     ```bash
     adb shell mkdir -p /sdcard/OGSR
     adb push /path/to/soc/gamedata.db* /sdcard/OGSR/
     ```
     (или просто скопируйте в папку `OGSR` в корне памяти телефона любым файловым менеджером / по USB).
   - **Вариант Б (прямо на телефоне):** нажмите в лаунчере **«Импорт ZIP / Мод»** и выберите архив с данными/модом.
   - **Вариант В (свой путь / приватная папка):** в лаунчере можно задать любую свою папку в памяти или выбрать `/Android/data/com.ogsr.online/files`.
3. Выберите пресет **Switch / Mobile**, масштаб рендера (`75%` для 60+ FPS) и нажмите **«ЗАПУСТИТЬ OGSR»**.

---

## Сборка из исходников (macOS / Linux)

Требуются: Android SDK (`platforms/android-34`, `build-tools/34+`), Android NDK r27+, JDK 17+, `cmake >= 3.24`, `ninja`, `git`, `python3`.

```bash
# Полная сборка одной командой (зависимости -> libmain.so + libSDL2.so -> подписанный APK)
bash scripts/build_all_android.sh
```

Или по шагам:
```bash
bash scripts/fetch_android_deps.sh     # 1. Скачать 3rd-party зависимости
bash scripts/build_android_native.sh   # 2. Собрать libmain.so и libSDL2.so (arm64-v8a)
bash scripts/package_android_apk.sh    # 3. Упаковать и подписать dist/ogsr-android-arm64.apk
```

---

## Лицензия и благодарности

- Исходный код движка X-Ray / OGSR распространяется **только для некоммерческого использования** (см. `LICENSE.md`).
- **Автор порта**: **Tsifrokayf**.
- **OGSR-2 / Vulkan-рендер / базовая Android-поддержка**: [`babasha/OGSR-2`](https://github.com/babasha/OGSR-2).
- **OGSR Engine**: команда [`OGSR/OGSR-Engine`](https://github.com/OGSR/OGSR-Engine).
- **Идеи мобильного лаунчера, раскладки кнопок и `bcdec`**: [`lesad710/openxray-android`](https://github.com/lesad710/openxray-android), [`Eternal-Entropia`](https://github.com/Eternal-Entropia/openxray-android) и [`iOrange/bcdec`](https://github.com/iOrange/bcdec).
