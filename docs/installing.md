# Installing

There is no ready-made image: it would have to contain Xiaomi's firmware. You build one with the files of your own phone. This is a guide for people
who have used `fastboot` before.

## Before you start

1. **Check the phone.** Mi 9 SE, `fastboot getvar product` says `grus`. The bootloader has to be unlocked (Xiaomi's own way, with waiting time). Never lock
   it again while something other than Xiaomi's system is installed.
2. **Save what only your phone has**, from a recovery with root rights: the partitions `persist`, `modemst1`, `modemst2`, `fsg`, `fsc`. They hold the
   IMEI and the factory calibration. Keep the copies private and never write to these partitions.
3. **Get Xiaomi's fastboot image** for the way back.
4. **Collect the firmware**, see [firmware/README.md](../firmware/README.md).

Only two partitions are ever written: `userdata` (Fedora) and `boot` (kernel). Leave everything else alone, above all `xbl`, `abl`, `tz` and the others
without a file system: a mistake there can kill the phone for good.

## Steps

1. Build the kernel ([kernel/](../kernel/README.md)) and the boot image with `TRY=1` ([boot/](../boot/README.md)).
2. `fastboot boot try.img`. Without a Fedora on `userdata` you get a message on the screen and a rescue shell over USB. Nothing has been
   written yet: this tells you whether kernel, screen and USB work on your phone.
3. Build the packages ([packages/](../packages/README.md)).
4. Make the root file system: Fedora 45 for `aarch64` in a folder or container with the packages below, the kernel modules in
   `/usr/lib/modules`, the firmware in `/usr/lib/firmware`, a user with number 1000 in the group `wheel`, and this `/etc/fstab`:

   ```
   PARTLABEL=userdata / ext4 defaults,noatime 0 0
   ```

   ```
   NetworkManager-wifi NetworkManager-wwan ModemManager bluez chatty calls feedbackd firefox flatpak gnome-clocks gnome-contacts
   gnome-control-center gnome-session gnome-software iio-sensor-proxy libcamera-ipa libcanberra-backend-pulse mesa-dri-drivers
   mesa-vulkan-drivers phoc phosh phosh-mobile-settings phrog pipewire-pulseaudio qrtr rmtfs stevia-phosh-osk-provider systemd-pam tqftpserv
   wireplumber xdg-desktop-portal-gtk zram-generator-defaults
   ```

   Enable `phrog`, `NetworkManager`, `ModemManager`, `bluetooth`, `rmtfs` and `tqftpserv`.
5. Put it into an ext4 image with the **label `grus-root`**, turn it into a sparse image (`img2simg`) and `fastboot flash userdata`. The bootloader says OKAY before
   it has finished writing and then answers nothing for minutes. Wait, don't unplug, and send only one command afterwards.
6. `fastboot boot try.img` again: Fedora should start from the phone. Grow the file system with `resize2fs`.
7. Only when everything works: build the image without `TRY=1` and `fastboot flash boot`.

If fastboot hangs in the middle of a command on a USB port directly at the computer, link power management is the reason. Either use a hub, or run this
until the next restart: `echo 18d1:d00d:k | sudo tee /sys/module/usbcore/parameters/quirks`

## Updates

The packages here replace those of Fedora. Keep dnf from putting the originals back, in `/etc/dnf/dnf.conf`:

```
excludepkgs=phosh,libphosh,iio-sensor-proxy,libssc,libcamera,libcamera-*,libadwaita,callaudiod,stevia,stevia-*,rbw
```

New kernels don't come by themselves: build, try with `fastboot boot`, then flash `boot`.

## Way back

Xiaomi's fastboot image with `flash_all.sh` (**not** `flash_all_lock.sh`) brings Android back.
