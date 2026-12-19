#!/bin/sh
# 第3章「配布 `.bit` を入手する」
# 実行場所: Ubuntu の端末。最後に OK と表示されればハッシュが一致している。
mkdir -p "$HOME/vax-bitstream"
cd "$HOME/vax-bitstream" || exit 1
BASE=https://github.com/itoh5588/dec_vax/releases/download/book-v1
curl -fLO "$BASE/arty_top_b.bit" || exit 1
curl -fLO "$BASE/arty_top_b.bit.sha256" || exit 1
sha256sum -c arty_top_b.bit.sha256
