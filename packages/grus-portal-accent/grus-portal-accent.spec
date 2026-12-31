# SPDX-License-Identifier: MIT
Name:           grus-portal-accent
Version:        0.1
Release:        1%{?dist}
Summary:        Accent colour for apps under Phosh
License:        GPL-3.0-or-later
Source0:        grus-portal-accent.c
Source1:        grus.portal
Source2:        org.freedesktop.impl.portal.desktop.grus.service
BuildRequires:  gcc pkgconfig(gio-2.0)
Requires:       phosh xdg-desktop-portal xdg-desktop-portal-gtk

%description
The GTK portal doesn't pass on the accent colour of the GNOME settings. This small addition does, so apps from Flathub follow it too.

%prep
%setup -q -c -T
cp %{SOURCE0} %{SOURCE1} %{SOURCE2} .

%build
gcc %{build_cflags} -std=gnu17 -Wall -Wextra -o grus-portal-accent grus-portal-accent.c $(pkg-config --cflags --libs gio-2.0) %{build_ldflags}

%install
install -Dpm755 grus-portal-accent %{buildroot}%{_libexecdir}/grus-portal-accent
install -Dpm644 grus.portal %{buildroot}%{_datadir}/xdg-desktop-portal/portals/grus.portal
install -Dpm644 org.freedesktop.impl.portal.desktop.grus.service %{buildroot}%{_datadir}/dbus-1/services/org.freedesktop.impl.portal.desktop.grus.service

%post
# our choice of portals: the one of Phosh plus one line
C=%{_sysconfdir}/xdg/xdg-desktop-portal/phosh-portals.conf
if [ ! -e "$C" ] && [ -e %{_datadir}/xdg-desktop-portal/phosh-portals.conf ]; then
	mkdir -p "${C%/*}"; { cat %{_datadir}/xdg-desktop-portal/phosh-portals.conf; echo '# from grus-portal-accent'; echo 'org.freedesktop.impl.portal.Settings=grus;gtk;'; } > "$C"
fi

%postun
C=%{_sysconfdir}/xdg/xdg-desktop-portal/phosh-portals.conf
if [ "$1" = 0 ] && grep -qs '^# from grus-portal-accent' "$C"; then rm -f "$C"; fi

%files
%{_libexecdir}/grus-portal-accent
%{_datadir}/xdg-desktop-portal/portals/grus.portal
%{_datadir}/dbus-1/services/org.freedesktop.impl.portal.desktop.grus.service

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.1-1
- First package
