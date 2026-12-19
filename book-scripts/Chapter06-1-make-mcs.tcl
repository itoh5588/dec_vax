# 第6章「MCS ファイルを作る」
# 実行場所: Vivado（Lab Edition でもよい）の Tcl Console。
#   source <このファイルのパス>
# で読み込む。vax-bitstream（Windows は C:\Users\自分の名前、Ubuntu は $HOME の下）の
# .bit から同じ場所に .mcs を作る。
if {$tcl_platform(platform) eq "windows"} {
  set book_home $env(USERPROFILE)
} else {
  set book_home $env(HOME)
}
set book_build [file normalize [file join $book_home vax-bitstream]]
set book_bit [file join $book_build arty_top_b.bit]
set book_mcs [file join $book_build arty_top_b.mcs]
write_cfgmem -format mcs -size 16 -interface SPIx4 \
  -loadbit "up 0x0 $book_bit" -file $book_mcs
