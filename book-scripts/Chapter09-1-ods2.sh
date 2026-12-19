#!/bin/sh
# 第9章「`ods2` を入れる」
# 実行場所: Ubuntu の端末。$HOME/simtools に取得してビルドする。
cd ~ || exit 1
git clone https://github.com/open-simh/simtools.git || exit 1
cd simtools/extracters/ods2 || exit 1
make -f makefile.unix DEFS=-D_FILE_OFFSET_BITS=64 LDLIBS= VHDOPTS=/dev/null || exit 1
ls -l ods2
