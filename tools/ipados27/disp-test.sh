#!/bin/bash
# Boot the 27 kernel in QEMU with the GOP display on (no -v: with it the display is not the main one). usage: disp-test.sh NAME SECONDS [EXTRA ARGS]
W=/path/to/ipados-tab/w27
sed 's/--args "-v debug/--args "debug/' $W/boot-test.sh > $W/.disp-run.sh
exec bash $W/.disp-run.sh "$1" "$2" "offline-mobile-graphics-load=1 offline-legacy-pm=1 offline-legacy-register=1 offline-legacy-gop=1 offline-legacy-validate=1 offline-legacy-phase=4 offline-legacy-transfer=1 offline-legacy-cpu-present=1 vsync=60 panic_on_crash_disabled=1 $3"
