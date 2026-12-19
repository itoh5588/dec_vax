# 第3章「配布 `.bit` を入手する」
# 実行場所: PowerShell。最後に True と表示されればハッシュが一致している。
mkdir "$HOME\vax-bitstream"
cd "$HOME\vax-bitstream"
$BASE = "https://github.com/itoh5588/dec_vax/releases/download/book-v1"
curl.exe -fLO "$BASE/arty_top_b.bit"
curl.exe -fLO "$BASE/arty_top_b.bit.sha256"
$want = (Get-Content arty_top_b.bit.sha256).Split(" ")[0]
(Get-FileHash arty_top_b.bit).Hash -eq $want
