#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, root: the file picker of Files (Nautilus) for every app that asks the system for a file, instead of the desktop one.
# install.sh [off | env]. Takes effect after "systemctl --user restart xdg-desktop-portal".
# "env" also installs 62-grus-portals.conf, which makes non-sandboxed GTK 4 apps ask the system too (after the next login);
# not installed by default: to be tried on the real screen first.
set -e; cd "$(dirname "$0")"; C=/etc/xdg/xdg-desktop-portal/phosh-portals.conf; S=/usr/share/xdg-desktop-portal; E=/usr/lib/environment.d/62-grus-portals.conf
L='org.freedesktop.impl.portal.FileChooser=grus-files;gtk;'
# Files must not ask the portal service for anything while it starts: the portal service starts Files as its picker and waits for
# it, Files asked the portal service for the settings and waited for it, and each login lost 28 s that way (found 31 Dec).
N=/usr/local/share/dbus-1/services/org.gnome.Nautilus.service
[ -e $C ] || { mkdir -p ${C%/*}; cp $S/phosh-portals.conf $C; }
grep -v '^org.freedesktop.impl.portal.FileChooser=' $C > $C.new
if [ "$1" = off ]; then mv $C.new $C; rm -f $S/portals/grus-files.portal $E $N; echo removed; exit; fi
mkdir -p ${N%/*}; printf '[D-BUS Service]\nName=org.gnome.Nautilus\nExec=/usr/bin/env GDK_DEBUG=no-portals /usr/bin/nautilus --gapplication-service\n' > $N; chmod 644 $N
echo "$L" >> $C.new; mv $C.new $C
install -m 644 grus-files.portal $S/portals/; if [ "$1" = env ]; then install -m 644 62-grus-portals.conf $E; else rm -f $E; fi; tail -n 3 $C
