# Using the phone

What differs from a stock Phosh. For everything else see [phosh.mobi](https://phosh.mobi) and the [GNOME help](https://help.gnome.org/).

## After a restart

1. Unlock with your code. The phone unlocks at the sixth digit; there is no button to press.
2. Enter the SIM PIN on the number pad that comes up. You have three tries, as on any phone. Until then there are no calls and no mobile data.

Logging out and in again keeps the SIM unlocked. Only a restart asks again.

## Gestures

| Gesture | What happens |
|---|---|
| Swipe up from the bottom edge | home page |
| Swipe up on the home page | all apps, with a search field at the bottom |
| Swipe in from the left or right edge | back: one page back, or the top dialog closes |
| The same on an app's first page | the home page; a second swipe closes the app |
| Swipe sideways on the bar at the bottom | the app before or after |
| Pull down from the top | quick settings, brightness, volume, notifications |
| Power + Volume Down | screenshot, saved in `Pictures/Screenshots` |

The back gesture sends a "back" key to the app. Apps made with GTK 4 and libadwaita understand it; for others a key can be set per app in
`/etc/grus/back-keys`.

## Home page

The page behind your apps shows the wallpaper, a clock and whatever widgets you put there.

* **Arrange:** press a widget or a free place for half a second. Everything gets a round "-" at the upper left corner. Drag a widget to a free
  place, or onto one of the same size to swap them. Hold it at the edge of the screen to carry it to the next page.
* **Size:** in the same mode, pull the round mark at the lower right corner. The widget takes the nearest size it has and shows what fits.
* **Add:** "Widgets" at the bottom opens the list; a tap puts a widget on the first free place.
* **Apps on the page:** in the list of apps, press an app for half a second and pick "Add to Home Page".
* **Leave:** "Done", a tap on a free place, or the back gesture.

Widgets: clock in dots, clock with hands, date, weather, battery, storage, memory, photo, world clock, next alarm, month, next event, media player,
search, and switches for Wi-Fi, Bluetooth, torch, silent and the dark style. The weather shows the first place you set in GNOME Weather, the world
clock and the alarm what you set in GNOME Clocks.

## Keyboard

German, French, Italian, Spanish (Latin America), Portuguese (Brazil) and English on a QWERTZ layout, Arabic with a word list for Moroccan Arabic,
and Japanese. You can type by swiping over the letters. The space bar shows which other languages are active.

**Passwords:** the key symbol at the top right of the keyboard fills in logins from a Bitwarden account. The first time it asks for e-mail, server
and master password.

## App icons

The app "App Icons" offers five looks for all app icons, among them dots in the manner of a dot matrix. Apps you install later get the chosen
look by themselves.

## Camera

The camera app takes photos and videos with all four cameras, with autofocus, and steadies videos. Details and limits: [cameras.md](cameras.md).

## Calls and data

Calls work; for a call the phone leaves 4G and uses 2G, because calls over 4G (VoLTE) are not supported yet. Mobile data works on 4G.
The microphone is weak in calls.

## Android apps

Android itself is not on the phone. Single Android apps can run through the
[Android Translation Layer](https://gitlab.com/android_translation_layer/android_translation_layer), which is its own project; how well depends
on the app.

## Files from a computer

Over the USB cable the phone is reachable by SSH. In the file manager of a Linux computer: `sftp://PHONE` and from there your home folder, with the phone's address on
the cable in place of `PHONE`.

## Updates

`dnf upgrade` as on any Fedora. The packages of this project are kept by an exclude line, see [installing.md](installing.md). A new kernel never
comes by itself.
