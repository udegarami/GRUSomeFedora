# SPDX-License-Identifier: MIT
# The Makefile strips the program, so there is nothing for a debug package
%global debug_package %{nil}
Name:           umtp-responder
Version:        2.0.0
Release:        1%{?dist}.grus2
Summary:        Lightweight USB Media Transfer Protocol (MTP) responder
License:        GPL-3.0-or-later
URL:            https://github.com/viveris/uMTP-Responder
Source0:        %{url}/archive/refs/tags/umtprd-%{version}.tar.gz
Source1:        grus-usb-mtp
Source2:        grus-usb-mtp.service
Source3:        grus-usb-mtp-lock.service
Source4:        80-grus-usb-mtp.preset
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  systemd-rpm-macros

%description
umtprd makes a Linux device show up as an MTP device on the computer it is
plugged into, through the kernel's FunctionFS.

%package -n grus-usb-mtp
Summary:        Files of the Mi 9 SE over USB, as with an Android phone
License:        MIT
BuildArch:      noarch
Requires:       umtp-responder = %{version}-%{release}
Requires:       glib2
%{?systemd_requires}

%description -n grus-usb-mtp
Adds MTP to the phone's USB device: pictures, videos, music, documents and
downloads show up in the computer's file manager while the phone is unlocked.

%prep
%autosetup -n uMTP-Responder-umtprd-%{version}

%build
# The Makefile adds its own flags to these, so they come through the environment
CFLAGS="%{optflags}" LDFLAGS="%{build_ldflags}" %make_build

%install
install -D -m 755 umtprd %{buildroot}%{_bindir}/umtprd
install -D -m 755 %{SOURCE1} %{buildroot}%{_libexecdir}/grus-usb-mtp
install -D -m 644 %{SOURCE2} %{buildroot}%{_unitdir}/grus-usb-mtp.service
install -D -m 644 %{SOURCE3} %{buildroot}%{_unitdir}/grus-usb-mtp-lock.service
install -D -m 644 %{SOURCE4} %{buildroot}%{_presetdir}/80-grus-usb-mtp.preset

%post -n grus-usb-mtp
%systemd_post grus-usb-mtp.service grus-usb-mtp-lock.service

%preun -n grus-usb-mtp
%systemd_preun grus-usb-mtp.service grus-usb-mtp-lock.service

%postun -n grus-usb-mtp
%systemd_postun_with_restart grus-usb-mtp.service

%files
%license LICENSE
%doc README.md conf/umtprd.conf
%{_bindir}/umtprd

%files -n grus-usb-mtp
%{_libexecdir}/grus-usb-mtp
%{_unitdir}/grus-usb-mtp.service
%{_unitdir}/grus-usb-mtp-lock.service
%{_presetdir}/80-grus-usb-mtp.preset

%changelog
* Mon Dec 28 2026 Mi 9 SE port <noreply@localhost> - 2.0.0-1.grus2
- Free space of the real disk, the phone's name on the computer, no retry loop if MTP does not fit, on by default

* Mon Dec 28 2026 Mi 9 SE port <noreply@localhost> - 2.0.0-1.grus1
- First package, with the service that adds MTP to the phone's USB device
