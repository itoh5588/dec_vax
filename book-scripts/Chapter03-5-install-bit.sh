#!/bin/sh
# 第3章「タイミング結果を確かめて置き場所へ写す」
# 実行場所: Ubuntu の端末。Chapter03-4-build-bit.sh の TIMING を確かめてから実行する。
DEC_VAX=${DEC_VAX:-$HOME/dec_vax}

cd "$DEC_VAX/arty" || exit 1
grep "^TIMING" build/vivadonone/vivado.log
git rev-parse HEAD
sha256sum build/vivadonone/arty_top_b.bit
mkdir -p "$HOME/vax-bitstream"
cp build/vivadonone/arty_top_b.bit "$HOME/vax-bitstream/"
