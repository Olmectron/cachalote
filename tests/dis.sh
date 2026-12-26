#!/bin/bash
# The translation of one seed's run, disassembled: bash tests/dis.sh seed (after tests/run.sh or many.sh has built the check)
OUT=${OUT:-$HOME/cachalote}
DUMP=$OUT/c.bin prlimit --core=1:1 qemu-aarch64 $OUT/difftest 1 $1 > $OUT/dis.txt 2>&1
cat $OUT/dis.txt
AT=$(sed -n 's/.*the run at \([0-9a-f]*\),.*/\1/p' $OUT/dis.txt | head -1)
aarch64-linux-gnu-objdump -D -b binary -m aarch64 --start-address=0x$AT $OUT/c.bin | tail -n +8 | cut -f1,2,3-
