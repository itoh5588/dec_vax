#!/bin/sh
# 第2章「SIMH を入れる」
# 実行場所: Ubuntu の端末。$HOME/open-simh に取得してビルドする。
git clone https://github.com/open-simh/simh.git ~/open-simh || exit 1
cd ~/open-simh || exit 1
make vax8600 || exit 1
ls -l BIN/vax8600
