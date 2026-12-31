# SPDX-License-Identifier: MIT
Name:           libssc
Version:        0.4.4
Release:        1.grus1%{?dist}
Summary:        Library for the sensors behind Qualcomm's Snapdragon Sensor Core
License:        GPL-3.0-or-later
URL:            https://codeberg.org/DylanVanAssche/libssc
Source0:        https://codeberg.org/DylanVanAssche/libssc/archive/v%{version}.tar.gz#/libssc-v%{version}.tar.gz
BuildRequires:  gcc meson
BuildRequires:  pkgconfig(glib-2.0) pkgconfig(gio-unix-2.0) pkgconfig(qmi-glib) pkgconfig(libprotobuf-c)
BuildRequires:  protobuf-c-compiler protobuf-compiler python3-devel

%description
Talks to the sensor part of the audio/sensor processor of Qualcomm phones over QRTR.
iio-sensor-proxy uses it for the accelerometer, light, proximity and compass sensors.
Packaged for the Xiaomi Mi 9 SE port; library, headers and tools in one package.

%prep
%autosetup -n libssc

%build
%meson
%meson_build

%install
%meson_install
# the Python test server (mocking/) is not needed on the phone, and its byte-compiled files appear only after this list is made
rm -rf %{buildroot}/usr/lib/python3*
find %{buildroot} -depth \( -name 'ssc_server*' -o -name 'ssc-server*' \) -exec rm -rf {} +
(cd %{buildroot} && find . \( -type f -o -type l \) | sed 's|^\.||') > files.list

%files -f files.list

%changelog
* Fri Dec 25 2026 grus port <noreply@localhost> - 0.4.4-1.grus1
- Local package for the Xiaomi Mi 9 SE port
