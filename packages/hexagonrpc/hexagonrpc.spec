# SPDX-License-Identifier: MIT
Name:           hexagonrpc
Version:        0.5.0
Release:        1%{?dist}
Summary:        Serves files to the audio and sensor processor of Qualcomm phones
License:        GPL-3.0-or-later
URL:            https://github.com/linux-msm/hexagonrpc
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz#/%{name}-%{version}.tar.gz
BuildRequires:  gcc meson

%description
The sensor part of the processor reads its settings through this program. Without it the processor restarts every 40 seconds.

%prep
%autosetup

%build
%meson -Dhexagonrpcd_verbose=false
%meson_build

%install
%meson_install
# grus-support has the unit for this phone; nothing is built against the library
rm -r %{buildroot}%{_libdir}/systemd %{buildroot}%{_libdir}/libhexagonrpc.so

%files
%license COPYING
%{_bindir}/hexagonrpcd
%{_libdir}/libhexagonrpc.so.0.5
%{_libexecdir}/hexagonrpc/
%{_mandir}/man1/hexagonrpcd.1*

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.5.0-1
- First package
