# Fedora's spec file with the changes for the Xiaomi Mi 9 SE port. SPDX-License-Identifier: MIT
Name:     stevia
Version:  0.57.0
Release:  10%{?dist}.grus
Summary:  On screen keyboard (OSK) Phosh
License:  GPL-3.0-or-later
URL:      https://gitlab.gnome.org/World/Phosh/stevia
Source:   %{url}/-/archive/v%{version_no_tilde _}/%{name}-v%{version_no_tilde _}.tar.gz
Patch1: grus-stevia.patch

ExcludeArch:  %{ix86}
# Tests fail on s390x. Nobody's asking to run an OSK on their mainframe.
ExcludeArch:  s390x

BuildRequires:  gcc
BuildRequires:  meson
BuildRequires:  pkgconfig(glib-2.0) >= 2.80
BuildRequires:  pkgconfig(gio-2.0) >= 2.80
BuildRequires:  pkgconfig(gobject-2.0) >= 2.80
BuildRequires:  pkgconfig(gmobile) >= 0.2.0
BuildRequires:  pkgconfig(gnome-desktop-3.0) >= 3.26
BuildRequires:  pkgconfig(gsettings-desktop-schemas) >= 47
BuildRequires:  pkgconfig(gtk+-3.0) >= 3.22
BuildRequires:  pkgconfig(gtk+-wayland-3.0) >= 3.22
BuildRequires:  pkgconfig(gdk-3.0) >= 3.22
BuildRequires:  pkgconfig(gdk-wayland-3.0) >= 3.22
BuildRequires:  pkgconfig(json-glib-1.0)
BuildRequires:  pkgconfig(libfeedback-0.0)
BuildRequires:  pkgconfig(libhandy-1) >= 1.8.0
BuildRequires:  pkgconfig(libsystemd) >= 241
BuildRequires:  pkgconfig(wayland-client) >= 1.14
BuildRequires:  pkgconfig(wayland-protocols) >= 1.39
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(hunspell)
BuildRequires:  anthy-unicode-devel
# FIXME: uim test fails "Didn't find our IM, can't parse outputs"
# BuildRequires:  pkgconfig(uim)
BuildRequires:  pkgconfig(dconf) >= 0.49
BuildRequires:  /usr/bin/fzf
BuildRequires:  /usr/bin/rst2man
BuildRequires:  gettext
BuildRequires:  systemd-rpm-macros
BuildRequires:  libappstream-glib
BuildRequires:  desktop-file-utils
BuildRequires:  systemd-rpm-macros

%description
Stevia is an on screen keyboard (OSK) for Phosh.

The purpose of Stevia is:
* to make typing pleasant and fast on touch screens
* be helpful when debugging input-method related issues
* be quick and easy to (cross)compile
* to be easy to extend (hence the API documentation)

%package phosh-osk-provider
Summary:   Use Stevia as Phosh's default OSK
BuildArch: noarch
Requires:  %{name}
Provides:  phosh-osk = 1.0
Conflicts: phosh-osk
Conflicts: squeekboard-phosh-osk-provider

%description phosh-osk-provider
%{summary}.

%prep
%autosetup -p1 -n %{name}-v%{version_no_tilde _}

%conf
%meson -Dman=true

%build
%meson_build

%install
%meson_install
%find_lang phosh-osk-%{name} --with-man

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/sm.puri.OSK0.desktop

%files -f phosh-osk-%{name}.lang
%doc README.md
%license COPYING
%{_bindir}/phosh-osk-stevia
%{_datadir}/glib-2.0/schemas/mobi.phosh.osk.enums.xml
%{_datadir}/glib-2.0/schemas/mobi.phosh.osk.gschema.xml
%{_datadir}/metainfo/mobi.phosh.Stevia.metainfo.xml
%{_datadir}/phosh-osk-stevia/
%{_mandir}/man1/phosh-osk-stevia.1*

%files phosh-osk-provider
%{_datadir}/applications/sm.puri.OSK0.desktop
%{_userunitdir}/mobi.phosh.OSK.service

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.57.0-10.grus
- Words, gliding and corrections in several languages, Japanese, filling in logins

* Thu Aug 20 2026 Sam Day <me@samcday.com> - 0.57.0-1
- v0.57.0 (fedora#2519772)

* Sun Aug 16 2026 Sam Day <me@samcday.com> - 0.57_rc1-1
- 0.57_rc1 (fedora#2512039)

* Fri Jul 17 2026 Fedora Release Engineering <releng@fedoraproject.org> - 0.56.0-4
- Rebuilt for https://fedoraproject.org/wiki/Fedora_45_Mass_Rebuild

* Tue Jul 07 2026 Sam Day <me@samcday.com> - 0.56.0-1
- v0.56.0

* Wed Jul 01 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.56~rc1-2
- Rebuild for gnome-desktop3

* Sun Jun 28 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.56~rc1-1
- Upstream release 0.56~rc1 (fedora#2491649)

* Mon May 18 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.55.0-1
- Upstream release 0.55.0 (fedora#2478327)

* Sat Apr 04 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.54.0-1
- Upstream release 0.54.0 (fedora#2454798)

* Wed Mar 25 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.54~rc1-1
- Upstream release v0.54~rc1 (fedora#2451153)

* Sat Feb 14 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.53.0-1
- Upstream release 0.53.0 (fedora#2439830)

* Tue Feb 10 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.53~rc1-1
- Upstream release 0.53-rc1

* Sat Jan 17 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.52.1-1
- Upstream release 0.52.1 (fedora#2430374)

* Sat Jan 17 2026 Fedora Release Engineering <releng@fedoraproject.org> - 0.52.0-2
- Rebuilt for https://fedoraproject.org/wiki/Fedora_44_Mass_Rebuild

* Sat Jan 03 2026 Tomi Lähteenmäki <lihis@lihis.net> - 0.52.0-1
- Upstream release 0.52.0 (fedora#2426935)

* Wed Dec 10 2025 Tomi Lähteenmäki <lihis@lihis.net> - 0.51.0-3
- ExcludeArch s390x

* Mon Nov 17 2025 Tomi Lähteenmäki <lihis@lihis.net> - 0.51.0-1
- Upstream release 0.51.0 (fedora#2415073)

* Sun Oct 12 2025 Tomi Lähteenmäki <lihis@lihis.net> - 0.50.1-1
- Upstream release 0.50.1

* Tue Oct 07 2025 Tomi Lähteenmäki <lihis@lihis.net> - 0.48.0-1
- Upstream release 0.48.0 (fedora#2388645)
## END: Generated by rpmautospec
