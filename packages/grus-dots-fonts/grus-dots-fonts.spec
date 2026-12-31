# SPDX-License-Identifier: MIT
Name:           grus-dots-fonts
Version:        1
Release:        1%{?dist}
Summary:        Dotted figures for the clock of the phone
License:        OFL-1.1
URL:            https://github.com/oliverlalan/Doto
Source0:        GrusDots-Regular.ttf
Source1:        OFL.txt
BuildArch:      noarch

%description
A fixed version of the variable font Doto (round dots, heaviest weight) with a narrower colon, made by mkdots.py. It has its own name because the
licence asks for that in changed versions.

%prep
%setup -q -c -T
cp %{SOURCE1} .

%install
install -Dpm644 %{SOURCE0} %{buildroot}%{_datadir}/fonts/grus-dots/GrusDots-Regular.ttf

%files
%license OFL.txt
%{_datadir}/fonts/grus-dots/

%changelog
* Sun Dec 27 2026 Mi 9 SE port <noreply@localhost> - 1-1
- First package
