#!/bin/bash
# Wait for the two images, check them against the OS profile and sign the root windows with this board's own key (Mac only).
set -euo pipefail
T=/path/to/ipados-tab; W=$T/w27; I=$W/images; TREE=$W/out/gts7xlwifi/ipados-27.0.1-24A446/gts7xlwifi/tree
while ! grep -q IMAGES_DONE $W/images.log; do pgrep -f images27.sh >/dev/null || { echo "extraction stopped"; exit 1; }; sleep 3; done
cd $I; (echo "8a12cdad43f8f0d33dadcf01a800a560222baf40c05f71374c460ba57ba3a739  043-68950-668.dmg" | shasum -a 256 -c -) & a=$!
echo "d5b4873d35c85f96eaafaa31c59602b485afe33b5067eff1af67ba31204cdb4a  043-69086-713.dmg" | shasum -a 256 -c -; wait $a
cd $T/UniXNU; . ../env.sh
python3 scripts/make-root-policies.py --tree $TREE --output $W/dev27/scripts/policies/ipados-27.0.1-24A446 \
  --window OS=$I/043-68950-668.dmg:2F8E6EED-68D5-4261-B8A3-12571BAA2DD4 --window SystemOS=$I/043-69086-713.dmg:F914C62A-AD00-47C6-8281-5746291C339A
find $W/dev27/scripts/policies -type f; echo POLICIES_OK
