#!/usr/bin/env bash
# 用 Luckfox 官方 SDK 的交叉工具链（GCC 8.3.0 + uclibc）编 glanceasy + arm_bench。
# 该工具链是 Linux ELF，只能在 WSL / Linux 主机上执行。
#
# 用法（WSL 里、仓库根目录）：
#   bash tools/arm_bench/build_arm_luckfox.sh
#   NOSIMD=1 bash tools/arm_bench/build_arm_luckfox.sh
#
# 可用环境变量覆盖：
#   TC       工具链前缀目录（默认取本机 clone 的 luckfox-pico-tools）
#   OUT      输出目录（默认 build/arm_luckfox）
#   NOSIMD   1 = 追加 -DGLANCEASY_NO_SIMD=1，产物加 _nosimd 后缀
set -euo pipefail

# 注意：工具链必须在 WSL 的 ext4 里 clone。在 Windows 上 clone 的同一份工具链
# 会被 git 按 CRLF 落地、symlink 退化成 20~160 字节的文本，表现为连锁的链接错误：
#   bin/ld 是 shell wrapper（execvp 找不到）→ liblto_plugin.so: file too short
#   → libstdc++.a / libm.a: file format not recognized
if [ -z "${TC:-}" ]; then
  for cand in "$HOME/luckfox-tools" "/mnt/c/Users/LyuRongjian/Tools/luckfox-tools"; do
    d="$cand/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf"
    if [ -x "$d/bin/arm-rockchip830-linux-uclibcgnueabihf-g++" ]; then TC="$d"; break; fi
  done
fi
TC=${TC:?toolchain not found, set TC=/path/to/arm-rockchip830-linux-uclibcgnueabihf}
CXX="$TC/bin/arm-rockchip830-linux-uclibcgnueabihf-g++"
CC="$TC/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc"
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
OUT=${OUT:-build/arm_luckfox}
NOSIMD=${NOSIMD:-0}
LTO=${LTO:-0}

[ -x "$CXX" ] || { echo "toolchain not found: $CXX" >&2; exit 1; }
mkdir -p "$OUT"

FLAGS=(-mcpu=cortex-a7 -mfloat-abi=hard -mfpu=neon-vfpv4 -O3 -DNDEBUG
       -DGLANCEASY_ENABLE_JIT=1 -DKHRONOS_STATIC
       -Ideps/glanceasy/include -Ideps/glanceasy -Ideps/glanceasy/src
       -Ideps/glanceasy/src/glsl -Ideps/glanceasy/deps/sljit/sljit_src)
if [ "$NOSIMD" = "1" ]; then FLAGS+=(-DGLANCEASY_NO_SIMD=1); fi
if [ "$LTO" = "1" ]; then FLAGS+=(-flto -ffat-lto-objects); fi
if [ -n "${DEFS:-}" ]; then FLAGS+=($DEFS); fi

SOURCES=(
  src/glanceasy_context.cpp src/glanceasy_raster.cpp src/glanceasy_texture.cpp
  src/glanceasy_texture_compressed.cpp src/glanceasy_draw.cpp
  src/glanceasy_fastmath.cpp src/glanceasy_simd.cpp
  src/glanceasy_api_common.cpp src/glanceasy_api_state.cpp
  src/glanceasy_api_buffer.cpp src/glanceasy_api_texture.cpp
  src/glanceasy_api_texture3d.cpp src/glanceasy_api_framebuffer.cpp
  src/glanceasy_api_program.cpp src/glanceasy_api_draw.cpp
  src/glanceasy_api_stubs.cpp
  src/glsl/glsl_types.cpp src/glsl/glsl_lexer.cpp src/glsl/glsl_parser.cpp
  src/glsl/glsl_program.cpp src/glsl/glsl_eval.cpp src/glsl/glsl_jit.cpp
)

suffix=""
if [ "$LTO" = "1" ]; then suffix="lto_"; fi
if [ "$NOSIMD" = "1" ]; then suffix="${suffix}nosimd_"; fi

OBJECTS=()
for src in "${SOURCES[@]}"; do
  obj="$OUT/${suffix}$(echo "$src" | tr '/' '_' | sed 's/\.cpp$/.o/')"
  OBJECTS+=("$obj")
  if [ -f "$obj" ] && [ "$obj" -nt "deps/glanceasy/$src" ]; then continue; fi
  echo "CC $src"
  "$CXX" "${FLAGS[@]}" -std=c++17 -c "deps/glanceasy/$src" -o "$obj"
done

SLJIT_OBJ="$OUT/${suffix}sljitLir.o"
if [ ! -f "$SLJIT_OBJ" ] || [ "$SLJIT_OBJ" -ot deps/glanceasy/deps/sljit/sljit_src/sljitLir.c ]; then
  echo "CC sljitLir.c"
  "$CC" "${FLAGS[@]}" -std=c99 -w -c deps/glanceasy/deps/sljit/sljit_src/sljitLir.c -o "$SLJIT_OBJ"
fi

BENCH_OBJ="$OUT/${suffix}arm_bench.o"
if [ ! -f "$BENCH_OBJ" ] || [ "$BENCH_OBJ" -ot tools/arm_bench/arm_bench.cpp ]; then
  echo "CC arm_bench.cpp"
  "$CXX" "${FLAGS[@]}" -std=c++17 -c tools/arm_bench/arm_bench.cpp -o "$BENCH_OBJ"
fi

EXE="$OUT/arm_bench_luckfox"
if [ "$LTO" = "1" ]; then EXE="${EXE}_lto"; fi
if [ "$NOSIMD" = "1" ]; then EXE="${EXE}_nosimd"; fi
echo "LINK $EXE"
# 板端只有 uclibc 的共享运行库，libstdc++/libgcc 走静态，libc 动态。
"$CXX" "${FLAGS[@]}" -static-libstdc++ -static-libgcc \
  "${OBJECTS[@]}" "$SLJIT_OBJ" "$BENCH_OBJ" -o "$EXE" -lm
echo "OK: $EXE ($(du -h "$EXE" | cut -f1))"
