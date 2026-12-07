//============================================================================
//  arty_wz.v - WZ: a WIZnet W5500 on the DW780's Unibus of the r-vax core
//  (vax_core with VAX_UNIBUS), as itself: the device only carries SPI
//  frames between the Unibus and the W5500, and the driver (4.3BSD's
//  if_wz.c) runs the chip. See docs/WZ.md.
//
//    WZCSR  +0  <7> RDY (read only): no SPI transfer under way
//               <6> IE: interrupt enable
//               <5> INT (read only): the W5500's INTn is low
//               <4> FRC (write 1): an interrupt now, if IE (the probe)
//               <2> ARM: the interrupt is armed (see below); write 1 to
//                   arm it
//               <0> OPEN: a frame is open (SCSn low); written 0 closes it
//    WZADR  +2  the W5500 offset address for the next frame
//    WZCTL  +4  written: opens a frame (closing an open one first): SCSn
//               low, WZADR and this byte (<7:3> BSB, <2> RWB; OM 00, the
//               variable length mode) go out; reads the last value
//    WZDAT  +6  in an open frame: a word read takes the next two bytes
//               (the first in <7:0>), a word write sends two (<7:0>
//               first), a byte write sends that byte
//    WZDATB +10 in an open frame: a read takes the next byte (<7:0>), a
//               write sends <7:0>
//    +12..+16   read 0
//
//  A data access, and a WZCTL write, hold slave sync until its bytes have
//  gone over SPI (8 SCK periods a byte; at 10 MHz two bytes take about
//  2 us, the adapter waits 12.8 us). Data accesses outside a frame do
//  nothing and read 0.
//
//  Interrupt on BR5 (ub_br[1]), vector VEC: while IE and FRC, or while IE,
//  INT and armed. The grant clears FRC and armed, so INTn, low until the
//  driver has cleared the W5500's interrupt, asks no more. ARM written 1
//  arms it again: the driver ends its interrupt routine with IE and ARM,
//  and gets a new interrupt at once if INTn is still low. IE going from 0
//  to 1 arms too, and so does INTn going high. Writes of IE alone (as when
//  a frame is closed) do not. INIT clears IE, FRC, ARM and OPEN.
//
//  SPDX-License-Identifier: BSD-2-Clause
//  Copyright (c) 2026 Akio Itoh
//============================================================================

`default_nettype none

module arty_wz #(
	parameter [17:0] BASE     = 18'o764100,
	parameter [15:0] VEC      = 16'o340,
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

	// the W5500
	output reg          spi_cs_n,
	output reg          spi_sck,
	output reg          spi_mosi,
	input  wire         spi_miso,
	input  wire         spi_int_n,

	output wire         w_ie,              // the driver has the interrupt on
	output reg          w_active           // SPI frames lately
);

	assign ub_vec = VEC;

	// ------------------------------------------------------ the registers
	reg         ie, frc, armed, open;
	reg  [15:0] adr;
	reg   [7:0] ctl;
	assign w_ie = ie;

	// INTn, synchronized; INT is its inverse
	reg   [2:0] int_s;
	always @(posedge clk) int_s <= {int_s[1:0], spi_int_n};
	wire        intp  = ~int_s[1];
	wire        int_up = int_s[1] & ~int_s[2];        // INTn went high

	wire        ireq = ie && (frc || (intp && armed));
	assign ub_br = {2'b00, ireq, 1'b0};               // BR5

	wire        sel = ub_msyn && (ub_a[17:4] == BASE[17:4]);
	reg   [2:0] s_t;
	reg         busy;                // this cycle waits for the SPI engine

	// ------------------------------------------------- the SPI engine
	// a job: close the frame first (j_close), open one (j_open: SCSn low
	// before the bytes), then j_n bytes from j_tx, MSB first; the bytes
	// read come into e_rx, the first ending in <7:0> after two
	localparam [2:0] E_IDLE = 3'd0, E_CSH = 3'd1, E_CSL = 3'd2, E_LOAD = 3'd3,
	                 E_BIT = 3'd4, E_DONE = 3'd5;
	reg   [2:0] es;
	reg   [3:0] et;
	reg  [23:0] esh;
	reg   [1:0] en;
	reg   [2:0] ebit;
	reg         ehalf;
	reg   [7:0] ebi;
	reg  [15:0] e_rx;
	reg         e_open;
	reg         e_done;

	reg  [19:0] act_t;               // the activity light's time

	localparam [2:0] J_CTL = 3'd0, J_RD2 = 3'd1, J_RD1 = 3'd2, J_WR = 3'd3,
	                 J_CLOSE = 3'd4;
	reg   [2:0] jk;                  // what the waiting cycle was

	always @(posedge clk) begin
		ub_intr <= 1'b0;
		e_done  <= 1'b0;
		if (act_t != 20'd0) act_t <= act_t - 20'd1;
		w_active <= (act_t != 20'd0);
		if (rst || ub_init) begin
			ie <= 1'b0; frc <= 1'b0; armed <= 1'b0; open <= 1'b0;
			adr <= 16'd0; ctl <= 8'd0;
			ub_ssyn <= 1'b0; ub_rd <= 16'd0;
			s_t <= 3'd0; busy <= 1'b0;
			es <= E_IDLE; et <= 4'd0;
			spi_cs_n <= 1'b1; spi_sck <= 1'b0; spi_mosi <= 1'b0;
			act_t <= 20'd0;
		end else begin
			/* ------------------------------------------- interrupt */
			if (int_up) armed <= 1'b1;
			if (ireq && ub_bg[1]) begin
				ub_intr <= 1'b1;            // the vector goes with it
				frc     <= 1'b0;
				armed   <= 1'b0;
			end

			/* ------------------------------------- register cycles */
			if (!sel) begin
				ub_ssyn <= 1'b0;
				s_t <= 3'd0;
				busy <= 1'b0;
			end else if (!ub_ssyn && !busy) begin
				if (s_t != 3'd4)
					s_t <= s_t + 3'd1;      // 100 ns to answer
				else if (!ub_c[1]) begin
					// reads (DATI, DATIP)
					case (ub_a[3:1])
					3'd0: begin
						ub_rd <= {8'd0, es == E_IDLE, ie, intp, 2'd0, armed, 1'b0, open};
						ub_ssyn <= 1'b1;
					end
					3'd1: begin ub_rd <= adr; ub_ssyn <= 1'b1; end
					3'd2: begin ub_rd <= {8'd0, ctl}; ub_ssyn <= 1'b1; end
					3'd3, 3'd4: if (open) begin
						esh <= 24'd0;
						en <= (ub_a[3:1] == 3'd3) ? 2'd2 : 2'd1;
						e_open <= 1'b0;
						jk <= (ub_a[3:1] == 3'd3) ? J_RD2 : J_RD1;
						busy <= 1'b1;
						es <= E_LOAD;
					end else begin
						ub_rd <= 16'd0; ub_ssyn <= 1'b1;
					end
					default: begin ub_rd <= 16'd0; ub_ssyn <= 1'b1; end
					endcase
				end else begin
					// writes (DATO, DATOB)
					case (ub_a[3:1])
					3'd0: begin
						if (!ub_c[0] || !ub_a[0]) begin
							ie <= ub_d[6];
							if ((ub_d[6] && !ie) || ub_d[2]) armed <= 1'b1;
							if (ub_d[4]) frc <= 1'b1;
						end
						if ((!ub_c[0] || !ub_a[0]) && !ub_d[0] && open) begin
							// close the frame
							e_open <= 1'b0; en <= 2'd0;
							jk <= J_CLOSE;
							busy <= 1'b1;
							spi_cs_n <= 1'b1; et <= 4'd0;
							es <= E_CSH;
						end else
							ub_ssyn <= 1'b1;
					end
					3'd1: begin
						if (!ub_c[0] || !ub_a[0]) adr[7:0]  <= ub_d[7:0];
						if (!ub_c[0] ||  ub_a[0]) adr[15:8] <= ub_d[15:8];
						ub_ssyn <= 1'b1;
					end
					3'd2: if (!ub_c[0] || !ub_a[0]) begin
						ctl <= ub_d[7:0];
						esh <= {adr, ub_d[7:3], ub_d[2], 2'b00};
						en <= 2'd3;
						e_open <= 1'b1;
						jk <= J_CTL;
						busy <= 1'b1;
						et <= 4'd0;
						if (open) begin
							spi_cs_n <= 1'b1;
							es <= E_CSH;
						end else begin
							spi_cs_n <= 1'b0;
							es <= E_CSL;
						end
					end else
						ub_ssyn <= 1'b1;
					3'd3, 3'd4: if (open) begin
						if (ub_a[3:1] == 3'd3 && !ub_c[0]) begin
							esh <= {ub_d[7:0], ub_d[15:8], 8'd0};
							en <= 2'd2;
						end else begin
							esh <= {(ub_c[0] && ub_a[0]) ? ub_d[15:8] : ub_d[7:0], 16'd0};
							en <= 2'd1;
						end
						e_open <= 1'b0;
						jk <= J_WR;
						busy <= 1'b1;
						es <= E_LOAD;
					end else
						ub_ssyn <= 1'b1;
					default: ub_ssyn <= 1'b1;
					endcase
				end
			end

			/* --------------------------- the waiting cycle answered */
			if (e_done && busy && !ub_ssyn) begin
				case (jk)
				J_CTL:   open <= 1'b1;
				J_CLOSE: open <= 1'b0;
				J_RD2:   ub_rd <= e_rx;
				J_RD1:   ub_rd <= {8'd0, e_rx[15:8]};
				default: ;
				endcase
				ub_ssyn <= 1'b1;
				act_t <= 20'hFFFFF;
			end

			/* ------------------------------------------ SPI engine */
			case (es)
			E_IDLE: ;
			E_CSH: begin                     // SCSn high a while
				if (et == 4'd7) begin
					et <= 4'd0;
					if (e_open) begin
						spi_cs_n <= 1'b0;
						es <= E_CSL;
					end else
						es <= E_DONE;
				end else
					et <= et + 4'd1;
			end
			E_CSL: begin                     // SCSn low before SCK
				if (et == 4'd3) begin
					et <= 4'd0;
					es <= E_LOAD;
				end else
					et <= et + 4'd1;
			end
			E_LOAD: begin
				if (en == 2'd0)
					es <= E_DONE;
				else begin
					ebit <= 3'd7;
					ehalf <= 1'b0;
					et <= 4'd0;
					es <= E_BIT;
				end
			end
			E_BIT: begin
				// MOSI before the rising edge, MISO taken at it
				if (!ehalf) spi_mosi <= esh[23];
				if (et == SPI_HALF - 1) begin
					et <= 4'd0;
					if (!ehalf) begin
						spi_sck <= 1'b1;
						ebi <= {ebi[6:0], spi_miso};
						ehalf <= 1'b1;
					end else begin
						spi_sck <= 1'b0;
						ehalf <= 1'b0;
						esh <= {esh[22:0], 1'b0};
						if (ebit == 3'd0) begin
							e_rx <= {ebi, e_rx[15:8]};
							en <= en - 2'd1;
							es <= E_LOAD;
						end else
							ebit <= ebit - 3'd1;
					end
				end else
					et <= et + 4'd1;
			end
			E_DONE: begin
				e_done <= 1'b1;
				es <= E_IDLE;
			end
			default: es <= E_IDLE;
			endcase
		end
	end

endmodule

`default_nettype wire
