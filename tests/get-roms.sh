#!/bin/sh
# Free test cartridges: 240p Test Suite (GPLv2+) and Miniplanets by Sik. $1 = where to.
set -eu
mkdir -p "$1"; cd "$1"
u=https://github.com/pinobatch/240p-test-mini/releases/download/v0.23
curl -fsSLO "$u/240pee.nes"; curl -fsSLO "$u/240pee_mb.gba"; curl -fsSLO "$u/gb240p.gb"
curl -fsSL -o miniplanets.bin "https://raw.githubusercontent.com/sikthehedgehog/miniplanets/0ac9c395289cc5d0837c96d45e61a27300e8eebc/Miniplanets%20REMIX%20Ver%20(REV04).bin"
sha256sum -c - <<'S'
04f01d7372f66ea2befe325b9bd655a9fcc395a31fa46d9466286bb8f9d2e62e  240pee.nes
47844f7140738a06f8f3bc09780da3ab095539a250b870f614feed561d9d6f34  240pee_mb.gba
733eb6e7ec0719752ddd5fcda4e715c2f2e20f4ac4bc971c4bd1d49272f9bb04  gb240p.gb
e8aee1b9fedca87b638a7624709d7f6e1a2aff8a5222083346d1cd63963acbe7  miniplanets.bin
S
