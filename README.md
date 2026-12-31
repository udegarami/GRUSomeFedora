# GRUSomeFedora: Fedora on the Xiaomi Mi 9 SE (grus)

Everything that turns a Xiaomi Mi 9 SE into a phone with Fedora 45 and Phosh: kernel patches and device tree, boot image, system
files, patched packages, a camera app, a back gesture and a keyboard that fills in your logins. It runs as a daily phone, and it is young: the port
was made in the last week of December 2026 and has been used on **one** phone.

> **Only for the Mi 9 SE, codename `grus`.** The Mi 9 Lite (`pyxis`) and the Mi 9 (`cepheus`) are different phones; never use an image of
> one on the other. `fastboot getvar product` has to answer `grus`.
> Installing erases Android and all your data. There is no warranty: you can lose the data on the phone, or the phone.

## What works

| | |
|---|---|
| Screen, touch, graphics chip, vibration, flash LED | yes |
| Wi-Fi 2.4 and 5 GHz, Bluetooth, USB network | yes |
| Mobile data, calls | yes; for calls the phone falls back to 2G, there is no VoLTE |
| SMS | set up like calls, hardly tested |
| Sound: loudspeaker, earpiece, microphone, Bluetooth | yes; the microphone is weak in calls |
| Motion, light, compass | yes |
| Proximity | no: the hardware has none, Android uses ultrasound |
| GPS | yes; predicted orbits are loaded by a timer, a first fix took 40 seconds |
| All four cameras, photo and video with autofocus | yes, see [docs/cameras.md](docs/cameras.md) |
| Hardware video encoder and decoder | yes, in programs that use GStreamer or V4L2 |
| Sleep, woken by calls and messengers | yes; the chip doesn't reach its deepest state yet, waking for alarms is untested |
| Files over USB (MTP), only while the phone is unlocked | yes |
| Charging | yes, with the limits of Xiaomi's battery; no fast charging |
| NFC | the reader finds tags and shows a link or text they carry; no payment, hardly tested |
| Fingerprint sensor, headphones over USB-C | no |

Data on the phone is **not encrypted**, and SELinux is off.

## What is where

| Folder | Contents |
|---|---|
| [`kernel/`](kernel/README.md) | patches for Linux 7.3.7 of the sdm670-mainline project, configuration, helper modules, generator for three camera drivers |
| [`boot/`](boot/README.md) | early start-up program, boot image script, the trick against Xiaomi's device tree overlays |
| [`firmware/`](firmware/README.md) | which files you need from your own phone (none are included) |
| [`packages/`](packages/README.md) | Fedora spec files and patches: Phosh, keyboard, libcamera, libadwaita, sound, sensors, and our own programs |
| [`docs/`](docs/README.md) | the documentation: installing, using the phone, what we changed in the interface, what the hardware needed |

Start with [docs/installing.md](docs/installing.md). If you port another phone with this chip (SDM670, SDM710, SDM712), read
[docs/hardware.md](docs/hardware.md) first: the Wi-Fi supply and the bootloader's overlays probably concern you too.

## How this was made

Nearly all code and text here was written by an AI, Claude by Anthropic, working on the real phone. The owner of the phone decided what to
build, tried it out and reported what was wrong. Please keep that in mind when you

* **reuse a patch**: it has been tested on one phone, and no kernel or package maintainer has reviewed it;
* **send something upstream**: say how it was made. The Linux kernel wants a human who has understood the patch and signs it off.
  Fedora asks for a note as well. libcamera and postmarketOS do not accept AI-written contributions, so please don't send them ours.

## Built on the work of others

This port stands on the work of many people; they are named in [CREDITS.md](CREDITS.md).

Licences: [LICENSES.md](LICENSES.md). This project has nothing to do with Xiaomi, Qualcomm, Nothing, Google, Bitwarden or the Fedora Project.
