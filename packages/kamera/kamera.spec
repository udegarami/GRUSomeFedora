# SPDX-License-Identifier: MIT
Name:           kamera
Version:        0.1
Release:        1%{?dist}
Summary:        Camera app for the Xiaomi Mi 9 SE
License:        GPL-3.0-or-later
Source0:        %{name}.tar.gz
ExclusiveArch:  aarch64
BuildRequires:  gcc-c++ desktop-file-utils glib2-devel libjpeg-turbo-devel
BuildRequires:  pkgconfig(libcamera) pkgconfig(libadwaita-1) pkgconfig(gtk4) pkgconfig(egl) pkgconfig(glesv2)
BuildRequires:  pkgconfig(gstreamer-app-1.0) pkgconfig(gstreamer-video-1.0) pkgconfig(gstreamer-allocators-1.0)
BuildRequires:  pkgconfig(zxing) pkgconfig(tesseract)
Requires:       tesseract-script-latin
Requires:       libcamera-ipa gstreamer1-plugins-good gstreamer1-plugins-bad-free

%description
Photos merged from several raw images, and videos with stabiliser and the phone's video chip. Made for the four cameras of this phone and the changed libcamera
that belongs to it.

%prep
%autosetup -n %{name}

%build
F="%{build_cxxflags} -std=c++20 -O3 -march=armv8.2-a+dotprod -mtune=cortex-a75 -ffast-math -Wno-deprecated-declarations"
G=$(pkg-config --cflags zxing tesseract libcamera libadwaita-1 gtk4 gstreamer-app-1.0 gstreamer-video-1.0 gstreamer-allocators-1.0 egl glesv2)
glib-compile-resources --sourcedir=data --generate-source --target=res.c data/kamera.gresource.xml
gcc %{build_cflags} $G -c res.c -o res.o
for f in cam main stack jpeg record convert loud steady code text; do echo $f; done | xargs -P %{_smp_build_ncpus} -I@ g++ $F $G -c @.cpp -o @.o
g++ %{build_ldflags} -o kamera *.o $(pkg-config --libs zxing tesseract libcamera libadwaita-1 gtk4 gstreamer-app-1.0 gstreamer-video-1.0 gstreamer-allocators-1.0 egl glesv2) -ljpeg -lpthread

%install
install -Dpm755 kamera %{buildroot}%{_bindir}/kamera
install -Dpm644 data/page.grus.Kamera.desktop %{buildroot}%{_datadir}/applications/page.grus.Kamera.desktop
install -Dpm644 data/page.grus.Kamera.svg %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/page.grus.Kamera.svg
desktop-file-validate %{buildroot}%{_datadir}/applications/page.grus.Kamera.desktop

%files
%{_bindir}/kamera
%{_datadir}/applications/page.grus.Kamera.desktop
%{_datadir}/icons/hicolor/scalable/apps/page.grus.Kamera.svg

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 0.1-1
- First package
