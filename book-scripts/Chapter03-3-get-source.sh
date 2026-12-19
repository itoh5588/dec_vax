#!/bin/sh
# 第3章「ソースを固定した版で入手する」
# 実行場所: Ubuntu の端末。$HOME/dec_vax に取得する（すでにあれば失敗する）。
# 最後に表示されたコミットを本文の値と比べる。
cd ~ || exit 1
git clone --branch book-v1 https://github.com/itoh5588/dec_vax.git || exit 1
cd dec_vax || exit 1
git rev-parse HEAD
