# SPDX-License-Identifier: MIT
Name:           q6voiced
Version:        0.2
Release:        1%{?dist}
Summary:        Opens the sound path between modem and audio processor during calls
License:        MIT
URL:            https://gitlab.postmarketos.org/postmarketOS/q6voiced
Source0:        q6voiced.c
Source1:        q6voiced.service
BuildRequires:  gcc pkgconfig(dbus-1) pkgconfig(alsa) systemd-rpm-macros
%{?systemd_requires}

%description
postmarketOS' q6voiced, changed to try again until the sound server has switched to the voice profile.

%prep
%setup -q -c -T
cp %{SOURCE0} %{SOURCE1} .

%build
gcc %{build_cflags} -o q6voiced q6voiced.c $(pkg-config --cflags --libs dbus-1 alsa) %{build_ldflags}

%install
install -Dpm755 q6voiced %{buildroot}%{_bindir}/q6voiced
install -Dpm644 q6voiced.service %{buildroot}%{_unitdir}/q6voiced.service

%post
%systemd_post q6voiced.service

%preun
%systemd_preun q6voiced.service

%files
%{_bindir}/q6voiced
%{_unitdir}/q6voiced.service

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.2-1
- First package
