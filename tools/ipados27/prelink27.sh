#!/bin/bash
# Join Apple's 24A446 kexts with the built kernel (Mac only). usage: prelink27.sh LOG
T=/path/to/ipados-tab; W=$T/w27; export XNU_KERNEL_CHAINED_FIXUPS=1 UNIXNU_KERNELCACHE=$W/out/ipsw/24A446/kernelcache.decompressed
cd $T/UniXNU; . ../env.sh
( ./unixnu defconfig gts7xlwifi_ipados27_defconfig -D $W/dev27 --out $W/out --uefi $UNIXNU_UEFI && ./unixnu build kernel -D $W/dev27 --out $W/out --uefi $UNIXNU_UEFI; echo PRELINK_EXIT=$? ) > $W/$1 2>&1
