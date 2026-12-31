# Sleep

The phone sleeps about 30 seconds after the screen goes dark (suspend to idle), and wakes for the power button, calls, chosen messengers
and timers. `grus-autosleep` decides; it keeps the phone awake on the charger, during calls and music, with an open SSH connection, and while a program asks for it.
On its first day in use it slept for 4 of 6 hours and lost 17 % of its battery.

What had to be solved:

1. **Calls didn't wake it.** The message from the modem waited in a queue. Data for a user space socket now ends the sleep (patch `qrtr-modem-wakes`). Waking on every
   modem interrupt doesn't work: the Wi-Fi driver talks to the modem at every suspend.
2. **The sensor process crashed at every resume** (patch `fastrpc-freezable-wait`).
3. **The audio processor never slept**, because of bit clocks and a master clock that were never given back (patches `sm8250-bclk`, `msm8916-wcd-digital-mclk`).
4. **The storage clocks were never released** (patch `ufs-lane-clocks`).
5. **One CPU ran at full speed during the sleep**, in 1 of 154 sleeps. The chip's device tree had no memory-mapped timer, so one CPU had to wake the others
   with its own timer (patch `sdm670-dtsi`). 240 of 240 sleeps are clean since.
6. **Sensors woke the audio processor** 35 to 50 times a second while a program listened. A sleep hook stops `iio-sensor-proxy` for the time of the sleep.

**Messengers:** if a program named in `/etc/grus/wake-apps` has an open connection, Wi-Fi stays on during sleep, and the chip wakes the phone for data of exactly
these connections (`grus-wowlan`, patch `ath10k-wowlan-patterns`). NetworkManager leaves the connection alone only if wake-on-WLAN is set at the moment of the
suspend. If it still finds it set at the resume, it reconnects and cuts every connection, so the order matters.

**Open:** the chip never reaches its deepest state, `aosd` and `cxsd` in `/sys/kernel/debug/qcom_stats` stay 0. It is not the modem, the audio processor, the display, the graphics
chip, Wi-Fi or the video codec: all were switched off in tests. Not tried: a sleep without the USB cable on a minimal system, and the
regulators that keep their vote during sleep. We would love to hear if you know more.
