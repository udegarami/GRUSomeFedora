#!/bin/sh
# SPDX-License-Identifier: MIT
# root, on the phone, from the folder with the files: install.sh [off]
# Puts grus-keep in place for Calendar; "off" takes everything away again. Nothing is restarted;
# the user's session picks it up with: systemctl --user daemon-reload, then a reload of the session bus.
set -e; cd "$(dirname "$0")"
L=/usr/lib64/grus; U=/usr/lib/systemd/user; D=/usr/local/share/dbus-1/services; W=/etc/systemd/user/gnome-session.target.wants
if [ "$1" = off ]; then
	rm -f $L/grus-keep.so $U/grus-keep-calendar.service $U/grus-keep-calendar.timer $D/org.gnome.Calendar.service $W/grus-keep-calendar.timer
	echo "grus-keep removed"; exit 0
fi
install -D -m 755 grus-keep.so $L/grus-keep.so
install -D -m 644 grus-keep-calendar.service $U/grus-keep-calendar.service
install -D -m 644 grus-keep-calendar.timer $U/grus-keep-calendar.timer
install -D -m 644 org.gnome.Calendar.service $D/org.gnome.Calendar.service
mkdir -p $W; ln -sf $U/grus-keep-calendar.timer $W/grus-keep-calendar.timer
echo "grus-keep installed"
