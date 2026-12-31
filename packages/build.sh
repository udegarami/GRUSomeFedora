#!/bin/bash
# SPDX-License-Identifier: MIT
# build.sh PACKAGE [-bb]: fetch the sources and make the source package, with -bb also the package. Results in ./out/
set -euo pipefail; cd "$(dirname "$0")"; P=${1:?which package?}; O=$PWD/out; T=$O/build/$P; mkdir -p "$T"
S=$(ls "$P"/*.spec); cp -r "$P"/. "$T/"
# packages whose program is in this repository get their files as one archive
[ -d "$P/src" ] && tar -C "$P" --transform "s/^src/$P/" -czf "$T/$P.tar.gz" src
[ -d "$P/files" ] && tar -C "$P" --transform "s/^files/$P/" -czf "$T/$P.tar.gz" files
[ -d "$P/data" ] && cp "$P"/data/* "$T/"
# files that only Fedora's package has (Source or Patch without address) come from its source package
miss=$(cd "$T" && spectool -l "${S##*/}" | sed 's/^[^:]*: //' | while read -r f; do case $f in *://*) ;; *) [ -e "$f" ] || echo "$f";; esac; done)
if [ -n "$miss" ]; then
	mkdir -p "$T/fedora"; cd "$T/fedora"; dnf -q download --srpm "$P"; rpm2cpio "$(ls -t "$P"-*.src.rpm | head -n 1)" | cpio -idmu --quiet; cp $miss "$T/"; cd - > /dev/null
fi
spectool -g -C "$T" "$T/${S##*/}"
D=(--define "_sourcedir $T" --define "_specdir $T" --define "_srcrpmdir $O" --define "_rpmdir $O" --define "_builddir $T/BUILD" --define "_buildrootdir $T/BUILDROOT")
rpmbuild -bs "${D[@]}" "$T/${S##*/}"
if [ "${2:-}" = -bb ]; then sudo dnf -y builddep "$T/${S##*/}"; rpmbuild -bb "${D[@]}" "$T/${S##*/}"; fi
