#!/bin/sh
# The recompiled functions are weak and a host override must win over them (cpu/x86_ops.h). This links the same
# three files four ways and runs each: objects only; the recompiled code in a static library; the override in one;
# both in one. Run it with the linker to check: ./weak_link.sh (the system's: ld64 on macOS), or LD=lld on Linux.
# CXX and CXXFLAGS as usual (-O2 by default, as the game's code).
set -e
cd "$(dirname "$0")"
CXX=${CXX:-clang++}
CXXFLAGS=${CXXFLAGS:--O2}
OUT=${OUT:-${TMPDIR:-/tmp}/weak_link.$$}
mkdir -p "$OUT"
LINK=""
[ -n "$LD" ] && LINK="-fuse-ld=$LD"
for f in recompiled override main; do $CXX $CXXFLAGS -fno-exceptions -c $f.cpp -o "$OUT/$f.o"; done
rm -f "$OUT/librecompiled.a" "$OUT/liboverride.a"
${AR:-ar} rcs "$OUT/librecompiled.a" "$OUT/recompiled.o"
${AR:-ar} rcs "$OUT/liboverride.a" "$OUT/override.o"
fail=0
run() {
    name=$1
    shift
    if ! $CXX $LINK "$@" -o "$OUT/$name"; then
        echo "$name: did not link"
        fail=1
        return
    fi
    echo "== $name"
    "$OUT/$name" || fail=1
}
run objects "$OUT/main.o" "$OUT/override.o" "$OUT/recompiled.o"
run recompiled_in_archive "$OUT/main.o" "$OUT/override.o" "$OUT/librecompiled.a"
run override_in_archive "$OUT/main.o" "$OUT/recompiled.o" "$OUT/liboverride.a"
run both_in_archives "$OUT/main.o" "$OUT/liboverride.a" "$OUT/librecompiled.a"
rm -rf "$OUT"
[ $fail = 0 ] && echo "weak_link: every link ok" || echo "weak_link: FAILED"
exit $fail
