#!/bin/sh
# 第6章「フラッシュへ書き込む」
# 実行場所: Ubuntu の端末。構成フラッシュの内容を書き換える。
# 先に 4.3BSD を /etc/halt で止めておく。.bit がまだなければ、make がビルドから始める。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
export VIVADO_SETTINGS="${VIVADO_SETTINGS:-$HOME/Xilinx-2025.2/2025.2/Vivado/settings64.sh}"
cd "$DEC_VAX/arty" || exit 1
make flash NIC=none
