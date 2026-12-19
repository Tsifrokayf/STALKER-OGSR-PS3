#!/usr/bin/env bash
set -euo pipefail

# Cross-compile S.T.A.L.K.E.R. OGSR Engine for PlayStation Vita (ARMv7 NEON + vitaGL)
# Produces STALKER-OGSR-Vita-Tsifrokayf.vpk with Extended Memory Mode (ATTRIBUTE2=12).
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export VITASDK="${VITASDK:-$ROOT/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

BUILD_DIR="${BUILD_DIR:-$ROOT/build_vita}"
DIST_DIR="${DIST_DIR:-$ROOT/dist}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc)}"

if [ ! -x "$VITASDK/bin/arm-vita-eabi-g++" ]; then
    echo "ERROR: VitaSDK not found at $VITASDK."
    exit 1
fi

echo "=== Configuring S.T.A.L.K.E.R. OGSR for PlayStation Vita (ARMv7 Cortex-A9 + vitaGL) ==="
cmake -S "$ROOT/ogsr_engine" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT/ogsr_engine/cmake/toolchain-vita.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DOGSR_WITH_GNS=OFF

echo "=== Building xr_3da ELF for PS Vita ($JOBS jobs) ==="
cmake --build "$BUILD_DIR" --target xr_3da -j "$JOBS"

echo "=== Converting ELF -> velf -> eboot.bin ==="
VPK_STAGE="$BUILD_DIR/vpk_stage"
rm -rf "$VPK_STAGE"
mkdir -p "$VPK_STAGE/sce_sys/livearea/contents"

vita-elf-create "$BUILD_DIR/xr_3da/xr_3da" "$BUILD_DIR/xr_3da.velf"
vita-make-fself -c -a 0x2800000000000001 "$BUILD_DIR/xr_3da.velf" "$VPK_STAGE/eboot.bin"

# ATTRIBUTE2=12 unlocks PS Vita Extended Memory Mode (+77-109 MB extra RAM!)
vita-mksfoex \
    -s TITLE_ID="STLK00001" \
    -s TITLE="S.T.A.L.K.E.R. OGSR" \
    -s STITLE="STALKER OGSR" \
    -s APP_VER="02.00" \
    -d ATTRIBUTE2=12 \
    "S.T.A.L.K.E.R. OGSR (Tsifrokayf)" \
    "$VPK_STAGE/sce_sys/param.sfo"

# Bundle default fsgame.ltx inside app0: (copied to ux0:data/stalker_ogsr/ on first boot)
if [ -f "$ROOT/android_overlay/fsgame.ltx" ]; then
    cp "$ROOT/android_overlay/fsgame.ltx" "$VPK_STAGE/fsgame.ltx"
fi

# Generate PS Vita 8-bit indexed PNG LiveArea assets (PS Vita strictly requires 8-bit palette PNGs!)
ICON_SRC="$ROOT/android/src/main/res/mipmap-xxxhdpi/ic_launcher.png"
if [ -f "$ICON_SRC" ] && python3 -c "import PIL" 2>/dev/null; then
    python3 - "$ICON_SRC" "$VPK_STAGE/sce_sys" <<'PY'
import sys, os
from PIL import Image, ImageDraw

src_path, out_dir = sys.argv[1], sys.argv[2]
la_dir = os.path.join(out_dir, "livearea", "contents")
os.makedirs(la_dir, exist_ok=True)

logo = Image.open(src_path).convert("RGBA")

def save_vita_png(img_rgba, path):
    # PS Vita LiveArea expects 8-bit indexed (palette) PNG (P mode, <=256 colors)
    img_p = img_rgba.quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG)
    img_p.save(path, format="PNG", optimize=True)

# 1. icon0.png: 128x128 bubble icon
icon = Image.new("RGBA", (128, 128), (18, 22, 20, 255))
l_icon = logo.resize((128, 128), Image.Resampling.LANCZOS)
icon.alpha_composite(l_icon, (0, 0))
save_vita_png(icon, os.path.join(out_dir, "icon0.png"))

# 2. bg.png: 840x500 LiveArea background
bg = Image.new("RGBA", (840, 500), (16, 20, 18, 255))
draw = ImageDraw.Draw(bg)
for y in range(500):
    v = int(14 + 18 * (y / 500.0))
    draw.line([(0, y), (840, y)], fill=(v, v + 5, v + 2, 255))
l_bg = logo.resize((260, 260), Image.Resampling.LANCZOS)
bg.alpha_composite(l_bg, (290, 90))
save_vita_png(bg, os.path.join(la_dir, "bg.png"))

# 3. startup.png: 280x158 LiveArea launch gate
st = Image.new("RGBA", (280, 158), (28, 38, 30, 255))
draw_s = ImageDraw.Draw(st)
draw_s.rectangle([2, 2, 277, 155], outline=(140, 200, 120, 255), width=3)
l_st = logo.resize((120, 120), Image.Resampling.LANCZOS)
st.alpha_composite(l_st, (80, 19))
save_vita_png(st, os.path.join(la_dir, "startup.png"))
PY
fi

cat > "$VPK_STAGE/sce_sys/livearea/contents/template.xml" <<'EOF'
<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
</livearea>
EOF

echo "=== Packing STALKER-OGSR-Vita-Tsifrokayf.vpk ==="
mkdir -p "$DIST_DIR"
VPK="$DIST_DIR/STALKER-OGSR-Vita-Tsifrokayf.vpk"
rm -f "$VPK"

PACK_ARGS=(
    --sfo="$VPK_STAGE/sce_sys/param.sfo"
    --eboot="$VPK_STAGE/eboot.bin"
)
[ -f "$VPK_STAGE/fsgame.ltx" ] && PACK_ARGS+=(--add "$VPK_STAGE/fsgame.ltx=fsgame.ltx")
[ -f "$VPK_STAGE/sce_sys/icon0.png" ] && PACK_ARGS+=(--add "$VPK_STAGE/sce_sys/icon0.png=sce_sys/icon0.png")
[ -f "$VPK_STAGE/sce_sys/livearea/contents/bg.png" ] && PACK_ARGS+=(--add "$VPK_STAGE/sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png")
[ -f "$VPK_STAGE/sce_sys/livearea/contents/startup.png" ] && PACK_ARGS+=(--add "$VPK_STAGE/sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png")
PACK_ARGS+=(--add "$VPK_STAGE/sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml")

vita-pack-vpk "${PACK_ARGS[@]}" "$VPK"

echo "=== PS Vita VPK build complete ==="
ls -lh "$VPK" "$VPK_STAGE/eboot.bin"
file "$BUILD_DIR/xr_3da/xr_3da"
