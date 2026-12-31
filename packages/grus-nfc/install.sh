#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, root: NFC from this folder: the module that describes the chip to the running kernel (loaded at every start),
# the system service neard (package, must be installed: dnf install neard) and the per-user service that reads tags while
# the phone is unlocked. "install.sh remove" takes it away again (the module stays loaded until the next start).
cd "$(dirname "$0")"; K=/lib/modules/$(uname -r)/extra; U=/usr/lib/systemd/user
if [ "$1" = remove ]; then systemctl disable --now neard; rm -f /etc/systemd/system/multi-user.target.wants/neard.service; rm -f $K/grus_nfc.ko /etc/modules-load.d/grus-nfc.conf /usr/libexec/grus-nfc $U/grus-nfc.service $U/graphical-session.target.wants/grus-nfc.service /usr/share/icons/hicolor/symbolic/apps/page.grus.Nfc-symbolic.svg /usr/share/glib-2.0/schemas/page.grus.Nfc.gschema.xml; glib-compile-schemas /usr/share/glib-2.0/schemas; depmod -a; exit; fi
[ ! -f grus_nfc.ko ] || { install -D -m 644 grus_nfc.ko $K/grus_nfc.ko; depmod -a; }
echo grus_nfc > /etc/modules-load.d/grus-nfc.conf
install -m 755 grus-nfc /usr/libexec/grus-nfc; install -m 644 grus-nfc.service $U/; mkdir -p $U/graphical-session.target.wants; ln -sf ../grus-nfc.service $U/graphical-session.target.wants/grus-nfc.service
install -m 644 page.grus.Nfc.gschema.xml /usr/share/glib-2.0/schemas/ && glib-compile-schemas /usr/share/glib-2.0/schemas
install -D -m 644 page.grus.Nfc-symbolic.svg /usr/share/icons/hicolor/symbolic/apps/page.grus.Nfc-symbolic.svg; gtk-update-icon-cache -q /usr/share/icons/hicolor 2>/dev/null
restorecon -R $K/grus_nfc.ko /etc/modules-load.d/grus-nfc.conf /usr/libexec/grus-nfc $U/grus-nfc.service /usr/share/icons/hicolor/symbolic/apps 2>/dev/null
# Fedora's neard has no start target and no D-Bus activation file ("enable" only makes an alias): start it with the system ourselves
mkdir -p /etc/systemd/system/multi-user.target.wants; ln -sf /usr/lib/systemd/system/neard.service /etc/systemd/system/multi-user.target.wants/neard.service
systemctl daemon-reload; systemctl enable --now neard; modinfo -n grus_nfc; systemctl is-active neard
