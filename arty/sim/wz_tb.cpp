// wz_tb.cpp - a unit bench for rtl/arty_wz.v (Verilator).
//
// Models: the CPU's register cycles on the Unibus and its interrupt
// grants, and a WIZnet W5500 on SPI (sim/w5500_model.h: registers,
// socket 0 MACRAW, interrupts). The test drives WZ as if_wz.c will: the
// probe, the chip's reset and setup, a frame out, frames in, and checks
// the interrupt's arming and how long slave sync waits.
//
// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 Akio Itoh

#include "Varty_wz.h"
#include "verilated.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include "w5500_model.h"

static Varty_wz *t;
static uint64_t cyc;
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static W5500 w;
static uint8_t miso;
static int intr_count;

static void step() {
	t->clk = 0; t->eval();
	w.tick(t->spi_cs_n, t->spi_sck, t->spi_mosi, miso);
	t->spi_miso = miso;
	t->spi_int_n = w.intn();
	// the CPU takes BR5 whenever it comes
	if ((t->ub_br & 2) && !t->ub_bg) t->ub_bg = 2;
	if (t->ub_intr) {
		intr_count++;
		CHECK(t->ub_vec == 0340, "vector %o", t->ub_vec);
		t->ub_bg = 0;
	}
	if (!(t->ub_br & 2)) t->ub_bg = 0;
	t->clk = 1; t->eval();
	cyc++;
}
static void run(int n) { while (n--) step(); }

// a CPU register cycle; the longest wait for slave sync is kept
static int ssyn_max;
static uint16_t ucycle(uint32_t a, int c, uint16_t d) {
	t->ub_a = a; t->ub_c = c; t->ub_d = d;
	run(3);
	t->ub_msyn = 1;
	int n = 0;
	while (!t->ub_ssyn) { step(); if (++n > 2000) { CHECK(0, "no SSYN at %o", a); break; } }
	if (n > ssyn_max) ssyn_max = n;
	uint16_t v = t->ub_rd;
	t->ub_msyn = 0;
	while (t->ub_ssyn) step();
	run(2);
	return v;
}

static const uint32_t CSR = 0764100, ADR = CSR + 2, CTL = CSR + 4, DAT = CSR + 6, DATB = CSR + 010;
static const int DATI = 0, DATO = 2, DATOB = 3;
static int ie;                    // IE as the driver has it

static void wcsr(uint16_t v) { ucycle(CSR, DATO, v); }
static uint16_t rcsr() { return ucycle(CSR, DATI, 0); }

// W5500 blocks
static const int B_COM = 0, B_S0 = 1, B_TX0 = 2, B_RX0 = 3;
static void wopen(uint16_t a, int bsb, int wr) {
	ucycle(ADR, DATO, a);
	ucycle(CTL, DATO, (bsb << 3) | (wr ? 4 : 0));
}
static void wclose() { wcsr(ie ? 0100 : 0); }
static uint8_t r8(int bsb, uint16_t a) {
	wopen(a, bsb, 0);
	uint8_t v = ucycle(DATB, DATI, 0);
	wclose();
	return v;
}
static void w8(int bsb, uint16_t a, uint8_t v) {
	wopen(a, bsb, 1);
	ucycle(DATB, DATO, v);
	wclose();
}
// 16-bit registers are big-endian: a word read gives the high byte in <7:0>
static uint16_t r16(int bsb, uint16_t a) {
	wopen(a, bsb, 0);
	uint16_t v = ucycle(DAT, DATI, 0);
	wclose();
	return (uint16_t)((v & 0xFF) << 8 | v >> 8);
}
static void w16(int bsb, uint16_t a, uint16_t v) {
	wopen(a, bsb, 1);
	ucycle(DAT, DATO, (uint16_t)((v >> 8) | (v & 0xFF) << 8));
	wclose();
}
// a block of bytes, as the driver copies a frame: words, and a last byte
static void wblock(int bsb, uint16_t a, const uint8_t *p, int n) {
	wopen(a, bsb, 1);
	int i = 0;
	for (; i + 1 < n; i += 2) ucycle(DAT, DATO, p[i] | p[i + 1] << 8);
	if (i < n) ucycle(DATB, DATO, p[i]);
	wclose();
}
static void rblock(int bsb, uint16_t a, uint8_t *p, int n) {
	wopen(a, bsb, 0);
	int i = 0;
	for (; i + 1 < n; i += 2) { uint16_t v = ucycle(DAT, DATI, 0); p[i] = v; p[i + 1] = v >> 8; }
	if (i < n) p[i] = ucycle(DATB, DATI, 0);
	wclose();
}

static bool wait_intr(int before, const char *what, int lim = 20000) {
	int n = 0;
	while (intr_count == before) { step(); if (++n > lim) { CHECK(0, "%s: no interrupt", what); return false; } }
	return true;
}

static std::vector<uint8_t> frame(int len, uint8_t seed) {
	std::vector<uint8_t> f(len);
	for (int i = 0; i < len; i++) f[i] = (uint8_t)(seed + i * 7);
	return f;
}

// the receive side of the interrupt routine: every frame waiting
static std::vector<std::vector<uint8_t>> got;
static void receive_all() {
	uint16_t rsr;
	while ((rsr = r16(B_S0, 0x26)) != 0) {
		uint16_t rd = r16(B_S0, 0x28);
		uint8_t hdr[2];
		rblock(B_RX0, rd, hdr, 2);
		int len = (hdr[0] << 8 | hdr[1]) - 2;
		std::vector<uint8_t> f(len);
		rblock(B_RX0, rd + 2, f.data(), len);
		got.push_back(f);
		w16(B_S0, 0x28, rd + 2 + len);
		w8(B_S0, 0x01, 0x40);         // RECV
	}
}

int main(int argc, char **argv) {
	Verilated::commandArgs(argc, argv);
	t = new Varty_wz;
	t->spi_int_n = 1;
	t->rst = 1; run(10); t->rst = 0; run(10);

	// after reset: RDY, nothing else
	CHECK(rcsr() == 0200, "csr after reset %o", rcsr());

	// the probe: IE and FRC give one interrupt with the vector
	int n0 = intr_count;
	wcsr(0120);
	run(50);
	CHECK(intr_count == n0 + 1, "probe: %d interrupts", intr_count - n0);
	wcsr(0);
	run(50);
	CHECK(intr_count == n0 + 1, "probe: interrupts after IE off");

	// outside a frame: data reads 0, at once
	CHECK(ucycle(DAT, DATI, 0) == 0, "data outside a frame");

	// VERSIONR, by byte and as a word (VERSIONR then 0x3A)
	CHECK(r8(B_COM, 0x39) == 0x04, "VERSIONR %02x", r8(B_COM, 0x39));
	CHECK((r16(B_COM, 0x39) >> 8) == 0x04, "VERSIONR by word");

	// MR.RST, then MR until RST is clear
	w8(B_COM, 0x00, 0x80);
	int polls = 0;
	while (r8(B_COM, 0x00) & 0x80) { if (++polls > 100) { CHECK(0, "MR.RST stays"); break; } }
	CHECK(polls > 0, "MR.RST: the model's reset time not seen");

	// the station address, by words; read back by bytes
	static const uint8_t mac[6] = { 0x08, 0x00, 0x2B, 0x00, 0x4E, 0x01 };
	wblock(B_COM, 0x09, mac, 6);
	for (int i = 0; i < 6; i++) CHECK(r8(B_COM, 0x09 + i) == mac[i], "SHAR[%d] %02x", i, r8(B_COM, 0x09 + i));
	CHECK(memcmp(&w.com[9], mac, 6) == 0, "SHAR in the chip");

	// a WZCTL write while a frame is open starts a new frame
	wopen(0x09, B_COM, 0);
	ucycle(ADR, DATO, 0x39);
	ucycle(CTL, DATO, 0);
	CHECK(ucycle(DATB, DATI, 0) == 0x04, "reopen: VERSIONR");
	wclose();
	CHECK(t->spi_cs_n == 1, "SCSn after close");

	// socket 0: 16 KB each way, MACRAW, open; interrupts for SEND_OK, RECV
	for (int s = 1; s < 8; s++) {
		w8((s << 2) | 1, 0x1E, 0);
		w8((s << 2) | 1, 0x1F, 0);
	}
	w8(B_S0, 0x1E, 16);
	w8(B_S0, 0x1F, 16);
	w8(B_S0, 0x00, 0x04);
	w8(B_S0, 0x01, 0x01);
	CHECK(r8(B_S0, 0x03) == 0x42, "S0_SR %02x", r8(B_S0, 0x03));
	w8(B_S0, 0x2C, 0x14);
	w8(B_COM, 0x18, 0x01);
	ie = 1;
	wcsr(0100);
	run(50);
	CHECK(rcsr() == 0304, "csr with IE on %o", rcsr());
	int nset = intr_count;

	// a frame out, odd length
	std::vector<uint8_t> tf = frame(61, 0x30);
	uint16_t wr = r16(B_S0, 0x24);
	wblock(B_TX0, wr, tf.data(), tf.size());
	w16(B_S0, 0x24, wr + tf.size());
	w8(B_S0, 0x01, 0x20);              // SEND
	if (wait_intr(nset, "SEND_OK")) {
		CHECK(rcsr() & 040, "SEND_OK: INT");
		uint8_t ir = r8(B_S0, 0x02);
		CHECK(ir == 0x10, "S0_IR %02x after SEND", ir);
		w8(B_S0, 0x02, ir);
		CHECK(!(rcsr() & 040), "INT after the clear");
		wcsr(0104);
	}
	CHECK(w.sent.size() == 1 && w.sent[0] == tf, "frame out: %zu sent", w.sent.size());

	// two frames in before the routine runs: one interrupt; the routine
	// takes both
	int n1 = intr_count;
	std::vector<uint8_t> rf1 = frame(60, 0x11), rf2 = frame(75, 0x55);
	w.inject(rf1);
	w.inject(rf2);
	if (wait_intr(n1, "RECV")) {
		run(200);
		CHECK(intr_count == n1 + 1, "RECV: %d interrupts before the clear", intr_count - n1);
		receive_all();
		uint8_t ir = r8(B_S0, 0x02);
		CHECK(ir == 0x04, "S0_IR %02x after RECV", ir);
		w8(B_S0, 0x02, ir);
		wcsr(0104);
		run(200);
		CHECK(intr_count == n1 + 1, "RECV: interrupts after the clear");
	}
	CHECK(got.size() == 2 && got[0] == rf1 && got[1] == rf2, "frames in: %zu", got.size());

	// arming: after the grant no new interrupt while INTn stays low; the
	// IE write at the end of the routine gives one at once if it is still low
	int n2 = intr_count;
	w.inject(frame(64, 0x77));
	if (wait_intr(n2, "arming")) {
		run(500);
		CHECK(intr_count == n2 + 1, "arming: %d interrupts, not armed", intr_count - n2);
		CHECK(!(rcsr() & 4), "arming: ARM after the grant");
		wclose();                          // IE alone: not armed
		run(200);
		CHECK(intr_count == n2 + 1, "arming: an IE write armed it");
		wcsr(0104);                        // still pending: again
		run(50);
		CHECK(intr_count == n2 + 2, "arming: %d interrupts after the IE write", intr_count - n2);
		got.clear();
		receive_all();
		w8(B_S0, 0x02, 0x04);
		wcsr(0104);
		run(50);
		CHECK(intr_count == n2 + 2, "arming: interrupts after the clear");
		CHECK(got.size() == 1, "arming: frames %zu", got.size());
	}

	// INIT: IE and OPEN off, SCSn high
	wopen(0x39, B_COM, 0);
	t->ub_init = 1; run(5); t->ub_init = 0; run(5);
	ie = 0;
	CHECK(rcsr() == 0200, "csr after INIT %o", rcsr());
	CHECK(t->spi_cs_n == 1, "SCSn after INIT");

	// slave sync within the adapter's 12.8 us (512 clocks at 40 MHz)
	printf("longest wait for SSYN: %d clocks\n", ssyn_max);
	CHECK(ssyn_max < 400, "SSYN wait %d clocks", ssyn_max);

	printf("%s (%llu clocks)\n", fails ? "FAIL" : "PASS", (unsigned long long)cyc);
	delete t;
	return fails ? 1 : 0;
}
