#!/usr/bin/env python3
"""Archive the no-op probe hooks of kits/gts7xlwifi/LinkStubs.c for the kernel link (CONFIG_XNU_EXTRA_LD_ARCHIVES).

Some of those hooks exist only while the component that owns the real definition is off, so the
file needs the same switch the kernel is built with. XNU_NATIVE_LEGACY_DISPLAY is the one that
matters today: on, LinkStubs.c leaves native_legacy_display_probe() to the display archive."""
import os
from pathlib import Path
import sys as _s; _s.path.insert(0, str(Path(__file__).resolve().parent))
from kernel_target import TRIPLE  # noqa: E402  the kernel build's target (arm64e for iPadOS 27)
import subprocess

ROOT = Path(__file__).resolve().parents[1]
out = ROOT / 'build/link-stubs'
out.mkdir(parents=True, exist_ok=True)
legacy_display = os.environ.get('XNU_NATIVE_LEGACY_DISPLAY', '0')
# BootProgressStubs.c carries the zero-valued definitions of the diagnostics BootProgress.c and
# BootLog.c reference as weak_import. It is in the same archive because both files answer the same
# question at the link: which names the kernel needs that no selected component defines.
sources = [ROOT / 'kits/gts7xlwifi/LinkStubs.c', # BootProgressStubs.c is left out for iPadOS 27: 420 KiB of placeholders for BootProgress.c, which is not built.
          
           ROOT / 'kits/gts7xlwifi/RootPolicy27.c', ROOT / 'kits/gts7xlwifi/Source27Stubs.c']
objects = []
for source in sources:
    obj = out / (source.stem + '.o')
    # No iPhoneOS SDK on this host (Command Line Tools only): the stubs need nothing but stdint.h,
    # so compile them freestanding for the same arm64 iOS kernel target.
    subprocess.run(['clang', '-target', TRIPLE, '-mkernel', '-ffreestanding', '-fvisibility=hidden',  # a default-visibility weak definition becomes a run-time import under chained fixups
                    f'-DXNU_NATIVE_LEGACY_DISPLAY={legacy_display}', '-DT970_IPADOS27=1',
                    '-Os', '-Wall', '-Werror', '-c', source, '-o', obj], check=True)
    objects.append(obj)
archive = out / 'libLinkStubs.a'
archive.unlink(missing_ok=True)
subprocess.run(['xcrun', 'ar', 'rcs', archive, *objects], check=True)
print(archive)
