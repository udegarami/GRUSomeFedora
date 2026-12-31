#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, root: install "Unlocking at Home" from this folder (off until the user switches it on in Settings > Phone);
# install.sh remove takes it away again (switch it off in the window first, which puts the code back)
cd "$(dirname "$0")"; U=/usr/lib/systemd/user; A=/usr/share/applications/page.grus.HomeUnlock.desktop; I=/usr/share/icons/hicolor/scalable/apps/page.grus.HomeUnlock.svg
W=/etc/systemd/user/graphical-session.target.wants/grus-home-unlock.service
if [ "$1" = remove ]; then rm -f /usr/libexec/grus-home-unlock /usr/bin/grus-home-unlock-settings $A $I $U/grus-home-unlock.service $W; exit; fi
install -m 755 grus-home-unlock /usr/libexec/; install -m 755 grus-home-unlock-settings /usr/bin/; install -m 644 page.grus.HomeUnlock.desktop /usr/share/applications/
install -m 644 page.grus.HomeUnlock.svg /usr/share/icons/hicolor/scalable/apps/; install -m 644 grus-home-unlock.service $U/
mkdir -p "$(dirname $W)"; ln -sf $U/grus-home-unlock.service $W; gtk-update-icon-cache -q /usr/share/icons/hicolor 2>/dev/null; update-desktop-database -q /usr/share/applications
ls -la /usr/libexec/grus-home-unlock /usr/bin/grus-home-unlock-settings $A $U/grus-home-unlock.service $W
