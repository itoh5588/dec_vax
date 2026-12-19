#!/bin/bash
# 第9章「`make vms46` でディスクを作る」
# 実行場所: Ubuntu の端末。使い方: ./Chapter09-2-make-vms46.sh 自分の配布テープのイメージ
# VMS の配布テープは本書にもこのリポジトリにも含まれない。使う権利のあるものを用意する。
# SYSTEM の新しいパスワードを聞く（画面には出ない）。vms46-rp07.dsk が
# 516,096,000 バイトならできている。カードには Chapter04-4-write-card.sh で書く。
if [ $# -ne 1 ] || [ ! -f "$1" ]; then
  echo "使い方: $0 配布テープのイメージ（.tap または .tap.gz）" >&2
  exit 1
fi
TAPE=$(realpath "$1")
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
export ODS2=${ODS2:-$HOME/simtools/extracters/ods2/ods2}
cd "$DEC_VAX/arty" || exit 1
read -r -s -p "VMS password: " VMS_PASSWORD; echo
export VMS_PASSWORD
make vms46 TAPE="$TAPE" || exit 1
ls -l vms/work/vms46-rp07.dsk
