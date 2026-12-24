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
