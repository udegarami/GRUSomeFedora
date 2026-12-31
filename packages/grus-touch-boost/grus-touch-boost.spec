# SPDX-License-Identifier: MIT
Name:           grus-touch-boost
Version:        0.2
Release:        1%{?dist}
Summary:        Faster graphics while the screen of a Xiaomi Mi 9 SE is touched
License:        GPL-3.0-or-later
Source0:        grus-touch-boost.c
Source1:        grus-touch-boost.service
BuildRequires:  gcc systemd-rpm-macros
%{?systemd_requires}

%description
The graphics chip's clock follows its load in steps of 50 ms, but a page slides in within 300 ms. This small service raises the lowest clock
of the graphics chip and lets apps run on the fast cores while a finger is on the screen and shortly after. It sleeps the rest of the time.
The patched phoc tells it through a pipe when something moves without a finger.

%prep

%build
gcc %{optflags} %{build_ldflags} -o %{name} %{SOURCE0}

%install
install -Dpm 755 %{name} %{buildroot}%{_libexecdir}/%{name}
install -Dpm 644 %{SOURCE1} %{buildroot}%{_unitdir}/%{name}.service

%post
%systemd_post %{name}.service

%preun
%systemd_preun %{name}.service

%postun
%systemd_postun_with_restart %{name}.service

%files
%{_libexecdir}/%{name}
%{_unitdir}/%{name}.service

%changelog
* Mon Dec 28 2026 Mi 9 SE port <noreply@localhost> - 0.2-1
- First package
