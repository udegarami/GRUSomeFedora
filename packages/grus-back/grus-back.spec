# SPDX-License-Identifier: MIT
Name:           grus-back
Version:        3
Release:        1%{?dist}
Summary:        Android-like back gesture for Phosh
License:        GPL-3.0-or-later AND MIT AND HPND-sell-variant
Source0:        grus-back.c
Source1:        grus-back.service
Source2:        back-keys
Source3:        wlr-layer-shell-unstable-v1.xml
Source4:        wlr-foreign-toplevel-management-unstable-v1.xml
Source5:        virtual-keyboard-unstable-v1.xml
Source6:        wlr-screencopy-unstable-v1.xml
BuildRequires:  gcc wayland-devel wayland-protocols-devel systemd-rpm-macros
BuildRequires:  pkgconfig(wayland-client) pkgconfig(cairo) pkgconfig(xkbcommon) pkgconfig(libsystemd)

%description
Swipe in from the left or right edge of the screen: the app in front gets a back key. If it has nothing to go back to, the home page of
Phosh comes up, and a second swipe closes the app. Which key an app gets is set in /etc/grus/back-keys.

%prep
%setup -q -c -T
echo 'enable grus-back.service' > 80-grus-back.preset
cp %{SOURCE0} %{SOURCE1} %{SOURCE2} %{SOURCE3} %{SOURCE4} %{SOURCE5} %{SOURCE6} .

%build
gen() { wayland-scanner client-header "$1" "$2.h"; wayland-scanner private-code "$1" "$2-code.c"; }
gen %{_datadir}/wayland-protocols/stable/xdg-shell/xdg-shell.xml xdg-shell
gen wlr-layer-shell-unstable-v1.xml layer-shell; gen wlr-foreign-toplevel-management-unstable-v1.xml toplevel
gen virtual-keyboard-unstable-v1.xml virtual-keyboard; gen wlr-screencopy-unstable-v1.xml screencopy
gcc %{build_cflags} -std=gnu17 -Wall -Wextra -o grus-back grus-back.c *-code.c $(pkg-config --cflags --libs wayland-client cairo xkbcommon libsystemd) -lm %{build_ldflags}

%install
install -Dpm755 grus-back %{buildroot}%{_libexecdir}/grus-back
install -Dpm644 grus-back.service %{buildroot}%{_userunitdir}/grus-back.service
install -Dpm644 80-grus-back.preset %{buildroot}%{_userpresetdir}/80-grus-back.preset
install -Dpm644 back-keys %{buildroot}%{_sysconfdir}/grus/back-keys

%post
%systemd_user_post grus-back.service

%preun
%systemd_user_preun grus-back.service

%files
%{_libexecdir}/grus-back
%{_userunitdir}/grus-back.service
%{_userpresetdir}/80-grus-back.preset
%dir %{_sysconfdir}/grus
%config(noreplace) %{_sysconfdir}/grus/back-keys

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 3-1
- First package
