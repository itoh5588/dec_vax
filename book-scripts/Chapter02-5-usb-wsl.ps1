# 第2章「USB を WSL2 に渡す」
# 実行場所: PowerShell。管理者として開く。
# 使い方: .\Chapter02-5-usb-wsl.ps1            … 道具を入れて、装置の一覧を表示するだけ
#         .\Chapter02-5-usb-wsl.ps1 <BUSID>    … その装置を WSL2 に渡す
# 入れた直後に usbipd が見つからないときは、PowerShell を開き直してやり直す。
param([string]$BUSID)
if (-not $BUSID) {
  if (-not (Get-Command usbipd -ErrorAction SilentlyContinue)) { winget install usbipd }
  usbipd list
  exit
}
usbipd bind --busid $BUSID
usbipd attach --wsl --busid $BUSID
