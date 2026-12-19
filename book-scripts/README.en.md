# Command files for the book

[日本語](README.md) | English

These files hold the commands from the book (written in Japanese) about running 4.3BSD and VAX/VMS on this VAX 8600, one file per section. A file name has the form `chapter-section number-content`. The commands are the same as in the book, with these additions:

- Device names (`CARD`, `CONSOLE`), the USB `BUSID` and the path of your VMS tape are passed as arguments. The example name `/dev/sdX` is refused.
- `Chapter04-4-write-card.sh`, which writes the card, stops if a partition is mounted, a backup file already exists or the card is too small, and writes nothing until you type `yes`. It saves the whole card to `card-before.img` first.
- `Chapter08-2-src-disk.sh` stops if `src-rp07.dsk` already exists.
- A script stops when one of its commands fails.
- `DEC_VAX`, `SIMH`, `VIVADO_SETTINGS` and `ODS2` keep their values if they are already set.

The comments in the files are in Japanese.

## Where to use them

| Suffix | Where |
| --- | --- |
| `.ps1` | run in Windows PowerShell |
| `.sh` | run in an Ubuntu terminal |
| `.tcl` | `source` it in the Vivado Tcl Console |
| `-43bsd.txt` | lines to type into 4.3BSD; not a script |
| `-vms.txt` | lines to type into VMS; not a script |

Type the lines of a `.txt` file one at a time and wait for the prompt. The console takes one character at a time, so pasted text can lose characters.

If PowerShell blocks scripts, run them like this:

```powershell
powershell -ExecutionPolicy Bypass -File .\Chapter03-1-download-bit.ps1
```

## List

| File | Chapter and section |
| --- | --- |
| `Chapter01-1-cpu-43bsd.txt` | Ch. 1, the VAX 8600 as the kernel sees it |
| `Chapter02-1-install-wsl.ps1` | Ch. 2, install WSL2 and Ubuntu |
| `Chapter02-2-ubuntu-tools.sh` | Ch. 2, install the Ubuntu tools |
| `Chapter02-3-simh.sh` | Ch. 2, build SIMH |
| `Chapter02-4-vivado-check.sh` | Ch. 2, check Vivado 2025.2 |
| `Chapter02-5-usb-wsl.ps1` | Ch. 2, hand a USB device to WSL2 |
| `Chapter03-1-download-bit.ps1` | Ch. 3, get the released `.bit` (Windows) |
| `Chapter03-1-download-bit.sh` | Ch. 3, get the released `.bit` (Ubuntu) |
| `Chapter03-2-build-tools.sh` | Ch. 3, check the build tools |
| `Chapter03-3-get-source.sh` | Ch. 3, get the source at the tag |
| `Chapter03-4-build-bit.sh` | Ch. 3, build the bitstream and show the timing |
| `Chapter03-5-install-bit.sh` | Ch. 3, copy the bitstream into place |
| `Chapter04-1-download-image.ps1` | Ch. 4, get the released image |
| `Chapter04-2-install-etcher.ps1` | Ch. 4, write the card with balenaEtcher |
| `Chapter04-3-make-disk.sh` | Ch. 4, build the disk image |
| `Chapter04-4-write-card.sh` | Ch. 4, identify the card; back up, write and read back |
| `Chapter05-1-serial-check.sh` | Ch. 5, terminal on Ubuntu (device name and permission) |
| `Chapter05-2-picocom.sh` | Ch. 5, terminal on Ubuntu (open the console) |
| `Chapter05-3-program.sh` | Ch. 5, configure the FPGA over JTAG |
| `Chapter05-4-halt-43bsd.txt` | Ch. 5, boot to `login:` (check and halt) |
| `Chapter06-1-make-mcs.tcl` | Ch. 6, make the MCS file |
| `Chapter06-2-flash.sh` | Ch. 6, write the configuration flash |
| `Chapter06-3-reboot-43bsd.txt` | Ch. 6, check `reboot` and power-on |
| `Chapter07-1-date-43bsd.txt` | Ch. 7, set the clock |
| `Chapter07-2-add-user-43bsd.txt` | Ch. 7, add a user |
| `Chapter07-3-hello-43bsd.txt` | Ch. 7, write with `ed`, compile with `cc` |
| `Chapter07-4-fp-43bsd.txt` | Ch. 7, floating point |
| `Chapter07-5-explore-43bsd.txt` | Ch. 7, `vi`, the manual, games and the kernel source |
| `Chapter07-6-halt-43bsd.txt` | Ch. 7, halt |
| `Chapter08-1-download-src-image.ps1` | Ch. 8, get the released image with the sources |
| `Chapter08-2-src-disk.sh` | Ch. 8, put the sources on the disk (start SIMH) |
| `Chapter08-3-extract-src-43bsd.txt` | Ch. 8, extract the sources |
| `Chapter08-4-makefile-43bsd.txt` | Ch. 8, add a line to the Makefile |
| `Chapter08-5-kernel-config-43bsd.txt` | Ch. 8, write the kernel configuration |
| `Chapter08-6-build-kernel-43bsd.txt` | Ch. 8, `config` and `make` |
| `Chapter08-7-install-kernel-43bsd.txt` | Ch. 8, boot the new kernel |
| `Chapter08-8-make-build-43bsd.txt` | Ch. 8, build everything |
| `Chapter08-9-check-43bsd.txt` | Ch. 8, check the result |
| `Chapter09-1-ods2.sh` | Ch. 9, build `ods2` |
| `Chapter09-2-make-vms46.sh` | Ch. 9, build the VMS disk from your own tape |
| `Chapter09-3-first-look-vms.txt` | Ch. 9, boot on the board (a first look) |
| `Chapter09-4-set-time-vms.txt` | Ch. 9, set the clock |
| `Chapter09-5-shutdown-vms.txt` | Ch. 9, shut down |
| `Chapter10-1-help-vms.txt` | Ch. 10, HELP |
| `Chapter10-2-add-user-vms.txt` | Ch. 10, add a user |
| `Chapter10-3-files-vms.txt` | Ch. 10, files and EDT |
| `Chapter10-4-mail-vms.txt` | Ch. 10, MAIL |
| `Chapter10-5-users-vms.txt` | Ch. 10, the second terminal |
| `Chapter10-6-cc-vms.txt` | Ch. 10, the C compiler (if you have it) |

The second argument of `Chapter04-4-write-card.sh` selects the image. Replace `/dev/sdX` with the real device name:

```sh
./Chapter04-4-write-card.sh /dev/sdX ~/dec_vax/arty/vms/work/vms46-rp07.dsk
```

No VAX/VMS disk image or tape is included here.
