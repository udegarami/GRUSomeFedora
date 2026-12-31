# SPDX-License-Identifier: MIT
Name:           grus-support
Version:        0.2
Release:        1%{?dist}
Summary:        System files for the Xiaomi Mi 9 SE (grus)
License:        MIT
Source0:        %{name}.tar.gz
BuildArch:      noarch
BuildRequires:  systemd-rpm-macros
Requires:       alsa-utils bluez glib2 iw iproute libadwaita libqmi-utils python3 systemd util-linux v4l-utils
Requires:       hexagonrpc q6voiced iio-sensor-proxy callaudiod
%{?systemd_requires}

%description
Sound profiles and loudspeaker protection, sensor and vibration rules, sleep with wake-ups for calls, messengers and alarms, the clock,
the satellite receiver, the Bluetooth address and the shape of the screen for the Xiaomi Mi 9 SE. Keeps every partition except userdata
read-only. Only for this phone.

%prep
%autosetup -n %{name}

%install
i() { install -Dpm "$1" "$2" "%{buildroot}$3"; }
for f in alarm-wake autosleep bt-addr clock gps-setup lockparts speaker-protect touch-css touch-flatpak ui-boost video-chip warm wowlan; do i 755 grus-$f %{_libexecdir}/grus-$f; done
for f in autosleep bt-addr clock clock-save gps lockparts sensorspd touch-css video-chip warm; do i 644 grus-$f.service %{_unitdir}/grus-$f.service; done
i 644 grus-clock-save.timer %{_unitdir}/grus-clock-save.timer
i 644 modemmanager-quick-suspend.conf %{_unitdir}/ModemManager.service.d/grus-quick-suspend.conf
i 644 rmtfs-grus.conf %{_unitdir}/rmtfs.service.d/grus.conf
for u in Shell Phrog OSK; do i 644 60-grus-screen.conf %{_userunitdir}/mobi.phosh.$u.service.d/60-grus-screen.conf; done
for f in sensors wowlan alarms; do i 755 grus-sleep-$f %{_prefix}/lib/systemd/system-sleep/grus-$f; done
i 644 grus-sleep.conf %{_prefix}/lib/systemd/sleep.conf.d/grus-sleep.conf
i 644 80-grus.preset %{_presetdir}/80-grus.preset
i 644 wake-apps %{_sysconfdir}/grus/wake-apps
i 644 grus-hugepages.conf %{_tmpfilesdir}/grus-hugepages.conf
i 644 grus-zram.conf %{_prefix}/lib/systemd/zram-generator.conf.d/50-grus.conf
i 644 grus-fastrpc.sysusers.conf %{_sysusersdir}/grus-fastrpc.conf
for f in 60-grus-adsp 73-grus-haptics 81-grus-sensors; do i 644 $f.rules %{_udevrulesdir}/$f.rules; done
i 644 99-grus-lockparts.rules %{_udevrulesdir}/99-grus-lockparts.rules
i 644 51-grus.conf %{_datadir}/wireplumber/wireplumber.conf.d/51-grus.conf
i 644 60-grus-display.conf %{_prefix}/lib/environment.d/60-grus-display.conf
i 644 xiaomi,grus.json %{_datadir}/grus/display-panels/xiaomi,grus.json
i 644 61-grus-touch.conf %{_prefix}/lib/environment.d/61-grus-touch.conf
i 644 61-grus-touch.conf.unit %{_userunitdir}/mobi.phosh.Shell.service.d/61-grus-touch.conf
i 644 grus-touch.css %{_datadir}/grus/grus-touch.css
i 644 warm.list %{_datadir}/grus/warm.list
for f in service path; do i 644 grus-touch-flatpak.$f %{_userunitdir}/grus-touch-flatpak.$f; done
i 644 touch-flatpak-skip %{_sysconfdir}/grus/touch-flatpak-skip
i 644 80-grus.user-preset %{_userpresetdir}/80-grus.preset
for f in lockscreen power shell; do i 644 90_grus-$f.gschema.override %{_datadir}/glib-2.0/schemas/90_grus-$f.gschema.override; done
i 644 "ucm/Xiaomi Mi 9 SE.conf" "%{_datadir}/alsa/ucm2/conf.d/sdm660/Xiaomi Mi 9 SE.conf"
for f in HiFi VoiceCall; do i 644 ucm/Xiaomi/grus/$f.conf %{_datadir}/alsa/ucm2/Xiaomi/grus/$f.conf; done
i 644 weights/session.slice.conf %{_userunitdir}/session.slice.d/50-grus-weight.conf
i 644 weights/session-.scope.conf %{_unitdir}/session-.scope.d/50-grus-weight.conf
i 644 weights/user.slice.conf %{_unitdir}/user.slice.d/50-grus-weight.conf
i 644 firefox-grus.js %{_sysconfdir}/firefox/defaults/pref/grus.js
i 755 black/grus-black %{_bindir}/grus-black
i 644 black/gtk4.css %{_datadir}/grus/black/gtk4.css

%post
%systemd_post grus-autosleep.service grus-bt-addr.service grus-clock.service grus-clock-save.timer grus-gps.service grus-lockparts.service grus-video-chip.service grus-touch-css.service grus-warm.service
%systemd_user_post grus-touch-flatpak.path grus-touch-flatpak.service

%preun
%systemd_preun grus-autosleep.service grus-bt-addr.service grus-clock.service grus-clock-save.timer grus-gps.service grus-lockparts.service grus-video-chip.service grus-touch-css.service grus-warm.service

%files
%{_libexecdir}/grus-*
%{_unitdir}/grus-*
%dir %{_unitdir}/ModemManager.service.d
%{_unitdir}/ModemManager.service.d/grus-quick-suspend.conf
%{_userunitdir}/mobi.phosh.*.service.d/
%{_userunitdir}/grus-touch-flatpak.*
%{_userpresetdir}/80-grus.preset
%{_prefix}/lib/systemd/system-sleep/grus-*
%{_prefix}/lib/systemd/sleep.conf.d/grus-sleep.conf
%{_presetdir}/80-grus.preset
%dir %{_sysconfdir}/grus
%config(noreplace) %{_sysconfdir}/grus/wake-apps
%config(noreplace) %{_sysconfdir}/grus/touch-flatpak-skip
%{_tmpfilesdir}/grus-hugepages.conf
%dir %{_prefix}/lib/systemd/zram-generator.conf.d
%{_prefix}/lib/systemd/zram-generator.conf.d/50-grus.conf
%{_sysusersdir}/grus-fastrpc.conf
%{_udevrulesdir}/*-grus-*.rules
%dir %{_unitdir}/rmtfs.service.d
%{_unitdir}/rmtfs.service.d/grus.conf
%{_datadir}/wireplumber/wireplumber.conf.d/51-grus.conf
%{_prefix}/lib/environment.d/60-grus-display.conf
%{_prefix}/lib/environment.d/61-grus-touch.conf
%{_datadir}/grus/
%{_bindir}/grus-black
%{_userunitdir}/session.slice.d/
%{_unitdir}/session-.scope.d/
%{_unitdir}/user.slice.d/
%dir %{_sysconfdir}/firefox/defaults
%dir %{_sysconfdir}/firefox/defaults/pref
%config(noreplace) %{_sysconfdir}/firefox/defaults/pref/grus.js
%{_datadir}/glib-2.0/schemas/90_grus-*.gschema.override
%{_datadir}/alsa/ucm2/conf.d/sdm660/
%{_datadir}/alsa/ucm2/Xiaomi/

%changelog
* Wed Dec 30 2026 Mi 9 SE port <noreply@localhost> - 0.2-1
- Touch sizes for GNOME apps (also those that come as Flatpak), app files read into memory after start

* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.1-1
- First package
