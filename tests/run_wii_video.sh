#!/usr/bin/env bash
# Linux x86-64. Headless checks, without a Switch or a game.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export work
cat > "$work/shim.h" <<'EOF'
#include <functional>
#include <cstdint>
// The desktop runner references these GL variables in its unused --film branch under NO_GL.
static std::function<void()> g_seen;
static uint8_t *g_rgb;
EOF
echo 'extern const char k_build[] = "wii-video-test";' > "$work/build_id.cpp"
flags=(-std=c++20 -mavx2 -DNO_GL -O1 -ffp-contract=off)
g++ "${flags[@]}" -c "$work/build_id.cpp" -o "$work/build_id.o"
g++ "${flags[@]}" -include "$work/shim.h" -Dmain=cachalote_pc_main -c pc/main.cpp -o "$work/platform.o"
for f in n64/*.cpp src/*/*.cpp pc/dsp_real.cpp wiiu/{about,zar,disc}.cpp tests/wii_video.cpp; do
    case "$f" in n64/make_a64.cpp|src/gx/render.cpp|src/gx/paint.cpp) continue;; esac
    echo "$f"
done | xargs -P "${JOBS:-4}" -n 1 bash -c 'g++ -mavx2 -DNO_GL -std=c++20 -O1 -ffp-contract=off -c "$1" -o "$work/${1//\//_}.o"' --
g++ "$work"/*.o -o "$work/video" -lz
g++ -std=c++20 -O1 -ffunction-sections -fdata-sections -Wl,--gc-sections tests/options.cpp src/input/{options,controls,mic}.cpp src/front/screens.cpp src/net/shelf.cpp -o "$work/options"
g++ -std=c++20 -O1 tests/language.cpp -o "$work/language"
(cd "$work"; ./video && ./options && ./language)
