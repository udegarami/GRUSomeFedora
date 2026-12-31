# Firmware

None of these files are included: they belong to Xiaomi, Qualcomm and Cirrus Logic. Take them from **your own phone** (or from Xiaomi's fastboot image for the Mi
9 SE; ours was V12.5.1.0.RFBEUXM) before you erase Android, and put them into `/usr/lib/firmware`:

| File there | Comes from |
|---|---|
| `qcom/sdm710/grus/adsp.*`, `modem.*`, `venus.*`, `mba.mbn`, `wlanmdsp.mbn`, `*.jsn` | the `modem` partition (FAT), folder `image` |
| `qcom/sdm710/grus/a615_zap.mbn` | `/vendor/firmware/a615_zap.elf`, renamed: the signed program of the graphics chip |
| `qcom/sdm710/grus/ipa_fws.mbn` | `/vendor/firmware/ipa_fws.elf`, renamed |
| `qca/crbtfw21.tlv`, `qca/crnv21.bin` | the `bluetooth` partition, folder `image` |
| `cs35l41-dsp1-spk-prot.wmfw`, `.bin` | `/vendor/firmware`, loudspeaker protection |
| `ath10k/WCN3990/hw1.0/board-2.bin` | made from the `bdwlan.*` files of the `modem` partition: `mkboard2.py FOLDER board-2.bin` |

`mkboard2.py` gives the unknown board number 0xff the file `bdf_ipa.bin`, like Xiaomi's own Wi-Fi service does on this phone. The file `bdwlan.bin`
is for other hardware.

**Sensors:** the audio processor asks for its settings files. Copy `/vendor/etc/sensors/` (`config`, `sns_reg_config`) and
the folder `sensors/registry` of the `persist` partition into `/usr/share/qcom/sdm710/Xiaomi/grus/sensors`, where the names are `config`, `sns_reg.conf` and
`registry`; `socinfo/` next to it holds what `/sys/devices/soc0` shows under Android (`hw_platform`, `soc_id`, `revision`, …). If they are missing, the audio processor crashes every 40 seconds, and the sound with it.

**Loudspeaker calibration:** `/etc/grus/speaker-calibration` holds two numbers that the factory measured for your very phone, as `cal_r=…` and
`ambient=…`. They are on the `persist` partition (`cs35l41_cal.txt`). Without the file the protection runs with standard values.
