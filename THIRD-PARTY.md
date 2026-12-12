# Third-party code and data

This repository contains only Wingtip's own code. Nothing below is committed;
`platform/wt fetch` and the scripts under data/ and eval/ download it, and each
keeps its own licence and notices:

- dump1090: the qnx-ports fork of antirez/dump1090, commit pinned in
  platform/ports/sources.lock, BSD-3-Clause. Built unmodified from its own
  checkout, so its LICENSE file and every copyright notice in its sources stay
  with it. Its testfiles/modes1.bin (real 1090 MHz IQ samples) ships with it.
- QNX packages from the QNX open-source package repository (Screen, EGL, GLES,
  Vulkan, libdrm: LicenseRef-QDL-Non-Commercial; rtl-sdr: GPL-2.0-or-later;
  libusb: LGPL-2.1-or-later), listed with checksums in
  platform/ports/sources.lock. They go into the QEMU image only.
- ADS-B Exchange sample data (1 Jan 2025): offered free "for testing and
  evaluation" with no open licence stated, so it is never redistributed here;
  data/adsbx.py fetches it. See data/SOURCES.md.
- The DF17 test vectors in eval/df17enc/test_df17.c are quoted from Junzi Sun,
  "The 1090 MHz Riddle" (https://mode-s.org/1090mhz/).
