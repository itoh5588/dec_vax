#!/bin/sh
# 第5章「Ubuntu で端末を開く場合」
# 実行場所: Ubuntu の端末。コンソールを 115200 bps、7 ビット、偶数パリティで開く。
# 使い方: ./Chapter05-2-picocom.sh [装置名]   （省略すると /dev/ttyUSB1）
# 終了は Ctrl-A Ctrl-X。
CONSOLE=${1:-/dev/ttyUSB1}
if [ ! -c "$CONSOLE" ]; then
  echo "$CONSOLE が見つからない。Chapter05-1-serial-check.sh で装置名を確かめる。" >&2
  exit 1
fi
picocom --baud 115200 --databits 7 --parity e --stopbits 1 \
  --flow n "$CONSOLE"
