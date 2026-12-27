#!/bin/bash
# Build the Wi-Fi archive for iPadOS 27 in the assembled tree (after a kernel build). Log: wifi27.log, WIFI_EXIT=
W=/path/to/ipados-tab/w27; cd $W/out/gts7xlwifi/ipados-27.0.1-24A446/gts7xlwifi_ipados27/tree
export PATH=/opt/homebrew/bin:$PATH:/opt/homebrew/opt/llvm/bin UNIXNU_XNU_ARCH=arm64e UNIXNU_IOS_VERSION=27.0.1 UNIXNU_IPSW_BUILD=24A446 T970_ATH12K_WIFI_DIR=$W/dev27/drivers/Ath12kWifi
nice python3 scripts/build-t970-wifi.py > $W/wifi27.log 2>&1; echo WIFI_EXIT=$? >> $W/wifi27.log
