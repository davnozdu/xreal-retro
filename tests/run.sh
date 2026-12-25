#!/bin/sh
# tests/run.sh - unit tests on this computer (ARM64 only: the scaler is NEON).
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
f="-std=gnu11 -g -O1 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -fsanitize=address,undefined -march=armv8-a+crc"
# shellcheck disable=SC2086
${CC:-cc} $f tests/test_scale.c src/scale.c -lm -o build/test_scale
# shellcheck disable=SC2086
${CC:-cc} $f -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME tests/test_units.c src/roms.c src/input.c src/audio.c src/util.c third_party/miniz.c -lm -lpthread -o build/test_units
build/test_scale
build/test_units
${CC:-cc} -shared -fPIC -O1 tests/fake_core.c -o build/fake_core.so
# shellcheck disable=SC2086
${CC:-cc} $f -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME tests/test_save.c src/save.c src/core.c src/scale.c src/util.c third_party/miniz.c -ldl -lm -lpthread -o build/test_save
build/test_save "$PWD/build/fake_core.so"
${CC:-cc} -std=gnu11 -O1 -g -D_GNU_SOURCE -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME -march=armv8-a+crc tests/test_cores.c src/core.c src/scale.c src/util.c third_party/miniz.c -ldl -lm -lpthread -o build/test_cores
