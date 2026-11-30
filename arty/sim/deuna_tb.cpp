// deuna_tb.cpp - a unit bench for rtl/arty_deuna.v (Verilator).
//
// Models: VAX memory behind the Unibus (the UBA's DMA side: NPR/NPG,
// DATI/DATO/DATOB), the CPU's register cycles and interrupt grants, and a
// WIZnet W5500 on SPI (registers, socket 0 MACRAW: SEND, RECV, 16 KB
// buffers). The test drives the DEUNA as 4.3BSD's if_de.c does, then
// sends and receives frames and checks them.
//
// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 Akio Itoh

#include "Varty_deuna.h"
#include "verilated.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <deque>

static Varty_deuna *t;
static uint64_t cyc;
static int fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

// ------------------------------------------------------------ VAX memory
static uint8_t vm[1 << 18];
static uint16_t rdw(uint32_t a) { return vm[a] | (vm[a + 1] << 8); }
static void wrw(uint32_t a, uint16_t v) { vm[a] = v; vm[a + 1] = v >> 8; }

// the DMA side: NPG some clocks after NPR; slave sync some clocks after MSYN
static int npg_t, ssyn_t;
static void unibus_dma() {
	if (t->dv_npr && !t->dv_npg) { if (++npg_t > 5) { t->dv_npg = 1; npg_t = 0; } }
	if (!t->dv_npr && !t->dv_msyn) t->dv_npg = 0;
	if (t->dv_msyn && !t->dv_ssyn) {
		if (++ssyn_t > 8) {
			uint32_t a = t->dv_a;
			switch (t->dv_c) {
			case 0: case 1: t->dv_rd = rdw(a & ~1u); break;
			case 2: wrw(a & ~1u, t->dv_d); break;
			case 3: vm[a] = (a & 1) ? (t->dv_d >> 8) : (t->dv_d & 0xFF); break;
			}
			t->dv_ssyn = 1; ssyn_t = 0;
		}
	}
	if (!t->dv_msyn) t->dv_ssyn = 0;
}

// ------------------------------------------------------------ W5500
struct W5500 {
	uint8_t com[0x40];
	uint8_t sreg[8][0x30];
	uint8_t txb[16384], rxb[16384];
	// SPI
	int cs_prev = 1, sck_prev = 0;
	int nbit = 0, nbyte = 0;
	uint8_t in = 0, out = 0;
	uint16_t addr = 0;
	uint8_t ctl = 0;
	std::vector<std::vector<uint8_t>> sent;
	uint16_t g16(int s, int r) { return (sreg[s][r] << 8) | sreg[s][r + 1]; }
	void p16(int s, int r, uint16_t v) { sreg[s][r] = v >> 8; sreg[s][r + 1] = v; }
	W5500() {
		memset(com, 0, sizeof com); memset(sreg, 0, sizeof sreg);
		for (int s = 0; s < 8; s++) { sreg[s][0x1E] = 2; sreg[s][0x1F] = 2; }
		com[0x39] = 0x04;    // VERSIONR
	}
	uint8_t rd(uint16_t a, uint8_t c) {
		int bsb = c >> 3;
		if (bsb == 0) return a < 0x40 ? com[a] : 0;
		int s = (bsb - 1) >> 2, k = (bsb - 1) & 3;
		if (k == 0) {
			if (a == 0x26 || a == 0x27) {
				uint16_t rsr = (g16(s, 0x2A) - g16(s, 0x28)) & 0x3FFF;   // RX_WR - RX_RD
				return a == 0x26 ? rsr >> 8 : rsr & 0xFF;
			}
			if (a == 0x20 || a == 0x21) {
				uint16_t fsr = 16384 - ((g16(s, 0x24) - g16(s, 0x22)) & 0x3FFF);
				return a == 0x20 ? fsr >> 8 : fsr & 0xFF;
			}
			return a < 0x30 ? sreg[s][a] : 0;
		}
		if (s == 0 && k == 1) return txb[a & 0x3FFF];
		if (s == 0 && k == 2) return rxb[a & 0x3FFF];   // (BSB 3)
		return 0;
	}
	void wr(uint16_t a, uint8_t c, uint8_t v) {
		int bsb = c >> 3;
		if (bsb == 0) {
			if (a == 0 && (v & 0x80)) { memset(sreg, 0, sizeof sreg);
				for (int s = 0; s < 8; s++) { sreg[s][0x1E] = 2; sreg[s][0x1F] = 2; } return; }
			if (a < 0x40) com[a] = v;
			return;
		}
		int s = (bsb - 1) >> 2, k = (bsb - 1) & 3;
		if (k == 0) {
			if (a == 0x01) { command(s, v); return; }
			if (a == 0x02) { sreg[s][2] &= ~v; return; }
			if (a < 0x30) sreg[s][a] = v;
			return;
		}
		if (s == 0 && k == 1) txb[a & 0x3FFF] = v;
	}
	void command(int s, uint8_t v) {
		if (v == 0x01 && (sreg[s][0] & 0x0F) == 0x04) sreg[s][3] = 0x42;
		if (v == 0x20) {
			uint16_t r = g16(s, 0x22), w = g16(s, 0x24);
			std::vector<uint8_t> f;
			for (uint16_t i = r; i != w; i++) f.push_back(txb[i & 0x3FFF]);
			sent.push_back(f);
			p16(s, 0x22, w);
			sreg[s][2] |= 0x10;      // SEND_OK
		}
		// RECV: the read pointer is already moved; nothing to do
	}
	void inject(const std::vector<uint8_t> &f) {
		uint16_t w = g16(0, 0x2A);
		uint16_t n = f.size() + 2;
		rxb[w & 0x3FFF] = n >> 8; rxb[(w + 1) & 0x3FFF] = n;
		for (size_t i = 0; i < f.size(); i++) rxb[(w + 2 + i) & 0x3FFF] = f[i];
		p16(0, 0x2A, w + n);
	}
	// one clock of the SPI pins
	void tick(int cs, int sck, int mosi, uint8_t &miso) {
		if (cs) { cs_prev = 1; sck_prev = sck; return; }
		if (cs_prev) { nbit = 0; nbyte = 0; out = 0; miso = 0; }
		cs_prev = 0;
		if (sck && !sck_prev) {              // rising: take MOSI
			in = (in << 1) | (mosi & 1);
			if (++nbit == 8) {
				nbit = 0;
				if (nbyte == 0) addr = in << 8;
				else if (nbyte == 1) addr |= in;
				else if (nbyte == 2) ctl = in;
				else if (ctl & 4) { wr(addr, ctl, in); addr++; }
				else addr++;
				nbyte++;
				if (nbyte >= 3 && !(ctl & 4)) out = rd(addr, ctl);
				else out = 0;
			}
		}
		if (!sck && sck_prev) {              // falling: the next bit out
			miso = (out >> (7 - nbit)) & 1;
		}
		sck_prev = sck;
	}
} w;

static uint8_t miso;

// ------------------------------------------------------------ clock
static int intr_count;
static void step() {
	t->clk = 0; t->eval();
	unibus_dma();
	w.tick(t->spi_cs_n, t->spi_sck, t->spi_mosi, miso);
	t->spi_miso = miso;
	// interrupts: grant BR5 when it is asked for
	if ((t->ub_br & 2) && !t->ub_bg) t->ub_bg = 2;
	if (t->ub_intr) {
		intr_count++;
		CHECK(t->ub_vec == 0120, "vector %o", t->ub_vec);
		t->ub_bg = 0;
	}
	if (!(t->ub_br & 2)) t->ub_bg = 0;
	t->clk = 1; t->eval();
	cyc++;
}
static void run(int n) { while (n--) step(); }

// a CPU register cycle (the bus is not the device's)
static uint16_t ucycle(uint32_t a, int c, uint16_t d) {
	while (t->dv_npg) step();
	t->ub_a = a; t->ub_c = c; t->ub_d = d;
	run(3);
	t->ub_msyn = 1;
	int n = 0;
	while (!t->ub_ssyn) { step(); if (++n > 1000) { CHECK(0, "no SSYN at %o", a); break; } }
	uint16_t v = t->ub_rd;
	t->ub_msyn = 0;
	while (t->ub_ssyn) step();
	return v;
}
static const uint32_t CSR = 0774510;
static uint16_t rd0() { return ucycle(CSR, 0, 0); }
static void wlow(uint16_t v) { ucycle(CSR, 3, v & 0xFF); }          // DATOB, even
static void whigh(uint16_t v) { ucycle(CSR + 1, 3, v & 0xFF00); }   // DATOB, odd

// wait for INTR, then clear the bits as deintr does; returns PCSR0
static uint16_t dewait(const char *what, int lim = 2000000) {
	int n = 0;
	uint16_t v;
	while (!((v = rd0()) & 0x80)) { run(20); if ((n += 20) > lim) { CHECK(0, "%s: no INTR", what); return v; } }
	whigh(v);
	return v;
}

// ------------------------------------------------------------ the test
static const uint32_t PCBB = 0x1000, UDBB = 0x1100, TDRB = 0x2000, RDRB = 0x2100;
static const int NXMT = 3, NRCV = 7, ELEN = 5;     // words, as if_de.c
static uint32_t txbuf(int i) { return 0x3000 + i * 0x600; }
static uint32_t rxbuf(int i) { return 0x6000 + i * 0x600; }
static int xfree, rxidx;
static int inte_on;   // INTE as the driver has it

static void pcb_cmd(uint16_t fc, uint16_t w1 = 0, uint16_t w2 = 0, uint16_t w3 = 0, const char *what = "cmd") {
	wrw(PCBB, fc); wrw(PCBB + 2, w1); wrw(PCBB + 4, w2); wrw(PCBB + 6, w3);
	whigh(rd0());                         // nothing pending
	wlow((inte_on ? 0x40 : 0) | 2);       // GETCMD
	uint16_t v = dewait(what);
	CHECK(!(v & 0x4000), "%s: PCEI (pcsr0 %04x)", what, v);
}

// wait until the transmit entry before xfree is the driver's again
static void txwait(int, const char *what) {
	uint32_t d = TDRB + ((xfree + NXMT - 1) % NXMT) * ELEN * 2;
	int n = 0;
	while (rdw(d + 4) & 0x8000) { run(100); if ((n += 100) > 3000000) { CHECK(0, "%s: not sent", what); return; } }
	uint16_t v = rd0(); whigh(v);
}

static uint32_t crc32(const uint8_t *p, size_t n) {
	uint32_t c = 0xFFFFFFFF;
	for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320 : c >> 1; }
	return ~c;
}

static const uint8_t MYMAC[6] = {0x08, 0x00, 0x2B, 0x00, 0x4E, 0x01};

static std::vector<uint8_t> frame(const uint8_t *dst, const uint8_t *src, uint16_t type, int len) {
	std::vector<uint8_t> f(len);
	memcpy(&f[0], dst, 6); memcpy(&f[6], src, 6);
	f[12] = type >> 8; f[13] = type;
	for (int i = 14; i < len; i++) f[i] = i * 7 + 3;
	return f;
}

static void send(const std::vector<uint8_t> &f, int pieces = 1) {
	size_t off = 0;
	for (int k = 0; k < pieces; k++) {
		size_t n = (k == pieces - 1) ? f.size() - off : f.size() / pieces;
		uint32_t d = TDRB + xfree * ELEN * 2, b = txbuf(xfree);
		memcpy(&vm[b], &f[off], n);
		wrw(d, n); wrw(d + 2, b & 0xFFFF);
		wrw(d + 4, ((b >> 16) & 3) | ((k == 0) ? 0x0200 : 0) | ((k == pieces - 1) ? 0x0100 : 0) | 0x8000);
		wrw(d + 6, 0);
		off += n;
		xfree = (xfree + 1) % NXMT;
	}
	wlow(0x40 | 8);                       // PDMD
}

int main(int argc, char **argv) {
	Verilated::commandArgs(argc, argv);
	t = new Varty_deuna;
	t->rst = 1; run(10); t->rst = 0;

	// the W5500 setup (1.6 ms + 1 ms)
	run(200000);
	CHECK(t->w_ready, "W5500 not set up");
	CHECK(w.sreg[0][3] == 0x42, "socket 0 not MACRAW (SR %02x)", w.sreg[0][3]);
	CHECK(w.sreg[0][0x1E] == 16 && w.sreg[0][0x1F] == 16 && w.sreg[1][0x1E] == 0, "buffer sizes");

	// deprobe: RSET, INTR
	ucycle(CSR, 2, 0x20);
	dewait("reset");
	CHECK(ucycle(CSR + 2, 0, 0) == 2, "PCSR1 not READY");

	// deattach: GETPCBB, read physical address
	ucycle(CSR + 4, 2, PCBB & 0xFFFF); ucycle(CSR + 6, 2, PCBB >> 16);
	wlow(1); dewait("getpcbb");
	pcb_cmd(0x04, 0, 0, 0, "rdphyad");
	CHECK(!memcmp(&vm[PCBB + 2], MYMAC, 6), "address %02x:%02x:..:%02x", vm[PCBB + 2], vm[PCBB + 3], vm[PCBB + 7]);

	// deinit: the rings, the mode
	for (int i = 0; i < NXMT; i++) { uint32_t d = TDRB + i * ELEN * 2; wrw(d + 2, txbuf(i)); wrw(d + 4, 0); }
	for (int i = 0; i < NRCV; i++) { uint32_t d = RDRB + i * ELEN * 2;
		wrw(d, 1520); wrw(d + 2, rxbuf(i)); wrw(d + 4, 0x8000); wrw(d + 6, 0); }
	wrw(UDBB, TDRB); wrw(UDBB + 2, (ELEN << 8)); wrw(UDBB + 4, NXMT);
	wrw(UDBB + 6, RDRB); wrw(UDBB + 8, (ELEN << 8)); wrw(UDBB + 10, NRCV);
	pcb_cmd(0x09, UDBB, 0, 0, "wtring");
	pcb_cmd(0x0D, 0x1001, 0, 0, "wtmode");       // TPAD|HDX
	wlow(0x40); dewait("inte"); inte_on = 1;    // the interlock
	wlow(0x40 | 4); dewait("start");
	CHECK(ucycle(CSR + 2, 0, 0) == 3, "PCSR1 not RUNNING");

	// ---- transmit: a 42-byte ARP request (a runt: padded to 60)
	static const uint8_t BC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
	static const uint8_t JUNK[6] = {1, 2, 3, 4, 5, 6};
	auto f1 = frame(BC, JUNK, 0x0806, 42);
	intr_count = 0;
	send(f1);
	txwait(0, "tx 1");
	CHECK(w.sent.size() == 1, "sent %zu frames", w.sent.size());
	if (w.sent.size() == 1) {
		auto &s = w.sent[0];
		CHECK(s.size() == 60, "length %zu", s.size());
		CHECK(!memcmp(&s[6], MYMAC, 6), "source not ours");
		CHECK(!memcmp(&s[0], BC, 6) && !memcmp(&s[12], &f1[12], 30), "data");
		bool z = true; for (int i = 42; i < 60; i++) z = z && !s[i];
		CHECK(z, "padding not zero");
	}
	uint16_t fl = rdw(TDRB + 4);
	CHECK(!(fl & 0x8000), "tx entry still owned (%04x)", fl);
	CHECK(fl & 0x2000, "no MTCH on a broadcast (%04x)", fl);
	CHECK(intr_count >= 1, "no interrupt");

	// ---- transmit, chained: 3 pieces, 1000 bytes, to someone
	static const uint8_t PEER[6] = {0x52, 0x55, 0x0A, 0x00, 0x02, 0x02};
	auto f2 = frame(PEER, MYMAC, 0x0800, 1000);
	send(f2, 3);
	txwait(0, "tx 2");
	CHECK(w.sent.size() == 2, "sent %zu frames", w.sent.size());
	if (w.sent.size() == 2) CHECK(w.sent[1] == f2, "chained frame differs (len %zu)", w.sent[1].size());
	CHECK(!(rdw(TDRB + 1 * ELEN * 2 + 4) & 0x2000), "MTCH on a frame not for us");

	// ---- receive: for us (a runt), not for us, broadcast
	auto r1 = frame(MYMAC, PEER, 0x0806, 42);
	auto r2 = frame(JUNK, PEER, 0x0800, 200);
	auto r3 = frame(BC, PEER, 0x0806, 100);
	w.inject(r1); w.inject(r2); w.inject(r3);
	for (int k = 0; k < 2; k++) {
		int n = 0;
		while (rdw(RDRB + rxidx * ELEN * 2 + 4) & 0x8000) { run(100); if ((n += 100) > 3000000) break; }
		uint32_t d = RDRB + rxidx * ELEN * 2;
		uint16_t f = rdw(d + 4), m = rdw(d + 6);
		auto &r = k == 0 ? r1 : r3;
		size_t len = r.size() < 60 ? 60 : r.size();
		std::vector<uint8_t> want(r); want.resize(len, 0);
		uint32_t c = crc32(&want[0], len);
		CHECK(!(f & 0x8000), "rx %d: not done", k);
		CHECK((f & 0x0300) == 0x0300, "rx %d: flags %04x", k, f);
		CHECK((m & 0x0FFF) == len + 4, "rx %d: MLEN %d, want %zu", k, m & 0xFFF, len + 4);
		CHECK(!memcmp(&vm[rxbuf(rxidx)], &want[0], len), "rx %d: data", k);
		uint32_t got = vm[rxbuf(rxidx) + len] | vm[rxbuf(rxidx) + len + 1] << 8 |
		               vm[rxbuf(rxidx) + len + 2] << 16 | (uint32_t)vm[rxbuf(rxidx) + len + 3] << 24;
		CHECK(got == c, "rx %d: CRC %08x, want %08x", k, got, c);
		wrw(d + 4, 0x8000); wrw(d + 6, 0);    // back to the DEUNA
		rxidx = (rxidx + 1) % NRCV;
	}
	run(200000);
	CHECK(rdw(RDRB + rxidx * ELEN * 2 + 4) & 0x8000, "a frame not for us came in");

	// ---- multicast: the list, then a frame to it
	static const uint8_t MC[6] = {0xAB, 0x00, 0x00, 0x04, 0x00, 0x00};
	memcpy(&vm[0x1200], JUNK, 6); memcpy(&vm[0x1206], MC, 6);
	pcb_cmd(0x07, 0x1200, 2 << 8, 0, "wtmulti");
	auto r4 = frame(MC, PEER, 0x6003, 300);
	w.inject(r4);
	{
		int n = 0;
		while (rdw(RDRB + rxidx * ELEN * 2 + 4) & 0x8000) { run(100); if ((n += 100) > 3000000) break; }
		uint32_t d = RDRB + rxidx * ELEN * 2;
		CHECK(!(rdw(d + 4) & 0x8000), "multicast frame: not received (%04x) rx_rd %04x rx_wr %04x",
		      rdw(d + 4), w.g16(0, 0x28), w.g16(0, 0x2A));
		CHECK(!memcmp(&vm[rxbuf(rxidx)], &r4[0], 300), "multicast frame: data (%02x %02x %02x)", vm[rxbuf(rxidx)], vm[rxbuf(rxidx)+1], vm[rxbuf(rxidx)+6]);
		wrw(d + 4, 0x8000);
		rxidx = (rxidx + 1) % NRCV;
	}

	// ---- receive into short buffers: chaining (a ring of 64-byte buffers)
	pcb_cmd(0x0F, 0, 0, 0, "rdstatus");          // (works while running)
	whigh(rd0()); wlow(0x40 | 15); dewait("stop");
	for (int i = 0; i < NRCV; i++) wrw(RDRB + i * ELEN * 2, 64);
	pcb_cmd(0x09, UDBB, 0, 0, "wtring 2");
	wlow(0x40 | 4); dewait("start 2");
	rxidx = 0; xfree = 0;
	auto r5 = frame(MYMAC, PEER, 0x0800, 150);   // 154 with the CRC: 3 buffers
	w.inject(r5);
	{
		int n = 0;
		while (rdw(RDRB + 2 * ELEN * 2 + 4) & 0x8000) { run(100); if ((n += 100) > 3000000) break; }
		std::vector<uint8_t> got;
		for (int i = 0; i < 3; i++) {
			uint32_t d = RDRB + i * ELEN * 2;
			uint16_t f = rdw(d + 4);
			CHECK(!(f & 0x8000), "chain %d not done", i);
			CHECK(((f >> 9) & 1) == (i == 0) && ((f >> 8) & 1) == (i == 2), "chain %d flags %04x", i, f);
			int len = i < 2 ? 64 : 154 - 128;
			got.insert(got.end(), &vm[rxbuf(i)], &vm[rxbuf(i)] + len);
		}
		CHECK(!memcmp(&got[0], &r5[0], 150), "chained data");
		CHECK((rdw(RDRB + 2 * ELEN * 2 + 6) & 0xFFF) == 154, "chained MLEN");
	}

	printf("%s: %d failure(s), %llu clocks, %d interrupts\n", fails ? "FAIL" : "PASS", fails,
	       (unsigned long long)cyc, intr_count);
	delete t;
	return fails ? 1 : 0;
}
