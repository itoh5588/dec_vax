/*
 * if_wzreg.h - WZ: a WIZnet W5500 on the Unibus (the Arty S7's FPGA VAX
 * 8600, rtl/arty_wz.v; docs/WZ.md). The device carries SPI frames to the
 * chip; the driver runs the chip. NetBSD version of 43bsd/sys/vaxif's.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */

#ifndef _DEV_QBUS_IF_WZREG_H_
#define _DEV_QBUS_IF_WZREG_H_

/* the device's registers, offsets from its CSR (0164100) */
#define	WZ_CSR		0	/* control and status */
#define	WZ_ADR		2	/* W5500 offset address of the next frame */
#define	WZ_CTL		4	/* written: opens a frame (BSB, RWB) */
#define	WZ_DAT		6	/* data: two bytes, the first in <7:0> */
#define	WZ_DATB		8	/* data: one byte, in <7:0> */
#define	WZ_NREGS	10

/* WZ_CSR */
#define	WZ_RDY		0200	/* no SPI transfer under way */
#define	WZ_IE		0100	/* interrupt enable */
#define	WZ_INT		0040	/* the W5500's INTn is low */
#define	WZ_FRC		0020	/* write 1: an interrupt now, if IE */
#define	WZ_ARM		0004	/* the interrupt is armed; write 1 to arm */
#define	WZ_OPEN		0001	/* a frame is open; write 0 to close it */

/* WZ_CTL: the W5500's control byte */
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

/*
 * SIOCGIFGENERIC with ifr_data pointing at a struct wzdiag: the chip's
 * state and the driver's counts (wzstat). Read only.
 */
struct wzdiag {
	uint8_t		wd_phycfgr;	/* PHYCFGR */
	uint8_t		wd_version;	/* VERSIONR (4) */
	uint8_t		wd_phymode;	/* the flags' PHY mode */
	uint8_t		wd_flags;	/* 1 RUNNING, 2 TXBUSY */
	uint8_t		wd_cr;		/* Sn_CR now */
	uint8_t		wd_ir;		/* Sn_IR now */
	uint8_t		wd_sr;		/* Sn_SR now (42: MACRAW) */
	uint8_t		wd_csr;		/* the device's CSR <7:0> */
	uint16_t	wd_txfsr;	/* Sn_TX_FSR now */
	uint16_t	wd_txrd;	/* Sn_TX_RD now */
	uint16_t	wd_txwr;	/* Sn_TX_WR now */
	uint16_t	wd_lastwr;	/* the TX_WR the driver wrote last */
	uint16_t	wd_rxrsr;	/* Sn_RX_RSR now */
	uint16_t	wd_rxrd;	/* Sn_RX_RD now */
	uint32_t	wd_intr;	/* interrupts */
	uint32_t	wd_txtmo;	/* frames given up waiting for SEND_OK */
	uint32_t	wd_rxbad;	/* frames in with a bad length */
	uint32_t	wd_txtime;	/* seconds the frame has been sent */
	uint32_t	wd_nsend;	/* SEND commands */
	uint32_t	wd_nsendok;	/* SEND_OK interrupts */
	uint32_t	wd_nrecv;	/* RECV commands */
	/* at the last frame given up waiting for SEND_OK */
	uint8_t		wd_tcr, wd_tir;	/* Sn_CR, Sn_IR */
	uint16_t	wd_ttxfsr;	/* Sn_TX_FSR */
	uint16_t	wd_ttxrd;	/* Sn_TX_RD */
	uint16_t	wd_ttxwr;	/* Sn_TX_WR */
	uint16_t	wd_tlastwr;	/* the TX_WR the driver wrote */
	uint16_t	wd_crtmo;	/* Sn_CR not cleared after a command */
};

#endif /* _DEV_QBUS_IF_WZREG_H_ */
