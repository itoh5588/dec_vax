/*
 * if_wz.c - WZ: a WIZnet W5500 Ethernet chip on the Unibus, for 4.3BSD on
 * the Arty S7 (a VAX 8600 in an FPGA). The device (rtl/arty_wz.v, see
 * docs/WZ.md) only carries SPI frames between the Unibus and the chip;
 * this driver runs the chip: socket 0 in MACRAW mode sends and receives
 * whole Ethernet frames, copied word by word through the device's data
 * register (programmed I/O, as if_ec.c does with the 3Com board).
 *
 * Modelled on if_de.c (Lou Salkind, NYU) and if_ec.c of 4.3BSD.
 *
 * config:	device wz0 at uba? csr 0164100 flags 0 vector wzintr
 *		flags <2:0> the PHY mode: 0 auto-negotiation, 1 10 Mb/s
 *		half duplex, 2 10 full, 3 100 half, 4 100 full
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */
#include "wz.h"
#if NWZ > 0

#include "../machine/pte.h"

#include "param.h"
#include "systm.h"
#include "mbuf.h"
#include "buf.h"
#include "protosw.h"
#include "socket.h"
#include "vmmac.h"
#include "ioctl.h"
#include "errno.h"
#include "syslog.h"

#include "../net/if.h"
#include "../net/netisr.h"
#include "../net/route.h"

#ifdef INET
#include "../netinet/in.h"
#include "../netinet/in_systm.h"
#include "../netinet/in_var.h"
#include "../netinet/ip.h"
#include "../netinet/if_ether.h"
#endif

#ifdef NS
#include "../netns/ns.h"
#include "../netns/ns_if.h"
#endif

#include "../vax/cpu.h"
#include "../vax/mtpr.h"
#include "if_wzreg.h"
#include "../vaxuba/ubareg.h"
#include "../vaxuba/ubavar.h"

int	wzdebug = 0;

int	wzprobe(), wzattach(), wzintr();
struct	uba_device *wzinfo[NWZ];
u_short wzstd[] = { 0 };
struct	uba_driver wzdriver =
	{ wzprobe, 0, wzattach, 0, wzstd, "wz", wzinfo };
int	wzinit(), wzoutput(), wzioctl(), wzreset(), wzwatch();
extern	struct ifnet loif;
struct	mbuf *wzget();

/* the station address: DEC's prefix, as the DEUNA bitstream has it */
u_char	wzdefaddr[6] = { 0x08, 0x00, 0x2b, 0x00, 0x4e, 0x01 };

/* PHYCFGR for each PHY mode (flags <2:0>), the PHY reset bit off */
u_char	wzphymode[5] = { 0x78, 0x40, 0x48, 0x50, 0x58 };

struct	wz_softc {
	struct	arpcom ws_ac;		/* Ethernet common part */
#define	ws_if	ws_ac.ac_if		/* network-visible interface */
#define	ws_addr	ws_ac.ac_enaddr		/* hardware Ethernet address */
	struct	wzdevice *ws_dev;
	int	ws_flags;
#define	WSF_RUNNING	1		/* the chip is set up */
#define	WSF_TXBUSY	2		/* a frame is being sent */
	int	ws_ie;			/* WZ_IE when the interrupt is on */
	int	ws_phy;			/* PHYCFGR last seen */
	int	ws_txtime;		/* seconds the frame has been sent */
	struct	wzstat ws_stat;
	struct	wzdiag ws_diag;		/* counts and the timeout snapshot */
} wz_softc[NWZ];

/*
 * Register access through SPI frames. Callers are at splimp: the
 * interrupt routine uses the same frames.
 */
#define	WZOPEN(a, off, ctl)	{ (a)->wzadr = (off); (a)->wzctl = (ctl); }
#define	WZCLOSE(ws)		((ws)->ws_dev->wzcsr = (ws)->ws_ie)

wzr8(ws, bsb, off)
	register struct wz_softc *ws;
	int bsb, off;
{
	register struct wzdevice *a = ws->ws_dev;
	register int v;

	WZOPEN(a, off, bsb);
	v = a->wzdatb & 0xff;
	WZCLOSE(ws);
	return (v);
}

wzw8(ws, bsb, off, v)
	register struct wz_softc *ws;
	int bsb, off, v;
{
	register struct wzdevice *a = ws->ws_dev;

	WZOPEN(a, off, bsb | WZ_WR);
	a->wzdatb = v & 0xff;
	WZCLOSE(ws);
}

/* the chip's 16-bit registers are big-endian */
wzr16(ws, bsb, off)
	register struct wz_softc *ws;
	int bsb, off;
{
	register struct wzdevice *a = ws->ws_dev;
	register int v;

	WZOPEN(a, off, bsb);
	v = a->wzdat;
	WZCLOSE(ws);
	return (((v << 8) & 0xff00) | ((v >> 8) & 0xff));
}

wzw16(ws, bsb, off, v)
	register struct wz_softc *ws;
	int bsb, off, v;
{
	register struct wzdevice *a = ws->ws_dev;

	WZOPEN(a, off, bsb | WZ_WR);
	a->wzdat = ((v >> 8) & 0xff) | ((v << 8) & 0xff00);
	WZCLOSE(ws);
}

/*
 * A command to socket 0: Sn_CR is written, and reads 0 again when the
 * chip has taken the command (W5500 datasheet, Sn_CR). The next command
 * or the next read of what this one changes waits for that. A chip that
 * never clears it is counted (wd_crtmo) and left; the watch routine's
 * timeout then deals with the frame.
 */
wzcmd(ws, cmd)
	register struct wz_softc *ws;
	int cmd;
{
	register int i;

	wzw8(ws, WZB_S0, S_CR, cmd);
	for (i = 0; i < WZ_CRWAIT; i++)
		if (wzr8(ws, WZB_S0, S_CR) == 0)
			return;
	ws->ws_diag.wd_crtmo++;
	if (wzdebug)
		log(LOG_WARNING, "wz%d: Sn_CR %x not cleared\n",
		    ws->ws_if.if_unit, cmd);
}

/*
 * Probe: an interrupt by FRC, so autoconf finds the vector; then the
 * chip's version.
 */
wzprobe(reg)
	caddr_t reg;
{
	register int br, cvec;		/* r11, r10 value-result */
	register struct wzdevice *addr = (struct wzdevice *)reg;
	register int v;

#ifdef lint
	br = 0; cvec = br; br = cvec;
	wzintr(0);
#endif
	addr->wzcsr = 0;
	addr->wzcsr = WZ_IE | WZ_FRC;
	DELAY(10000);
	addr->wzcsr = 0;
	WZOPEN(addr, W_VERSIONR, WZB_COM);
	v = addr->wzdatb & 0xff;
	addr->wzcsr = 0;
	if (v != 4) {
		printf("wz: VERSIONR %x, not a W5500\n", v);
		return (0);
	}
	return (sizeof (struct wzdevice));
}

/*
 * Interface exists: make it known to the network code. The chip is set
 * up when the interface gets an address.
 */
wzattach(ui)
	struct uba_device *ui;
{
	register struct wz_softc *ws = &wz_softc[ui->ui_unit];
	register struct ifnet *ifp = &ws->ws_if;

	ws->ws_dev = (struct wzdevice *)ui->ui_addr;
	ws->ws_ie = 0;
	ifp->if_unit = ui->ui_unit;
	ifp->if_name = "wz";
	ifp->if_mtu = ETHERMTU;
	ifp->if_flags = IFF_BROADCAST | IFF_NOTRAILERS;
	bcopy((caddr_t)wzdefaddr, (caddr_t)ws->ws_addr, sizeof (ws->ws_addr));
	ws->ws_stat.ws_version = wzr8(ws, WZB_COM, W_VERSIONR);
	ws->ws_stat.ws_phymode = ui->ui_flags & WZF_PHYMODE;
	if (ws->ws_stat.ws_phymode > 4)
		ws->ws_stat.ws_phymode = 0;
	printf("wz%d: W5500 version %d, hardware address %s\n", ui->ui_unit,
	    ws->ws_stat.ws_version, ether_sprintf(ws->ws_addr));
	ifp->if_init = wzinit;
	ifp->if_output = wzoutput;
	ifp->if_ioctl = wzioctl;
	ifp->if_reset = wzreset;
	ifp->if_watchdog = wzwatch;
	if_attach(ifp);
}

/*
 * Reset of interface after UNIBUS reset.
 */
wzreset(unit, uban)
	int unit, uban;
{
	register struct uba_device *ui;

	if (unit >= NWZ || (ui = wzinfo[unit]) == 0 || ui->ui_alive == 0 ||
	    ui->ui_ubanum != uban)
		return;
	printf(" wz%d", unit);
	wz_softc[unit].ws_if.if_flags &= ~IFF_RUNNING;
	wz_softc[unit].ws_flags = 0;
	wz_softc[unit].ws_ie = 0;
	wzinit(unit);
}

/*
 * Set the chip up: reset, station address, PHY mode, socket 0 in MACRAW
 * with all 16 KB each way, interrupts for SEND_OK and RECV.
 */
wzinit(unit)
	int unit;
{
	register struct wz_softc *ws = &wz_softc[unit];
	register struct ifnet *ifp = &ws->ws_if;
	register int i;
	int s;

	/* not yet, if address still unknown */
	if (ifp->if_addrlist == (struct ifaddr *)0)
		return;
	if (ws->ws_flags & WSF_RUNNING)
		return;

	s = splimp();
	ws->ws_ie = 0;
	ws->ws_dev->wzcsr = 0;

	/* the chip's reset: MR.RST reads 1 until it is over, then 1 ms */
	wzw8(ws, WZB_COM, W_MR, MR_RST);
	for (i = 0; i < 5000; i++) {
		if ((wzr8(ws, WZB_COM, W_MR) & MR_RST) == 0)
			break;
		DELAY(100);
	}
	DELAY(1000);
	if (i == 5000 || wzr8(ws, WZB_COM, W_VERSIONR) != 4) {
		printf("wz%d: chip reset failed\n", unit);
		goto fail;
	}

	/* the PHY: the mode, then a PHY reset (auto-negotiation needs it) */
	i = wzphymode[ws->ws_stat.ws_phymode];
	wzw8(ws, WZB_COM, W_PHYCFGR, i);
	DELAY(1000);
	wzw8(ws, WZB_COM, W_PHYCFGR, i | PHY_RST);
	ws->ws_phy = -1;

	for (i = 0; i < 6; i++)
		wzw8(ws, WZB_COM, W_SHAR + i, ws->ws_addr[i]);

	for (i = 1; i < 8; i++) {
		wzw8(ws, WZB_SN(i), S_RXBUF_SIZE, 0);
		wzw8(ws, WZB_SN(i), S_TXBUF_SIZE, 0);
	}
	wzw8(ws, WZB_S0, S_RXBUF_SIZE, 16);
	wzw8(ws, WZB_S0, S_TXBUF_SIZE, 16);
	wzw8(ws, WZB_S0, S_MR, SMR_MACRAW | SMR_MFEN);
	wzcmd(ws, SCR_OPEN);
	for (i = 0; i < 1000; i++) {
		if (wzr8(ws, WZB_S0, S_SR) == SSR_MACRAW)
			break;
		DELAY(100);
	}
	if (i == 1000) {
		printf("wz%d: socket 0 not open, SR %x\n", unit,
		    wzr8(ws, WZB_S0, S_SR));
		goto fail;
	}
	wzw8(ws, WZB_S0, S_IR, 0xff);
	wzw8(ws, WZB_S0, S_IMR, SIR_SENDOK | SIR_RECV);
	wzw8(ws, WZB_COM, W_SIMR, 0x01);

	ws->ws_flags = WSF_RUNNING;
	ws->ws_txtime = 0;
	ifp->if_flags |= IFF_RUNNING;
	ifp->if_timer = 1;
	ws->ws_ie = WZ_IE;
	ws->ws_dev->wzcsr = WZ_IE | WZ_ARM;
	wzstart(unit);
	splx(s);
	return;
fail:
	ifp->if_flags &= ~IFF_UP;
	splx(s);
}

/*
 * Start output: the next frame on the queue into the TX buffer, then
 * SEND. One frame at a time: MACRAW sends what is between TX_RD and
 * TX_WR as one frame. The next starts on SEND_OK.
 */
wzstart(unit)
	int unit;
{
	register struct wz_softc *ws = &wz_softc[unit];
	register struct wzdevice *a = ws->ws_dev;
	register struct mbuf *m;
	struct mbuf *m0;
	register int len, n;
	register u_char *cp;
	int wr, tot;

	if ((ws->ws_flags & (WSF_RUNNING | WSF_TXBUSY)) != WSF_RUNNING)
		return;
	IF_DEQUEUE(&ws->ws_if.if_snd, m0);
	if (m0 == 0)
		return;
	wr = wzr16(ws, WZB_S0, S_TX_WR);
	WZOPEN(a, wr, WZB_TX0 | WZ_WR);
	tot = 0;
	for (m = m0; m; m = m->m_next) {
		len = m->m_len;
		if (len == 0)
			continue;
		cp = mtod(m, u_char *);
		tot += len;
		for (n = len >> 1; n > 0; n--) {
			a->wzdat = *(u_short *)cp;
			cp += 2;
		}
		if (len & 1)
			a->wzdatb = *cp;
	}
	/* pad to the shortest frame */
	if (tot & 1 && tot < ETHERMIN + sizeof (struct ether_header)) {
		a->wzdatb = 0;
		tot++;
	}
	while (tot < ETHERMIN + sizeof (struct ether_header)) {
		a->wzdat = 0;
		tot += 2;
	}
	WZCLOSE(ws);
	m_freem(m0);
	wzw16(ws, WZB_S0, S_TX_WR, (wr + tot) & 0xffff);
	wzcmd(ws, SCR_SEND);
	ws->ws_diag.wd_lastwr = (wr + tot) & 0xffff;
	ws->ws_diag.wd_nsend++;
	ws->ws_flags |= WSF_TXBUSY;
	ws->ws_txtime = 0;
}

/*
 * Interrupt: SEND_OK and RECV of socket 0. The interrupt is cleared in
 * the chip first, so a frame that comes meanwhile sets it again; the
 * routine ends by arming the device's interrupt, which then asks at once
 * if INTn is low again.
 */
wzintr(unit)
	int unit;
{
	register struct wz_softc *ws = &wz_softc[unit];
	register int ir;

	ws->ws_stat.ws_intr++;
	if ((ws->ws_flags & WSF_RUNNING) == 0) {
		ws->ws_dev->wzcsr = 0;
		return;
	}
	ir = wzr8(ws, WZB_S0, S_IR);
	if (ir)
		wzw8(ws, WZB_S0, S_IR, ir);
	if (ir & SIR_RECV)
		wzrecv(unit);
	if (ir & SIR_SENDOK) {
		ws->ws_flags &= ~WSF_TXBUSY;
		ws->ws_if.if_opackets++;
		ws->ws_diag.wd_nsendok++;
	}
	wzstart(unit);
	ws->ws_dev->wzcsr = WZ_IE | WZ_ARM;
}

/*
 * Every frame waiting in the RX buffer: a 2-byte length (counting
 * itself), the Ethernet header, the data (no CRC). Frames not for us
 * (the chip's MAC filter lets ours and broadcasts through) and trailer
 * frames are dropped.
 */
wzrecv(unit)
	int unit;
{
	register struct wz_softc *ws = &wz_softc[unit];
	register struct wzdevice *a = ws->ws_dev;
	register u_short *wp;
	register int i;
	struct ether_header eh;
	struct mbuf *m;
	int rd, len, s;
	register struct ifqueue *inq;

	while (wzr16(ws, WZB_S0, S_RX_RSR) != 0) {
		rd = wzr16(ws, WZB_S0, S_RX_RD);
		WZOPEN(a, rd, WZB_RX0);
		i = a->wzdat;
		len = ((i << 8) & 0xff00) | ((i >> 8) & 0xff);
		if (len < 2 + sizeof (struct ether_header) ||
		    len > 2 + sizeof (struct ether_header) + ETHERMTU) {
			/* lost track of the buffer: set the chip up again */
			WZCLOSE(ws);
			ws->ws_stat.ws_rxbad++;
			ws->ws_if.if_ierrors++;
			log(LOG_ERR, "wz%d: bad length %d, reset\n", unit, len);
			ws->ws_flags = 0;
			wzinit(unit);
			return;
		}
		wp = (u_short *)&eh;
		for (i = 0; i < sizeof (struct ether_header) / 2; i++)
			*wp++ = a->wzdat;
		len -= 2 + sizeof (struct ether_header);
		m = 0;
		if ((eh.ether_dhost[0] & 1) == 0 &&
		    bcmp((caddr_t)eh.ether_dhost, (caddr_t)ws->ws_addr, 6) != 0)
			;				/* not ours */
		else if (len > 0)
			m = wzget(a, len, &ws->ws_if);
		WZCLOSE(ws);
		wzw16(ws, WZB_S0, S_RX_RD,
		    (rd + 2 + sizeof (struct ether_header) + len) & 0xffff);
		wzcmd(ws, SCR_RECV);
		ws->ws_diag.wd_nrecv++;
		if (m == 0)
			continue;
		ws->ws_if.if_ipackets++;

		eh.ether_type = ntohs((u_short)eh.ether_type);
		switch (eh.ether_type) {
#ifdef INET
		case ETHERTYPE_IP:
			schednetisr(NETISR_IP);
			inq = &ipintrq;
			break;
		case ETHERTYPE_ARP:
			arpinput(&ws->ws_ac, m);
			continue;
#endif
#ifdef NS
		case ETHERTYPE_NS:
			schednetisr(NETISR_NS);
			inq = &nsintrq;
			break;
#endif
		default:
			m_freem(m);
			continue;
		}
		s = splimp();
		if (IF_QFULL(inq)) {
			IF_DROP(inq);
			splx(s);
			m_freem(m);
			continue;
		}
		IF_ENQUEUE(inq, m);
		splx(s);
	}
}

/*
 * The frame's data from the open RX frame into mbufs, the interface
 * pointer first (as if_ubaget and ecget give it).
 */
struct mbuf *
wzget(a, totlen, ifp)
	register struct wzdevice *a;
	int totlen;
	struct ifnet *ifp;
{
	register struct mbuf *m;
	struct mbuf *top = 0, **mp = &top;
	register int len, words;
	register u_short *to;
	u_char *mcp;

	while (totlen > 0) {
		MGET(m, M_DONTWAIT, MT_DATA);
		if (m == 0)
			goto bad;
		len = totlen;
		if (ifp)
			len += sizeof (ifp);
		if (len >= NBPG) {
			MCLGET(m);
			if (m->m_len == CLBYTES)
				m->m_len = len = MIN(len, CLBYTES);
			else
				m->m_len = len = MIN(MLEN, len);
		} else {
			m->m_len = len = MIN(MLEN, len);
			m->m_off = MMINOFF;
		}
		mcp = mtod(m, u_char *);
		if (ifp) {
			*(mtod(m, struct ifnet **)) = ifp;
			mcp += sizeof (ifp);
			len -= sizeof (ifp);
			ifp = (struct ifnet *)0;
		}
		/*
		 * Whole words, while the bytes keep their order; an odd
		 * length ends with a byte. Only the last mbuf can be odd: the
		 * others are full (MLEN and CLBYTES are even).
		 */
		if (words = (len >> 1)) {
			to = (u_short *)mcp;
			do
				*to++ = a->wzdat;
			while (--words > 0);
			mcp = (u_char *)to;
		}
		if (len & 1)
			*mcp++ = a->wzdatb;
		*mp = m;
		mp = &m->m_next;
		totlen -= len;
	}
	return (top);
bad:
	/* the rest of the frame is left; RX_RD moves past it anyway */
	m_freem(top);
	return (0);
}

/*
 * Ethernet output routine: the header (our address as the source: the
 * chip sends the frame as given), queued; no trailers.
 */
wzoutput(ifp, m0, dst)
	struct ifnet *ifp;
	struct mbuf *m0;
	struct sockaddr *dst;
{
	int type, s, error;
	u_char edst[6];
	struct in_addr idst;
	register struct wz_softc *ws = &wz_softc[ifp->if_unit];
	register struct mbuf *m = m0;
	register struct ether_header *eh;
	struct mbuf *mcopy = (struct mbuf *)0;
	int usetrailers;

	if ((ifp->if_flags & (IFF_UP|IFF_RUNNING)) != (IFF_UP|IFF_RUNNING)) {
		error = ENETDOWN;
		goto bad;
	}
	switch (dst->sa_family) {
#ifdef INET
	case AF_INET:
		idst = ((struct sockaddr_in *)dst)->sin_addr;
		if (!arpresolve(&ws->ws_ac, m, &idst, edst, &usetrailers))
			return (0);	/* if not yet resolved */
		/*
		 * The W5500 does not hear its own frames (as the 3Com board,
		 * if_ec.c); the DEUNA does (MTCH). So, as the DEUNA: a
		 * broadcast goes out and a copy to us through the loopback;
		 * a frame to our own address (arpresolve gives it when lo0
		 * is not up) only to us.
		 */
		if (!bcmp((caddr_t)edst, (caddr_t)etherbroadcastaddr,
		    sizeof (edst)))
			mcopy = m_copy(m, 0, (int)M_COPYALL);
		else if (!bcmp((caddr_t)edst, (caddr_t)ws->ws_addr,
		    sizeof (edst)))
			return (looutput(&loif, m, dst));
		type = ETHERTYPE_IP;
		break;
#endif
#ifdef NS
	case AF_NS:
		type = ETHERTYPE_NS;
		bcopy((caddr_t)&(((struct sockaddr_ns *)dst)->sns_addr.x_host),
		    (caddr_t)edst, sizeof (edst));
		break;
#endif
	case AF_UNSPEC:
		eh = (struct ether_header *)dst->sa_data;
		bcopy((caddr_t)eh->ether_dhost, (caddr_t)edst, sizeof (edst));
		type = eh->ether_type;
		break;
	default:
		printf("wz%d: can't handle af%d\n", ifp->if_unit,
		    dst->sa_family);
		error = EAFNOSUPPORT;
		goto bad;
	}

	/* the header: in the first mbuf if it has room, else in a new one */
	if (m->m_off > MMAXOFF ||
	    MMINOFF + sizeof (struct ether_header) > m->m_off) {
		m = m_get(M_DONTWAIT, MT_HEADER);
		if (m == 0) {
			error = ENOBUFS;
			goto bad;
		}
		m->m_next = m0;
		m->m_off = MMINOFF;
		m->m_len = sizeof (struct ether_header);
	} else {
		m->m_off -= sizeof (struct ether_header);
		m->m_len += sizeof (struct ether_header);
	}
	eh = mtod(m, struct ether_header *);
	eh->ether_type = htons((u_short)type);
	bcopy((caddr_t)edst, (caddr_t)eh->ether_dhost, sizeof (edst));
	bcopy((caddr_t)ws->ws_addr, (caddr_t)eh->ether_shost, 6);

	s = splimp();
	if (IF_QFULL(&ifp->if_snd)) {
		IF_DROP(&ifp->if_snd);
		splx(s);
		m_freem(m);
		if (mcopy)
			m_freem(mcopy);
		return (ENOBUFS);
	}
	IF_ENQUEUE(&ifp->if_snd, m);
	wzstart(ifp->if_unit);
	splx(s);
	return (mcopy ? looutput(&loif, mcopy, dst) : 0);
bad:
	m_freem(m0);
	if (mcopy)
		m_freem(mcopy);
	return (error);
}

/*
 * Once a second: the link (PHYCFGR), told on the console when it
 * changes; a frame that got no SEND_OK in 3 seconds is given up; frames
 * left in the RX buffer without an interrupt are taken. if_slowtimo
 * calls this at softclock level: up to splimp, as the interrupt routine
 * uses the same SPI frames.
 */
wzwatch(unit)
	int unit;
{
	register struct wz_softc *ws = &wz_softc[unit];
	register struct ifnet *ifp = &ws->ws_if;
	register int phy;
	register struct wzdiag *d;
	int s;

	s = splimp();
	if ((ws->ws_flags & WSF_RUNNING) == 0) {
		splx(s);
		return;
	}
	ifp->if_timer = 1;
	phy = wzr8(ws, WZB_COM, W_PHYCFGR);
	ws->ws_stat.ws_phycfgr = phy;
	if (ws->ws_phy < 0 ||
	    (phy & (PHY_LNK|PHY_SPD|PHY_DPX)) !=
	    (ws->ws_phy & (PHY_LNK|PHY_SPD|PHY_DPX))) {
		if (phy & PHY_LNK)
			printf("wz%d: link up, %s Mbps, %s duplex\n", unit,
			    (phy & PHY_SPD) ? "100" : "10",
			    (phy & PHY_DPX) ? "full" : "half");
		else if (ws->ws_phy >= 0)
			printf("wz%d: link down\n", unit);
	}
	ws->ws_phy = phy;
	if ((ws->ws_flags & WSF_TXBUSY) && ++ws->ws_txtime >= 3) {
		/* the registers as they are now, before the next frame */
		d = &ws->ws_diag;
		d->wd_tmo++;
		d->wd_tcr = wzr8(ws, WZB_S0, S_CR);
		d->wd_tir = wzr8(ws, WZB_S0, S_IR);
		d->wd_ttxfsr = wzr16(ws, WZB_S0, S_TX_FSR);
		d->wd_ttxrd = wzr16(ws, WZB_S0, S_TX_RD);
		d->wd_ttxwr = wzr16(ws, WZB_S0, S_TX_WR);
		d->wd_tlastwr = d->wd_lastwr;
		ws->ws_flags &= ~WSF_TXBUSY;
		ws->ws_stat.ws_txtmo++;
		ifp->if_oerrors++;
		if (wzdebug)
			log(LOG_WARNING, "wz%d: no SEND_OK\n", unit);
		wzstart(unit);
	}
	if (wzr16(ws, WZB_S0, S_RX_RSR) != 0)
		wzrecv(unit);
	splx(s);
}

/*
 * Process an ioctl request.
 */
wzioctl(ifp, cmd, data)
	register struct ifnet *ifp;
	int cmd;
	caddr_t data;
{
	register struct ifaddr *ifa = (struct ifaddr *)data;
	register struct wz_softc *ws = &wz_softc[ifp->if_unit];
	struct wzstat *wst;
	register struct wzdiag *d;
	int s = splimp(), error = 0;

	switch (cmd) {

	case SIOCSIFADDR:
		ifp->if_flags |= IFF_UP;
		wzinit(ifp->if_unit);
		switch (ifa->ifa_addr.sa_family) {
#ifdef INET
		case AF_INET:
			((struct arpcom *)ifp)->ac_ipaddr =
			    IA_SIN(ifa)->sin_addr;
			arpwhohas((struct arpcom *)ifp, &IA_SIN(ifa)->sin_addr);
			break;
#endif
#ifdef NS
		case AF_NS:
		    {
			register struct ns_addr *ina = &(IA_SNS(ifa)->sns_addr);

			if (ns_nullhost(*ina))
				ina->x_host = *(union ns_host *)(ws->ws_addr);
			else {
				bcopy((caddr_t)ina->x_host.c_host,
				    (caddr_t)ws->ws_addr, 6);
				ws->ws_flags = 0;
				wzinit(ifp->if_unit);
			}
			break;
		    }
#endif
		}
		break;

	case SIOCSIFFLAGS:
		if ((ifp->if_flags & IFF_UP) == 0 &&
		    ws->ws_flags & WSF_RUNNING) {
			wzcmd(ws, SCR_CLOSE);
			ws->ws_ie = 0;
			ws->ws_dev->wzcsr = 0;
			ws->ws_flags = 0;
			ifp->if_flags &= ~IFF_RUNNING;
		} else if (ifp->if_flags & IFF_UP &&
		    (ws->ws_flags & WSF_RUNNING) == 0)
			wzinit(ifp->if_unit);
		break;

	case SIOCGWZSTAT:
		wst = (struct wzstat *)&((struct ifreq *)data)->ifr_addr;
		ws->ws_stat.ws_phycfgr = wzr8(ws, WZB_COM, W_PHYCFGR);
		ws->ws_stat.ws_sr = wzr8(ws, WZB_S0, S_SR);
		*wst = ws->ws_stat;
		break;

	case SIOCGWZDIAG:
		/* the name stays as the caller gave it */
		d = &ws->ws_diag;
		d->wd_cr = wzr8(ws, WZB_S0, S_CR);
		d->wd_ir = wzr8(ws, WZB_S0, S_IR);
		d->wd_sr = wzr8(ws, WZB_S0, S_SR);
		d->wd_flags = ws->ws_flags;
		d->wd_txfsr = wzr16(ws, WZB_S0, S_TX_FSR);
		d->wd_txrd = wzr16(ws, WZB_S0, S_TX_RD);
		d->wd_txwr = wzr16(ws, WZB_S0, S_TX_WR);
		d->wd_rxrsr = wzr16(ws, WZB_S0, S_RX_RSR);
		d->wd_rxrd = wzr16(ws, WZB_S0, S_RX_RD);
		d->wd_sndlen = ifp->if_snd.ifq_len;
		d->wd_snddrops = ifp->if_snd.ifq_drops;
		d->wd_txtime = ws->ws_txtime;
		bcopy((caddr_t)d + IFNAMSIZ, data + IFNAMSIZ,
		    sizeof (struct wzdiag) - IFNAMSIZ);
		break;

	default:
		error = EINVAL;
	}
	splx(s);
	return (error);
}
#endif
