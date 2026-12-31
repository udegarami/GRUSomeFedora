# What we changed in the interface

Phosh stays Phosh: GTK, libadwaita, GNOME apps. The changes below make it behave more like the phone launchers people know, and give it one look:
black, white, one accent colour, and dots in the manner of a dot matrix display. Fonts and drawings are our own or free ones.

Each change lives in one patch per package in [`packages/`](../packages/README.md). What Phosh does by itself is described on
[phosh.mobi](https://phosh.mobi).

## Home page (package `phosh`)

**Why:** stock Phosh shows the running apps and the app list as one screen. People coming from Android expect a page of their own with the
wallpaper, a clock and widgets, and the apps one swipe away.

* A grid of four columns with pages side by side (`home-grid.c`). It knows nothing about widgets: it places children, moves them with the finger,
  swaps, removes and resizes them, and tells the page when the layout changed.
* The widgets (`home-widgets.c`): one table with every kind, its default size and the sizes it can take; one function per kind that builds it.
  A widget learns its size through style classes (`cols-N`, `rows-N`), so most of the adapting is done in the style sheet.
* The page (`home-page.c`) ties both together, holds the list of widgets to pick from, and stores the layout in the setting
  `sm.puri.phosh home-layout`: kind, options, page, column, row, columns, rows.
* The weather comes from libgweather. The services it asks want a contact address of whoever runs the software; it is the setting
  `weather-contact`, and without it the weather widgets say that they aren't set up and ask nothing.
* The kinds today: clock, clock with hands, world clock, next alarm; at a glance (next event or alarm), date, month, next event, agenda;
  weather, sunrise and sunset (worked out on the phone, no network); note (a text file from Documents); photo; media player; battery,
  batteries of connected devices, storage, memory, switches for Wi-Fi, Bluetooth, torch, silent and dark style; search; app shortcuts.
  The chooser lists them as a catalogue, grouped under the app that a tap on the widget opens.
* Panel, dialogs and the volume bar are light by day and dark at night, with the style of the apps (see "By the clock").
* The top bar reads like the one of other phones (`top-panel.c`, `top-panel.ui`): the time first, then one small icon per app that has
  notifications; on the right the state icons with Bluetooth, Wi-Fi, mobile network and the battery last. Where the display has a notch in the
  middle, a spacer of the notch's width keeps that place free (`layout-manager.c`).
* The lock screen clock stands behind the foreground of the wallpaper, as on other phones (`lockscreen-bg.c`, `lockscreen.c`). The
  shell looks for the skyline of the picture itself: the sky is everything that can be reached from the top edge without crossing a
  hard step in colour, so haze and soft clouds let it through and hills, trees and buildings don't (a few milliseconds on a small
  copy of the picture). The clock is moved so that the highest point of the foreground covers the foot of the digits, the date goes
  above it, and the foreground is painted over the clock. While the page slides up to the keypad the clock rises out and the
  foreground stays. A picture without a clear skyline keeps the usual lock screen. A cut-out file next to the picture wins over the
  search (`beach.jpg` → `beach.depth.png`, grey, white where the foreground is; an all black one switches the effect off for that
  picture); `tools/depth-mask/grus-depth-mask PICTURE` makes one and shows what the search finds. Where the upper edge of the
  foreground is flat (the sea's horizon) every digit is covered alike, so the clock stands less deep there. Switch: Settings › Phone ›
  Lock Screen › "Clock behind the picture" (`sm.puri.phosh lockscreen-depth`).
* The lock screen asks for its picture again when it is shown without one (`lockscreen-manager.c`): on the phone the picture was
  lost at the start of the session and the lock screen stayed black until the settings changed.

## Display server (package `phoc`)

**Why:** what moves on the screen should be moved by the graphics chip, not redrawn by the shell.

* Sheets, the app list, turning the screen and the back gesture are animated in phoc; Phosh paints each picture once.
* A swipe up on the home page drags the app list. While the page is being arranged the shell withdraws that, so widgets can be dragged upwards.
* Windows that don't fit the screen are shrunk until they do (the setting `sm.puri.phoc scale-to-fit`, on for all apps). Stock phoc asks a
  shrunk, maximized window for the free area divided by its scale; an app that takes that size then keeps the scale for ever, for example
  after the screen was turned and turned back. Here the scale of a maximized window comes from the smallest size the app says it can take
  (`view.c`, `view_scale_by_min_size`).

## Lock screen and SIM PIN (package `phosh`)

* The code is checked at the sixth digit (`sm.puri.phosh.lockscreen auto-submit-length`).
* The SIM PIN is asked for with a number pad instead of the full keyboard.

## Back gesture (`grus-back`, package `libadwaita`)

**Why:** Linux apps have no common "back". A small program watches the screen edges and sends a key; a patch to libadwaita makes its apps go back
one page or close the top dialog on that key, also when they don't have the keyboard focus. On an app's first page it leads to the home page, and a second swipe closes the app.

## Quick settings (package `phosh`)

Two large tiles, round switches, and thick sliders for brightness and volume whose filled part shows the value.

* Every switch can be taken out and put back, the built-in ones too (Wi-Fi, Bluetooth, torch and so on): the key
  `sm.puri.phosh.plugins quick-settings-hidden` lists the built-in ones that are off, and Settings › Phone › Top Bar has a switch for each.
  A pencil next to the gear in the panel opens that page.
* A switch for NFC (plugin `nfc-quick-setting`). It sets `page.grus.Nfc enabled`, which the service `grus-nfc` follows; without that
  service's schema the switch is greyed out.

## App icons (`grus-icons`)

A program draws every app's icon in one style from the app's own symbol, or, where there is none, filters the app's logo: into dots, or
into a drawing in one colour on a soft tile, depending on the style. A path unit
runs it whenever an app is installed. The app "App Icons" picks the style.

## Keyboard (package `stevia`)

Layouts on QWERTZ for six languages, Arabic, Japanese, typing by swiping, word lists, and a key that opens the login picker (`phosh-autofill`,
which talks to Bitwarden through `rbw`).

## Screenshot keys (package `phosh`)

Power + Volume Down takes a screenshot.

Holding the power key opens a menu with Power Off, Restart, Screenshot and Emergency (`power-menu-manager.c`, `power-menu.ui`). Restart takes
the place of Phosh's Lock button, since a short press of the key locks already. It asks first and, like Power Off, works only while unlocked.

## One settings app (packages `gnome-control-center`, `phosh-mobile-settings`, `phosh`)

**Why:** a phone has one Settings app. Stock Phosh has two: GNOME Settings, and Mobile Settings for everything about the shell.

* GNOME Settings gets a panel "Phone" that only exists when it runs under Phosh. It loads Mobile Settings' pages from a module and shows them
  inside its own window (`grus-phone-panel.patch`); Mobile Settings is built so that it offers its pages as that module (`grus-pms-embed.patch`).
* Apps can mark themselves as phone settings in their desktop file and then show up in the panel's group "More".
* The gear and the long presses in the shell's pull-down panel open GNOME Settings at the matching page.
* Phosh's own developers go the other way round, GNOME's panels inside Mobile Settings. When that is complete, it is the one to use.

## By the clock (`grus-schedule`)

Light style by day, dark at night, night light and quiet time, each with its own times, in one small settings page. A timer runs it at the
times set; nothing stays in memory in between.

## Unlocking at home (`grus-home-unlock`)

Off unless you switch it on. The lock screen opens without the code only while all of this holds: the phone is connected to a Wi-Fi
network that you marked as home, that network has a password, and the code was entered in this session within the last four hours. After a
restart the code comes first. Whatever ends the helper puts the code back.

## File picker (`grus-file-picker`)

Apps that ask the system for a file get the picker of Files, which fits a phone screen, instead of the desktop dialog. Files is started
without portal use of its own for this, otherwise it and the portal service wait for each other when the session starts.

## Apps kept ready (`grus-keep`)

A small library that keeps a GTK 4 app alive with its window built after the window was closed, so that the next opening takes a third of a
second. Used for Calendar.
