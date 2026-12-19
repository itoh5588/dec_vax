#!/bin/sh
# 第3章「回路データを作る」
# 実行場所: Ubuntu の端末。場所が違う場合は DEC_VAX、SIMH、VIVADO_SETTINGS を設定してから実行する。
# 最後の TIMING の行で、WNS と WHS がどちらも 0 以上であることを確かめる。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
SIMH=${SIMH:-$HOME/open-simh}
export VIVADO_SETTINGS="${VIVADO_SETTINGS:-$HOME/Xilinx-2025.2/2025.2/Vivado/settings64.sh}"

cd "$DEC_VAX/arty" || exit 1
make bit NIC=none VMB="$SIMH/VAX/vmb.exe" VAX8600="$SIMH/BIN/vax8600" || exit 1
ls -l build/vivadonone/arty_top_b.bit
grep "^TIMING" build/vivadonone/vivado.log
