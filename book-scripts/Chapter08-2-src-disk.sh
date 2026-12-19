#!/bin/sh
# 第8章「ソースをディスクに入れる」
# 実行場所: Ubuntu の端末。場所が違う場合は DEC_VAX、SIMH を設定してから実行する。
# SIMH が起動したら、: に hp(0,0)vmunix、root device? に hp0 と答え、
# Chapter08-3、Chapter08-4 の行を打つ。終わったら sim> で quit。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}
SIMH=${SIMH:-$HOME/open-simh}

cd "$DEC_VAX/arty/43bsd/work" || exit 1
if [ -e src-rp07.dsk ]; then
  echo "src-rp07.dsk が既にある。作り直すなら、別の名前に変えてからやり直す。" >&2
  exit 1
fi
cp 43bsd-rp07.dsk src-rp07.dsk || exit 1
cat > src.ini <<'EOF'
set cpu 32m
set rp0 noautosize
set rp0 rp07
att rp0 src-rp07.dsk
att tu0 -r 43.tap
set tto 7b
set rl dis
set tq dis
set rq dis
set hk dis
set ry dis
set lpt dis
set ts dis
load -o stand/boot 0
dep r10 0
dep r11 0
go 2
EOF
"$SIMH/BIN/vax8600" src.ini
