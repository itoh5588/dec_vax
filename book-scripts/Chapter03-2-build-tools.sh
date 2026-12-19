#!/bin/bash
# 第3章「ビルドに使う道具を追加する」
# 実行場所: Ubuntu の端末。場所が違う場合は SIMH、VIVADO_SETTINGS を設定してから実行する。
SIMH=${SIMH:-$HOME/open-simh}
export VIVADO_SETTINGS="${VIVADO_SETTINGS:-$HOME/Xilinx-2025.2/2025.2/Vivado/settings64.sh}"

git --version
make --version
python3 --version
ls -l "$SIMH/BIN/vax8600" "$SIMH/VAX/vmb.exe"
. "$VIVADO_SETTINGS"
vivado -version
