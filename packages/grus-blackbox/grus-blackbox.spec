# SPDX-License-Identifier: MIT
Name:           grus-blackbox
Version:        0.1
Release:        1%{?dist}
Summary:        Says which program ran on a processor core that stopped answering
License:        MIT
Source0:        grus-blackbox.c
Source1:        grus-blackbox.service
Source2:        90-grus-recover.conf
BuildRequires:  gcc systemd-rpm-macros
%{?systemd_requires}

%description
A recorder for freezes. One small thread sits on every processor core and writes down the time once a second. When a core stays
silent, another core writes a report to /var/log/grus-blackbox: what ran on the silent core, what waits behind it, its last
interrupts and the end of the kernel log. A kernel setting restarts the phone ten seconds after the kernel itself gives up on a
core, so a freeze ends without the power button. Not tied to one phone.

%prep
%setup -q -c -T
cp %{SOURCE0} %{SOURCE1} %{SOURCE2} .

%build
gcc %{build_cflags} -pthread -o grus-blackbox grus-blackbox.c %{build_ldflags}

%install
install -Dpm755 grus-blackbox %{buildroot}%{_libexecdir}/grus-blackbox
install -Dpm644 grus-blackbox.service %{buildroot}%{_unitdir}/grus-blackbox.service
install -Dpm644 90-grus-recover.conf %{buildroot}%{_sysctldir}/90-grus-recover.conf

%post
%systemd_post grus-blackbox.service
%sysctl_apply 90-grus-recover.conf

%preun
%systemd_preun grus-blackbox.service

%files
%{_libexecdir}/grus-blackbox
%{_unitdir}/grus-blackbox.service
%{_sysctldir}/90-grus-recover.conf

%changelog
* Wed Dec 30 2026 Mi 9 SE port <noreply@localhost> - 0.1-1
- First package
