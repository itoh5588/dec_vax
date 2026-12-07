# WZ: the W5500 as itself, with a 4.3BSD driver

Status, 2026-12-07: `rtl/arty_wz.v` and its unit bench (`make wztb`) pass;
187 LUTs out of context. The driver is next.

The DEUNA (`NIC.md`) hides the W5500 behind a DEC device, so the systems'
own drivers work. WZ is the other way round: the FPGA only carries SPI
between the Unibus and the W5500, and a new 4.3BSD driver, `if_wz.c`,
runs the W5500 itself. Why:

- The VAX can see the W5500: link, speed and duplex (PHYCFGR), the
  socket's state. A DEUNA has no such registers.
- Room in the FPGA: the DEUNA takes 1,574 LUTs and slices are at 100%;
  an SPI bridge should take a few hundred.
- A driver written for 4.3BSD, as one was written in 1986.

WZ is a second bitstream (`ARTY_WZ` in place of `ARTY_DEUNA`), for
4.3BSD. The DEUNA bitstream stays for VMS. Whether VMS V4.6 can use the
network at all is open (DECnet-VAX V4 needs its key kit; no TCP/IP).

## Hardware

The shield as for the DEUNA (`NIC.md`: tape on J8 RST, jumper from the
shield's power-header hole 3 to hole 4), and one more pin:

| Signal | Shield | Arty S7 |
|---|---|---|
| SCSn, SCLK, MOSI, MISO | D10, ICSP | IO10 H16, IO13 G16, IO11 H17, IO12 K14 (as now) |
| SD card CS | D4 | IO4 T14, held high (as now) |
| **INTn** | **D2** (R25, pads 2-3, fitted) | **IO2 L16**, input, pull-up |

INTn is the W5500's interrupt, low while an unmasked interrupt is pending
(WIZnet's Rev 1.1 schematic; on Rev 1.1 R25 links D2 to INTn, and the
part list says the same).

## The device: `arty_wz.v`

Unibus slave at **764100** (8 words), interrupt on **BR5**, vector
**0340**. These are free in the ARTY kernel (DZ11 760100, DEUNA 774510),
so one kernel can have both `de0` and `wz0` and finds whichever the
bitstream has.

| Address | Register | Bits |
|---|---|---|
| 764100 | WZCSR | <7> RDY (read only): no SPI transfer under way. <6> IE: interrupt enable. <5> INT (read only): INTn is low. <4> FRC (write 1): one interrupt now, if IE (for the probe). <2> ARM: the interrupt is armed; write 1 to arm it. <0> OPEN: a frame is open (SCSn low); write 0 to close it. |
| 764102 | WZADR | the W5500 offset address (16 bits) for the next frame |
| 764104 | WZCTL | written: opens a frame: SCSn low, sends WZADR and this byte (<7:3> BSB, <2> RWB; OM = 00, variable length), sets OPEN |
| 764106 | WZDAT | in an open frame: a word read takes the next two bytes (the first in <7:0>), a word written sends two (<7:0> first), a byte write (DATOB) sends one |
| 764110 | WZDATB | a read takes the next one byte, in <7:0> |
| 764112-764116 | | read 0 |

A data access holds slave sync until its bytes have gone over SPI (two
bytes at 10 MHz: about 2 us; the adapter waits 12.8 us for it), so the
driver needs no polling of RDY. Byte order: a frame is copied with word
accesses to and from memory in its own order (the VAX is little-endian:
the first byte is the low byte).

Interrupt: BR5 while IE and FRC, or IE and INT and ARM. INTn is a level
that stays low until the driver has cleared the W5500's interrupt
(Sn_IR), and the driver closes frames by writing WZCSR (IE stays on), so
neither the level nor IE writes may ask again: the grant clears FRC and
ARM, and only ARM written 1, IE going from 0 to 1, or INTn going high arm
it again. The driver ends its interrupt routine with IE and ARM (0104):
if INTn is still low (a frame came meanwhile) that is a new interrupt at
once, so none is lost, and none comes while the routine runs. INIT clears
IE, FRC, ARM and OPEN (SCSn high).

SPI: mode 0, 10 MHz to start (as the DEUNA), 20 MHz later if the
wiring takes it (the W5500 is good to 33.3 MHz; the Arty has 200 ohm
series resistors on these pins).

## The driver: `if_wz.c`

Modelled on 4.3BSD's `if_de.c` and `if_ec.c` (the 3Com board, which also
copies frames by programmed I/O).

- **wzprobe**: FRC with IE, so autoconf finds the vector; then reads
  VERSIONR (04).
- **wzattach**: the interface, `wz0`, with the station address (the same
  08-00-2b-00-4e-01 as the DEUNA, or from the config `flags`).
- **wzinit**: MR.RST, wait for MR.RST to clear and 1 ms more (as found on
  the board, `NIC.md`); SHAR; the PHY mode from `flags` (auto-negotiation,
  100 or 10, half or full; set by PHYCFGR with a PHY reset, which is what
  made auto-negotiation work, 2026-12-07); socket 0 MACRAW, 16 KB each way,
  MFEN off; SIMR = socket 0, S0_IMR = RECV and SEND_OK; IE.
- **wzoutput / wzstart**: the Ethernet header as `if_de.c` builds it (no
  trailers), then the mbuf chain to the TX buffer at S0_TX_WR (wrapping
  at 16 KB), S0_TX_WR forward, SEND. One frame at a time: the next starts
  on SEND_OK.
- **wzintr**: S0_IR. SEND_OK: the next frame. RECV: while S0_RX_RSR is not
  0: the two-byte length, the frame into mbufs, S0_RX_RD forward, RECV
  command, the frame to the protocol. Clear S0_IR.
- **wzwatch** (once a second): PHYCFGR; when the link changes the console
  says so: `wz0: link up, 100 Mbps, full duplex` / `wz0: link down`.
- **wzioctl**: addresses and flags, as `if_de.c`; and one more: the
  PHYCFGR and the counters for a small program, `wzstat`.

The frame copy is the cost: about 750 word accesses for 1,500 bytes, each
a Unibus reference plus 1.6 us of SPI: some 2-3 ms a full frame.

## Steps

1. This design.
2. Done: `arty_wz.v` and a bench (`sim/wz_tb.cpp`, `make wztb`) with the
   W5500 model, which now has interrupts (SIR, SIMR, Sn_IR, Sn_IMR,
   INTn). The test drives the registers as the driver will: the probe,
   VERSIONR, MR.RST and its wait, SHAR, socket 0 open, a 61-byte frame
   out, two frames in on one interrupt, the arming (it fails with IE
   writes arming), INIT; slave sync waits 119 clocks at most (3 us).
   Out of context (`make wzooc`): 187 LUTs, 141 registers, no block
   RAM, +20.5 ns at 40 MHz (the DEUNA: 1,574 LUTs, 1,033, 1).
3. `if_wz.c` in the ARTY kernel (`conf/files.vax`, `wz0 at uba? csr
   0164100 vector wzintr`), built on 4.3BSD in SIMH.
4. Done: `make simb NIC=wz` (and `make bit NIC=wz`, the INTn pin in
   `xdc/arty_wz.xdc`). The ARTY kernel finds `wz0 at uba0 csr 164100 vec
   340`, comes up multi-user (`/fastboot` on the bench's copy of the
   disk: the bench stops at the HALT of `reboot`, which the root's
   salvage asks for), `wzstat` shows the link, and `ping 10.0.2.2` gets
   3 of 3 back in 5-7 ms (the DEUNA: 5-8); `netstat -i` no errors.
   Keys typed with `KEYGAP=200000` (without it `login` loses letters).
   The bitstream: 29,394 LUTs (90.2%, the DEUNA's 94%), 98.5% slices
   (100%), WNS +1.344 ns.
5. On the board: ping, telnet, the speed message; then the speed of a
   bulk copy against the DEUNA's 15 KB/s.
