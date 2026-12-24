#!/bin/sh
# cores/build.sh [id...] - builds the libretro cores of cores.tsv for the glasses into dist/cores.
# Sources are fetched at the pinned commit into build/cores/<id> and patched with cores/<id>.patch.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
src=${XR_CORE_SRC:-$root/build/cores}
out=$root/dist/cores
mkdir -p "$src" "$out" "$root/build/log"
jobs=$(getconf _NPROCESSORS_ONLN)
failed=
tab=$(printf '\t')
while IFS="$tab" read -r id repo sha dir makefile extra output; do
    case "$id" in ''|\#*) continue ;; esac
    if [ $# -gt 0 ]; then case " $* " in *" $id "*) ;; *) continue ;; esac; fi
    s=$src/$id
    if [ "$(git -C "$s" rev-parse HEAD 2>/dev/null || true)" != "$sha" ]; then
        rm -rf "$s"
        git init -q "$s"
        git -C "$s" fetch -q --depth 1 "https://github.com/$repo" "$sha"
        git -C "$s" checkout -q FETCH_HEAD
        git -C "$s" submodule update -q --init --recursive --depth 1
        [ ! -f "$root/cores/$id.patch" ] || git -C "$s" apply "$root/cores/$id.patch"
    fi
    [ "$extra" != - ] || extra=
    log=$root/build/log/$id.log
    # shellcheck disable=SC2086
    if make -C "$s/$dir" -f "$makefile" -j"$jobs" platform=unix $extra \
        CC="$root/tools/zcc" CXX="$root/tools/zc++" LD="$root/tools/zc++" AR="zig ar" \
        AS="$root/tools/zcc" GIT_VERSION=" ${sha%"${sha#???????}"}" >"$log" 2>&1 </dev/null; then
        cp "$s/$dir/$output.so" "$out/$id.so"
        echo "ok     $id $(wc -c <"$out/$id.so")"
    else
        echo "FAILED $id (see $log)"
        failed="$failed $id"
    fi
done <"$root/cores/cores.tsv"
[ -z "$failed" ]
