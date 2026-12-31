# SPDX-License-Identifier: MIT
// Mi 9 SE: Firefox looks for a video decoder on every start and asks each of the 14 /dev/video* nodes in a program of its own.
// 12 of them are the camera and Firefox can't use the other two like this either. Not looking saves 1.1 s of 4.4 s. 4 = not on this device
pref("gfx.blacklist.hardwarevideodecoding", 4);
pref("gfx.blacklist.hardwarevideoencoding", 4);
pref("gfx.blacklist.hardwarevideodecodingvulkan", 4);
// File windows (upload, save as) come from the system, which shows the phone-sized picker of Files. 1 = always
pref("widget.use-xdg-desktop-portal.file-picker", 1);
