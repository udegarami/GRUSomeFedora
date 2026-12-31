# Cameras

| Camera | Sensor | Address | Focus |
|---|---|---|---|
| Main | Sony IMX586, 48 MP (used at 12 MP) | CCI 0, 0x1a, CSIPHY0 | DW9763, CCI 0, 0x0c |
| Telephoto | OmniVision OV8856, 8 MP | CCI 1, 0x36, CSIPHY2 | DW9763, CCI 1, 0x0e |
| Ultra wide | Samsung S5K3L6, 13 MP | CCI 0, 0x10, CSIPHY1 | fixed |
| Front | Samsung S5K3T1, 20 MP (used at 5 MP) | CCI 1, 0x2d, CSIPHY1 | fixed |

Ultra wide and front camera share a CSIPHY through a switch on GPIO 25. I/O supply from GPIO 28, core supplies from S6, analog from BOB.

## Raw data that never stops

The capture stopped at random, up to several times a minute. The VFE reported an RDI overflow and kept counting interrupts, but no image arrived any
more. After ruling out bus priorities, clocks, bandwidth votes and CPU load one by one, the reason was the **IOMMU**: display and camera share it, and buffers made
of 4 KB pages need a table lookup for every page. When the display fetched a new picture, the camera's lookups came too late.

The cure is memory in blocks of 2 MB: raw images rounded up to whole blocks (`camss-sdm670`), display buffers aligned to 2 MB (`msm-gem-2mb-mappings`) and
`transparent_hugepage_shmem=within_size` on the command line. No stop in 11 minutes of recording under load since.

If your cameras work only for the first 30 seconds after the start, something is missing that the display keeps switched on. Test with a dark screen. Here it
was the `refgen` supply of the CSIPHYs.

## Focus detection pixels

The IMX586 sends them with the 4000x3000 and 2000x1500 modes: data type 0x34 in the same virtual channel, 992x1488 values of 10 bits. A row alternates right and
left; the pairs are 8 pixels of the sensor apart, and four rows are shifted by 2, 0, 4 and 6. The kernel patch offers them as a second video node. The use in
libcamera is being worked on.

The ultra wide camera has 32 such pixels in every block of 64x64 at the places of blue pixels. They are 30 to 40 % too bright and have to be repaired in the
picture (`packages/kamera/src/focuspixels.h`).

## Software

* **libcamera** ([packages/libcamera](../packages/libcamera/README.md)): colours and lens shading for the four cameras, exposure without flicker, autofocus by contrast, fixed frame
  rates for videos, and a fix for a leak of 75 MB at every camera start.
* **Kamera** ([packages/kamera](../packages/kamera)): merges 4 to 10 raw images into one picture. Videos in 1080p with stabiliser and the hardware encoder.
