#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, root: install the orbit-data helper for the satellite receiver from this folder; "install.sh remove" takes it away
cd "$(dirname "$0")"; U=/usr/lib/systemd/system
if [ "$1" = remove ]; then systemctl disable --now grus-gps-assist.timer; rm -f /usr/libexec/grus-gps-assist /usr/libexec/grus-xtra-inject $U/grus-gps-assist.service $U/grus-gps-assist.timer; systemctl daemon-reload; exit; fi
install -m 755 grus-gps-assist grus-xtra-inject /usr/libexec/; install -m 644 grus-gps-assist.service grus-gps-assist.timer $U/
restorecon /usr/libexec/grus-gps-assist /usr/libexec/grus-xtra-inject $U/grus-gps-assist.service $U/grus-gps-assist.timer 2>/dev/null
systemctl daemon-reload; systemctl enable --now grus-gps-assist.timer; systemctl list-timers grus-gps-assist.timer --no-pager | sed -n 1,2p
