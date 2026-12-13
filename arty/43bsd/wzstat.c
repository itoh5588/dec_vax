/*
 * wzstat - the W5500's state on 4.3BSD (if_wz.c): link, speed, duplex,
 * the PHY mode, the socket, the driver's counts, and the send side
 * (SIOCGWZDIAG: socket 0's TX registers, the queue, the last timeout).
 *
 *	wzstat [wz0]
 *
 * cc -O -o wzstat wzstat.c
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */
#include <stdio.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>

/* from /sys/vaxif/if_wzreg.h */
struct wzstat {
	u_char	ws_phycfgr;
	u_char	ws_version;
	u_char	ws_sr;
	u_char	ws_phymode;
	long	ws_intr;
	long	ws_txtmo;
	long	ws_rxbad;
};
#define	SIOCGWZSTAT	_IOWR(i,40, struct ifreq)

/* from /sys/vaxif/if_wzreg.h: the send side (kernels after 12-09) */
struct wzdiag {
	char	wd_name[IFNAMSIZ];
	u_char	wd_cr, wd_ir, wd_sr, wd_flags;
	u_short	wd_txfsr, wd_txrd, wd_txwr, wd_lastwr;
	u_short	wd_rxrsr, wd_rxrd;
	long	wd_sndlen, wd_snddrops, wd_txtime;
	long	wd_nsend, wd_nsendok, wd_nrecv;
	long	wd_tmo;
	u_char	wd_tcr, wd_tir;
	u_short	wd_ttxfsr, wd_ttxrd, wd_ttxwr, wd_tlastwr, wd_crtmo;
};
#define	SIOCGWZDIAG	_IOWR(i,41, struct wzdiag)

char *modes[] = { "auto-negotiation", "10 half (fixed)", "10 full (fixed)",
	"100 half (fixed)", "100 full (fixed)" };

main(argc, argv)
	int argc;
	char **argv;
{
	struct ifreq ifr;
	struct wzstat *ws = (struct wzstat *)&ifr.ifr_addr;
	struct wzdiag wd;
	int s, p;

	strncpy(ifr.ifr_name, argc > 1 ? argv[1] : "wz0", sizeof ifr.ifr_name);
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
		perror("wzstat: socket");
		exit(1);
	}
	if (ioctl(s, SIOCGWZSTAT, (caddr_t)&ifr) < 0) {
		perror("wzstat: SIOCGWZSTAT");
		exit(1);
	}
	p = ws->ws_phycfgr;
	printf("%s: W5500 version %d\n", ifr.ifr_name, ws->ws_version);
	if (p & 1)
		printf("link:    up, %s Mbps, %s duplex\n",
		    (p & 2) ? "100" : "10", (p & 4) ? "full" : "half");
	else
		printf("link:    down\n");
	printf("mode:    %s (PHYCFGR %02x)\n",
	    ws->ws_phymode < 5 ? modes[ws->ws_phymode] : "?", p);
	printf("socket:  SR %02x%s\n", ws->ws_sr,
	    ws->ws_sr == 0x42 ? " (MACRAW)" : "");
	printf("counts:  %ld interrupts, %ld send timeouts, %ld bad lengths\n",
	    ws->ws_intr, ws->ws_txtmo, ws->ws_rxbad);

	bzero((char *)&wd, sizeof wd);
	strncpy(wd.wd_name, ifr.ifr_name, sizeof wd.wd_name);
	if (ioctl(s, SIOCGWZDIAG, (caddr_t)&wd) < 0) {
		printf("send:    (no SIOCGWZDIAG in this kernel)\n");
		exit(0);
	}
	printf("send:    %ld SEND, %ld SEND_OK, %ld RECV; %s, %ld s; ",
	    wd.wd_nsend, wd.wd_nsendok, wd.wd_nrecv,
	    (wd.wd_flags & 2) ? "busy" : "idle", wd.wd_txtime);
	printf("queue %ld, %ld dropped\n", wd.wd_sndlen, wd.wd_snddrops);
	printf("now:     CR %02x IR %02x SR %02x TX_FSR %04x RD %04x WR %04x",
	    wd.wd_cr, wd.wd_ir, wd.wd_sr, wd.wd_txfsr, wd.wd_txrd, wd.wd_txwr);
	printf(" (wrote %04x)\n", wd.wd_lastwr);
	printf("         RX_RSR %04x RX_RD %04x\n", wd.wd_rxrsr, wd.wd_rxrd);
	if (wd.wd_tmo)
		printf("timeout: #%ld: CR %02x IR %02x TX_FSR %04x RD %04x WR %04x (wrote %04x)\n",
		    wd.wd_tmo, wd.wd_tcr, wd.wd_tir, wd.wd_ttxfsr,
		    wd.wd_ttxrd, wd.wd_ttxwr, wd.wd_tlastwr);
	if (wd.wd_crtmo)
		printf("Sn_CR:   %u commands not taken by the chip\n",
		    wd.wd_crtmo);
	exit(0);
}
