#!/bin/sh
# 第4章「`make disk` で作る」
# 実行場所: Ubuntu の端末。場所が違う場合は DEC_VAX、SIMH を設定してから実行する。
# 43bsd-rp07.dsk が 516,096,000 バイトならできている。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
SIMH=${SIMH:-$HOME/open-simh}

cd "$DEC_VAX/arty" || exit 1
make disk VAX8600="$SIMH/BIN/vax8600" || exit 1
ls -l 43bsd/work/43bsd-rp07.dsk 43bsd/work/boot.aout
