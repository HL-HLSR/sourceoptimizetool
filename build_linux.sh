#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

SGT_SDK="${SGT_SDK:-$SCRIPT_DIR/../Ghosting-Mod-Renewed/sp/src}"
SGT_MATH_COMPAT="${SGT_MATH_COMPAT:-$SCRIPT_DIR/../Ghosting-Mod-Renewed/linux/out/math_finite_compat.o}"
SGT_ENGINE_BIN="${SGT_ENGINE_BIN:-$HOME/Games/HLSR/Games/ghosting-renewed-linux/bin}"

if [ ! -f "$SGT_SDK/public/engine/iserverplugin.h" ]; then
    echo "ERROR: SGT_SDK not found at $SGT_SDK" >&2
    exit 2
fi
if [ ! -f "$SGT_SDK/lib/public/linux32/tier1.a" ]; then
    echo "ERROR: tier1.a not found at $SGT_SDK/lib/public/linux32/tier1.a" >&2
    exit 3
fi

mkdir -p out

COMMON_CXXFLAGS=(
    -m32 -O2 -msse2 -mstackrealign -fno-omit-frame-pointer -fPIC -fpermissive
    -D_GLIBCXX_USE_CXX11_ABI=0
    -DPOSIX -DLINUX -D_LINUX -DGNUC -DNO_MALLOC_OVERRIDE -DNDEBUG
    -D__cdecl=
    -fno-lifetime-dse -fno-delete-null-pointer-checks -fno-strict-aliasing
    -Wall
    -Wno-unused-parameter -Wno-missing-field-initializers
    -Wno-narrowing -Wno-register -Wno-class-memaccess
    -Wno-nonnull-compare -Wno-deprecated-declarations
    -Wno-unknown-pragmas -Wno-switch -Wno-address
    -Wno-sign-compare -Wno-misleading-indentation
    -Wno-reorder -Wno-ignored-qualifiers -Wno-ignored-attributes
    -Wno-expansion-to-defined -Wno-invalid-offsetof
)

if [ "${1:-}" != "notest" ]; then
    echo "=== Running pure Linux unit tests ==="
    g++ -m32 -O2 -D_GLIBCXX_USE_CXX11_ABI=0 -DNDEBUG -Wall -Wno-misleading-indentation \
        tests/controller_tests.cpp src/config_controller.cpp \
        -o out/controller_tests
    ./out/controller_tests

    g++ -m32 -O2 -D_GLIBCXX_USE_CXX11_ABI=0 -DSGT_PURE_TEST -DNDEBUG -Wall -Wno-misleading-indentation \
        tests/patch_tests.cpp src/engine_patches.cpp \
        -o out/guarded_bytes_tests
    ./out/guarded_bytes_tests

    g++ -m32 -O2 -D_GLIBCXX_USE_CXX11_ABI=0 -UNDEBUG -Wall -Wno-misleading-indentation \
        tests/level_mode_tests.cpp \
        -o out/level_mode_tests
    ./out/level_mode_tests

    echo "=== Pure Linux unit tests PASSED ==="
fi

echo "=== Building out/sourceoptimizetool.so ==="
SRCS=(
    src/plugin.cpp
    src/hitch_adapter.cpp
    src/hitch/hitch_profiler.cpp
    src/config_controller.cpp
    src/engine_patches.cpp
    src/restore_memory_gate.cpp
    src/loaded_image_guard.cpp
    src/native/native_runtime.cpp
    src/shader_reset/shader_reset.cpp
    src/shader_reset/scheduler.cpp
    src/shader_reset/boundary_guard.cpp
)

EXTRA_OBJS=()
if [ -f "$SGT_MATH_COMPAT" ]; then
    EXTRA_OBJS+=("$SGT_MATH_COMPAT")
fi

g++ "${COMMON_CXXFLAGS[@]}" -shared -fvisibility=hidden \
    -I"$SGT_SDK/public" \
    -I"$SGT_SDK/public/tier0" \
    -I"$SGT_SDK/public/tier1" \
    -I"$SGT_SDK/common" \
    -I"$SGT_SDK/game/shared" \
    "${SRCS[@]}" \
    "${EXTRA_OBJS[@]}" \
    "$SGT_SDK/lib/public/linux32/tier1.a" \
    -L"$SGT_ENGINE_BIN" -Wl,--as-needed -ltier0 -lvstdlib -lpthread -ldl -lm \
    -Wl,--version-script="$SCRIPT_DIR/sourceoptimizetool.map" \
    -Wl,--no-undefined \
    -Wl,-z,relro,-z,now \
    -Wl,-rpath,'$ORIGIN:$ORIGIN/../../bin' \
    -o out/sourceoptimizetool.so

echo "=== Verifying exports & dependencies ==="
nm -D --defined-only out/sourceoptimizetool.so | awk '$2=="T" {print $3}'
LD_LIBRARY_PATH="$SGT_ENGINE_BIN:${LD_LIBRARY_PATH:-}" ldd out/sourceoptimizetool.so
ls -lh out/sourceoptimizetool.so
