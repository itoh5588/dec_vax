/*
 * if_wz.c - WZ: a WIZnet W5500 Ethernet chip on the Unibus, for NetBSD/vax
 * on the Arty S7 (a VAX 8600 in an FPGA). The device (rtl/arty_wz.v, see
 * docs/WZ.md) only carries SPI frames between the Unibus and the chip;
 * this driver runs the chip: socket 0 in MACRAW mode sends and receives
 * whole Ethernet frames, copied word by word through the device's data
 * register (programmed I/O).
 *
 * Ported from the 4.3BSD driver (43bsd/sys/vaxif/if_wz.c); the bus side
 * after NetBSD's if_de.c.
 *
 * config:	wz0 at uba? csr 0164100 flags 0
 *		flags <2:0> the PHY mode: 0 auto-negotiation, 1 10 Mb/s
 *		half duplex, 2 10 full, 3 100 half, 4 100 full
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */

#include <sys/cdefs.h>

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/errno.h>
#include <sys/syslog.h>
#include <sys/device.h>
#include <sys/callout.h>
#include <sys/bus.h>

#include <net/if.h>
#include <net/if_ether.h>
#include <net/if_dl.h>
#include <net/bpf.h>

#include <dev/qbus/ubavar.h>
#include <dev/qbus/if_wzreg.h>

#include "ioconf.h"

/* the station address: DEC's prefix, as the DEUNA bitstream has it */
static const uint8_t wzdefaddr[ETHER_ADDR_LEN] =
	{ 0x08, 0x00, 0x2b, 0x00, 0x4e, 0x01 };

/* PHYCFGR for each PHY mode (flags <2:0>), the PHY reset bit off */
static const uint8_t wzphymode[5] = { 0x78, 0x40, 0x48, 0x50, 0x58 };

#define	WZ_MINFRAME	(ETHER_MIN_LEN - ETHER_CRC_LEN)	/* 60 */

struct wz_softc {
	device_t	sc_dev;
	struct ethercom	sc_ec;
#define	sc_if	sc_ec.ec_if
	struct evcnt	sc_intrcnt;
	bus_space_tag_t	sc_iot;
	bus_space_handle_t sc_ioh;
	callout_t	sc_tick;
	uint8_t		sc_enaddr[ETHER_ADDR_LEN];
	int		sc_flags;
#define	WSF_RUNNING	1		/* the chip is set up */
#define	WSF_TXBUSY	2		/* a frame is being sent */
	int		sc_ie;		/* WZ_IE when the interrupt is on */
	int		sc_phy;		/* PHYCFGR last seen, -1 none */
	struct wzdiag	sc_diag;	/* counts and the timeout snapshot */
	uint16_t	sc_txbuf[(ETHER_MAX_LEN + 1) / 2];
};

static int	wzmatch(device_t, cfdata_t, void *);
static void	wzattach(device_t, device_t, void *);
static int	wzinit(struct ifnet *);
static void	wzstop(struct ifnet *, int);
static void	wzstart(struct ifnet *);
static int	wzioctl(struct ifnet *, u_long, void *);
static void	wzintr(void *);
static void	wzreset(device_t);
static void	wztick(void *);
static int	wz_chipinit(struct wz_softc *);
static void	wz_send(struct wz_softc *);
static void	wz_recv(struct wz_softc *);

CFATTACH_DECL_NEW(wz, sizeof(struct wz_softc), wzmatch, wzattach, NULL, NULL);

#define	WZ_RCSR(sc, r)	bus_space_read_2((sc)->sc_iot, (sc)->sc_ioh, (r))
#define	WZ_WCSR(sc, r, v) bus_space_write_2((sc)->sc_iot, (sc)->sc_ioh, (r), (v))

/*
 * Register access through SPI frames. Callers are at splnet: the
 * interrupt routine uses the same frames. A frame is opened by writing
 * the offset and the control byte, closed by writing the CSR with OPEN 0.
 */
#define	WZOPEN(sc, off, ctl)	do {			\
	WZ_WCSR(sc, WZ_ADR, (off));			\
	WZ_WCSR(sc, WZ_CTL, (ctl));			\
} while (0)
#define	WZCLOSE(sc)		WZ_WCSR(sc, WZ_CSR, (sc)->sc_ie)

static int
wzr8(struct wz_softc *sc, int bsb, int off)
{
	int v;

	WZOPEN(sc, off, bsb);
	v = WZ_RCSR(sc, WZ_DATB) & 0xff;
	WZCLOSE(sc);
	return v;
}

static void
wzw8(struct wz_softc *sc, int bsb, int off, int v)
{

	WZOPEN(sc, off, bsb | WZ_WR);
	WZ_WCSR(sc, WZ_DATB, v & 0xff);
	WZCLOSE(sc);
}

/* the chip's 16-bit registers are big-endian */
static int
wzr16(struct wz_softc *sc, int bsb, int off)
{
	int v;

	WZOPEN(sc, off, bsb);
	v = WZ_RCSR(sc, WZ_DAT);
	WZCLOSE(sc);
	return ((v << 8) & 0xff00) | ((v >> 8) & 0xff);
}

static void
wzw16(struct wz_softc *sc, int bsb, int off, int v)
{

	WZOPEN(sc, off, bsb | WZ_WR);
	WZ_WCSR(sc, WZ_DAT, ((v >> 8) & 0xff) | ((v << 8) & 0xff00));
	WZCLOSE(sc);
}

/*
 * A command to socket 0: Sn_CR is written, and reads 0 again when the
 * chip has taken the command (W5500 datasheet, Sn_CR). The next command
 * or the next read of what this one changes waits for that. A chip that
 * never clears it is counted (wd_crtmo) and left; the tick's timeout
 * then deals with the frame.
 */
static void
wzcmd(struct wz_softc *sc, int cmd)
{
	int i;

	wzw8(sc, WZB_S0, S_CR, cmd);
	for (i = 0; i < WZ_CRWAIT; i++)
		if (wzr8(sc, WZB_S0, S_CR) == 0)
			return;
	sc->sc_diag.wd_crtmo++;
}

/*
 * Match: an interrupt by FRC, so the Unibus code finds the vector; then
 * the chip's version.
 */
static int
wzmatch(device_t parent, cfdata_t cf, void *aux)
{
	struct uba_attach_args *ua = aux;
	bus_space_tag_t iot = ua->ua_iot;
	bus_space_handle_t ioh = ua->ua_ioh;
	int v;

	bus_space_write_2(iot, ioh, WZ_CSR, 0);
	bus_space_write_2(iot, ioh, WZ_CSR, WZ_IE | WZ_FRC);
	DELAY(10000);
	bus_space_write_2(iot, ioh, WZ_CSR, 0);
	bus_space_write_2(iot, ioh, WZ_ADR, W_VERSIONR);
	bus_space_write_2(iot, ioh, WZ_CTL, WZB_COM);
	v = bus_space_read_2(iot, ioh, WZ_DATB) & 0xff;
	bus_space_write_2(iot, ioh, WZ_CSR, 0);
	if (v != 4) {
		printf("wz: VERSIONR %x, not a W5500\n", v);
		return 0;
	}
	return 1;
}

/*
 * Interface exists: make it known to the network code. The chip is set
 * up when the interface is brought up (if_init).
 */
static void
wzattach(device_t parent, device_t self, void *aux)
{
	struct uba_attach_args *ua = aux;
	struct wz_softc *sc = device_private(self);
	struct ifnet *ifp = &sc->sc_if;
	int mode;

	sc->sc_dev = self;
	sc->sc_iot = ua->ua_iot;
	sc->sc_ioh = ua->ua_ioh;
	sc->sc_ie = 0;
	sc->sc_phy = -1;
	memcpy(sc->sc_enaddr, wzdefaddr, ETHER_ADDR_LEN);

	mode = device_cfdata(self)->cf_flags & WZF_PHYMODE;
	if (mode > 4)
		mode = 0;
	sc->sc_diag.wd_phymode = mode;
	sc->sc_diag.wd_version = wzr8(sc, WZB_COM, W_VERSIONR);
	printf(": W5500 version %d, hardware address %s\n",
	    sc->sc_diag.wd_version, ether_sprintf(sc->sc_enaddr));

	callout_init(&sc->sc_tick, 0);
	callout_setfunc(&sc->sc_tick, wztick, sc);

	uba_intr_establish(ua->ua_icookie, ua->ua_cvec, wzintr, sc,
	    &sc->sc_intrcnt);
	uba_reset_establish(wzreset, sc->sc_dev);
	evcnt_attach_dynamic(&sc->sc_intrcnt, EVCNT_TYPE_INTR, ua->ua_evcnt,
	    device_xname(sc->sc_dev), "intr");

	strlcpy(ifp->if_xname, device_xname(self), IFNAMSIZ);
	ifp->if_softc = sc;
	ifp->if_flags = IFF_BROADCAST | IFF_SIMPLEX;
	ifp->if_ioctl = wzioctl;
	ifp->if_start = wzstart;
	ifp->if_init = wzinit;
	ifp->if_stop = wzstop;
	IFQ_SET_READY(&ifp->if_snd);

	if_attach(ifp);
	ether_ifattach(ifp, sc->sc_enaddr);
}

/*
 * Set the chip up: reset, station address, PHY mode, socket 0 in MACRAW
 * with all 16 KB each way, interrupts for SEND_OK and RECV. At splnet.
 */
static int
wz_chipinit(struct wz_softc *sc)
{
	int i;

	sc->sc_flags = 0;
	sc->sc_ie = 0;
	WZ_WCSR(sc, WZ_CSR, 0);

	/* the chip's reset: MR.RST reads 1 until it is over, then 1 ms */
	wzw8(sc, WZB_COM, W_MR, MR_RST);
	for (i = 0; i < 5000; i++) {
		if ((wzr8(sc, WZB_COM, W_MR) & MR_RST) == 0)
			break;
		DELAY(100);
	}
	DELAY(1000);
	if (i == 5000 || wzr8(sc, WZB_COM, W_VERSIONR) != 4) {
		aprint_error_dev(sc->sc_dev, "chip reset failed\n");
		return EIO;
	}

	/* the PHY: the mode, then a PHY reset (auto-negotiation needs it) */
	i = wzphymode[sc->sc_diag.wd_phymode];
	wzw8(sc, WZB_COM, W_PHYCFGR, i);
	DELAY(1000);
	wzw8(sc, WZB_COM, W_PHYCFGR, i | PHY_RST);
	sc->sc_phy = -1;

	for (i = 0; i < ETHER_ADDR_LEN; i++)
		wzw8(sc, WZB_COM, W_SHAR + i, sc->sc_enaddr[i]);

	for (i = 1; i < 8; i++) {
		wzw8(sc, WZB_SN(i), S_RXBUF_SIZE, 0);
		wzw8(sc, WZB_SN(i), S_TXBUF_SIZE, 0);
	}
	wzw8(sc, WZB_S0, S_RXBUF_SIZE, 16);
	wzw8(sc, WZB_S0, S_TXBUF_SIZE, 16);
	wzw8(sc, WZB_S0, S_MR, SMR_MACRAW | SMR_MFEN);
	wzcmd(sc, SCR_OPEN);
	for (i = 0; i < 1000; i++) {
		if (wzr8(sc, WZB_S0, S_SR) == SSR_MACRAW)
			break;
		DELAY(100);
	}
	if (i == 1000) {
		aprint_error_dev(sc->sc_dev, "socket 0 not open, SR %x\n",
		    wzr8(sc, WZB_S0, S_SR));
		return EIO;
	}
	wzw8(sc, WZB_S0, S_IR, 0xff);
	wzw8(sc, WZB_S0, S_IMR, SIR_SENDOK | SIR_RECV);
	wzw8(sc, WZB_COM, W_SIMR, 0x01);

	sc->sc_flags = WSF_RUNNING;
	sc->sc_diag.wd_txtime = 0;
	sc->sc_ie = WZ_IE;
	WZ_WCSR(sc, WZ_CSR, WZ_IE | WZ_ARM);
	return 0;
}

static int
wzinit(struct ifnet *ifp)
{
	struct wz_softc *sc = ifp->if_softc;
	int s, error;

	s = splnet();
	callout_stop(&sc->sc_tick);
	error = wz_chipinit(sc);
	if (error) {
		ifp->if_flags &= ~(IFF_UP | IFF_RUNNING);
		splx(s);
		return error;
	}
	ifp->if_flags |= IFF_RUNNING;
	ifp->if_flags &= ~IFF_OACTIVE;
	callout_schedule(&sc->sc_tick, hz);
	wz_send(sc);
	splx(s);
	return 0;
}

static void
wzstop(struct ifnet *ifp, int disable)
{
	struct wz_softc *sc = ifp->if_softc;
	int s;

	s = splnet();
	callout_stop(&sc->sc_tick);
	if (sc->sc_flags & WSF_RUNNING)
		wzcmd(sc, SCR_CLOSE);
	sc->sc_ie = 0;
	WZ_WCSR(sc, WZ_CSR, 0);
	sc->sc_flags = 0;
	ifp->if_flags &= ~(IFF_RUNNING | IFF_OACTIVE);
	if_link_state_change(ifp, LINK_STATE_UNKNOWN);
	sc->sc_phy = -1;
	splx(s);
}

/*
 * Reset of interface after Unibus reset.
 */
static void
wzreset(device_t dev)
{
	struct wz_softc *sc = device_private(dev);
	struct ifnet *ifp = &sc->sc_if;

	ifp->if_flags &= ~(IFF_RUNNING | IFF_OACTIVE);
	sc->sc_flags = 0;
	sc->sc_ie = 0;
	if (ifp->if_flags & IFF_UP)
		wzinit(ifp);
}

static void
wzstart(struct ifnet *ifp)
{
	struct wz_softc *sc = ifp->if_softc;
	int s;

	s = splnet();
	wz_send(sc);
	splx(s);
}

/*
 * The next frame on the queue into the TX buffer, then SEND. One frame
 * at a time: MACRAW sends what is between TX_RD and TX_WR as one frame.
 * The next starts on SEND_OK. At splnet.
 */
static void
wz_send(struct wz_softc *sc)
{
	struct ifnet *ifp = &sc->sc_if;
	struct mbuf *m;
	int len, wr;

	if ((sc->sc_flags & (WSF_RUNNING | WSF_TXBUSY)) != WSF_RUNNING)
		return;
	IFQ_DEQUEUE(&ifp->if_snd, m);
	if (m == NULL)
		return;
	len = m->m_pkthdr.len;
	if (len > ETHER_MAX_LEN - ETHER_CRC_LEN) {
		/* cannot happen with the MTU; drop it */
		m_freem(m);
		if_statinc(ifp, if_oerrors);
		return;
	}
	m_copydata(m, 0, len, sc->sc_txbuf);
	bpf_mtap(ifp, m, BPF_D_OUT);
	m_freem(m);
	/* pad to the shortest frame */
	if (len < WZ_MINFRAME) {
		memset((char *)sc->sc_txbuf + len, 0, WZ_MINFRAME - len);
		len = WZ_MINFRAME;
	}

	wr = wzr16(sc, WZB_S0, S_TX_WR);
	WZOPEN(sc, wr, WZB_TX0 | WZ_WR);
	bus_space_write_multi_2(sc->sc_iot, sc->sc_ioh, WZ_DAT,
	    sc->sc_txbuf, len >> 1);
	if (len & 1)
		WZ_WCSR(sc, WZ_DATB, ((uint8_t *)sc->sc_txbuf)[len - 1]);
	WZCLOSE(sc);
	wzw16(sc, WZB_S0, S_TX_WR, (wr + len) & 0xffff);
	wzcmd(sc, SCR_SEND);
	sc->sc_diag.wd_lastwr = (wr + len) & 0xffff;
	sc->sc_diag.wd_nsend++;
	sc->sc_flags |= WSF_TXBUSY;
	ifp->if_flags |= IFF_OACTIVE;
	sc->sc_diag.wd_txtime = 0;
}

/*
 * Interrupt: SEND_OK and RECV of socket 0. The interrupt is cleared in
 * the chip first, so a frame that comes meanwhile sets it again; the
 * routine ends by arming the device's interrupt, which then asks at once
 * if INTn is low again.
 */
static void
wzintr(void *arg)
{
	struct wz_softc *sc = arg;
	struct ifnet *ifp = &sc->sc_if;
	int ir;

	sc->sc_diag.wd_intr++;
	if ((sc->sc_flags & WSF_RUNNING) == 0) {
		WZ_WCSR(sc, WZ_CSR, 0);
		return;
	}
	ir = wzr8(sc, WZB_S0, S_IR);
	if (ir)
		wzw8(sc, WZB_S0, S_IR, ir);
	if (ir & SIR_RECV)
		wz_recv(sc);
	if ((ir & SIR_SENDOK) && (sc->sc_flags & WSF_TXBUSY)) {
		sc->sc_flags &= ~WSF_TXBUSY;
		ifp->if_flags &= ~IFF_OACTIVE;
		if_statinc(ifp, if_opackets);
		sc->sc_diag.wd_nsendok++;
	}
	if (sc->sc_flags & WSF_RUNNING) {
		wz_send(sc);
		WZ_WCSR(sc, WZ_CSR, WZ_IE | WZ_ARM);
	}
}

/*
 * Every frame waiting in the RX buffer: a 2-byte length (counting
 * itself), the Ethernet header, the data (no CRC). The chip's MAC filter
 * lets ours and broadcasts through. At splnet.
 */
static void
wz_recv(struct wz_softc *sc)
{
	struct ifnet *ifp = &sc->sc_if;
	struct mbuf *m;
	int rd, len, v;
	uint8_t *p;

	while (wzr16(sc, WZB_S0, S_RX_RSR) != 0) {
		rd = wzr16(sc, WZB_S0, S_RX_RD);
		WZOPEN(sc, rd, WZB_RX0);
		v = WZ_RCSR(sc, WZ_DAT);
		len = ((v << 8) & 0xff00) | ((v >> 8) & 0xff);
		if (len < 2 + ETHER_HDR_LEN ||
		    len > 2 + ETHER_HDR_LEN + ETHERMTU) {
			/* lost track of the buffer: set the chip up again */
			WZCLOSE(sc);
			sc->sc_diag.wd_rxbad++;
			if_statinc(ifp, if_ierrors);
			log(LOG_ERR, "%s: bad length %d, reset\n",
			    device_xname(sc->sc_dev), len);
			if (wz_chipinit(sc) != 0)
				ifp->if_flags &= ~IFF_RUNNING;
			return;
		}
		len -= 2;

		/* the whole frame into one cluster, the IP header aligned */
		MGETHDR(m, M_DONTWAIT, MT_DATA);
		if (m != NULL) {
			MCLGET(m, M_DONTWAIT);
			if ((m->m_flags & M_EXT) == 0) {
				m_freem(m);
				m = NULL;
			}
		}
		if (m != NULL) {
			m->m_data += 2;
			p = mtod(m, uint8_t *);
			bus_space_read_multi_2(sc->sc_iot, sc->sc_ioh, WZ_DAT,
			    (uint16_t *)p, len >> 1);
			if (len & 1)
				p[len - 1] = WZ_RCSR(sc, WZ_DATB) & 0xff;
		}
		/* the rest of a frame not taken is left; RX_RD moves past */
		WZCLOSE(sc);
		wzw16(sc, WZB_S0, S_RX_RD, (rd + 2 + len) & 0xffff);
		wzcmd(sc, SCR_RECV);
		sc->sc_diag.wd_nrecv++;
		if (m == NULL) {
			if_statinc(ifp, if_ierrors);
			continue;
		}
		m_set_rcvif(m, ifp);
		m->m_pkthdr.len = m->m_len = len;
		if_percpuq_enqueue(ifp->if_percpuq, m);
	}
}

/*
 * Once a second: the link (PHYCFGR), told when it changes; a frame that
 * got no SEND_OK in 3 seconds is given up; frames left in the RX buffer
 * without an interrupt are taken. Up to splnet, as the interrupt routine
 * uses the same SPI frames.
 */
static void
wztick(void *arg)
{
	struct wz_softc *sc = arg;
	struct ifnet *ifp = &sc->sc_if;
	struct wzdiag *d = &sc->sc_diag;
	int phy, s;

	s = splnet();
	if ((sc->sc_flags & WSF_RUNNING) == 0) {
		splx(s);
		return;
	}
	phy = wzr8(sc, WZB_COM, W_PHYCFGR);
	d->wd_phycfgr = phy;
	if (sc->sc_phy < 0 ||
	    (phy & (PHY_LNK | PHY_SPD | PHY_DPX)) !=
	    (sc->sc_phy & (PHY_LNK | PHY_SPD | PHY_DPX))) {
		if (phy & PHY_LNK) {
			printf("%s: link up, %s Mbps, %s duplex\n",
			    device_xname(sc->sc_dev),
			    (phy & PHY_SPD) ? "100" : "10",
			    (phy & PHY_DPX) ? "full" : "half");
			if_link_state_change(ifp, LINK_STATE_UP);
		} else {
			if (sc->sc_phy >= 0)
				printf("%s: link down\n",
				    device_xname(sc->sc_dev));
			if_link_state_change(ifp, LINK_STATE_DOWN);
		}
	}
	sc->sc_phy = phy;
	if ((sc->sc_flags & WSF_TXBUSY) && ++d->wd_txtime >= 3) {
		/* the registers as they are now, before the next frame */
		d->wd_txtmo++;
		d->wd_tcr = wzr8(sc, WZB_S0, S_CR);
		d->wd_tir = wzr8(sc, WZB_S0, S_IR);
		d->wd_ttxfsr = wzr16(sc, WZB_S0, S_TX_FSR);
		d->wd_ttxrd = wzr16(sc, WZB_S0, S_TX_RD);
		d->wd_ttxwr = wzr16(sc, WZB_S0, S_TX_WR);
		d->wd_tlastwr = d->wd_lastwr;
		sc->sc_flags &= ~WSF_TXBUSY;
		ifp->if_flags &= ~IFF_OACTIVE;
		if_statinc(ifp, if_oerrors);
		wz_send(sc);
	}
	if (wzr16(sc, WZB_S0, S_RX_RSR) != 0)
		wz_recv(sc);
	if (sc->sc_flags & WSF_RUNNING)
		callout_schedule(&sc->sc_tick, hz);
	splx(s);
}

/*
 * Process an ioctl request. SIOCGIFGENERIC gives the chip's state and
 * the driver's counts (struct wzdiag at ifr_data).
 */
static int
wzioctl(struct ifnet *ifp, u_long cmd, void *data)
{
	struct wz_softc *sc = ifp->if_softc;
	struct ifreq *ifr = data;
	struct wzdiag d;
	int s, error = 0;

	s = splnet();
	switch (cmd) {
	case SIOCGIFGENERIC:
		sc->sc_diag.wd_flags = sc->sc_flags;
		sc->sc_diag.wd_csr = WZ_RCSR(sc, WZ_CSR) & 0xff;
		sc->sc_diag.wd_phycfgr = wzr8(sc, WZB_COM, W_PHYCFGR);
		sc->sc_diag.wd_cr = wzr8(sc, WZB_S0, S_CR);
		sc->sc_diag.wd_ir = wzr8(sc, WZB_S0, S_IR);
		sc->sc_diag.wd_sr = wzr8(sc, WZB_S0, S_SR);
		sc->sc_diag.wd_txfsr = wzr16(sc, WZB_S0, S_TX_FSR);
		sc->sc_diag.wd_txrd = wzr16(sc, WZB_S0, S_TX_RD);
		sc->sc_diag.wd_txwr = wzr16(sc, WZB_S0, S_TX_WR);
		sc->sc_diag.wd_rxrsr = wzr16(sc, WZB_S0, S_RX_RSR);
		sc->sc_diag.wd_rxrd = wzr16(sc, WZB_S0, S_RX_RD);
		d = sc->sc_diag;
		splx(s);
		return copyout(&d, ifr->ifr_data, sizeof(d));

	default:
		error = ether_ioctl(ifp, cmd, data);
		if (error == ENETRESET)
			error = 0;	/* no multicast filter to set */
		break;
	}
	splx(s);
	return error;
}
