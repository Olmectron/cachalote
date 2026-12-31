#!/bin/bash
# The programs' texts as uam takes them. dktexts.sh PROGRAM UAM SCENE.gx...: what the pictures need (PC's --play), each compiled by uam
set -u
P=$1 UAM=$2; shift 2; D=$(mktemp -d); bad=0 n=0
for g in "$@"; do mkdir -p $D/$(basename $g .gx); TEXTS=$D/$(basename $g .gx) $P --out $D/picture --play $g > /dev/null 2>&1; done
printf '#version 450\n#define BLOCK layout(std140, binding = 0)\n#define WAY(n) layout(location = n)\n#define EVEN noperspective\n#define MAPS layout(binding = 0)\n#define EXACT\n' > $D/head
for f in $(md5sum $D/*/*.vert $D/*/*.frag | sort | uniq -w32 | cut -c35-); do
    grep -q WAY $f || continue
    cat $D/head $f > $D/t; n=$((n + 1))
    $UAM -s ${f##*.} -o $D/t.dksh $D/t || { bad=$((bad + 1)); echo "refused: $f"; }
done
echo "$n texts, $bad refused"; [ $bad = 0 ] && rm -r $D
