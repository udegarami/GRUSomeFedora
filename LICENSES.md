# Licences

In short: a change to somebody else's program has that program's licence (it has to), our own programs are GPL-3.0-or-later, small
system files and scripts are MIT, texts are CC0-1.0. Inside the patches, files of the patched projects carry those projects' own licence lines.

Every part keeps the licence of the project it belongs to. Files say so in their first lines (`SPDX-License-Identifier`); the texts are in `LICENSES/`.

| Part | Licence |
|---|---|
| `kernel/` | GPL-2.0-only; the Goodix driver © Goodix, Linaro Ltd. and Jens Reidel |
| `kernel/grus.config` | CC0-1.0 |
| `boot/`, `firmware/mkboard2.py`, `packages/grus-support/`, all spec files | MIT |
| `packages/phosh`, `phoc`, `stevia`, `callaudiod`, `iio-sensor-proxy`, `libssc`, `hexagonrpc` | GPL-3.0-or-later, like the projects |
| `packages/libadwaita`, `libhandy`, `libcamera` | LGPL-2.1-or-later, like the projects |
| `packages/kamera`, `grus-back`, `grus-portal-accent`, `grus-touch-boost`, `phosh-autofill`, `newpipe-back` | GPL-3.0-or-later |
| `packages/grus-blackbox` | MIT |
| `packages/gnome-control-center` (the patch) | GPL-2.0-or-later, like the project |
| `packages/phosh-mobile-settings` (the patch) | GPL-3.0-or-later, like the project |
| `packages/grus-keep` | GPL-3.0-or-later |
| `packages/grus-schedule`, `grus-home-unlock`, `grus-file-picker`, `grus-gps-assist`, `grus-nfc`, `tools/` | MIT, except where a file names another licence |
| `packages/umtp-responder` | our files MIT; the program itself is GPL-3.0-or-later and not included |
| `packages/newpipe-back/jni.h` | Apache-2.0, © The Android Open Source Project |
| `packages/grus-back/*.xml` | the licences named in the files (Wayland protocol descriptions) |
| `packages/q6voiced` | MIT, from postmarketOS |
| `packages/showtime` | GPL-3.0-or-later, like the program |
| `packages/rbw` | MIT, like the project |
| `packages/grus-icons` | GPL-3.0-or-later; the symbols of WhatsApp, Signal, Bitwarden and NewPipe are from Simple Icons (CC0-1.0) and trademarks of their owners |
| `packages/grus-dots-fonts` | OFL-1.1; changed version of Doto, © The Doto Project Authors |
| `docs/` and the other texts | CC0-1.0 |

The word lists of the keyboard are not included. `packages/stevia/words/mkwords.py` makes them from the dictionaries of the Android Open
Source Project (Apache-2.0), FrequencyWords (CC-BY-SA-4.0) and Tatoeba (CC-BY-2.0). `mkary.py` adds the Arabic of Morocco from the Moroccan Wikipedia
and the OLDI Seed corpus (both CC-BY-SA-4.0) and `ary-everyday.txt`, our own list (GPL-3.0-or-later). A package with finished lists has to name these
sources and follow their terms.

Not included because they belong to Xiaomi or Qualcomm: firmware, the settings of the sensor core, the register tables of three cameras and the
tuning of all four. The scripts here take them from your own phone.
