## the W5500 Ethernet Shield (ARTY_DEUNA, ARTY_WZ; not with NIC=none): SPI
## header and shield IO
## (200 ohm series resistors on the board)
set_property -dict { PACKAGE_PIN H16 IOSTANDARD LVCMOS33 DRIVE 8 } [get_ports eth_cs_n]
set_property -dict { PACKAGE_PIN G16 IOSTANDARD LVCMOS33 DRIVE 8 } [get_ports eth_sclk]
set_property -dict { PACKAGE_PIN H17 IOSTANDARD LVCMOS33 DRIVE 8 } [get_ports eth_mosi]
set_property -dict { PACKAGE_PIN K14 IOSTANDARD LVCMOS33 PULLUP true } [get_ports eth_miso]
set_property -dict { PACKAGE_PIN T14 IOSTANDARD LVCMOS33 } [get_ports eth_sdcs_n]
set_false_path -to   [get_ports {eth_cs_n eth_sclk eth_mosi eth_sdcs_n}]
set_false_path -from [get_ports eth_miso]
