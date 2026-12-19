#!/bin/sh
# 第5章「JTAG で構成する」
# 実行場所: Ubuntu の端末。自分でビルドした .bit で構成する。端末を先に開いておく。
# .bit がまだなければ、make がビルドから始める。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
export VIVADO_SETTINGS="${VIVADO_SETTINGS:-$HOME/Xilinx-2025.2/2025.2/Vivado/settings64.sh}"
cd "$DEC_VAX/arty" || exit 1
make program NIC=none
