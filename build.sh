#!/bin/sh
# build.sh - dist/xreal-retro for the glasses (needs only zig). Cores: cores/build.sh.
# build.sh host - build/xreal-retro for this computer, headless use only.
set -eu
cd "$(dirname "$0")"
mkdir -p build dist
flags="-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -D_GNU_SOURCE"
src="src/main.c src/core.c src/video.c src/scale.c src/audio.c src/input.c src/roms.c src/ui.c src/cpu.c src/util.c src/save.c"
mz="-DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_ARCHIVE_WRITING_APIS -DMINIZ_NO_TIME"
if [ "${1:-}" = host ]; then
    # shellcheck disable=SC2086
    ${CC:-cc} $flags -march=armv8-a+crc $mz $src third_party/miniz.c -o build/xreal-retro -lm -lpthread -ldl
else
    # shellcheck disable=SC2086
    tools/zcc $flags $mz $src third_party/miniz.c -s -Wl,-s -o dist/xreal-retro -lm -lpthread -ldl
    ls -l dist/xreal-retro
fi
