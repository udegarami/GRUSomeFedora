# Boot image

Xiaomi's bootloader starts an Android boot image (header version 0) with the kernel, the device tree appended to it, and an initramfs.

```sh
# busybox for arm64 from Alpine Linux: the static one, and "extras" for telnetd and udhcpd
mkdir -p busybox && podman run --rm --platform linux/arm64 docker.io/library/alpine sh -c 'apk add -q --no-cache busybox-static busybox-extras >&2;
  mkdir /x; cp -L /bin/busybox.static /bin/busybox-extras /lib/ld-musl-aarch64.so.1 /x/; tar -c -C /x .' | tar -x -C busybox && mv busybox/busybox.static busybox/busybox

TRY=1 ./mkbootimage.sh LINUX_BUILD_FOLDER busybox DTBO_FOLDER try.img      # needs mkbootimg, dtc, clang, lld, cpio
fastboot boot try.img                                                      # runs from memory, writes nothing
```

* `DTBO_FOLDER`: the device tree overlays of your phone's `dtbo` partition, one file each (`mkdtboimg dump dtbo.img -b dtbo`).
* **Overlays:** the bootloader merges one of these overlays into our device tree and expects the labels of Xiaomi's kernel there. `mksink.py` adds
  all these labels and points them to one disabled dummy node. So the overlay goes nowhere, and the `dtbo` partition can stay as it is.
* **`init`** starts Fedora only from a partition named `userdata` that holds an ext4 file system with the label `grus-root`, and makes every other partition
  read-only first. It ignores `root=` and `init=` on the command line: the bootloader appends Android's own values there.
* **Rescue shell:** if it finds no such file system, the phone offers a root shell over USB (`telnet 172.16.42.1`), without a password.
* `TRY=1` adds `grus_return`: whatever happens, the next restart ends in fastboot. Use it for every new kernel.

The command line still has `clk_ignore_unused pd_ignore_unused`, a leftover of the first days. A small system starts without them, the full one
hasn't been tested without.
