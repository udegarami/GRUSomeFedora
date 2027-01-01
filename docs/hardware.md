# The hardware, and what it needs

Notes from bringing up the Mi 9 SE with a mainline kernel in December 2026. Much of it should hold for other phones with SDM670, SDM710 or SDM712.

## Bootloader

* It merges one of Xiaomi's device tree overlays into ours, renames the root node to `qcom,sdm710-mtp`, `qcom,sdm710`, and replaces the model name. Kernel tables
  that are looked up by `qcom,sdm670` need a second entry, and programs of the session need `GMOBILE_DT_COMPATIBLES=xiaomi,grus`.
* It appends Android's command line after ours (`root=/dev/dm-0 ro init=/init skip_initramfs`). The initramfs must not believe it.
* The letters of the storage units change between starts. Always go by the partition name.
* The IOMMU has to run in DMA mode. With identity mapping the Wi-Fi firmware reports `AXI_ERROR_DETECTED`.

## Wi-Fi switches the phone off

The phone lost power at the moment the Wi-Fi firmware started. The reason is a regulator: **LDO8 of the PM660L (L8B, 3.3 V)** feeds the touchscreen *and* the second
antenna path of the WCN3990 (`vdd-3.3-ch1`). Xiaomi's kernel keeps it in high power mode. Mainline sends no mode, it falls into low power mode, is overloaded, and
the PM660L cuts everything (`GP_FAULT1`). The cure in the device tree:

```dts
regulator-initial-mode = <RPMH_REGULATOR_MODE_HPM>;    /* L8B */
&wifi { vdd-3.3-ch1-supply = <&vreg_l8b_3p3>; };
```

If your SDM710 phone dies when Wi-Fi comes up, look for the regulator of `ch1` first. Also: board number 0xff has to get the board data `bdf_ipa.bin`, as Xiaomi's
service does it, and not `bdwlan.bin`.

## Sound

Loudspeaker with a Cirrus CS35L41 amplifier, earpiece and two microphones on the analog codec of the PM660L.

* **The audio processor restarts every 40 seconds** until somebody serves the settings files of its sensor part (`hexagonrpcd -s`).
* After a restart of the audio processor the master clock of the codec is dead and the pins are reset. Both are set up again by the patched drivers.
* The driver switched the bit clocks on at every stream and never off. That alone keeps the audio processor awake for good.
* 24 bit recordings are noise; 16 bit and 48 kHz are pinned in WirePlumber.
* Fedora loads `snd-seq` together with the first sound driver, so the kernel needs `CONFIG_SND_SEQUENCER=m`.
* These freeze the phone: reading `/sys/kernel/debug/gpio` or the pins of the audio processor while it is off, dumping the registers of the amplifier through
  debugfs, and reading memory of other processors through `/dev/mem`.

## Modem, calls, position

* Mobile data needs the IPA with its firmware. `rmtfs` runs with `-r`, so the modem's storage stays read-only.
* The voice path between modem and audio processor runs for as long as PCM 4 is open. `q6voiced` opens it during a call; the first tries fail until the sound server
  has switched to the voice profile, so it repeats them.
* PipeWire 1.6 makes a separate output of every UCM device, so loudspeaker and earpiece are two profiles of the card. Fedora's `callaudiod` can only
  switch ports; ours switches profiles.
* The satellite receiver sends only `$PQWM1` until it is told which NMEA messages to send, see `grus-gps-setup`.
* A first position needs the predicted orbits ("XTRA" file) that Android downloads. ModemManager 1.24 can load such a file
  (`mmcli --location-inject-assistance-data`), but gives up on this modem; `grus-xtra-inject` hands it over in parts through libqmi, and
  `grus-gps-assist` fetches it from the server the modem names, after start-up and every six hours.
* NFC: an NXP chip on I2C bus 3 of the SoC (address 0x28; interrupt GPIO 44, enable GPIO 12, firmware GPIO 43, clock request on GPIO 4 of the
  PM660). The mainline driver `nxp-nci_i2c` runs it. The device tree of the boot image doesn't describe it yet, so the module `grus_nfc`
  adds the description to the running kernel (an overlay, as `grus_flash` and `grus_venus` do). On top sit `neard` and `grus-nfc`. The
  interrupt pin needs a pull-down, not Xiaomi's pull-up: with the pull-up the line rises when the chip is switched off, and `nxp-nci_i2c`
  takes that for a message from a chip that is off, notes a hardware fault and can't switch the chip on again.

## Sensors

Accelerometer BMI160, light sensor TCS3701 and compass AK0991x sit behind the sensor core of the audio processor (`libssc`). Its axes are those of Android; for
`iio-sensor-proxy` x and y have to be turned round. The proximity part of the TCS3701 is marked as not used, Android measures the distance with ultrasound.

## Battery and charging

PM660 charger with the limits of Xiaomi's battery node. The driver used fixed values before. The clock in the power chip counts seconds since it first got
power and can't be set: `grus-clock` keeps the difference on disk.

* On some USB ports the charger never finishes finding out what it is plugged into (APSD). The driver asked again every second and reported
  an error for the kind of port, which made the kernel drop every event of the charger. The desktop then judged "plugged or not" by the battery
  alone and played the plug sound whenever a full battery switched between charging and not charging. The driver here asks at most five
  times, then treats the port as a plain one with 500 mA and reports its kind as unknown.
* **Never unload the charger driver (`qcom_smbx`) on a running phone:** it resets at once. A new version becomes active through a normal restart.

## Video chip

Hardware decoding and encoding of H.264 and H.265 (Venus). GStreamer picks the devices up by itself.

* The firmware rejects made-up addresses for the end-of-stream buffer; the driver hands it a real 4 KB buffer.
* The encoder got time stamps that did not fit the frame rate, which made files nine times too big.
* After a jump inside a video GStreamer restarts the queue for pictures before the one for data. The driver never gave its picture buffers to the
  firmware then, and decoding hung (`vdec_start_output()` does it now).
* Mainline treats the chip like the SDM845 with two video cores and sends a second program to the second one. Here the firmware refuses that
  (session error 100e): recording failed while a player was open. `grus_venus` names the chip `qcom,sdm670-venus`, for which the driver uses
  one core, and playing and recording work side by side.
* Fedora's video player uses one window here, see `packages/showtime`. The same patch keeps it from hanging when a video is tapped twice.
* **Never unload `venus_core` on a running phone:** it resets at once.

## USB

The port works as a device only: the phone can be plugged into a computer (network over the cable), but nothing can be plugged into the phone.
Headphones, sticks and adapters need the host side: the plug has to be described in the device tree (the PM660 senses what is plugged in and
which way round), with role switching and the 5 V output. Not done yet.

## Screen

Samsung EA8076 command mode panel, 1080x2340, 60 Hz, with a notch and round corners (`packages/grus-support/files/xiaomi,grus.json`).
The fingerprint sensor under the glass is a Goodix chip behind the secure world. It answers, and that is as far as it goes.

**Faster than 60 Hz:** the panel's oscillator follows the DSI clock, so a faster pixel clock makes it refresh faster. With
`panel_samsung_ea8076.fast_modes=1` on the kernel command line the driver also offers 66, 72 and 75 Hz. Measured on one phone: 75.1 Hz, 6 of
481 pictures late while the top panel is moved (60 Hz: 0 of 387), and the rate survives switching the screen off and on. **This is more than the panel
is specified for**: on Android, people reported a green tint at 75 Hz on single phones and a fingerprint sensor that stopped working at 85 Hz. What it
costs in battery has not been measured. 60 Hz stays the default; choose another rate in the running session:

```sh
wlr-randr --output DSI-1 --custom-mode 1080x2340@75Hz     # back: wlr-randr --output DSI-1 --preferred
```

phoc remembers the choice. Use `--custom-mode`: phoc 0.57 ignores `--mode` for any mode but the preferred one.
