# Ethernet for the Arty S7 port: a DEUNA on a W5500

Status, 2026-12-01: `rtl/arty_deuna.v` is in the system (`ARTY_DEUNA`);
4.3BSD pings through it in the full-system simulation; no shield yet. The board has no Ethernet;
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
- The W5500 is then reset with the board's RESET button, and the NIC
  resets it in software (`MR.RST`).

Pmod JA and JB stay free. The inner shield rows (IO26-IO41) share pins
with Pmod JC and JD and are not used.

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
5. On the board, when the shield is here: W5500 register reads first,
   then 4.3BSD `ping` and `telnet` on the LAN.
6. VMS: XEA0 up; DECnet if a license key can be had.

## Risks

- LUTs: 89% now; if the NIC does not fit, parts the systems do not use
  would have to make room.
- The W5500's MACRAW framing (2-byte length header, CRC stripped) is from
  WIZnet's library, not the datasheet; to be checked on the board.
- Timing at higher utilization (WNS +1.344 ns with the NIC).
