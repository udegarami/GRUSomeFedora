# SPDX-License-Identifier: MIT
%global debug_package %{nil}
Name: rbw
Version: 1.15.0
Release: 1%{?dist}.grus1
Summary: Unofficial Bitwarden command line client (with verification of new devices, pull request 403)
License: MIT
URL: https://github.com/doy/rbw
Source0: https://github.com/doy/rbw/archive/refs/tags/%{version}.tar.gz#/rbw-%{version}.tar.gz
# pull request 403 of the project: signing in from a new device
Patch1: pr403.diff
BuildRequires: cargo gcc
Requires: pinentry
%description
%{summary}.
%prep
%autosetup -p1
%build
# fetches the crates listed in Cargo.lock
cargo build --release --locked
%install
install -Dm755 target/release/rbw %{buildroot}%{_bindir}/rbw
install -Dm755 target/release/rbw-agent %{buildroot}%{_bindir}/rbw-agent
install -Dm644 LICENSE %{buildroot}%{_licensedir}/rbw/LICENSE
%files
%license %{_licensedir}/rbw/LICENSE
%{_bindir}/rbw
%{_bindir}/rbw-agent
