#!/bin/bash
# SPDX-License-Identifier: MIT
# Boot image for the Mi 9 SE: mkbootimage.sh LINUX_BUILD_FOLDER BUSYBOX_FOLDER DTBO_FOLDER OUT.img     TRY=1: any restart returns to fastboot
set -euo pipefail
[ $# = 4 ] || { sed -n 3p "$0"; exit 1; }
K=$1/arch/arm64/boot; BB=$2; DTBO=$3; OUT=$4; H=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
file -L "$BB/busybox" | grep -q 'ARM aarch64.*static' || { echo "no static arm64 busybox in $BB"; exit 1; }
# the overlays of the bootloader land in a dummy node; then check that those for this phone (board number 34) can be applied
python3 -I "$H/mksink.py" "$K/dts/qcom/sdm710-xiaomi-grus.dtb" "$W/grus.dtb" "$DTBO"/* > "$W/sink.txt"; head -n 1 "$W/sink.txt"; n=0
for o in "$DTBO"/*; do
	[ "$(fdtget -t u "$o" / qcom,board-id 2>/dev/null)" = "34 0" ] || continue
	fdtoverlay -i "$W/grus.dtb" -o "$W/test.dtb" "$o" || { echo "overlay $o doesn't fit"; exit 1; }; n=$((n + 1))
done
[ $n -gt 0 ] || { echo "no overlay for board 34 in $DTBO: are these the files of a Mi 9 SE?"; exit 1; }
mkdir -p "$W"/r/{bin,lib,dev,proc,sys,run,tmp,etc}
install -m 755 "$H/init" "$W/r/init"; install -m 755 "$BB/busybox" "$BB/busybox-extras" "$W/r/bin/"
install -m 755 "$BB/ld-musl-aarch64.so.1" "$W/r/lib/"; ln -s busybox-extras "$W/r/bin/telnetd"; ln -s busybox-extras "$W/r/bin/udhcpd"
# tiny program: restart into fastboot (made once, kept as "rbl" next to this script)
[ -x "$H/rbl" ] || clang --target=aarch64-linux-gnu -Os -static -nostdlib -ffreestanding -fuse-ld=lld -o "$H/rbl" "$H/rbl.c"
install -m 755 "$H/rbl" "$W/r/bin/rbl"
(cd "$W/r" && find . | sort | cpio -o -H newc -R 0:0 --quiet | gzip -9) > "$W/initramfs"
cat "$K/Image.gz" "$W/grus.dtb" > "$W/kernel"
C="loglevel=7 clk_ignore_unused pd_ignore_unused console=tty0 panic=30 rdinit=/init grus_disk${TRY:+ grus_return} transparent_hugepage_shmem=within_size"
C="$C selinux=0 systemd.gpt_auto=0 audit=0 modules-load=qcom_wdt systemd.watchdog_sec=60 oops=panic"
mkbootimg --kernel "$W/kernel" --ramdisk "$W/initramfs" --base 0 --kernel_offset 0x8000 --ramdisk_offset 0x1000000 --second_offset 0 \
	--tags_offset 0x100 --pagesize 4096 --header_version 0 --cmdline "$C" -o "$OUT"
ls -l "$OUT"
