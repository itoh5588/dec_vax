/*
 * wzstat - the W5500's state on 4.3BSD (if_wz.c): link, speed, duplex,
 * the PHY mode, the socket, the driver's counts.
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

char *modes[] = { "auto-negotiation", "10 half (fixed)", "10 full (fixed)",
	"100 half (fixed)", "100 full (fixed)" };

main(argc, argv)
	int argc;
	char **argv;
{
	struct ifreq ifr;
	struct wzstat *ws = (struct wzstat *)&ifr.ifr_addr;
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
	exit(0);
}
