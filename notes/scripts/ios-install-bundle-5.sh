#!/var/mobile/Library/sweetssh/bin/sh
# WP210: SSH bundle 5 (wp210-flash, sweetlog, reboot/poweroff, ps fix; toybox with dd, tr, sync)
# installed FROM iOS: into the shim file at 96 MiB (block 24576), where the
# shim in backboardd unpacks it at the next boot. Only that area changes; the
# shim itself (the first 51 MB, mapped by running processes) is not touched.
#   sh ios-install-bundle-5.sh --check     read only
#   sh ios-install-bundle-5.sh --install   backup of the area, write, verify
B=/var/mobile/sweetssh-bundle-5.bin
SHA=a63604365c12d3d17d4b4461d6fb3cae3ebaa8ebfbb36b6c57b1b4246867d4fe
BYTES=1945880
F=/usr/standalone/update/ramdisk/arm64SURamDisk.dmg
FBYTES=113246235
die() { echo "STOP: $*"; exit 1; }
[ "$1" = --check ] || [ "$1" = --install ] || die "usage: $0 --check|--install"
[ "$(id -u)" = 0 ] || die "run as root"
[ -f "$B" ] || die "copy sweetssh-bundle.bin to $B first"
[ "$(wc -c < "$B")" -eq "$BYTES" ] || die "wrong bundle size"
[ "$(sha256sum < "$B" | cut -d' ' -f1)" = "$SHA" ] || die "wrong bundle checksum"
[ -f "$F" ] || die "no $F"
[ "$(wc -c < "$F")" -eq "$FBYTES" ] || die "the shim file has an unexpected size"
[ "$(dd if="$F" bs=4096 skip=24576 count=1 2>/dev/null | head -c 8)" = SWSSHB01 ] || die "no SSH bundle at 96 MiB in $F"
if [ "$1" = --check ]; then
	echo "CHECK PASSED: --install would replace the bundle at 96 MiB in $F"
	exit 0
fi
dd if="$F" of=/var/mobile/bundle-area-backup.bin bs=4096 skip=24576 2>/dev/null || die "backup failed"
echo "backup of the bundle area: /var/mobile/bundle-area-backup.bin"
dd if="$B" of="$F" bs=4096 seek=24576 conv=notrunc 2>/dev/null || die "write failed (restore: dd if=/var/mobile/bundle-area-backup.bin of=$F bs=4096 seek=24576 conv=notrunc)"
sync
got=$(dd if="$F" bs=4096 skip=24576 2>/dev/null | head -c "$BYTES" | sha256sum | cut -d' ' -f1)
[ "$got" = "$SHA" ] || die "verify failed ($got); restore: dd if=/var/mobile/bundle-area-backup.bin of=$F bs=4096 seek=24576 conv=notrunc"
[ "$(wc -c < "$F")" -eq "$FBYTES" ] || die "the file size changed"
echo "INSTALL VERIFIED: bundle 5 is in place; it is unpacked at the next boot."
