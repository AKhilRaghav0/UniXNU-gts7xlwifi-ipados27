#!/bin/bash
# Extract and decrypt the two iPadOS 27.0.1 system images (Mac only). The encrypted copies stay on the exFAT volume.
set -euo pipefail
T=/path/to/ipados-tab; Z=$T/ipsw27/iPad17,3_27.0.1_24A446_Restore.ipsw; A="/Volumes/New Volume/ipados27-aea"; O=$T/w27/images; mkdir -p "$A" $O
one() { n=$1; [ -f "$A/$n" ] || { unzip -p "$Z" $n > "$A/$n.part"; mv "$A/$n.part" "$A/$n"; }
  k=$(ipsw fw aea --key "$A/$n" 2>/dev/null | grep -oE 'base64:[A-Za-z0-9+/=]+' | head -1); [ -n "$k" ] || { echo "NO KEY $n"; return 1; }
  /usr/bin/aea decrypt -i "$A/$n" -o $O/${n%.aea}.part -key-value "$k"; mv $O/${n%.aea}.part $O/${n%.aea}; rm "$A/$n"; echo "IMAGE_OK $(stat -f %z $O/${n%.aea}) ${n%.aea}"; }
one 043-68950-668.dmg.aea; one 043-69086-713.dmg.aea; echo IMAGES_DONE
