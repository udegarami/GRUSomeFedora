#!/bin/bash
# SPDX-License-Identifier: MIT
# Phone, user: install.sh LIBRARY | off : Back key for NewPipe (only this app; nothing of the package is changed)
A=net.newpipe.NewPipe; D=$HOME/.var/app/$A/data; L=$D/grus-backkey.so
if [ "$1" = off ]; then flatpak override --user --unset-env=LD_PRELOAD $A; rm -f "$L"; else install -D -m 755 "$1" "$L" && flatpak override --user --env=LD_PRELOAD="$L" $A; fi
flatpak override --user --show $A
