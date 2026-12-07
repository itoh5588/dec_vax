# out-of-context synthesis of rtl/arty_wz.v alone: its size and timing (make wzooc)
read_verilog ../../rtl/arty_wz.v
synth_design -top arty_wz -part xc7s50csga324-1 -mode out_of_context -flatten_hierarchy rebuilt
create_clock -period 25.000 [get_ports clk]
report_utilization -file util.rpt
report_timing_summary -file timing.rpt
