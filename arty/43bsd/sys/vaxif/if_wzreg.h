/*
 * if_wzreg.h - WZ: a WIZnet W5500 on the Unibus (the Arty S7's FPGA VAX
 * 8600, rtl/arty_wz.v; docs/WZ.md). The device carries SPI frames to the
 * chip; the driver runs the chip.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */

struct wzdevice {
	u_short	wzcsr;		/* control and status */
	u_short	wzadr;		/* W5500 offset address of the next frame */
	u_short	wzctl;		/* written: opens a frame (BSB, RWB) */
	u_short	wzdat;		/* data: two bytes, the first in <7:0> */
	u_short	wzdatb;		/* data: one byte, in <7:0> */
};

/* wzcsr */
#define	WZ_RDY		0200	/* no SPI transfer under way */
#define	WZ_IE		0100	/* interrupt enable */
#define	WZ_INT		0040	/* the W5500's INTn is low */
#define	WZ_FRC		0020	/* write 1: an interrupt now, if IE */
#define	WZ_ARM		0004	/* the interrupt is armed; write 1 to arm */
#define	WZ_OPEN		0001	/* a frame is open; write 0 to close it */

#define	WZ_BITS	"\20\10RDY\7IE\6INT\5FRC\3ARM\1OPEN"

/* wzctl: the W5500's control byte */
#define	WZ_WR		04	/* RWB: write */
#define	WZB_COM		(0<<3)	/* common registers */
#define	WZB_S0		(1<<3)	/* socket 0 registers */
#define	WZB_TX0		(2<<3)	/* socket 0 TX buffer */
#define	WZB_RX0		(3<<3)	/* socket 0 RX buffer */
#define	WZB_SN(s)	((((s)<<2)|1)<<3)	/* socket s registers */

/* common registers */
#define	W_MR		0x00
#define	W_SHAR		0x09
#define	W_SIR		0x17
#define	W_SIMR		0x18
#define	W_PHYCFGR	0x2E
#define	W_VERSIONR	0x39

#define	MR_RST		0x80

#define	PHY_RST		0x80	/* 0: reset the PHY */
#define	PHY_OPMD	0x40	/* 1: the mode from OPMDC, not the pins */
#define	PHY_OPMDC	0x38	/* the mode */
#define	PHY_DPX		0x04	/* full duplex */
#define	PHY_SPD		0x02	/* 100 Mb/s */
#define	PHY_LNK		0x01	/* link up */

/* socket registers */
#define	S_MR		0x00
#define	S_CR		0x01
#define	S_IR		0x02
#define	S_SR		0x03
#define	S_RXBUF_SIZE	0x1E
#define	S_TXBUF_SIZE	0x1F
#define	S_TX_FSR	0x20
#define	S_TX_RD		0x22
#define	S_TX_WR		0x24
#define	S_RX_RSR	0x26
#define	S_RX_RD		0x28
#define	S_IMR		0x2C

#define	SMR_MACRAW	0x04
#define	SMR_MFEN	0x80	/* MACRAW: our address and broadcast only */
#define	SCR_OPEN	0x01
#define	SCR_CLOSE	0x10
#define	SCR_SEND	0x20
#define	SCR_RECV	0x40
#define	WZ_CRWAIT	1000	/* reads of Sn_CR, waiting for 0 */
#define	SIR_SENDOK	0x10
#define	SIR_RECV	0x04
#define	SSR_MACRAW	0x42

#define	WZ_BUFSIZE	16384	/* socket 0's TX and RX buffers */

/*
 * The PHY mode, from the config file's flags <2:0>:
 * 0 auto-negotiation, 1 10 Mb/s half duplex, 2 10 full, 3 100 half,
 * 4 100 full (PHYCFGR's OPMDC 111, 000, 001, 010, 011).
 */
#define	WZF_PHYMODE	07

/* SIOCGWZSTAT: the chip's state, in the ifreq's address part */
struct wzstat {
	u_char	ws_phycfgr;	/* PHYCFGR */
	u_char	ws_version;	/* VERSIONR (4) */
	u_char	ws_sr;		/* socket 0's SR (42: MACRAW) */
	u_char	ws_phymode;	/* the flags' PHY mode */
	long	ws_intr;	/* interrupts */
	long	ws_txtmo;	/* frames given up waiting for SEND_OK */
	long	ws_rxbad;	/* frames in with a bad length */
};
#define	SIOCGWZSTAT	_IOWR(i,40, struct ifreq)

/*
 * SIOCGWZDIAG: the send side, to see a send that stops: socket 0's
 * registers now, the driver's queue and counts, and the registers as
 * they were at the last frame given up waiting for SEND_OK. Read only.
 */
struct wzdiag {
	char	wd_name[IFNAMSIZ];	/* wz0, as in an ifreq */
	u_char	wd_cr;			/* Sn_CR now */
	u_char	wd_ir;			/* Sn_IR now */
	u_char	wd_sr;			/* Sn_SR now */
	u_char	wd_flags;		/* ws_flags (2: TXBUSY) */
	u_short	wd_txfsr;		/* Sn_TX_FSR now */
	u_short	wd_txrd;		/* Sn_TX_RD now */
	u_short	wd_txwr;		/* Sn_TX_WR now */
	u_short	wd_lastwr;		/* the TX_WR the driver wrote last */
	u_short	wd_rxrsr;		/* Sn_RX_RSR now */
	u_short	wd_rxrd;		/* Sn_RX_RD now */
	long	wd_sndlen;		/* frames on if_snd */
	long	wd_snddrops;		/* frames dropped, if_snd full */
	long	wd_txtime;		/* seconds the frame has been sent */
	long	wd_nsend;		/* SEND commands */
	long	wd_nsendok;		/* SEND_OK interrupts */
	long	wd_nrecv;		/* RECV commands */
	/* at the last frame given up waiting for SEND_OK */
	long	wd_tmo;			/* frames given up */
	u_char	wd_tcr, wd_tir;		/* Sn_CR, Sn_IR */
	u_short	wd_ttxfsr;		/* Sn_TX_FSR */
	u_short	wd_ttxrd, wd_ttxwr;	/* Sn_TX_RD, Sn_TX_WR */
	u_short	wd_tlastwr;		/* the TX_WR the driver wrote */
	u_short	wd_crtmo;		/* Sn_CR not cleared after a command */
};
#define	SIOCGWZDIAG	_IOWR(i,41, struct wzdiag)
