# SPDX-License-Identifier: MIT
Name:           grus-icons
Version:        0.1
Release:        1%{?dist}
Summary:        Icons of all apps in one style
License:        GPL-3.0-or-later AND CC0-1.0
Source0:        grus-icons.tar.gz
BuildArch:      noarch
BuildRequires:  systemd-rpm-macros
Requires:       python3-gobject python3-cairo gdk-pixbuf2 adwaita-icon-theme

%description
Makes an icon theme from the symbols the apps bring for GNOME: white on dark tiles, made of dots, dark on light tiles, or the original icons in grey.
Apps without a symbol get their own icon through a filter (grey, dots or one colour, by style). New apps are added by themselves. "grus-icons symbols" switches it on, "grus-icons off" off.

%prep
%setup -q -n grus-icons

%install
install -Dpm755 grus-icons %{buildroot}%{_bindir}/grus-icons
install -d %{buildroot}%{_datadir}/grus-icons/symbols
install -pm644 symbols/* %{buildroot}%{_datadir}/grus-icons/symbols/
install -Dpm644 grus-icons.path %{buildroot}%{_userunitdir}/grus-icons.path
install -Dpm644 grus-icons.service %{buildroot}%{_userunitdir}/grus-icons.service
install -d %{buildroot}%{_userunitdir}/graphical-session.target.wants
ln -s ../grus-icons.path %{buildroot}%{_userunitdir}/graphical-session.target.wants/grus-icons.path

%files
%{_bindir}/grus-icons
%{_datadir}/grus-icons/
%{_userunitdir}/grus-icons.path
%{_userunitdir}/grus-icons.service
%{_userunitdir}/graphical-session.target.wants/grus-icons.path

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.1-1
- First package
