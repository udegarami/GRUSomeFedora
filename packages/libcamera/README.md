# libcamera for the Mi 9 SE

libcamera 0.7.2 with a software image processor that knows more: statistics by zones, calibrated white balance and colour matrices, lens shading, exposure up to
60 ms without flicker, autofocus by contrast (single, continuous, by window), fixed frame rates, and a fix for the memory the GPU part lost at every start.

libcamera does not accept contributions written with AI. Please don't send this patch there.

## Tuning files

The patch refers to four files that are not included, because their numbers come from Xiaomi's tuning. Make them from the files of your phone
(`/vendor/lib64/camera/com.qti.tuned.*.bin`) **before you build**:

```sh
cd tuning && python3 -I mktuning.py ../ FOLDER_WITH_THE_BIN_FILES        # needs numpy
```

They are `imx586.yaml`, `ov8856.yaml`, `s5k3l6.yaml` and `s5k3t1.yaml` next to the spec file. The script contains two corrections of the white balance we
measured with a white wall.
