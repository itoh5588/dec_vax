# Ethernet for the Arty S7 port: a DEUNA on a W5500

Status, 2026-12-06: works on the board. From a PC on the LAN, `telnet`
to 4.3BSD on the Arty logs in, and bulk output (`man ls`, `/etc/termcap`
five times, 718 KB) comes through at about 15 KB/s. The link runs at
10BASE-T half duplex (see "On the board" below). VMS not tried yet.

The board has no Ethernet;
this plan adds one through a WIZnet W5500 on an Arduino shield, and shows
it to the VAX as a Unibus **DEUNA** (DEC's Unibus Ethernet adapter), so
the systems' own drivers work unchanged:

- 4.3BSD: the `de` driver (in GENERIC at csr 0174510, vector 0120), TCP/IP.
- VAX/VMS V4.6: XEDRIVER (`XEA0:`, line `UNA-0`), DECnet.

## Hardware

**WIZnet W5500 Ethernet Shield** (Arduino Uno form). The W5500 has the MAC,
the PHY and 32 KB of packet buffers, and talks SPI. Its MACRAW mode
(socket 0 only) sends and receives raw frames; with `S0_MR.MFEN` = 0 it
receives every frame on the wire, and on transmit the host writes the
whole frame, source address included.

Checked against the shield's schematics (Rev 1.0 and 1.01) and the Arty S7
reference manual (Rev E):

| | Shield | Arty S7 |
|---|---|---|
| Power | 5V pin → AME8815 → 3.3 V | shield 5V0 = board 5 V (1.0 A in all on USB power, 5 A on J13) |
| SPI | ICSP header (MISO, SCK, MOSI) | the 2x3 SPI header = IO11-IO13 (H17 MOSI, K14 MISO, G16 SCK), 200 Ω series |
| W5500 SCSn | D10 (R33) | IO10 (H16) |
| SD card CS | D4, 10 k pull-up | IO4: leave it an input, the SD card stays off |
| W5500 INTn | not connected (R25-R30 pads) | not needed: the NIC polls |
| Levels | W5500 3.3 V; Rev 1.0's MISO buffer runs on IOREF | IOREF = 3.3 V; shield pins take at most 3.4 V |

**One conflict.** The Arty's SPI header is `SS SCLK MISO / GND MOSI N/C`.
An Arduino ICSP plug is `MISO 5V / SCK MOSI / RST GND`, so the shield's
ICSP 5V lands on N/C (fine), but its **RST lands on SS, which is IO10**,
the W5500's chip select. The shield also ties RST to the header's RESET,
which on the Arty is CK_RST and the RESET button. So:

- Insulate the ICSP RST pin (tape over the Arty SPI header's SS pin), or
  move the shield's chip select to D9 (R33 off, R32 0 Ω).
- The NIC resets the W5500 in software (`MR.RST`).

The board showed a second conflict, on the power header; see "On the
board".

Pmod JA and JB stay free. The inner shield rows (IO26-IO41) share pins
with Pmod JC and JD and are not used.

## On the board

The shield in hand is marked "W5500 ETHERNET SHIELD V1.1". Its level
buffers (U3-U8) are not fitted and are bypassed by 0 Ω resistors, so the
W5500 drives the 3.3 V pins directly.

**RESET on the power header.** The shield's RST net (the W5500's RSTn)
goes to the power header's RESET pin, which on the Arty is CK_RST, a
3.3 V FPGA input. Measured: about 5 V between the shield's RST and GND.
What was done:

1. Kapton tape over the RST hole of the Arty's power header (J8, front
   row, 3rd hole from the left, silkscreen RST), and over the ICSP RST
   pin as above. With power off, check that the shield's RST does not
   connect to any leg of the Arty's RESET button.
2. The shield's RST net then floats (about 2.4 V measured), and the
   W5500 stays half in reset: VERSIONR reads 04, but register writes are
   lost (S0_SR stays 00). **Tie the shield's power-header hole 3 (RESET)
   to hole 4 (3.3V) with a jumper wire.** Do not press the shield's own
   RESET button (S1) after that: it would short 3.3 V to ground.
3. Even taped, CK_RST picked up short glitches each time the W5500 was
   set up, and the system reset again and again (the console showed
   `>00000000` endlessly). `arty_top_b.v` now takes CK_RST as a reset
   only when it stays low for 1 ms; the RESET button still works.

Later, the shield's RST could be driven from a free FPGA pin instead of
the jumper, which would give a hardware reset of the W5500.

**Link.** At power-on defaults (auto-negotiation, all modes) the PHY never
links: PHYCFGR reads BAh (LNK 0) every time, and the switch port stays
dark; a Raspberry Pi on the same cable and port links. Forced to
10BASE-T half duplex (PHYCFGR 40h, 1 ms, then C0h) it links at once
(PHYCFGR C1h). The NIC now does this after `MR.RST`. A DEUNA is a
10 Mbit/s device, so nothing is lost, but why 100 Mbit/s does not link
is still open. The shield's RJ45 LEDs also behave oddly at 10 Mbit/s
(green on steady, orange blinking with traffic); the next step is to
compare the shield with WIZnet's Rev 1.1 schematic (RJ45 part, LED
wiring, magnetics).

**W5500 reset time.** After `MR.RST` the W5500 ignores writes for a while.
The NIC reads MR until the RST bit clears (up to about 0.5 s), waits
1 ms more, then writes the setup. If the setup fails it tries again
after about 1 s (it was every 1.6 ms, which made 4.3BSD's `/etc/rc` very
slow when no shield was fitted). The W5500 model in `sim/w5500_model.h`
now models the reset time; the old sequence fails against it.

**Using it with 4.3BSD.** The ARTY kernel has `de0`. The network image
sets, in `/etc/rc.local`:

    ifconfig de0 inet arty netmask 255.255.255.0 up

with `arty` in `/etc/hosts` (an address on the local LAN; no default
route, so LAN only), `/dev/ptyp*` and `/dev/ttyp*` made with
`MAKEDEV pty0`, and a user `guest`. Then, from the PC:

    telnet <address>

root cannot log in over telnet (ttyp is not secure): log in as a user
and `su`. LD0 lights when the W5500 is set up and blinks with traffic.

**Reading the DEUNA from 4.3BSD.** `/dev/kmem` cannot read the Unibus I/O
page; `/dev/kUmem` can (16-bit reads and writes, root only). The CSR
address is `deinfo[0]->ui_addr`, at offset 16 in `struct uba_device`.
Find `_deinfo` with `nm /vmunix | grep deinfo`, then, for example:

    long rl(f,a)long a;{long v=0;lseek(f,a,0);read(f,&v,4);return v;}
    main(){int f=open("/dev/kmem",0),g=open("/dev/kUmem",0),k;
      unsigned short w;long ui=rl(f,DEINFO),ad=rl(f,ui+16);
      for(k=0;k<8;k+=2){lseek(g,ad+k,0);w=0;read(g,&w,2);
        printf("PCSR%d %06o\n",k/2,w);}}

(`DEINFO` is the address `nm` gives.) On the board this read PCSR0 =
000110 (INTE, last command PDMD) and PCSR1 = 3 (RUN) while sending. The
console monitor's `P` command is not reliable for this: reads of Unibus
registers there return stale values (an open core issue).

## What the drivers use

Logged with open-simh's `vax8600` and its DEUNA (`set xu type=deuna`,
`attach xu nat:`, `set xu debug=TRACE;REG;PACKET`):

| | 4.3BSD GENERIC | VMS V4.6 XEDRIVER |
|---|---|---|
| Port commands | GETPCBB, GETCMD, START, PDMD | the same, and SELFTEST |
| PCB functions | write ring format, read physical address, write mode | write ring format, read default physical address, write physical address, write multicast list (1 entry), write mode (0x3801) |
| Rings | one buffer per frame (STP and ENP in one entry); 3 transmit, 7 receive | one buffer per frame |
| Not used | counters, status, system ID, load server, chaining | the same |

In SIMH, 4.3BSD pings the NAT gateway and accepts a TCP connection from
the host through `de0`. VMS sets up the line, but DECnet's circuit does
not start: `%SYSTEM-F-NOLICENSE` (DECnet-VAX V4 needs its key kit). That is
a VMS matter, not the hardware's.

Details the NIC must get right:

- Receive: the message length counts 4 CRC bytes (BSD subtracts 4; VMS
  expects them), and the W5500 strips the CRC, so the NIC appends it.
- Receive: frames shorter than 60 bytes are padded to 60 (BSD drops them
  as too short).
- Transmit with `MOD_TPAD`: pad to 60 bytes.
- SELFTEST must end in the READY state (SIMH's notes: VMS 3.7 fails
  otherwise).

## Design

One Verilog module, `rtl/arty_deuna.v`, plain state machines, no
processor (the drivers use few functions, so a CPU and its firmware would
cost more than they save).

- **Unibus slave**: PCSR0-PCSR3 at 774510, interrupt on BR5, vector 0120.
- **Port command engine**: GETPCBB, GETCMD, SELFTEST, START, STOP, PDMD,
  NOOP; the sanity timer commands are accepted and do nothing.
- **PCB functions**: read/write physical address, read default address,
  read/write multicast list (up to 10), read/write ring format, read/write
  mode; read counters and read status return zeros; the rest answer
  "function not implemented" (PCEI).
- **Rings**: descriptors and buffers in VAX memory through Unibus DMA (the
  UBA's `dv_*` port: NPR, then word cycles through the map). Chaining is
  supported on transmit (STP/ENP across entries) because data streams;
  receive uses one buffer per frame.
- **Receive filter**: our address, broadcast, the multicast list, or all
  with `MOD_PROM` / all multicast with `MOD_ENAL`.
- **CRC**: CRC-32 computed as receive data streams, appended after the
  frame.
- **W5500**: SPI mode 0 at 10 MHz (40 MHz / 4) to start, 20 MHz later.
  Init: soft reset, socket 0 MACRAW with 16 KB TX and 16 KB RX, MFEN off.
  Transmit: write the frame at `S0_TX_WR`, advance it, `SEND`, wait.
  Receive: poll `S0_RX_RSR`, read the 2-byte length, stream the frame,
  advance `S0_RX_RD`, `RECV`.

Core change: `vax_core` brings the UBA's `dv_*` DMA port out under
`VAX_UNIBUS`, as it already does for `ub_*`.

Budget: the design uses 89% of the LUTs today (about 3,500 free). Target
for the NIC: under 1,500 LUTs and 1-2 block RAMs. Checked with an
out-of-context synthesis of the module before it goes into the system.

Speed: SPI at 10 MHz is about 1.2 MB/s, Unibus DMA about 2 MB/s; the
VAX's TCP/IP stack will be the limit (a real DEUNA rarely passed
1.5 Mbit/s).

## Steps

1. Done: `vax_core` brings `dv_*` out under `VAX_UNIBUS`.
2. Done: `arty_deuna.v` and `sim/deuna_tb.cpp` (`make deunatb`): C++
   models of Unibus memory and of the W5500 (registers, socket 0 MACRAW,
   SEND, RECV); the test drives the registers as `if_de.c` does. It
   checks transmit (padding, our source address, MTCH, a frame in three
   buffers) and receive (for us, broadcast, not for us, multicast, the
   CRC, padding, a frame chained over three buffers).
3. Done: out-of-context synthesis (`make deunaooc`): 1,574 LUTs, 1,033
   registers, 1 block RAM; +16.9 ns of slack at 40 MHz.
4. Done: in the system (`arty_sys.v`, `ARTY_DEUNA`; the shield's pins in
   `arty_top_b.v` and the XDC; LD0 shows the W5500 found, blinking with
   traffic). The full-system bench (`simb`) has the W5500 model and a host
   at 10.0.2.2 that answers ARP and ICMP echo. 4.3BSD GENERIC finds
   `de0`, reads its address, and `ping 10.0.2.2` gets 3 of 3 replies.
   Bitstream (before the UBA fix below): 30,611 LUTs (93.9%), 51 block
   RAMs, WNS +1.344 ns.

   This found a deadlock in the UBA (`rtl/mister/vax_uba.v`): reading a
   BRRVR waited for the Unibus to be free, but the microsequencer served a
   device's DMA cycles only when idle, so a vector read during a DMA burst
   hung until the SBI timed out (machine check, mbox error). Now a DMA
   cycle that comes while the vector read waits is served first, and the
   read starts again. The DZ11 does no DMA, so this did not show before.
5. Done, 2026-12-06: on the board, 4.3BSD `ping` and `telnet` on the LAN
   (see "On the board"). Bulk output then found a second UBA problem:
   4.3BSD panicked with a machine check (mbox error, MEAR 20006034 =
   BRRVR5, the DEUNA's vector read; SBI timeout). The DEUNA sends a frame
   as about 760 DMA cycles in back-to-back bursts of 16, and the fix above
   let every new burst go before the waiting vector read, past the SBI's
   102.4 us timeout. Now, once a vector read has given way to a DMA cycle
   (`brv_wait`), no new NPR grant is given until the read is done.
   tests/mmu 75/75 and `make deunatb` pass; on the board, 718 KB over
   telnet with no machine check. Bitstream: LUT 94.3%, Slice 100%,
   WNS +1.202 ns; it is in the flash.
6. VMS: XEA0 up; DECnet if a license key can be had.

## Risks

- Space: with the NIC, LUTs are at 94.3% and slices at 100%; there was no
  room even for debug logic. Anything new needs room made first.
- The W5500's MACRAW framing (2-byte length header, CRC stripped) is from
  WIZnet's library, not the datasheet; it works on the board.
- Timing: WNS +1.202 ns at 40 MHz.
- 100BASE-TX does not link with this shield (open, see above).
