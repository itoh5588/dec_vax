# 本書のコマンド集

日本語 | [English](README.en.md)

『れがしーなOS達: FPGAで動かす VAX 8600 と 4.3BSD・VMS』の本文のコマンドを、節ごとに一つのファイルへ切り出したものである。ファイル名は `章-節の順番-内容` で、本文の章と節に対応する。コマンドは本文と同じで、次の点だけを加えている。

- 装置名（`CARD`、`CONSOLE`）、USB の `BUSID`、VMS の配布テープの場所は、書き換えずに引数で渡す。例の名前 `/dev/sdX` のままでは動かない。
- カードへ書く `Chapter04-4-write-card.sh` は、マウント中の区画、既存のバックアップ、容量不足のときに止まり、`yes` と入力するまで書き込まない。書く前に、カード全体を `card-before.img` に保存する。
- `Chapter08-2-src-disk.sh` は、`src-rp07.dsk` が既にあると、作業中のディスクを上書きしないよう止まる。
- 途中のコマンドが失敗したら、そこで止まる。
- `DEC_VAX`（ソース）、`SIMH`（Open SIMH）、`VIVADO_SETTINGS`、`ODS2` は、設定済みならその値を使う。省略すると本文と同じ場所（`~/dec_vax`、`~/open-simh` など）になる。

## 使う場所

| 末尾 | 使う場所 |
| --- | --- |
| `.ps1` | Windows の PowerShell で実行する |
| `.sh` | Ubuntu の端末で実行する |
| `.tcl` | Vivado の Tcl Console で `source` する |
| `-43bsd.txt` | 4.3BSD に手で打つ行。実行するファイルではない |
| `-vms.txt` | VMS に手で打つ行。実行するファイルではない |

`.txt` には、プロンプトと画面の出力を除いて、打つ行だけを載せた。基板のコンソールは一度に 1 文字しか受け取れないので、貼り付けると文字が落ちることがある。一行ずつ打ち、次のプロンプトを待つ。画面の出力は本文にある。

PowerShell でスクリプトの実行が止められている場合は、次のように実行する。

```powershell
powershell -ExecutionPolicy Bypass -File .\Chapter03-1-download-bit.ps1
```

## 一覧

| ファイル | 章・節 |
| --- | --- |
| `Chapter01-1-cpu-43bsd.txt` | 第1章 カーネルから見た VAX 8600 |
| `Chapter02-1-install-wsl.ps1` | 第2章 WSL2 と Ubuntu を入れる |
| `Chapter02-2-ubuntu-tools.sh` | 第2章 Ubuntu の道具を入れる |
| `Chapter02-3-simh.sh` | 第2章 SIMH を入れる |
| `Chapter02-4-vivado-check.sh` | 第2章 Vivado 2025.2 を入れる（回路を自分でビルドする場合） |
| `Chapter02-5-usb-wsl.ps1` | 第2章 USB を WSL2 に渡す |
| `Chapter03-1-download-bit.ps1` | 第3章 配布 `.bit` を入手する |
| `Chapter03-1-download-bit.sh` | 第3章 配布 `.bit` を入手する |
| `Chapter03-2-build-tools.sh` | 第3章 ビルドに使う道具を追加する |
| `Chapter03-3-get-source.sh` | 第3章 ソースを固定した版で入手する |
| `Chapter03-4-build-bit.sh` | 第3章 回路データを作る |
| `Chapter03-5-install-bit.sh` | 第3章 タイミング結果を確かめて置き場所へ写す |
| `Chapter04-1-download-image.ps1` | 第4章 配布イメージを入手する |
| `Chapter04-2-install-etcher.ps1` | 第4章 balenaEtcher でカードに書く |
| `Chapter04-3-make-disk.sh` | 第4章 `make disk` で作る |
| `Chapter04-4-write-card.sh` | 第4章 書込み先のカードを特定する／保存、書込み、読戻し |
| `Chapter05-1-serial-check.sh` | 第5章 Ubuntu で端末を開く場合 |
| `Chapter05-2-picocom.sh` | 第5章 Ubuntu で端末を開く場合 |
| `Chapter05-3-program.sh` | 第5章 JTAG で構成する |
| `Chapter05-4-halt-43bsd.txt` | 第5章 起動して `login:` まで進む |
| `Chapter06-1-make-mcs.tcl` | 第6章 MCS ファイルを作る |
| `Chapter06-2-flash.sh` | 第6章 フラッシュへ書き込む |
| `Chapter06-3-reboot-43bsd.txt` | 第6章 `reboot` と電源投入を確かめる |
| `Chapter07-1-date-43bsd.txt` | 第7章 時計を合わせる |
| `Chapter07-2-add-user-43bsd.txt` | 第7章 自分の利用者を作る |
| `Chapter07-3-hello-43bsd.txt` | 第7章 `ed` で書き、`cc` でコンパイルする |
| `Chapter07-4-fp-43bsd.txt` | 第7章 浮動小数点 |
| `Chapter07-5-explore-43bsd.txt` | 第7章 `vi` を使う／マニュアルを読む／ゲームで遊ぶ／カーネルのソースを眺める |
| `Chapter07-6-halt-43bsd.txt` | 第7章 使い終わったら |
| `Chapter08-1-download-src-image.ps1` | 第8章 配布イメージの読者：ソース入りのイメージを書く |
| `Chapter08-2-src-disk.sh` | 第8章 ソースをディスクに入れる |
| `Chapter08-3-extract-src-43bsd.txt` | 第8章 ソースをディスクに入れる |
| `Chapter08-4-makefile-43bsd.txt` | 第8章 Makefile に一行を足す |
| `Chapter08-5-kernel-config-43bsd.txt` | 第8章 設定ファイルを作る |
| `Chapter08-6-build-kernel-43bsd.txt` | 第8章 `config` と `make` |
| `Chapter08-7-install-kernel-43bsd.txt` | 第8章 新しいカーネルで起動する |
| `Chapter08-8-make-build-43bsd.txt` | 第8章 全体をビルドする |
| `Chapter08-9-check-43bsd.txt` | 第8章 結果を確かめる |
| `Chapter09-1-ods2.sh` | 第9章 `ods2` を入れる |
| `Chapter09-2-make-vms46.sh` | 第9章 `make vms46` でディスクを作る |
| `Chapter09-3-first-look-vms.txt` | 第9章 基板で起動する |
| `Chapter09-4-set-time-vms.txt` | 第9章 時計について |
| `Chapter09-5-shutdown-vms.txt` | 第9章 停止する |
| `Chapter10-1-help-vms.txt` | 第10章 困ったら HELP |
| `Chapter10-2-add-user-vms.txt` | 第10章 自分の利用者を作る |
| `Chapter10-3-files-vms.txt` | 第10章 ファイルを作る／EDT で書き換える |
| `Chapter10-4-mail-vms.txt` | 第10章 ほかの利用者とやりとりする |
| `Chapter10-5-users-vms.txt` | 第10章 2 台目の端末を使う |
| `Chapter10-6-cc-vms.txt` | 第10章 コンパイラを使う（持っている読者） |

カードへ書くイメージは、二つ目の引数で選ぶ。省略すると第4章の 4.3BSD のイメージを書く。次の `/dev/sdX` は例の名前で、そのままでは拒否される。第4章の手順で `lsblk` を使って確かめた実際の装置名（例: `/dev/sdb`）に置き換える。

```sh
./Chapter04-4-write-card.sh /dev/sdX ~/dec_vax/arty/vms/work/vms46-rp07.dsk
```

VAX/VMS のディスクイメージと配布テープは、ここには含まれない。
