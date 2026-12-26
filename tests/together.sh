#!/bin/bash
# bash tests/together.sh RUNNER FILE [fields] [more options]: a program on N copies of the PC's runner (pc/build.sh with GBA=), each with other
# buttons; what each has in memory must be the same in all. N=2 to 4; FIRST: the first one's GBX_ADDR (several tests at once); K1 to K4 and X1 to X4:
# each one's keys and options. GL= (nothing): drawn. SAVES: a folder with what the first one
# has saved. KEEP: a folder for what each one said. GBX_WAY=1 with --wireless, GBX_LOSS and GBX_DELAY: as tests/joylink.sh
R=$1; F=$2; n=${3:-600}; shift 3; N=${N:-2}; A=${FIRST:-1}; Q=; file -L "$R" | grep -q aarch64 && Q=qemu-aarch64
W=$(mktemp -d); K=("60-90:a,120-150:left,300-306:y" "70-100:b,200-230:right,400-440:a" "80-84:x,210-250:up" "90-95:y,260-290:down")
for ((k = 0; k < N; k++)); do
    keys=K$((k + 1)); more=X$((k + 1)); mkdir -p $W/$k/saves; ((k)) || cp $SAVES/*.raw $SAVES/*.nand $W/0/saves 2> /dev/null
    (cd $W/$k; sleep 0.$k; GBX_ADDR=$((A + k)) timeout ${T:-55} $Q $R ${GL---no-gl} --frames $n --hash ${EACH:-10} --clock 1000000000 --saves $W/$k/saves --keys "${!keys:-${K[$k]}}" --together $((k ? 0 : N - 1)) "$@" ${!more} "$F" > log 2>&1) &
done; wait
for ((k = 0; k < N; k++)); do
    tr '\r' '\n' < $W/$k/log | grep -ao 'field [0-9]*: memory [0-9a-f]\{16\}' > $W/$k/sums
    echo "$((k + 1)): $(wc -l < $W/$k/sums) sums, $(comm -12 <(sort $W/0/sums) <(sort $W/$k/sums) | wc -l) as the first's; $(grep -a 'consoles, \|^alone' $W/$k/log | tail -1)"
    grep -a "same game\|isn't this\|wasn't the same\|left\b.*alone\|by itself\|isn't here\|Waiting\|menu open\|no room\|version\|disc" $W/$k/log | grep -av "^disc:\|^\[ios" | sort -u | head -${L:-4}
done
[ -n "$KEEP" ] && mkdir -p "$KEEP" && for ((k = 0; k < N; k++)); do cp $W/$k/log "$KEEP/$k.log"; done
rm -r $W
