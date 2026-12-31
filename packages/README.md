# Packages

Each folder is one package with its spec file. The ones that change a Fedora package are Fedora's own spec file plus one patch.

| Package | What is different |
|---|---|
| `grus-support` | system files of this phone: sound profiles, sensors, sleep, alarms, clock, GPS, screen shape |
| `phosh` | home page with clock, widgets and favourites, app list with a search, settings panel with big switches and sliders, number pads for the unlock code and the SIM, leaving the app list from the screen edge, screenshot with power and volume down; only apps turn to the side |
| `phoc` | the display server: apps grow out of their icon, follow the finger when going back or to the next app, the keyboard, panels and the turning display move smoothly |
| `libhandy` | the cards of the open apps move without repainting |
| `grus-touch-boost` | a faster graphics chip while the screen is touched or something moves |
| `stevia` | the on-screen keyboard: words, corrections and gliding in several languages at once, learning, Japanese, a key that fills in logins |
| `libadwaita` | the back key closes the top dialog or goes back one page, wherever the focus is |
| `libcamera` | see [its README](libcamera/README.md) |
| `callaudiod`, `q6voiced` | sound of phone calls; follows a change between earpiece and loudspeaker during the call |
| `showtime` | Fedora's video player: no hang when a video is tapped twice, one window (apply the patch to Fedora's source package) |
| `libssc`, `iio-sensor-proxy`, `hexagonrpc` | motion, light and compass sensors |
| `rbw` | Bitwarden client, with the open pull request 403 (signing in from a new device) |
| `phosh-autofill` | the window that offers logins to the keyboard; the vault itself is handled by `rbw` |
| `kamera` | camera app for photos and videos |
| `grus-back` | back gesture from the left and right edge; at the first page it goes to the home page, a second swipe closes the app |
| `grus-portal-accent` | hands the accent colour of the settings to apps, also those from Flathub |
| `grus-icons` | all app icons in one style, as white symbols on dark tiles, dots, light tiles or in grey; new apps are added by themselves |
| `grus-dots-fonts` | the font of the dotted clock |
| `gnome-control-center`, `phosh-mobile-settings` | one settings app: a panel "Phone" in GNOME Settings that shows the shell's settings pages inside (one patch each for Fedora's packages) |
| `grus-schedule` | light and dark style, night light and quiet time by the clock, with a settings page |
| `grus-home-unlock` | no code on the lock screen while in the home Wi-Fi; off by default |
| `grus-file-picker` | the picker of Files for every app that asks the system for a file |
| `grus-keep` | keeps Calendar ready so that it opens at once |
| `grus-gps-assist` | loads the predicted satellite orbits into the modem, by a timer |
| `grus-nfc` | NFC tags: reader on while the phone is unlocked, a notification per tag, switched by the setting `page.grus.Nfc enabled` (needs `neard` and the kernel module `grus_nfc`) |
| `umtp-responder` | the phone's files in the file manager of a computer over USB (MTP), only while the phone is unlocked |
| `newpipe-back` | a back key for NewPipe from Flathub (no package, see `install.sh`) |

## Building

```sh
sudo dnf install rpm-build rpmdevtools dnf5-plugins
./build.sh PACKAGE            # source package only
./build.sh PACKAGE -bb        # and the package itself, on an aarch64 system
```

On a PC the easiest way is a container for `linux/arm64` with `qemu-user-static`, or a project at [COPR](https://copr.fedorainfracloud.org), which has real
machines for this architecture. `rbw` downloads crates while it builds, so COPR needs "enable internet access" for it.

Order: `libssc` before `iio-sensor-proxy`, `libcamera` before `kamera`.
`phosh`, `phoc`, `libhandy` and `stevia` belong together: `phoc` moves what the others only draw once.
The version of `phosh`, `phoc`, `libhandy`, `stevia` and `libadwaita` has to fit your Fedora. The patches are for the versions of Fedora 45 in December 2026.

## The keyboard's word lists

The package works without them, but then offers nothing. `stevia/words/mkwords.py` makes `LANGUAGE.words` from an Android dictionary, a frequency list
and example sentences; its first lines describe the format. `stevia/words/mkary.py` makes `ar_MA.words` from the Arabic list and texts in Darija, for the
Moroccan layout. The keyboard looks for the files in `/usr/share/phosh-osk-stevia/words`.
