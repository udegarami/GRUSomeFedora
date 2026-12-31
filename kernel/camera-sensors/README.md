# Drivers for three of the four cameras

Linux 7.3 has a driver for the telephoto camera (OV8856), but none for the main camera (Sony IMX586), the ultra wide (Samsung S5K3L6) and the front
camera (Samsung S5K3T1). Their register tables are in Xiaomi's files on the phone. We don't pass them on; these scripts turn your
files into drivers:

```sh
# from the vendor partition of the phone, or from Xiaomi's fastboot image: /vendor/lib64/camera/com.qti.sensormodule.*.bin
for s in imx586 s5k3l6 s5k3t1; do
    python3 -I modinfo.py com.qti.sensormodule.$s.bin $s.json
    python3 -I gendrv.py $s $s.json linux/drivers/media/i2c/$s.c
done
```

`modinfo.py` decodes the identity, the order of the supplies, the modes and all register tables. `gendrv.py` fills in the template `sensor.c.in`, whose
code follows the kernel's `s5kjn1.c`. Checked with the files of MIUI V12.5.1.0.RFBEUXM.
