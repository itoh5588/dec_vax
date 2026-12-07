## WZ (ARTY_WZ, make bit NIC=wz): the W5500's INTn, shield D2 (R25 fitted)
## to the Arty's IO2; open drain on the shield, so pulled up here
set_property -dict { PACKAGE_PIN L16 IOSTANDARD LVCMOS33 PULLUP true } [get_ports eth_int_n]
set_false_path -from [get_ports eth_int_n]
