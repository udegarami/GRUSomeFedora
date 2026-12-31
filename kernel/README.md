# Kernel

Base: Linux 7.3.7 of the [sdm670-mainline](https://gitlab.com/sdm670-mainline/linux) project, tag `sdm670-v7.3.7`.

```sh
git clone --depth 1 -b sdm670-v7.3.7 https://gitlab.com/sdm670-mainline/linux.git && cd linux
for p in $(cat ../kernel/patches/series); do patch -p1 < ../kernel/patches/$p || break; done
```

Every patch starts with a few lines about what it does and why. They are split by topic, not made to be sent anywhere as they are.

**Configuration:** start with postmarketOS' `config-postmarketos-qcom-sdm670.aarch64` and merge `grus.config`:

```sh
cp config-postmarketos-qcom-sdm670.aarch64 .config
ARCH=arm64 LLVM=1 scripts/kconfig/merge_config.sh -m .config ../kernel/grus.config
make ARCH=arm64 LLVM=1 olddefconfig && make ARCH=arm64 LLVM=1 -j$(nproc) Image.gz dtbs modules
```

**Cameras:** three of the four drivers have to be generated first, see [camera-sensors/](camera-sensors/README.md). Without them turn off
`CONFIG_VIDEO_IMX586`, `CONFIG_VIDEO_S5K3L6` and `CONFIG_VIDEO_S5K3T1`; the telephoto camera works anyway.

**`modules/`** holds helpers that change a running kernel whose boot image is older than these patches (bus priorities, flash LED, video chip). With a
fresh build you need only `grus_venus`: the video chip is still switched on this way after the start and not in the device tree. It
loads an overlay, `grus_venus.dtso`; the Makefile expects it as a C array in `grus_venus_dtbo.h` (`dtc -@ -O dtb`, then `xxd -i`-like).

Never unload `venus_core` on this phone: it restarts at once.
