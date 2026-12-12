//============================================================================
//  race_top.v - the BR5 grant shared by the DZ11 and WZ (sim/race_tb.cpp):
//  vax_uba, arty_dz11 and arty_wz wired as arty_sys.v wires them (ARTY_DZ,
//  ARTY_WZ). Keep the grant to WZ the same expression as in arty_sys.v.
//
//  SPDX-License-Identifier: BSD-2-Clause
//  Copyright (c) 2026 Akio Itoh
//============================================================================
`default_nettype none
module race_top (
	input  wire        clk, rst,
	input  wire        sbi_cmd,
	input  wire  [3:0] sbi_fn,
	input  wire [27:0] sbi_adr,
	input  wire  [3:0] sbi_msk,
	input  wire [31:0] sbi_wdat,
	output wire        nx_ack, nx_busy, nx_err,
	output wire [31:0] nx_rdat,
	input  wire        int_n,
	output wire  [3:0] o_br, o_bg, o_dzbr, o_wzbr,
	output wire        o_dzintr, o_wzintr
);
	wire [17:0] ub_a; wire [1:0] ub_c; wire [15:0] ub_d, ub_rd, ub_vec;
	wire ub_msyn, ub_ssyn, ub_intr, ub_init;
	wire [3:0] ub_br, ub_bg;
	wire dz_ssyn, dz_intr, de_ssyn, de_intr;
	wire [15:0] dz_rd, dz_vec, de_rd, de_vec;
	wire [3:0] dz_br, de_br;
	assign ub_ssyn = dz_ssyn | de_ssyn;
	assign ub_rd   = dz_ssyn ? dz_rd : de_rd;
	assign ub_br   = dz_br | de_br;
	assign ub_intr = dz_intr | de_intr;
	assign ub_vec  = dz_intr ? dz_vec : de_vec;
	reg   [3:0] ub_bg_q;
	always @(posedge clk)
		ub_bg_q <= ub_bg;
	wire  [3:0] ne_bg = ub_bg & ~ub_bg_q & ~dz_br;
	assign o_br = ub_br; assign o_bg = ub_bg; assign o_dzbr = dz_br; assign o_wzbr = de_br;
	assign o_dzintr = dz_intr; assign o_wzintr = de_intr;
	wire nx_rds; wire [3:0] req;
	wire dm_req; wire [3:0] dm_fn; wire [27:0] dm_adr; wire [3:0] dm_msk, dm_msk2;
	wire [63:0] dm_wdat; wire [4:0] dm_id; wire dv_npg, dv_ssyn; wire [15:0] dv_rd;
	vax_uba #(.CLK_HZ(40000000), .TR(4'd3), .UBN(2'd0), .ILV(2'd0)) uba0 (
		.clk(clk), .rst(rst),
		.sbi_cmd(sbi_cmd), .sbi_fn(sbi_fn), .sbi_adr(sbi_adr), .sbi_msk(sbi_msk),
		.sbi_wdat(sbi_wdat), .nx_ack(nx_ack), .nx_busy(nx_busy), .nx_err(nx_err),
		.nx_rds(nx_rds), .nx_rdat(nx_rdat), .sbi_unjam(1'b0),
		.dm_req(dm_req), .dm_fn(dm_fn), .dm_adr(dm_adr), .dm_msk(dm_msk), .dm_msk2(dm_msk2),
		.dm_wdat(dm_wdat), .dm_id(dm_id), .dm_done(1'b0), .dm_nr(1'b0), .dm_busy(1'b0),
		.dm_rds(1'b0), .dm_rdat(64'd0), .req(req),
		.ub_a(ub_a), .ub_c(ub_c), .ub_d(ub_d), .ub_msyn(ub_msyn), .ub_ssyn(ub_ssyn), .ub_rd(ub_rd),
		.dv_npr(1'b0), .dv_npg(dv_npg), .dv_a(18'd0), .dv_c(2'd0), .dv_d(16'd0),
		.dv_msyn(1'b0), .dv_ssyn(dv_ssyn), .dv_rd(dv_rd),
		.ub_br(ub_br), .ub_bg(ub_bg), .ub_intr(ub_intr), .ub_vec(ub_vec), .ub_init(ub_init));
	wire dz_txd;
	arty_dz11 #(.CLK_HZ(40000000)) dz0 (
		.clk(clk), .rst(rst), .ub_a(ub_a), .ub_c(ub_c), .ub_d(ub_d), .ub_msyn(ub_msyn),
		.ub_ssyn(dz_ssyn), .ub_rd(dz_rd), .ub_br(dz_br), .ub_bg(ub_bg), .ub_intr(dz_intr),
		.ub_vec(dz_vec), .ub_init(ub_init), .txd(dz_txd), .rxd(1'b1));
	wire cs_n, sck, mosi, w_ie, w_act;
	arty_wz wz0 (
		.clk(clk), .rst(rst), .ub_a(ub_a), .ub_c(ub_c), .ub_d(ub_d), .ub_msyn(ub_msyn),
		.ub_ssyn(de_ssyn), .ub_rd(de_rd), .ub_br(de_br), .ub_bg(ne_bg),
		.ub_intr(de_intr), .ub_vec(de_vec), .ub_init(ub_init),
		.spi_cs_n(cs_n), .spi_sck(sck), .spi_mosi(mosi), .spi_miso(1'b0),
		.spi_int_n(int_n), .w_ie(w_ie), .w_active(w_act));
endmodule
