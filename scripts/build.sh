#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="${TC:-$ROOT/toolchain/aarch64--glibc--stable-2025.08-1}"
CMAKE="${CMAKE:-$ROOT/toolchain/cmake-3.31.6-linux-x86_64/bin/cmake}"
SYSROOT="${SYSROOT:-$ROOT/sysroot}"
BUILD_DIR="${BUILD_DIR:-$ROOT/build/m0-a55}"
STRIP="${TC}/bin/aarch64-buildroot-linux-gnu-strip"
HOST_CC="${HOST_CC:-/usr/bin/gcc}"

if [[ ! -x "$TC/bin/aarch64-buildroot-linux-gnu-gcc" ]]; then
  echo "ERROR: Bootlin toolchain not found at $TC" >&2
  exit 1
fi
if [[ ! -x "$CMAKE" ]]; then
  echo "ERROR: CMake not found at $CMAKE" >&2
  exit 1
fi
if [[ ! -d "$SYSROOT/usr/include" || ! -d "$SYSROOT/usr/lib" ]]; then
  echo "ERROR: Target sysroot not found at $SYSROOT" >&2
  echo "Expected $SYSROOT/usr/include and $SYSROOT/usr/lib from the RG DS (BananaOS)." >&2
  exit 1
fi

CPU_FLAGS="-O3 -mcpu=cortex-a55 -fno-strict-aliasing -D_GNU_SOURCE"
INC_FLAGS="-I$SYSROOT/usr/include -I$SYSROOT/usr/include/SDL2 -I$SYSROOT/usr/include/libdrm -I$ROOT/yabause/src"
LINK_FLAGS="-Wl,--allow-multiple-definition -Wl,--allow-shlib-undefined -L$SYSROOT/usr/lib -L$SYSROOT/lib -Wl,-rpath-link,$SYSROOT/usr/lib:$SYSROOT/lib"

EXTRA_CMAKE_ARGS=()
if [[ "${ENABLE_LTO:-0}" == "1" ]]; then
  CPU_FLAGS="$CPU_FLAGS -flto=4 -fno-fat-lto-objects"
  LINK_FLAGS="$LINK_FLAGS -flto=4 -O3 -mcpu=cortex-a55"
  EXTRA_CMAKE_ARGS+=(
    -DCMAKE_AR="$TC/bin/aarch64-buildroot-linux-gnu-gcc-ar"
    -DCMAKE_RANLIB="$TC/bin/aarch64-buildroot-linux-gnu-gcc-ranlib"
  )
fi

export CC="$TC/bin/aarch64-buildroot-linux-gnu-gcc"
export CXX="$TC/bin/aarch64-buildroot-linux-gnu-g++"
export AR="$TC/bin/aarch64-buildroot-linux-gnu-gcc-ar"
export RANLIB="$TC/bin/aarch64-buildroot-linux-gnu-gcc-ranlib"
export CPATH="$SYSROOT/usr/include:$SYSROOT/usr/include/SDL2"

mkdir -p "$BUILD_DIR"

PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig" \
PKG_CONFIG_SYSROOT_DIR="$SYSROOT" \
"$CMAKE" -S "$ROOT/yabause" -B "$BUILD_DIR" \
  -DCMAKE_SYSTEM_NAME=Linux \
  -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
  -DCMAKE_C_COMPILER="$TC/bin/aarch64-buildroot-linux-gnu-gcc" \
  -DCMAKE_CXX_COMPILER="$TC/bin/aarch64-buildroot-linux-gnu-g++" \
  -DCMAKE_FIND_ROOT_PATH="$SYSROOT/usr;$SYSROOT" \
  -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
  -DCMAKE_BUILD_TYPE=Release \
  -DYAB_PORTS=retro_arena \
  -DYAB_WANT_DYNAREC_DEVMIYAX=ON \
  -DYAB_WANT_VULKAN=OFF \
  -DUSE_EGL=ON \
  -DOPENGL_FOUND=TRUE \
  -DOPENGL_gl_LIBRARY="$SYSROOT/usr/lib/libGLESv2.so" \
  -DOPENGL_INCLUDE_DIR="$SYSROOT/usr/include" \
  -DCMAKE_C_FLAGS="$CPU_FLAGS $INC_FLAGS -Wno-implicit-function-declaration -Wno-incompatible-pointer-types -Wno-int-conversion" \
  -DCMAKE_CXX_FLAGS="$CPU_FLAGS $INC_FLAGS" \
  -DCMAKE_EXE_LINKER_FLAGS="$LINK_FLAGS" \
  "${EXTRA_CMAKE_ARGS[@]}"

# 1) Build host bin2c so nanogui resource embedding works under cross-compilation.
#    First let CMake's bin2c target build (if clean dir), then overwrite with host binary.
BIN2C_SRC="$(find "$ROOT/yabause" -name bin2c.c | head -n 1)"
BIN2C_OUT="$BUILD_DIR/src/retro_arena/nanogui-sdl/bin2c"
if [[ -n "$BIN2C_SRC" ]]; then
  make -C "$BUILD_DIR" bin2c >/dev/null 2>&1 || true
  mkdir -p "$(dirname "$BIN2C_OUT")"
  "$HOST_CC" "$BIN2C_SRC" -o "$BIN2C_OUT"
  touch "$BIN2C_OUT"
fi

# 2) Use device shared libpng16 instead of the static archive (avoids missing NEON symbols).
LINK_TXT="$BUILD_DIR/src/retro_arena/CMakeFiles/yabause-retro-arena.dir/link.txt"
if [[ -f "$LINK_TXT" ]]; then
  sed -i 's|png/install/lib/libpng16.a|-lpng16|g' "$LINK_TXT"
fi

# 3) Build target directly (avoid CMake re-running the cross-compiled bin2c target).
make -C "$BUILD_DIR" -j"$(nproc)"
"$STRIP" -o "$BUILD_DIR/scubasaturn" "$BUILD_DIR/src/retro_arena/yabasanshiro"
echo "Built: $BUILD_DIR/scubasaturn"
ls -lh "$BUILD_DIR/scubasaturn"
