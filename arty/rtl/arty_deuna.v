//============================================================================
//  arty_deuna.v - a DEUNA (Unibus Ethernet port) on the DW780's Unibus of
//  the r-vax core (vax_core with VAX_UNIBUS), with a WIZnet W5500 on SPI
//  as the Ethernet side (socket 0 in MACRAW mode: raw frames; the W5500
//  adds the CRC on transmit and strips it on receive).
//
//  Enough of the DEUNA for 4.3BSD's de driver and VMS's XEDRIVER (see
//  docs/NIC.md for what they use):
//
//    PCSR0  <15:8> SERI PCEI RXI TXI DNI RCBI FATI USCI, written 1 to
//           clear; <7> INTR (summary), <6> INTE, <5> RSET (reset, reads 0),
//           <3:0> the port command. A write that changes INTE only sets
//           DNI (the DEUNA's interlock); NOOP sets nothing.
//    PCSR1  <6:4> 0 (a DEUNA), <3:0> the state: 2 ready, 3 running, 5 halted
//    PCSR2, PCSR3  the PCB address (<15:1>, <1:0>)
//
//  Port commands: GETPCBB, GETCMD, SELFTEST, START, STOP, HALT, PDMD; BOOT
//  gives PCEI; the others only DNI. GETCMD's functions: NOOP, read default
//  and current physical address, write physical address, read and write
//  the multicast list (10), read and write the ring format, read and write
//  the mode, read status, read counters (zeros); others PCEI.
//
//  The rings are in VAX memory, reached by DMA through the UBA's map.
//  Transmit takes chained buffers (STP .. ENP), pads to 60 bytes and puts
//  our address in as the source, as the DEUNA does; MTCH when the frame is
//  for us (our address, broadcast or the multicast list), so the driver
//  loops it back. Receive takes the frames for us (all with PROM; all
//  multicast with ENAL), pads to 60, appends the CRC, chains buffers
//  (unless DRDC: then one buffer and NCHN if it did not fit); the message
//  length counts the CRC. A frame waits in the W5500 until the ring has a
//  buffer for it.
//
//  Interrupts on BR5 (ub_br[1]), vector VEC, when INTE and a bit of
//  <15:8> comes on.
//
//  SPDX-License-Identifier: BSD-2-Clause
//  Copyright (c) 2026 Akio Itoh
//============================================================================

`default_nettype none

module arty_deuna #(
	parameter [17:0] BASE     = 18'o774510,
	parameter [15:0] VEC      = 16'o120,
	parameter [47:0] MAC      = 48'h01_4E_00_2B_00_08,  // 08-00-2B-00-4E-01 (byte 0 low)
	parameter        SPI_HALF = 2                      // clocks per SCK half: 10 MHz at 40
) (
	input  wire         clk,
	input  wire         rst,

	// the Unibus, device side (vax_uba.v)
	input  wire  [17:0] ub_a,
	input  wire   [1:0] ub_c,
	input  wire  [15:0] ub_d,
	input  wire         ub_msyn,
	output reg          ub_ssyn,
	output reg   [15:0] ub_rd,
	output wire   [3:0] ub_br,
	input  wire   [3:0] ub_bg,
	output reg          ub_intr,
	output wire  [15:0] ub_vec,
	input  wire         ub_init,

	// as DMA master
	output reg          dv_npr,
	input  wire         dv_npg,
	output reg   [17:0] dv_a,
	output reg    [1:0] dv_c,
	output reg   [15:0] dv_d,
	output reg          dv_msyn,
	input  wire         dv_ssyn,
	input  wire  [15:0] dv_rd,

	// the W5500
	output reg          spi_cs_n,
	output reg          spi_sck,
	output reg          spi_mosi,
	input  wire         spi_miso,

	output wire         w_ready,           // the W5500 is set up
	output reg          w_active           // a frame went in or out lately
);

	assign ub_vec = VEC;

	localparam [3:0] ST_READY = 4'd2, ST_RUN = 4'd3, ST_HALT = 4'd5;

	// the buffer: 4 KB; the transmit frame at 0, the receive frame at
	// 2048, the multicast list at 3584
	localparam [11:0] TXB = 12'd0, RXB = 12'd2048, MCB = 12'd3584;

	// W5500 blocks (BSB) and registers
	localparam [4:0] B_COM = 5'b00000, B_S0 = 5'b00001, B_TX = 5'b00010,
	                 B_RX = 5'b00011;
	localparam [15:0] W_MR = 16'h0000, W_PHY = 16'h002E, S_MR = 16'h0000, S_CR = 16'h0001,
	                  S_IR = 16'h0002, S_SR = 16'h0003, S_BUFSZ = 16'h001E,
	                  S_TXWR = 16'h0024, S_RXRSR = 16'h0026, S_RXRD = 16'h0028;

	// PCSR0 <15:8>
	localparam [7:0] I_SERI = 8'h80, I_PCEI = 8'h40, I_RXI = 8'h20,
	                 I_TXI = 8'h10, I_DNI = 8'h08, I_RCBI = 8'h04;

	// ==================================================================
	//  the registers
	// ==================================================================
	reg   [7:0] ints;
	reg         inte;
	reg   [3:0] pcmd;
	reg   [3:0] state;
	reg  [15:0] pcsr2;
	reg   [1:0] pcsr3;
	wire        intr = |ints;

	reg         cmd_req;             // a port command for the engine
	reg         soft_rst;            // one clock: RSET or INIT

	// from the engine, one clock each
	reg   [7:0] ev_int;
	reg   [3:0] ev_state;
	reg         ev_state_we;
	reg         ev_cmd_done;

	reg         ireq;
	assign ub_br = {2'b00, ireq, 1'b0};    // BR5

	wire        sel = ub_msyn && (ub_a[17:3] == BASE[17:3]);
	reg   [2:0] s_t;
	wire  [7:0] ints_ev = ints | ev_int;

	always @(posedge clk) begin
		ub_intr  <= 1'b0;
		soft_rst <= 1'b0;
		if (rst || ub_init) begin
			ints <= I_DNI;                  // the reset is done
			inte <= 1'b0;
			pcmd <= 4'd0;
			state <= ST_READY;
			pcsr2 <= 16'd0;
			pcsr3 <= 2'd0;
			cmd_req <= 1'b0;
			ireq <= 1'b0;
			ub_ssyn <= 1'b0;
			ub_rd <= 16'd0;
			s_t <= 3'd0;
			soft_rst <= 1'b1;
		end else begin
			/* ------------------------------ interrupt, engine events */
			if (!intr || !inte)
				ireq <= 1'b0;
			if (ireq && ub_bg[1]) begin
				ub_intr <= 1'b1;
				ireq    <= 1'b0;
			end
			if (inte && (ev_int & ~ints) != 8'd0)
				ireq <= 1'b1;
			ints <= ints_ev;
			if (ev_state_we) state <= ev_state;
			if (ev_cmd_done) cmd_req <= 1'b0;

			/* --------------------------------------- the registers */
			if (!sel) begin
				ub_ssyn <= 1'b0;
				s_t <= 3'd0;
			end else if (!ub_ssyn) begin
				if (s_t != 3'd4)
					s_t <= s_t + 3'd1;
				else begin
					ub_ssyn <= 1'b1;
					case (ub_a[2:1])
					2'd0: ub_rd <= {ints, intr, inte, 2'b00, pcmd};
					2'd1: ub_rd <= {12'd0, state};
					2'd2: ub_rd <= pcsr2;
					default: ub_rd <= {14'd0, pcsr3};
					endcase
					if (ub_c[1]) case (ub_a[2:1])
					2'd0: begin
						// <15:8> written 1 to clear (a word, or the odd byte)
						if (!ub_c[0] || ub_a[0])
							ints <= ints_ev & ~ub_d[15:8];
						if (!ub_c[0] || !ub_a[0]) begin
							if (ub_d[5]) begin             // RSET
								ints  <= I_DNI;
								inte  <= 1'b0;
								pcmd  <= 4'd0;
								state <= ST_READY;
								cmd_req <= 1'b0;
								ireq  <= 1'b0;
								soft_rst <= 1'b1;
							end else if (ub_d[6] != inte) begin
								// the INTE interlock: DNI, no command
								inte <= ub_d[6];
								ints <= (ints_ev & ~(ub_c[0] ? 8'd0 : ub_d[15:8])) | I_DNI;
								if (ub_d[6]) ireq <= 1'b1;
							end else begin
								pcmd <= ub_d[3:0];
								if (ub_d[3:0] != 4'd0 && !cmd_req)
									cmd_req <= 1'b1;
							end
						end
					end
					2'd2: begin
						if (!ub_c[0] || !ub_a[0]) pcsr2[7:0]  <= {ub_d[7:1], 1'b0};
						if (!ub_c[0] ||  ub_a[0]) pcsr2[15:8] <= ub_d[15:8];
					end
					2'd3: if (!ub_c[0] || !ub_a[0]) pcsr3 <= ub_d[1:0];
					default: ;
					endcase
				end
			end
		end
	end

	// ==================================================================
	//  the buffer: port A for the engine, port B for the SPI side
	// ==================================================================
	reg   [7:0] mem [0:4095];
	reg  [11:0] a_ad;
	reg   [7:0] a_wd;
	reg         a_we;
	reg   [7:0] a_rd;
	reg  [11:0] b_ad;
	reg   [7:0] b_wd;
	reg         b_we;
	reg   [7:0] b_rd;

	always @(posedge clk) begin
		if (a_we) mem[a_ad] <= a_wd;
		a_rd <= mem[a_ad];
	end
	always @(posedge clk) begin
		if (b_we) mem[b_ad] <= b_wd;
		b_rd <= mem[b_ad];
	end

	// ==================================================================
	//  DMA: one Unibus cycle per request, DATI (00), DATO (10) or DATOB
	//  (11). The bus is kept while requests follow closely, 16 at most.
	// ==================================================================
	reg         dma_go;
	reg   [1:0] dma_c;
	reg  [17:0] dma_a;
	reg  [15:0] dma_wd;
	reg         dma_done;
	reg         dma_err;
	reg  [15:0] dma_rdat;

	localparam [2:0] D_IDLE = 3'd0, D_NPR = 3'd1, D_SET = 3'd2, D_SYN = 3'd3,
	                 D_REL = 3'd4, D_FREE = 3'd5;
	reg   [2:0] ds;
	reg   [8:0] dt;
	reg   [3:0] dburst;
	reg         downed;

	always @(posedge clk) begin
		dma_done <= 1'b0;
		if (rst || soft_rst) begin
			ds <= D_IDLE;
			dv_npr <= 1'b0;
			dv_msyn <= 1'b0;
			dv_a <= 18'd0;
			dv_c <= 2'd0;
			dv_d <= 16'd0;
			downed <= 1'b0;
			dma_err <= 1'b0;
			dburst <= 4'd0;
			dt <= 9'd0;
		end else case (ds)
		D_IDLE: begin
			if (dma_go) begin
				dv_a <= dma_a;
				dv_c <= dma_c;
				dv_d <= dma_wd;
				dt <= 9'd0;
				if (downed)
					ds <= D_SET;
				else begin
					dv_npr <= 1'b1;
					ds <= D_NPR;
				end
			end else if (downed) begin
				if (dt == 9'd16) begin       // nothing more: the bus back
					dv_npr <= 1'b0;
					downed <= 1'b0;
					ds <= D_FREE;
				end else
					dt <= dt + 9'd1;
			end
		end
		D_NPR: if (dv_npg) begin
			downed <= 1'b1;
			dburst <= 4'd0;
			dt <= 9'd0;
			ds <= D_SET;
		end
		D_SET: begin
			// address and data 150 ns before MSYN
			if (dt == 9'd6) begin
				dv_msyn <= 1'b1;
				dt <= 9'd0;
				ds <= D_SYN;
			end else
				dt <= dt + 9'd1;
		end
		D_SYN: begin
			if (dv_ssyn) begin
				dv_msyn <= 1'b0;
				dma_rdat <= dv_rd;
				dma_err <= 1'b0;
				ds <= D_REL;
			end else if (dt == 9'd400) begin   // no slave sync in 10 us
				dv_msyn <= 1'b0;
				dma_rdat <= 16'd0;
				dma_err <= 1'b1;
				ds <= D_REL;
			end else
				dt <= dt + 9'd1;
		end
		D_REL: if (!dv_ssyn) begin
			dma_done <= 1'b1;
			dt <= 9'd0;
			dburst <= dburst + 4'd1;
			if (dburst == 4'd15) begin
				dv_npr <= 1'b0;
				downed <= 1'b0;
				ds <= D_FREE;
			end else
				ds <= D_IDLE;
		end
		D_FREE: if (!dv_npg) ds <= D_IDLE;   // the UBA has it back
		default: ds <= D_IDLE;
		endcase
	end

	// ==================================================================
	//  SPI: one W5500 transaction, mode 0: the address, the control byte,
	//  sp_n data bytes. Data out from sp_wd (n <= 2, the high byte first)
	//  or the buffer from sp_bad; data in to sp_rdat (the last two bytes,
	//  big-endian as the W5500's registers) and, with sp_buf, the buffer.
	// ==================================================================
	reg         sp_go;
	reg  [15:0] sp_addr;
	reg   [4:0] sp_bsb;
	reg         sp_wr;
	reg  [10:0] sp_n;
	reg  [15:0] sp_wd;
	reg         sp_buf;
	reg  [11:0] sp_bad;
	reg         sp_done;
	reg  [15:0] sp_rdat;

	localparam [2:0] P_IDLE = 3'd0, P_CS = 3'd1, P_LOAD = 3'd2, P_BIT = 3'd3,
	                 P_NEXT = 3'd4, P_ADV = 3'd5, P_LAT = 3'd6, P_END = 3'd7;
	reg   [2:0] ps;
	reg   [7:0] psh;
	reg   [7:0] prx;
	reg   [2:0] pbit;
	reg   [3:0] pt;
	reg  [11:0] pi;                  // byte index: 0-2 header, then data
	reg  [15:0] pwsh;
	reg         phalf;
	wire [11:0] plast = {1'b0, sp_n} + 12'd2;

	always @(posedge clk) begin
		sp_done <= 1'b0;
		b_we <= 1'b0;
		if (rst || soft_rst) begin
			ps <= P_IDLE;
			spi_cs_n <= 1'b1;
			spi_sck <= 1'b0;
			spi_mosi <= 1'b0;
			pt <= 4'd0;
			b_ad <= 12'd0;
		end else case (ps)
		P_IDLE: if (sp_go) begin
			spi_cs_n <= 1'b0;
			pi <= 12'd0;
			pwsh <= (sp_n == 11'd1) ? {sp_wd[7:0], 8'd0} : sp_wd;
			b_ad <= sp_bad;
			pt <= 4'd0;
			ps <= P_CS;
		end
		P_CS: if (pt == 4'd3) ps <= P_LOAD; else pt <= pt + 4'd1;
		P_LOAD: begin
			case (pi)
			12'd0: psh <= sp_addr[15:8];
			12'd1: psh <= sp_addr[7:0];
			12'd2: psh <= {sp_bsb, sp_wr, 2'b00};
			default: psh <= !sp_wr ? 8'h00 : sp_buf ? b_rd : pwsh[15:8];
			endcase
			pbit <= 3'd7;
			pt <= 4'd0;
			phalf <= 1'b0;
			ps <= P_BIT;
		end
		P_BIT: begin
			// MOSI before the rising edge, MISO taken at it
			if (!phalf) spi_mosi <= psh[pbit];
			if (pt == SPI_HALF - 1) begin
				pt <= 4'd0;
				if (!phalf) begin
					spi_sck <= 1'b1;
					prx <= {prx[6:0], spi_miso};
					phalf <= 1'b1;
				end else begin
					spi_sck <= 1'b0;
					phalf <= 1'b0;
					if (pbit == 3'd0) ps <= P_NEXT;
					else pbit <= pbit - 3'd1;
				end
			end else
				pt <= pt + 4'd1;
		end
		P_NEXT: begin
			if (pi >= 12'd3) begin
				if (!sp_wr) begin
					sp_rdat <= {sp_rdat[7:0], prx};
					if (sp_buf) begin
						b_we <= 1'b1;            // at b_ad, this clock
						b_wd <= prx;
					end
				end
				pwsh <= {pwsh[7:0], 8'd0};
			end
			pi <= pi + 12'd1;
			pt <= 4'd0;
			if (pi == plast) ps <= P_END;
			else if (pi >= 12'd3) ps <= P_ADV;
			else ps <= P_LOAD;
		end
		P_ADV: begin b_ad <= b_ad + 12'd1; ps <= P_LAT; end
		P_LAT: ps <= P_LOAD;                 // the buffer's read latency
		P_END: begin
			spi_cs_n <= 1'b1;
			spi_sck <= 1'b0;
			if (pt == 4'd3) begin
				sp_done <= 1'b1;
				ps <= P_IDLE;
			end else
				pt <= pt + 4'd1;
		end
		default: ps <= P_IDLE;
		endcase
	end

	// ==================================================================
	//  CRC-32 (Ethernet, reflected)
	// ==================================================================
	function [31:0] crc8;
		input [31:0] c;
		input  [7:0] d;
		integer i;
		reg [31:0] x;
		begin
			x = c ^ {24'd0, d};
			for (i = 0; i < 8; i = i + 1)
				x = x[0] ? ((x >> 1) ^ 32'hEDB88320) : (x >> 1);
			crc8 = x;
		end
	endfunction

	// ==================================================================
	//  the engine
	// ==================================================================
	reg   [6:0] st, ret, mret;
	reg  [47:0] phys;
	reg  [15:0] mode;
	reg   [3:0] mc_n;
	reg  [15:0] pcb0, pcb1, pcb2;
	reg  [17:0] pcbb;
	wire [17:0] udbb = {pcb2[1:0], pcb1};
	reg  [17:0] tdrb, rdrb;          // ring bases
	reg   [7:0] telen, relen;        // entry length in words
	reg  [15:0] trlen, rrlen;        // entries
	reg  [15:0] txi, rxi;            // the next entry
	reg  [17:0] txda, rxda;          // and its address
	reg         tx_pend;             // PDMD: look at the transmit ring
	reg         w_ok;                // the W5500 is set up
	reg  [15:0] w_tmr;
	reg  [21:0] act_t;

	reg  [15:0] dw0, dw1, dw2, dw3;  // the descriptor

	// movers between memory and the buffer
	reg  [17:0] mv_ma;               // memory address
	reg  [11:0] mv_n;                // bytes to go
	reg  [11:0] mv_base;             // buffer base
	reg  [11:0] mv_p;                // position in the stream
	reg  [11:0] mv_flen;             // frame bytes, then the CRC
	reg  [31:0] crc;
	reg   [7:0] mv_b0;

	reg  [11:0] flen;                // the frame in the buffer
	reg  [11:0] rxlen;               // received: frame and CRC
	reg         ferr, rbad, rfirst;
	reg  [15:0] wptr, whdr, wtmp;

	// the filter
	reg  [47:0] dst;
	reg   [2:0] fk;
	reg   [3:0] fe;
	reg  [11:0] fa;
	reg         fmatch, fm_e;

	reg   [3:0] lk;
	reg  [15:0] lcnt;

	localparam [6:0]
		S_IDLE  = 7'd0,  S_DMAW  = 7'd1,  S_SPIW  = 7'd2,
		S_WI0   = 7'd3,  S_WI1   = 7'd4,  S_WI2   = 7'd5,  S_WI3  = 7'd6,
		S_WI4   = 7'd7,  S_WI5   = 7'd8,  S_WI6   = 7'd9,  S_WI7  = 7'd10,
		S_WI8   = 7'd11,
		S_CMD   = 7'd12, S_OK    = 7'd13, S_ERR   = 7'd14,
		S_GC0   = 7'd15, S_GC1   = 7'd16, S_GC2   = 7'd17, S_GC3  = 7'd18,
		S_GCF   = 7'd19, S_PCW   = 7'd20, S_PCW1  = 7'd21, S_PCW2 = 7'd22,
		S_WR0   = 7'd23, S_WR1   = 7'd24, S_WRF   = 7'd25,
		S_RR0   = 7'd26, S_RR1   = 7'd27, S_CTR   = 7'd28,
		S_M2B   = 7'd29, S_M2B1  = 7'd30, S_M2B2  = 7'd31,
		S_B2M   = 7'd32, S_B2M1  = 7'd33, S_B2M2  = 7'd34, S_B2M3 = 7'd35,
		S_B2M4  = 7'd36, S_B2M5  = 7'd37,
		S_PAD   = 7'd38, S_SRC   = 7'd39,
		S_FLT   = 7'd40, S_FLTW  = 7'd41, S_FLT1  = 7'd42, S_FLT2 = 7'd43,
		S_FLTV  = 7'd44, S_FLT3  = 7'd45,
		S_TX0   = 7'd46, S_TX1   = 7'd47, S_TX2   = 7'd48, S_TX3  = 7'd49,
		S_TX4   = 7'd50, S_TX5   = 7'd51, S_TX6   = 7'd52, S_TX7  = 7'd53,
		S_TX8   = 7'd54, S_TX9   = 7'd55, S_TXA   = 7'd56, S_TXB  = 7'd57,
		S_TXC   = 7'd58, S_TXE   = 7'd59, S_TXF   = 7'd60, S_TXW  = 7'd61,
		S_TXV   = 7'd62, S_TXN   = 7'd63,
		S_RX0   = 7'd64, S_RX1   = 7'd65, S_RX2   = 7'd66, S_RX3  = 7'd67,
		S_RX4   = 7'd68, S_RX5   = 7'd69, S_RX6   = 7'd70, S_RX7  = 7'd71,
		S_RX8   = 7'd72, S_RX9   = 7'd73, S_RXA   = 7'd74, S_RXB  = 7'd75,
		S_RXC   = 7'd76, S_RXD   = 7'd77, S_RXE   = 7'd78, S_RXF  = 7'd79,
		S_RXG   = 7'd80, S_RXH   = 7'd81, S_RXI   = 7'd82, S_RXJ  = 7'd83,
		S_WIV   = 7'd84, S_WIW   = 7'd85, S_WIX   = 7'd86, S_PHA  = 7'd87,
		S_PHB   = 7'd88, S_PHC   = 7'd89;

	reg  [9:0] w_wait;                   // setup retry: 1.6 ms units
	initial w_wait = 10'd0;

	task dma;
		input  [1:0] c;
		input [17:0] a;
		input [15:0] d;
		input  [6:0] nxt;
		begin
			dma_go <= 1'b1;
			dma_c  <= c;
			dma_a  <= a;
			dma_wd <= d;
			ret    <= nxt;
			st     <= S_DMAW;
		end
	endtask

	task spi;
		input [15:0] a;
		input  [4:0] bsb;
		input        wr;
		input [10:0] n;
		input [15:0] d;
		input        bf;
		input [11:0] bad;
		input  [6:0] nxt;
		begin
			sp_go   <= 1'b1;
			sp_addr <= a;
			sp_bsb  <= bsb;
			sp_wr   <= wr;
			sp_n    <= n;
			sp_wd   <= d;
			sp_buf  <= bf;
			sp_bad  <= bad;
			ret     <= nxt;
			st      <= S_SPIW;
		end
	endtask

	// the stream's byte: the buffer, or the CRC after the frame
	wire [11:0] mv_q = mv_p - mv_flen;
	wire [31:0] crcf = ~crc;
	wire  [7:0] mv_byte = (mv_p < mv_flen) ? a_rd :
	                      (mv_q[1:0] == 2'd0) ? crcf[7:0] :
	                      (mv_q[1:0] == 2'd1) ? crcf[15:8] :
	                      (mv_q[1:0] == 2'd2) ? crcf[23:16] : crcf[31:24];

	// the next ring entries
	wire        tx_wrap = (txi + 16'd1 == trlen);
	wire        rx_wrap = (rxi + 16'd1 == rrlen);
	wire [17:0] tx_step = {9'd0, telen, 1'b0};
	wire [17:0] rx_step = {9'd0, relen, 1'b0};

	// receive: what goes in this buffer
	wire [11:0] rx_left = rxlen - mv_p;

	assign w_ready = w_ok;

	always @(posedge clk) begin
		dma_go <= 1'b0;
		sp_go <= 1'b0;
		a_we <= 1'b0;
		ev_int <= 8'd0;
		ev_state_we <= 1'b0;
		ev_cmd_done <= 1'b0;
		if (act_t != 22'd0) act_t <= act_t - 22'd1;
		w_active <= (act_t != 22'd0);
		if (rst || soft_rst) begin
			st <= S_IDLE;
			phys <= MAC;
			mode <= 16'd0;
			mc_n <= 4'd0;
			tdrb <= 18'd0; rdrb <= 18'd0;
			telen <= 8'd0; relen <= 8'd0;
			trlen <= 16'd0; rrlen <= 16'd0;
			txi <= 16'd0; rxi <= 16'd0;
			txda <= 18'd0; rxda <= 18'd0;
			tx_pend <= 1'b0;
			w_tmr <= 16'd0;
			lcnt <= 16'd0;
			if (rst) begin
				w_ok <= 1'b0;
				w_wait <= 10'd0;
				act_t <= 22'd0;
			end
		end else case (st)

		S_DMAW: if (dma_done) st <= ret;
		S_SPIW: if (sp_done) st <= ret;

		// ---------------------------------------------------- main loop
		S_IDLE: begin
			w_tmr <= w_tmr + 16'd1;
			if (cmd_req)
				st <= S_CMD;
			else if (!w_ok) begin
				if (w_tmr == 16'hFFFF) begin          // 1.6 ms, then setup
					if (w_wait == 10'd0) st <= S_WI0;
					else w_wait <= w_wait - 10'd1;
				end
			end else if (state == ST_RUN && tx_pend)
				st <= S_TX0;
			else if (state == ST_RUN && w_tmr[9:0] == 10'd0)
				st <= S_RX0;                 // a frame? every 25 us
		end

		// ---------------------------------------------------- W5500 setup
		S_WI0: begin
			lcnt <= 16'd0;
			spi(W_MR, B_COM, 1'b1, 11'd1, 16'h0080, 1'b0, 12'd0, S_WI1);   // reset
		end
		S_WI1: if (lcnt == 16'd40000) begin lcnt <= 16'd0; st <= S_WIV; end
		       else lcnt <= lcnt + 16'd1;    // 1 ms
		// MR.RST reads 1 until the W5500's reset is over: wait for 0
		// (up to ~0.5 s), then 1 ms more before the setup writes
		S_WIV: spi(W_MR, B_COM, 1'b0, 11'd1, 16'd0, 1'b0, 12'd0, S_WIW);
		S_WIW: if (!sp_rdat[7]) begin
			lcnt <= 16'd0;
			st <= S_WIX;
		end else if (lcnt == 16'd50000) begin
			w_wait <= 10'd600;
			st <= S_IDLE;
		end else begin
			lcnt <= lcnt + 16'd1;
			st <= S_WIV;
		end
		S_WIX: if (lcnt == 16'd40000) st <= S_PHA;
		       else lcnt <= lcnt + 16'd1;
		// the PHY: 10BASE-T half duplex, no auto-negotiation (PHYCFGR
		// OPMD 1, OPMDC 000), taken at a PHY reset (RST low 1 ms). With
		// auto-negotiation this shield never got a link (2026-12-06:
		// PHYCFGR BAh, LNK 0; the switch saw nothing); forced 10 Mb/s
		// links (C1h). The DEUNA is a 10 Mb/s device anyway.
		S_PHA: begin
			lcnt <= 16'd0;
			spi(W_PHY, B_COM, 1'b1, 11'd1, 16'h0040, 1'b0, 12'd0, S_PHB);
		end
		S_PHB: if (lcnt == 16'd40000)
		           spi(W_PHY, B_COM, 1'b1, 11'd1, 16'h00C0, 1'b0, 12'd0, S_PHC);
		       else lcnt <= lcnt + 16'd1;
		S_PHC: begin lk <= 4'd7; st <= S_WI2; end
		// sockets 7..1 no buffers, socket 0 16 KB each way
		S_WI2: spi(S_BUFSZ, {lk[2:0], 2'b01}, 1'b1, 11'd2,
		           (lk == 4'd0) ? 16'h1010 : 16'h0000, 1'b0, 12'd0, S_WI3);
		S_WI3: if (lk == 4'd0) st <= S_WI4; else begin lk <= lk - 4'd1; st <= S_WI2; end
		S_WI4: spi(S_MR, B_S0, 1'b1, 11'd1, 16'h0004, 1'b0, 12'd0, S_WI5);   // MACRAW, MFEN 0
		S_WI5: spi(S_CR, B_S0, 1'b1, 11'd1, 16'h0001, 1'b0, 12'd0, S_WI6);   // OPEN
		S_WI6: begin lcnt <= 16'd0; st <= S_WI7; end
		S_WI7: spi(S_SR, B_S0, 1'b0, 11'd1, 16'd0, 1'b0, 12'd0, S_WI8);
		S_WI8: begin
			lcnt <= lcnt + 16'd1;
			if (sp_rdat[7:0] == 8'h42) begin   // SOCK_MACRAW
				w_ok <= 1'b1;
				st <= S_IDLE;
			end else if (lcnt == 16'd100) begin
				w_wait <= 10'd600;           // ~1 s
				st <= S_IDLE;                // no W5500: again later
			end
			else
				st <= S_WI7;
		end

		// ---------------------------------------------------- port commands
		S_CMD: begin
			ev_cmd_done <= 1'b1;
			case (pcmd)
			4'd1: begin                      // GETPCBB
				pcbb <= {pcsr3, pcsr2};
				st <= S_OK;
			end
			4'd2: st <= S_GC0;               // GETCMD
			4'd3: begin                      // SELFTEST
				ev_state <= ST_READY; ev_state_we <= 1'b1;
				st <= S_OK;
			end
			4'd4: if (state == ST_READY) begin   // START
				ev_state <= ST_RUN; ev_state_we <= 1'b1;
				txi <= 16'd0; rxi <= 16'd0;
				txda <= tdrb; rxda <= rdrb;
				st <= S_OK;
			end else st <= S_ERR;
			4'd5: st <= S_ERR;               // BOOT
			4'd8: begin                      // PDMD
				tx_pend <= 1'b1;
				st <= S_OK;
			end
			4'd14: if (state == ST_READY || state == ST_RUN) begin   // HALT
				ev_state <= ST_HALT; ev_state_we <= 1'b1;
				tx_pend <= 1'b0;
				st <= S_OK;
			end else st <= S_ERR;
			4'd15: if (state == ST_RUN) begin    // STOP
				ev_state <= ST_READY; ev_state_we <= 1'b1;
				tx_pend <= 1'b0;
				st <= S_OK;
			end else st <= S_ERR;
			default: st <= S_OK;
			endcase
		end
		S_OK:  begin ev_int <= I_DNI;  st <= S_IDLE; end
		S_ERR: begin ev_int <= I_PCEI; st <= S_IDLE; end

		// GETCMD: the PCB's words, then the function
		S_GC0: dma(2'b00, pcbb, 16'd0, S_GC1);
		S_GC1: begin pcb0 <= dma_rdat; dma(2'b00, pcbb + 18'd2, 16'd0, S_GC2); end
		S_GC2: begin pcb1 <= dma_rdat; dma(2'b00, pcbb + 18'd4, 16'd0, S_GC3); end
		S_GC3: begin pcb2 <= dma_rdat; dma(2'b00, pcbb + 18'd6, 16'd0, S_GCF); end
		S_GCF: begin
			if (dma_err || pcb0[15:8] != 8'd0)
				st <= S_ERR;
			else case (pcb0[7:0])
			8'h00: st <= S_OK;
			8'h02: begin                     // read default physical address
				dw1 <= MAC[15:0]; dw2 <= MAC[31:16]; dw3 <= MAC[47:32];
				lk <= 4'd3; st <= S_PCW;
			end
			8'h04: begin                     // read physical address
				dw1 <= phys[15:0]; dw2 <= phys[31:16]; dw3 <= phys[47:32];
				lk <= 4'd3; st <= S_PCW;
			end
			8'h05: if (pcb1[0]) st <= S_ERR; // write physical address
			else begin
				phys <= {dma_rdat, pcb2, pcb1};
				st <= S_OK;
			end
			8'h06: begin                     // read multicast list
				mv_ma <= udbb;
				mv_base <= MCB; mv_p <= 12'd0;
				mv_n <= {8'd0, mc_n} * 12'd6;
				mv_flen <= 12'hFFF;
				mret <= S_OK; st <= S_B2M;
			end
			8'h07: if (pcb2[15:8] > 8'd10) st <= S_ERR;   // write multicast list
			else begin
				mc_n <= pcb2[11:8];
				mv_ma <= udbb;
				mv_base <= MCB; mv_p <= 12'd0;
				mv_n <= {4'd0, pcb2[15:8]} * 12'd6;
				mret <= S_OK; st <= S_M2B;
			end
			8'h08: st <= (pcb1[0] || pcb2[7:2] != 6'd0) ? S_ERR : S_RR0;
			8'h09: st <= (pcb1[0] || pcb2[7:2] != 6'd0 || state == ST_RUN) ? S_ERR : S_WR0;
			8'h0A, 8'h0B: begin              // counters: zeros
				lcnt <= dma_rdat; st <= S_CTR;
			end
			8'h0C: begin                     // read mode
				dw1 <= mode; lk <= 4'd1; st <= S_PCW;
			end
			8'h0D: begin                     // write mode
				mode <= pcb1;
				st <= S_OK;
			end
			8'h0E, 8'h0F: begin              // read status
				dw1 <= 16'd0; dw2 <= 16'd10; dw3 <= 16'd32;
				lk <= 4'd3; st <= S_PCW;
			end
			default: st <= S_ERR;
			endcase
		end

		// dw1.. (lk words) to the PCB from its second word
		S_PCW:  dma(2'b10, pcbb + 18'd2, dw1, S_PCW1);
		S_PCW1: if (lk == 4'd1) st <= S_OK; else dma(2'b10, pcbb + 18'd4, dw2, S_PCW2);
		S_PCW2: if (lk == 4'd2) st <= S_OK; else dma(2'b10, pcbb + 18'd6, dw3, S_OK);

		// write ring format: the UDB's six words
		S_WR0: begin lk <= 4'd0; dma(2'b00, udbb, 16'd0, S_WR1); end
		S_WR1: begin
			case (lk)
			4'd0: tdrb[15:0] <= dma_rdat;
			4'd1: begin tdrb[17:16] <= dma_rdat[1:0]; telen <= dma_rdat[15:8]; end
			4'd2: trlen <= dma_rdat;
			4'd3: rdrb[15:0] <= dma_rdat;
			4'd4: begin rdrb[17:16] <= dma_rdat[1:0]; relen <= dma_rdat[15:8]; end
			default: rrlen <= dma_rdat;
			endcase
			if (lk == 4'd5) st <= S_WRF;
			else begin
				lk <= lk + 4'd1;
				dma(2'b00, udbb + {13'd0, lk + 4'd1, 1'b0}, 16'd0, S_WR1);
			end
		end
		S_WRF: begin
			txi <= 16'd0; rxi <= 16'd0;
			txda <= tdrb; rxda <= rdrb;
			st <= (tdrb[0] || rdrb[0] || rrlen < 16'd2 || trlen == 16'd0) ? S_ERR : S_OK;
		end

		// read ring format
		S_RR0: begin lk <= 4'd0; st <= S_RR1; end
		S_RR1: if (lk == 4'd6) st <= S_OK; else begin
			lk <= lk + 4'd1;
			dma(2'b10, udbb + {13'd0, lk, 1'b0},
			    (lk == 4'd0) ? tdrb[15:0] :
			    (lk == 4'd1) ? {telen, 6'd0, tdrb[17:16]} :
			    (lk == 4'd2) ? trlen :
			    (lk == 4'd3) ? rdrb[15:0] :
			    (lk == 4'd4) ? {relen, 6'd0, rdrb[17:16]} : rrlen, S_RR1);
		end

		// read counters: lcnt words of zeros
		S_CTR: if (lcnt == 16'd0 || lcnt > 16'd64) st <= S_OK; else begin
			lcnt <= lcnt - 16'd1;
			dma(2'b10, udbb + {1'b0, lcnt - 16'd1, 1'b0}, 16'd0, S_CTR);
		end

		// ---------------------------------------------------- movers
		// memory -> buffer: mv_n bytes from mv_ma to mv_base + mv_p
		S_M2B: if (mv_n == 12'd0) st <= mret;
		       else dma(2'b00, {mv_ma[17:1], 1'b0}, 16'd0, S_M2B1);
		S_M2B1: begin
			a_we <= 1'b1;
			a_ad <= mv_base + mv_p;
			a_wd <= mv_ma[0] ? dma_rdat[15:8] : dma_rdat[7:0];
			mv_p <= mv_p + 12'd1;
			mv_ma <= mv_ma + 18'd1;
			mv_n <= mv_n - 12'd1;
			st <= (!mv_ma[0] && mv_n >= 12'd2) ? S_M2B2 : S_M2B;
		end
		S_M2B2: begin
			a_we <= 1'b1;
			a_ad <= mv_base + mv_p;
			a_wd <= dma_rdat[15:8];
			mv_p <= mv_p + 12'd1;
			mv_ma <= mv_ma + 18'd1;
			mv_n <= mv_n - 12'd1;
			st <= S_M2B;
		end

		// buffer -> memory: mv_n bytes of the stream to mv_ma (the
		// buffer at mv_base + mv_p, the CRC from mv_flen on)
		S_B2M: if (mv_n == 12'd0) st <= mret; else begin
			a_ad <= mv_base + mv_p;
			st <= S_B2M1;
		end
		S_B2M1: st <= S_B2M2;                // the buffer's read latency
		S_B2M2: begin
			mv_b0 <= mv_byte;
			if (mv_p < mv_flen) crc <= crc8(crc, a_rd);
			mv_p <= mv_p + 12'd1;
			if (!mv_ma[0] && mv_n >= 12'd2) begin
				a_ad <= mv_base + mv_p + 12'd1;
				st <= S_B2M3;
			end else
				dma(2'b11, mv_ma, {mv_byte, mv_byte}, S_B2M4);
		end
		S_B2M3: st <= S_B2M5;
		S_B2M5: begin
			if (mv_p < mv_flen) crc <= crc8(crc, a_rd);
			mv_p <= mv_p + 12'd1;
			mv_n <= mv_n - 12'd1;
			mv_ma <= mv_ma + 18'd1;
			dma(2'b10, mv_ma, {mv_byte, mv_b0}, S_B2M4);
		end
		S_B2M4: begin
			mv_n <= mv_n - 12'd1;
			mv_ma <= mv_ma + 18'd1;
			st <= S_B2M;
		end

		// zeros at mv_base + mv_p up to byte 60
		S_PAD: if (mv_p >= 12'd60) st <= mret; else begin
			a_we <= 1'b1;
			a_ad <= mv_base + mv_p;
			a_wd <= 8'd0;
			mv_p <= mv_p + 12'd1;
		end

		// our address as the transmit frame's source (bytes 6-11)
		S_SRC: if (lk == 4'd6) st <= mret; else begin
			a_we <= 1'b1;
			a_ad <= TXB + 12'd6 + {8'd0, lk};
			a_wd <= phys[{lk[2:0], 3'b000} +: 8];
			lk <= lk + 4'd1;
		end

		// the filter: is the frame at mv_base for us? -> fmatch
		S_FLT:  begin fk <= 3'd0; a_ad <= mv_base; st <= S_FLTW; end
		S_FLTW: st <= S_FLT1;
		S_FLT1: begin
			dst <= {a_rd, dst[47:8]};
			if (fk == 3'd5) st <= S_FLT2;
			else begin
				fk <= fk + 3'd1;
				a_ad <= mv_base + {9'd0, fk} + 12'd1;
				st <= S_FLTW;
			end
		end
		S_FLT2: begin
			fmatch <= mode[15] || (mode[14] && dst[0]) ||
			          dst == phys || dst == 48'hFFFF_FFFF_FFFF;
			fk <= 3'd0; fe <= 4'd0; fm_e <= 1'b1;
			fa <= MCB; a_ad <= MCB;
			st <= (mc_n == 4'd0) ? mret : S_FLTV;
		end
		S_FLTV: st <= S_FLT3;
		S_FLT3: begin
			if (fk == 3'd5) begin
				if (fm_e && a_rd == dst[47:40]) fmatch <= 1'b1;
				fm_e <= 1'b1;
				fk <= 3'd0;
				fe <= fe + 4'd1;
			end else begin
				fm_e <= fm_e && (a_rd == dst[{fk, 3'b000} +: 8]);
				fk <= fk + 3'd1;
			end
			fa <= fa + 12'd1;
			a_ad <= fa + 12'd1;
			st <= (fk == 3'd5 && fe + 4'd1 == mc_n) ? mret : S_FLTV;
		end

		// ---------------------------------------------------- transmit
		// an entry: word 0 length, 1 address, 2 flags and address
		// <17:16>, 3 errors
		S_TX0: dma(2'b00, txda + 18'd4, 16'd0, S_TX1);
		S_TX1: begin
			dw2 <= dma_rdat;
			if (dma_err || !dma_rdat[15]) begin
				tx_pend <= 1'b0;             // the driver's: done
				if (dma_err) ev_int <= I_SERI;
				st <= S_IDLE;
			end else
				dma(2'b00, txda, 16'd0, S_TX2);
		end
		S_TX2: begin dw0 <= dma_rdat; dma(2'b00, txda + 18'd2, 16'd0, S_TX3); end
		S_TX3: begin
			dw1 <= dma_rdat;
			if (dw2[9]) begin                // STP: a new frame
				flen <= 12'd0;
				ferr <= 1'b0;
			end
			st <= S_TX4;
		end
		S_TX4: begin
			// the data (1514 bytes in all at most)
			mv_ma <= {dw2[1:0], dw1};
			mv_base <= TXB;
			mv_p <= flen;
			if ({4'd0, flen} + dw0 > 16'd1514) begin
				mv_n <= 12'd1514 - flen;
				ferr <= 1'b1;
			end else
				mv_n <= dw0[11:0];
			mret <= S_TX5;
			st <= S_M2B;
		end
		S_TX5: begin
			flen <= mv_p;
			dw3 <= 16'd0;
			if (dw2[8]) begin                // ENP: pad, source, send
				mret <= S_TX6;
				st <= S_PAD;
			end else
				st <= S_TXV;
		end
		S_TX6: begin flen <= mv_p; lk <= 4'd0; mret <= S_TX7; st <= S_SRC; end
		S_TX7: begin mv_base <= TXB; mret <= S_TX8; st <= S_FLT; end
		S_TX8: spi(S_TXWR, B_S0, 1'b0, 11'd2, 16'd0, 1'b0, 12'd0, S_TX9);
		S_TX9: begin
			wptr <= sp_rdat;
			spi(sp_rdat, B_TX, 1'b1, flen[10:0], 16'd0, 1'b1, TXB, S_TXA);
		end
		S_TXA: spi(S_TXWR, B_S0, 1'b1, 11'd2, wptr + {4'd0, flen}, 1'b0, 12'd0, S_TXB);
		S_TXB: begin
			lcnt <= 16'd0;
			spi(S_CR, B_S0, 1'b1, 11'd1, 16'h0020, 1'b0, 12'd0, S_TXC);   // SEND
		end
		S_TXC: spi(S_IR, B_S0, 1'b0, 11'd1, 16'd0, 1'b0, 12'd0, S_TXE);
		S_TXE: begin
			// SEND_OK; or 2000 looks (7 ms): no link, a retry failure
			lcnt <= lcnt + 16'd1;
			if (sp_rdat[4] || lcnt == 16'd2000) begin
				act_t <= 22'd4000000;
				if (!sp_rdat[4]) dw3 <= 16'h0400;          // RTRY
				spi(S_IR, B_S0, 1'b1, 11'd1, 16'h0010, 1'b0, 12'd0, S_TXF);
			end else
				st <= S_TXC;
		end
		S_TXF: begin
			if (ferr) dw3 <= dw3 | 16'h8000; // BUFL
			st <= S_TXW;
		end
		S_TXW: dma(2'b10, txda + 18'd6, dw3, S_TXV);
		S_TXV: dma(2'b10, txda + 18'd4,
		           {1'b0, (dw2[8] && (ferr || dw3 != 16'd0)),
		            (dw2[8] && fmatch), 3'b000, dw2[9:0]}, S_TXN);
		S_TXN: begin
			if (dw2[8]) ev_int <= I_TXI;
			txi  <= tx_wrap ? 16'd0 : txi + 16'd1;
			txda <= tx_wrap ? tdrb : txda + tx_step;
			st <= cmd_req ? S_IDLE : S_TX0;  // a command first
		end

		// ---------------------------------------------------- receive
		// a frame in the W5500? (the size read until it reads the same)
		S_RX0: spi(S_RXRSR, B_S0, 1'b0, 11'd2, 16'd0, 1'b0, 12'd0, S_RX1);
		S_RX1: begin
			wtmp <= sp_rdat;
			spi(S_RXRSR, B_S0, 1'b0, 11'd2, 16'd0, 1'b0, 12'd0, S_RX2);
		end
		S_RX2: begin
			if (sp_rdat != wtmp) st <= S_RX0;
			else if (sp_rdat == 16'd0) st <= S_IDLE;
			else dma(2'b00, rxda + 18'd4, 16'd0, S_RX3);   // a buffer?
		end
		S_RX3: begin
			dw2 <= dma_rdat;
			if (dma_err || !dma_rdat[15]) begin
				if (dma_err) ev_int <= I_SERI;
				st <= S_IDLE;                // it waits in the W5500
			end else
				spi(S_RXRD, B_S0, 1'b0, 11'd2, 16'd0, 1'b0, 12'd0, S_RX4);
		end
		S_RX4: begin
			wptr <= sp_rdat;
			spi(sp_rdat, B_RX, 1'b0, 11'd2, 16'd0, 1'b0, 12'd0, S_RX5);   // the length
		end
		S_RX5: begin
			whdr <= sp_rdat;
			flen <= sp_rdat[11:0] - 12'd2;
			rbad <= (sp_rdat < 16'd16 || sp_rdat > 16'd1516);
			if (sp_rdat < 16'd16 || sp_rdat > 16'd1516)
				st <= S_RX6;
			else
				spi(wptr + 16'd2, B_RX, 1'b0, sp_rdat[10:0] - 11'd2, 16'd0, 1'b1, RXB, S_RX6);
		end
		S_RX6: spi(S_RXRD, B_S0, 1'b1, 11'd2, wptr + whdr, 1'b0, 12'd0, S_RX7);
		S_RX7: spi(S_CR, B_S0, 1'b1, 11'd1, 16'h0040, 1'b0, 12'd0, S_RX8);   // RECV
		S_RX8: spi(S_CR, B_S0, 1'b0, 11'd1, 16'd0, 1'b0, 12'd0, S_RX9);
		S_RX9: begin
			if (sp_rdat[7:0] != 8'd0) st <= S_RX8;
			else if (rbad) st <= S_IDLE;
			else begin
				act_t <= 22'd4000000;
				mv_base <= RXB;
				mret <= S_RXA;
				st <= S_FLT;
			end
		end
		S_RXA: begin
			if (!fmatch) st <= S_RX0;        // not for us; the next one
			else begin
				mv_base <= RXB;
				mv_p <= flen;
				mret <= S_RXB;
				st <= S_PAD;
			end
		end
		S_RXB: begin
			mv_flen <= mv_p;
			rxlen <= mv_p + 12'd4;
			mv_p <= 12'd0;
			crc <= 32'hFFFFFFFF;
			rfirst <= 1'b1;
			st <= S_RXC;
		end
		S_RXC: dma(2'b00, rxda, 16'd0, S_RXD);
		S_RXD: begin dw0 <= dma_rdat; dma(2'b00, rxda + 18'd2, 16'd0, S_RXE); end
		S_RXE: begin
			dw1 <= dma_rdat;
			mv_ma <= {dw2[1:0], dma_rdat};
			mv_n <= (dw0 < {4'd0, rx_left}) ? dw0[11:0] : rx_left;
			mret <= S_RXF;
			st <= S_B2M;
		end
		S_RXF: begin
			// MLEN, and NCHN when it did not fit and DRDC is on
			dw3 <= {2'b00, (mode[13] && mv_p != rxlen), 1'b0, rxlen};
			st <= S_RXG;
		end
		S_RXG: dma(2'b10, rxda + 18'd6, dw3, S_RXH);
		S_RXH: dma(2'b10, rxda + 18'd4,
		           {6'd0, rfirst, (mv_p == rxlen || mode[13]), dw2[7:0]}, S_RXI);
		S_RXI: begin
			rxi  <= rx_wrap ? 16'd0 : rxi + 16'd1;
			rxda <= rx_wrap ? rdrb : rxda + rx_step;
			rfirst <= 1'b0;
			if (mv_p == rxlen || mode[13]) begin
				ev_int <= I_RXI;
				st <= S_IDLE;
			end else
				dma(2'b00, (rx_wrap ? rdrb : rxda + rx_step) + 18'd4, 16'd0, S_RXJ);
		end
		S_RXJ: begin
			// the next buffer of a chained frame
			dw2 <= dma_rdat;
			if (dma_err || !dma_rdat[15]) begin
				ev_int <= I_RCBI;            // no buffer: the rest is lost
				st <= S_IDLE;
			end else
				st <= S_RXC;
		end
		default: st <= S_IDLE;
		endcase
	end

endmodule

`default_nettype wire
