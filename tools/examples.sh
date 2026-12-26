#!/bin/bash
# Every example program through the translated code, in WSL: bash tools/examples.sh FOLDER, with FOLDER/{gc,wii}/NAME/NAME.dol.
# Four at once: each runs under qemu-aarch64, records what it draws, and the PC's build turns that into OUT/NAME.png.
E=$1; OUT=${OUT:-$HOME/cachalote}; HERE=$(cd "$(dirname "$0")/.." && pwd); mkdir -p $OUT/pics
one() {
    f=$1; n=$(basename $f .dol); w=; case $f in */wii/*) n=wii-$n; w=--wii;; esac
    o=$OUT/pics/$n; rm -f $o.png
    timeout ${LIMIT:-50} prlimit --core=1:1 qemu-aarch64 $OUT/a64/cachalote $w --out $o --record ${AT:-60} --frames $((${AT:-60} + 10)) $f > $o.log 2>&1; r=$?
    g=$o-${AT:-60}.gx; [ -e $g.show ] && $OUT/x86/cachalote $w --out $o --play $g >> $o.log 2>&1
    rm -f $g $g.show
    echo "$n: $r, $(grep -E "fields in|bad|no such" $o.log | tail -1)"
}
export -f one; export OUT
ls $E/{gc,wii}/*/*.dol 2>/dev/null | xargs -P 4 -I{} bash -c 'one {}'
