#!/bin/bash
# RELEASE comparison kernel for the prelink step (Mac only, never runs). usage: reference27.sh
T=/path/to/ipados-tab; W=$T/w27; TREE=$W/out/gts7xlwifi/ipados-27.0.1-24A446/gts7xlwifi_ipados27/tree
cd $T/UniXNU; . ../env.sh
export PATH=/opt/homebrew/opt/llvm/bin:$PATH XNU_KERNEL_CHAINED_FIXUPS=1 UNIXNU_IOS_VERSION=27.0 UNIXNU_XNU_DARWIN=25.5.0 UNIXNU_XNU_VERSION=12377.121.6
( cd $TREE && python3 $TREE/scripts/build-fileset-release-reference.py --tree . --lto; echo REF_EXIT=$? ) > $W/reference.log 2>&1
