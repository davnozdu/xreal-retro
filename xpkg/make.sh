#!/bin/sh
# make.sh VERSION OUT.tar.gz - package "retro" for xreal-installer (paths from /usrdata).
set -eu
here=$(cd "$(dirname "$0")/.." && pwd); s=$(mktemp -d); p=$s/root
mkdir -p "$p/pkg" "$p/opt/packages/retro/cores"
echo retro > "$p/pkg/ID"; echo "$1" > "$p/pkg/VERSION"; : > "$p/pkg/conffiles"
printf '#!/bin/sh\nmkdir -p "${XPKG_ROOT:-}/media_data/roms/bios" 2>/dev/null\nexit 0\n' > "$p/pkg/postinst.sh"
install -m 755 "$here/dist/xreal-retro" "$p/opt/packages/retro/"
install -m 644 "$here/device/app.conf" "$here/cores/cores.tsv" "$here/LICENSE" "$here/CORES.md" "$p/opt/packages/retro/"
for f in "$here"/dist/cores/*.so; do gzip -9nc "$f" > "$p/opt/packages/retro/cores/${f##*/}.gz"; done
( cd "$p" && tar czf "$2" --owner=0 --group=0 pkg opt ); rm -rf "$s"
