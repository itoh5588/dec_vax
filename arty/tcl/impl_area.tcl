# Implementation from a synthesized checkpoint (syn-normal.dcp), with the
# area-oriented opt_design: for a design that the default flow cannot place
set top arty_top_b
set_param general.maxThreads 8
open_checkpoint syn-normal.dcp
opt_design -directive ExploreArea
report_utilization -file opt_util.rpt
place_design
phys_opt_design
route_design
write_checkpoint -force rou.dcp
report_utilization -file rou_util.rpt
report_utilization -hierarchical -hierarchical_depth 4 -file rou_util_h.rpt
report_timing_summary -max_paths 20 -file rou_tim.rpt
report_clock_utilization -file rou_clk.rpt
report_drc -file rou_drc.rpt
set wns [get_property SLACK [get_timing_paths -max_paths 1 -nworst 1 -setup]]
set whs [get_property SLACK [get_timing_paths -max_paths 1 -nworst 1 -hold]]
puts "TIMING WNS $wns WHS $whs"
write_bitstream -force $top.bit
puts "BUILD DONE"
