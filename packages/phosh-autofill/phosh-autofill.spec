# SPDX-License-Identifier: MIT
Name:           phosh-autofill
Version:        0.1.0
Release:        1%{?dist}
Summary:        Fill in logins from a Bitwarden vault with the on-screen keyboard
License:        GPL-3.0-or-later
Source0:        phosh-autofill.c
Source1:        mobi.phosh.Autofill.desktop
Source2:        mobi.phosh.Autofill.svg
BuildRequires:  gcc desktop-file-utils pkgconfig(libadwaita-1) pkgconfig(json-glib-1.0)
Requires:       rbw
Requires:       pinentry-gnome3
%global debug_package %{nil}

%description
Shows the logins of a Bitwarden vault, those for the current app first, and hands the chosen one to the on-screen
keyboard, which fills it in. The vault itself is handled by rbw.

%prep
%build
gcc %{build_cflags} -std=gnu17 -Wall -o phosh-autofill %{SOURCE0} $(pkg-config --cflags --libs libadwaita-1 json-glib-1.0) %{build_ldflags}

%install
install -Dpm755 phosh-autofill %{buildroot}%{_bindir}/phosh-autofill
install -Dpm644 %{SOURCE1} %{buildroot}%{_datadir}/applications/mobi.phosh.Autofill.desktop
install -Dpm644 %{SOURCE2} %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/mobi.phosh.Autofill.svg
desktop-file-validate %{buildroot}%{_datadir}/applications/mobi.phosh.Autofill.desktop

%files
%{_bindir}/phosh-autofill
%{_datadir}/applications/mobi.phosh.Autofill.desktop
%{_datadir}/icons/hicolor/scalable/apps/mobi.phosh.Autofill.svg
