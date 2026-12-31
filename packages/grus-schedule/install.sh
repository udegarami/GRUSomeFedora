#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, root: install "By the Clock" (dark style and quiet time at set times) from this folder; install.sh remove takes it away again
# (before that the user switches both off in the window, which removes their timer)
cd "$(dirname "$0")"; U=/usr/lib/systemd/user; A=/usr/share/applications/page.grus.Schedule.desktop; I=/usr/share/icons/hicolor/scalable/apps/page.grus.Schedule.svg
if [ "$1" = remove ]; then rm -f /usr/bin/grus-schedule /usr/bin/grus-schedule-settings $A $I $U/grus-schedule.service; exit; fi
install -m 755 grus-schedule grus-schedule-settings /usr/bin/; install -m 644 page.grus.Schedule.desktop /usr/share/applications/; install -m 644 page.grus.Schedule.svg /usr/share/icons/hicolor/scalable/apps/
install -m 644 grus-schedule.service $U/; gtk-update-icon-cache -q /usr/share/icons/hicolor 2>/dev/null; ls -la /usr/bin/grus-schedule* $A $U/grus-schedule.service
