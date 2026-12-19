#!/bin/sh
# 第2章「Vivado 2025.2 を入れる（回路を自分でビルドする場合）」
# 実行場所: Ubuntu の端末。入れ先が違う場合は VIVADO_SETTINGS を設定してから実行する。
# export はこのスクリプトの中だけで有効なので、続けて手で操作する場合は本文の export を打つ。
export VIVADO_SETTINGS="${VIVADO_SETTINGS:-$HOME/Xilinx-2025.2/2025.2/Vivado/settings64.sh}"
test -f "$VIVADO_SETTINGS" && echo ok
