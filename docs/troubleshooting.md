# When something goes wrong

## The phone doesn't start

* **After a new kernel that was only started from RAM:** hold Power until it restarts. Nothing was written, so what is on the phone is untouched.
  An image built with `TRY=1` goes back to fastboot on a restart; `fastboot reboot` then starts the installed system.
* **After flashing a new boot image:** Volume Down + Power brings up fastboot. Flash the boot image you used before.
* **Nothing helps:** Xiaomi's fastboot image with `flash_all.sh` brings Android back, see [installing.md](installing.md). Never use
  `flash_all_lock.sh`.

As long as you only ever wrote `boot` and `userdata`, the phone can always be brought back this way.

## Fastboot

* **It answers one command and then nothing**, on a USB port directly at the computer: link power management. Use a hub, or
  `echo 18d1:d00d:k | sudo tee /sys/module/usbcore/parameters/quirks` until the computer restarts.
* **It says OKAY and then ignores everything** after flashing `userdata`: it is still writing, for a minute or two. Wait, don't unplug, and send
  one command afterwards.
* **Check before every flash:** `fastboot getvar product` has to say `grus`.

## Things that freeze or reset the running phone

* Unloading the driver of the charger (`qcom_smbx`) or of the video chip (`venus_core`): the phone restarts at once. A new version of these only
  becomes active through a normal restart.
* Reloading the camera driver (`qcom_camss`): the cameras stay dead until the next restart.
* Reading `/sys/kernel/debug/gpio`, the registers of the loudspeaker amplifier through debugfs, or memory of other processors through `/dev/mem`.

## No sound, or the sound stops after 40 seconds

The audio processor restarts until it gets its settings files (`hexagonrpcd`). Check that its service runs and that the files from your phone
are in place, see [firmware/README.md](../firmware/README.md).

## No network after a restart

The SIM waits for its PIN. Until you enter it there are no calls and no mobile data. Wi-Fi does not depend on it.

## The phone switches off when Wi-Fi starts

A supply in low power mode, see [hardware.md](hardware.md). This is fixed in the device tree here; it matters if you change the tree or port
another phone.

## Plug sounds without plugging

On some USB ports the charger never finishes finding out what it is plugged into. The driver here handles that; with an older kernel image you
hear the plug sound again and again while the battery is full.

## An update put Fedora's package back

`dnf` replaced one of the packages of this project with Fedora's. Install ours again and check the exclude line in `/etc/dnf/dnf.conf`,
see [installing.md](installing.md).

## The interface is gone or hangs

Log in over the USB cable with SSH. Log the session out with `gnome-session-quit --logout --no-prompt` as your user; the login screen comes
back and the SIM stays unlocked. Don't kill Phosh: that ends the whole session uncleanly.

## Reporting a fault

Say which kernel image and which package versions you run (`uname -r`, `rpm -q phosh phoc`), what you did, and add the lines from
`journalctl -b` around the time it happened. Leave out serial numbers, phone numbers and Wi-Fi names.
