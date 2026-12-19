# 第4章「配布イメージを入手する」
# 実行場所: PowerShell。最後に True と表示されればハッシュが一致している。
mkdir "$HOME\vax-media"
cd "$HOME\vax-media"
$BASE = "https://github.com/itoh5588/dec_vax/releases/download/book-v1"
curl.exe -fLO "$BASE/43bsd-rp07.img.xz"
curl.exe -fLO "$BASE/43bsd-rp07.img.xz.sha256"
$want = (Get-Content 43bsd-rp07.img.xz.sha256).Split(" ")[0]
(Get-FileHash 43bsd-rp07.img.xz).Hash -eq $want
