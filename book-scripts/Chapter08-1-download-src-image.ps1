# 第8章「配布イメージの読者：ソース入りのイメージを書く」
# 実行場所: PowerShell。最後に True と表示されればハッシュが一致している。
# 第4章で作った $HOME\vax-media を使う。
cd "$HOME\vax-media"
$BASE = "https://github.com/itoh5588/dec_vax/releases/download/book-v1"
curl.exe -fLO "$BASE/43bsd-rp07-src.dsk.xz"
curl.exe -fLO "$BASE/43bsd-rp07-src.dsk.xz.sha256"
$want = (Get-Content 43bsd-rp07-src.dsk.xz.sha256).Split(" ")[0]
(Get-FileHash 43bsd-rp07-src.dsk.xz).Hash -eq $want
