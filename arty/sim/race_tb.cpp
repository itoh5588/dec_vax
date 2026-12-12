// race_tb.cpp - the DZ11 and WZ both ask on BR5 (Verilator, sim/race_top.v).
//
// The CPU's side is SBI transfers to the real vax_uba: the CR, the devices'
// registers on the Unibus, BRRVR 5 for the vector. INTn is driven here (no
// W5500). Case A: WZ alone. Case B: the DZ11's transmit interrupt and WZ
// at once: BRRVR 5 must give 304 and then 340. 2026-12-10 on the board:
// WZ took the grant in the clock after the DZ11 had dropped BR5 (the
// adapter still granting), lost its vector and never asked again.
//
// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 Akio Itoh
#include "Vrace_top.h"
#include "verilated.h"
#include <cstdio>
#include <cstdint>
static Vrace_top *t; static uint64_t cyc;
static int wz_bg_seen, wz_intr_n, dz_intr_n;
static void step() {
	t->clk = 0; t->eval();
	t->clk = 1; t->eval(); cyc++;
	if (t->o_dzintr) dz_intr_n++;
	if (t->o_wzintr) { wz_intr_n++; printf("  cyc %llu: WZ takes a grant (ub_intr), bg=%x dz_br=%x\n",
		(unsigned long long)cyc, t->o_bg, t->o_dzbr); }
}
static void run(int n) { while (n--) step(); }
static const uint32_t UREG = 0x8001800;          // UBA registers, TR 3
static uint32_t sbi(int fn, uint32_t adr, int msk, uint32_t wd, int *err) {
	for (int tries = 0; tries < 100000; tries++) {
		t->sbi_cmd = 1; t->sbi_fn = fn; t->sbi_adr = adr; t->sbi_msk = msk; t->sbi_wdat = wd;
		for (int n = 0; n < 20000; n++) {
			t->clk = 0; t->eval();
			int ack = t->nx_ack, er = t->nx_err, bz = t->nx_busy; uint32_t rd = t->nx_rdat;
			t->clk = 1; t->eval(); cyc++;
			if (t->o_dzintr) dz_intr_n++;
			if (t->o_wzintr) { wz_intr_n++; printf("  cyc %llu: WZ takes a grant (ub_intr), bg=%x dz_br=%x\n",
				(unsigned long long)cyc, t->o_bg, t->o_dzbr); }
			if (ack || er) { t->sbi_cmd = 0; if (err) *err = er; run(2); return ack ? (t->nx_rdat) : 0; }
			if (bz) break;
			(void)rd;
		}
		t->sbi_cmd = 0; run(4);
	}
	printf("SBI: no confirmation\n"); return 0;
}
static uint32_t rreg(int r) { int e = 0; uint32_t v = sbi(1, UREG + r, 0xF, 0, &e); return v; }
static void wreg(int r, uint32_t v) { sbi(2, UREG + r, 0xF, v, 0); }
static uint32_t uadr(uint32_t ua) { return 0x8000000 | 0x40000 | (ua >> 2); }
static void uw(uint32_t ua, uint16_t v) {
	int hi = ua & 2;
	sbi(2, uadr(ua), hi ? 0xC : 0x3, hi ? (uint32_t)v << 16 : v, 0);
	run(400);                                     // let the Unibus write finish
}
static uint16_t ur(uint32_t ua) {
	int hi = ua & 2;
	uint32_t v = sbi(1, uadr(ua), hi ? 0xC : 0x3, 0, 0);
	return hi ? v >> 16 : v & 0xffff;
}
static const uint32_t DZCSR = 0760100, DZTCR = 0760104, WZCSR = 0764100;
int main(int argc, char **argv) {
	Verilated::commandArgs(argc, argv);
	t = new Vrace_top;
	t->int_n = 1; t->rst = 1; run(20); t->rst = 0; run(200);
	wreg(1, 0x60);                                 // CR: IFS, BRIE
	printf("CR %08x CNFGR %08x\n", rreg(1), rreg(0));

	// case A: only WZ asks
	printf("case A: WZ alone\n");
	t->int_n = 0; uw(WZCSR, 0104); run(100);
	printf("  WZCSR %03o br %x\n", ur(WZCSR), t->o_br);
	uint32_t v = rreg(0xD);
	printf("  BRRVR5 = %08x (vector %03o)\n", v, v & 0xffff);
	int fails = ((v & 0xffff) != 0340);
	t->int_n = 1; run(100); uw(WZCSR, 0); run(100);

	// case B: DZ (transmit) and WZ both ask before the CPU reads BRRVR 5
	printf("case B: DZ and WZ together\n");
	uw(DZTCR, 0x0001);                             // line 0 enabled
	t->int_n = 0; uw(WZCSR, 0104); run(100);
	uw(DZCSR, 0x4020);                             // TIE, MSE: TRDY -> transmit interrupt
	run(200);
	printf("  br %x dz_br %x wz_br %x, WZCSR %03o\n", t->o_br, t->o_dzbr, t->o_wzbr, ur(WZCSR));
	v = rreg(0xD);
	fails += ((v & 0xffff) != 0304);
	printf("  BRRVR5 #1 = %08x (vector %03o)\n", v, v & 0xffff);
	run(200);
	uint16_t c = ur(WZCSR);
	printf("  after: WZCSR %03o (IE %d INT %d ARM %d), wz_br %x, INTn %s\n", c,
	       (c >> 6) & 1, (c >> 5) & 1, (c >> 2) & 1, t->o_wzbr, t->int_n ? "high" : "low");
	v = rreg(0xD);
	printf("  BRRVR5 #2 = %08x (vector %03o)\n", v, v & 0xffff);
	printf("grants taken: DZ %d, WZ %d\n", dz_intr_n, wz_intr_n);
	int lost = ((v & 0xffff) != 0340);
	fails += lost + (wz_intr_n != 2) + (dz_intr_n != 1);
	printf(lost ? "WZ interrupt LOST (INTn low, nothing asks)\n" : "WZ interrupt delivered\n");
	printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
	delete t; return fails != 0;
}
