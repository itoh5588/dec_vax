/*
 * wzstat - the W5500's state on NetBSD/vax (if_wz.c): link, speed,
 * duplex, the PHY mode, the socket, the driver's counts, the send side
 * and the last timeout (SIOCGIFGENERIC, struct wzdiag).
 *
 *	wzstat [wz0]
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Akio Itoh
 */
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <err.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../sys/dev/qbus/if_wzreg.h"

static const char *modes[] = {
	"auto-negotiation", "10 Mbps half duplex", "10 Mbps full duplex",
	"100 Mbps half duplex", "100 Mbps full duplex"
};

int
main(int argc, char **argv)
{
	const char *name = argc > 1 ? argv[1] : "wz0";
	struct ifreq ifr;
	struct wzdiag d;
	int s, p;

	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		err(1, "socket");
	memset(&ifr, 0, sizeof(ifr));
	memset(&d, 0, sizeof(d));
	strlcpy(ifr.ifr_name, name, sizeof(ifr.ifr_name));
	ifr.ifr_data = (void *)&d;
	if (ioctl(s, SIOCGIFGENERIC, &ifr) < 0)
		err(1, "%s: SIOCGIFGENERIC", name);
	close(s);

	p = d.wd_phycfgr;
	printf("%s: W5500 version %d\n", name, d.wd_version);
	if (p & PHY_LNK)
		printf("link:    up, %s Mbps, %s duplex\n",
		    (p & PHY_SPD) ? "100" : "10", (p & PHY_DPX) ? "full" : "half");
	else
		printf("link:    down\n");
	printf("mode:    %s (PHYCFGR %02x)\n",
	    d.wd_phymode < 5 ? modes[d.wd_phymode] : "?", p);
	printf("socket:  SR %02x%s, CSR %03o\n", d.wd_sr,
	    d.wd_sr == SSR_MACRAW ? " (MACRAW)" : "", d.wd_csr);
	printf("counts:  %u interrupts, %u send timeouts, %u bad lengths\n",
	    d.wd_intr, d.wd_txtmo, d.wd_rxbad);
	printf("send:    %u SEND, %u SEND_OK, %u RECV; %s, %u s\n",
	    d.wd_nsend, d.wd_nsendok, d.wd_nrecv,
	    (d.wd_flags & 2) ? "busy" : "idle", d.wd_txtime);
	printf("now:     CR %02x IR %02x SR %02x TX_FSR %04x RD %04x WR %04x"
	    " (wrote %04x)\n", d.wd_cr, d.wd_ir, d.wd_sr, d.wd_txfsr,
	    d.wd_txrd, d.wd_txwr, d.wd_lastwr);
	printf("         RX_RSR %04x RX_RD %04x\n", d.wd_rxrsr, d.wd_rxrd);
	if (d.wd_txtmo)
		printf("timeout: #%u: CR %02x IR %02x TX_FSR %04x RD %04x"
		    " WR %04x (wrote %04x)\n", d.wd_txtmo, d.wd_tcr, d.wd_tir,
		    d.wd_ttxfsr, d.wd_ttxrd, d.wd_ttxwr, d.wd_tlastwr);
	if (d.wd_crtmo)
		printf("Sn_CR:   %u commands not taken by the chip\n",
		    d.wd_crtmo);
	return 0;
}
