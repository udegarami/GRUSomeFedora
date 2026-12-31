# Build it yourself

From sources to a running phone, in the order that works. Each step has its own page; this one only says what comes when, and what you need.

## What you need

* A PC with Fedora (other distributions work, the commands differ), `podman` and `qemu-user-static` for the `aarch64` packages, or a real
  `aarch64` machine. How to install these is in the [Fedora documentation](https://docs.fedoraproject.org/).
* Free space for a kernel tree and the container images (tens of GB), and patience: a package built through emulation takes ten minutes and more.
* The phone, a USB cable, `fastboot`.
* The firmware from your own phone. None is included here.

## Order

| Step | Page | Result |
|---|---|---|
| 1. Firmware | [firmware/README.md](../firmware/README.md) | the files the chips need, taken from your phone |
| 2. Kernel | [kernel/README.md](../kernel/README.md) | `Image.gz`, the device tree, the modules |
| 3. Boot image | [boot/README.md](../boot/README.md) | an image for `fastboot boot` (try) and one for `fastboot flash boot` (keep) |
| 4. Packages | [packages/README.md](../packages/README.md) | the packages that differ from Fedora's |
| 5. System and flashing | [installing.md](installing.md) | Fedora on the phone |

## Rules that save you trouble

* **Try from RAM first.** `fastboot boot` starts a kernel without writing anything. Any restart brings back what was there before. Flash only
  what has run this way.
* **Kernel and modules belong together.** A new kernel with old modules on the phone starts, and then nothing works. Copy the modules before you
  start the new kernel.
* **One heavy build at a time.** Emulated builds take a lot of memory; two at once can take the PC down.
* **Keep the image you flashed last.** It is your way back when the next one fails.

## Changing something

* The kernel patches are sorted by topic; each says in its first lines what it is for.
* A package that changes one of Fedora's is Fedora's spec file plus one patch. To change it: unpack Fedora's source package, apply our patch,
  edit, make a new patch.
* The interface can be tried on a PC before it goes on the phone: Phosh and phoc run in a hidden window. The tests of both projects have to
  give the same result as before your change.
