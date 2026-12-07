// w5500_model.h - a model of a WIZnet W5500 on SPI for the benches:
// registers, socket 0 in MACRAW mode (OPEN, SEND, RECV), 16 KB buffers.
// Frames sent go to W5500::sent (and to the on_send hook, if set);
// W5500::inject() puts a received frame in the RX buffer as the chip does
// (a 2-byte length that counts itself, then the frame without its CRC).
// Interrupts: Sn_IR (SEND_OK, RECV), Sn_IMR, SIR and SIMR; intn() is the
// INTn pin (0: an unmasked socket interrupt is pending).
//
// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 Akio Itoh

#ifndef W5500_MODEL_H
#define W5500_MODEL_H

#include <cstdint>
#include <cstring>
#include <vector>
#include <functional>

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
	// after MR.RST the chip stays in reset for a while (the board's took
	// over 1 ms): MR reads 80h and writes are lost; counted in bytes here
	int resetting = 0;
	std::vector<std::vector<uint8_t>> sent;
	std::function<void(const std::vector<uint8_t> &)> on_send;
	uint16_t g16(int s, int r) { return (sreg[s][r] << 8) | sreg[s][r + 1]; }
	void p16(int s, int r, uint16_t v) { sreg[s][r] = v >> 8; sreg[s][r + 1] = v; }
	W5500() {
		memset(com, 0, sizeof com); memset(sreg, 0, sizeof sreg);
		for (int s = 0; s < 8; s++) { sreg[s][0x1E] = 2; sreg[s][0x1F] = 2; }
		com[0x39] = 0x04;    // VERSIONR
	}
	uint8_t rd(uint16_t a, uint8_t c) {
		int bsb = c >> 3;
		if (resetting > 0) { resetting--; return (bsb == 0 && a == 0) ? 0x80 : (bsb == 0 && a == 0x39) ? 0x04 : 0; }
		if (bsb == 0) {
			if (a == 0x17) com[0x17] = sir();
			if (a == 0x2E) return phycfgr();
			return a < 0x40 ? com[a] : 0;
		}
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
		if (resetting > 0) { resetting--; return; }
		if (bsb == 0) {
			if (a == 0 && (v & 0x80)) { memset(sreg, 0, sizeof sreg);
				com[0x16] = 0; com[0x18] = 0;
				for (int s = 0; s < 8; s++) { sreg[s][0x1E] = 2; sreg[s][0x1F] = 2; }
				resetting = 64; return; }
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
			if (on_send) on_send(f);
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
		sreg[0][2] |= 0x04;          // RECV
	}
	uint8_t sir() {
		uint8_t v = 0;
		for (int s = 0; s < 8; s++) if (sreg[s][2] & sreg[s][0x2C]) v |= 1 << s;
		return v;
	}
	int intn() { return (sir() & com[0x18]) ? 0 : 1; }
	// PHYCFGR: out of reset (RST 1) the link is up in the mode written
	// (OPMD 1: OPMDC; auto-negotiation and the pins' default: 100 full);
	// LNK, SPD, DPX in <2:0>
	uint8_t phycfgr() {
		uint8_t v = com[0x2E];
		if (v == 0) v = 0xB8;                // the pins: all capable
		if (!(v & 0x80)) return v & 0xF8;
		static const uint8_t st[8] = { 1, 5, 3, 7, 3, 7, 7, 7 };
		int m = (v & 0x40) ? (v >> 3) & 7 : 7;
		return (v & 0xF8) | st[m];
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
};

#endif
