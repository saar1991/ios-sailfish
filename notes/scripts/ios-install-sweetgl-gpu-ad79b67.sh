#!/var/mobile/Library/sweetssh/bin/sh
# WP210: the combined sweetgl shim (llvmpipe + softpipe + panfrost, branch llvmpipe-test ad79b67,
# workflow sweetgl-llvmpipe run 48851778790) installed FROM iOS into the first 96 MiB of the shim file
# /usr/standalone/update/ramdisk/arm64SURamDisk.dmg, which backboardd loads (boot-arg sweetenv). The SSH
# bundle at 96 MiB (block 24576) is not touched.
#
# The running backboardd maps the old shim from this file, so the write will make it crash and restart
# (dropbear runs in its own session and stays). The writing part therefore runs detached, logs to
# /var/mobile/sweetgl-install.log and reboots the phone when it is done (verified) or restored (verify failed).
# Test of the script's logic on a PC copy of the layout (sparse 113246235-byte file): check, install, verify,
# the reboot call and the "already installed" answer all as intended.
#
#   sh ios-install-sweetgl-gpu-ad79b67.sh --check     read only: sizes, checksums, the old shim (OLD), the bundle
#   sh ios-install-sweetgl-gpu-ad79b67.sh --install   the same checks, a backup, then the detached write + reboot
#
# The kernel keeps the code signature of a loaded file per vnode, so the rewritten shim only loads after
# the reboot; until then backboardd may fail to start, which is expected.
#
# The new shim still draws with llvmpipe (the CPU) until /var/mobile/gpu/sweetgl-driver says "panfrost".
N=/var/mobile/sweetgl-gpu-ad79b67.dylib
NSHA=9c7067f20b81a35db3fd6a37097f40646c1b2bb97f2341279f392ecef7d659bf
NBYTES=55009920
OLDSHA=766b73dcbc50adfccdd0070d3ebd5cb9ff0cffecafe9bdbca485d97a7f9ea8ba
OLDBYTES=55009424
F=/usr/standalone/update/ramdisk/arm64SURamDisk.dmg
FBYTES=113246235
AREA_BLOCKS=24576
BK=/var/mobile/sweetgl-area-backup-before-ad79b67.bin   # the 606a1cb backup (sweetgl-area-backup.bin) stays
LOG=/var/mobile/sweetgl-install.log
BIN=/var/mobile/Library/sweetssh/bin
PATH=$BIN:$PATH
die() { echo "STOP: $*"; exit 1; }

checks() {
	[ "$(id -u)" = 0 ] || die "run as root"
	[ -f "$N" ] || die "copy the artifact's sweetgl.dylib to $N first"
	[ "$(wc -c < "$N")" -eq "$NBYTES" ] || die "wrong size of $N"
	[ "$(sha256sum < "$N" | cut -d' ' -f1)" = "$NSHA" ] || die "wrong checksum of $N"
	[ "$NBYTES" -lt $((AREA_BLOCKS * 4096)) ] || die "the new shim does not fit below the bundle"
	[ -f "$F" ] || die "no $F"
	[ "$(wc -c < "$F")" -eq "$FBYTES" ] || die "the shim file has an unexpected size"
	[ "$(dd if="$F" bs=4096 skip=$AREA_BLOCKS count=1 2>/dev/null | head -c 8)" = SWSSHB01 ] ||
		die "no SSH bundle at 96 MiB in $F"
	if [ "$(head -c "$NBYTES" "$F" | sha256sum | cut -d' ' -f1)" = "$NSHA" ]; then
		echo "the new shim is already installed (it is loaded from the next boot on)"
		exit 0
	fi
	cur=$(head -c "$OLDBYTES" "$F" | sha256sum | cut -d' ' -f1)
	[ "$cur" = "$OLDSHA" ] || die "the shim file does not hold the expected old shim (first $OLDBYTES bytes: $cur)"
	command -v reboot >/dev/null 2>&1 || die "no reboot command (SSH bundle 4+)"
	command -v sync >/dev/null 2>&1 || die "no sync command (SSH bundle 5)"
	if toybox setsid true > /dev/null 2>&1; then DETACH=setsid; else DETACH=trap; fi
	echo "detach method: $DETACH"
	avail=$(df -k /var/mobile | tail -1 | tr -s ' ' | cut -d' ' -f4)
	[ "${avail:-0}" -gt 200000 ] || die "less than 200 MB free in /var/mobile for the backup"
}

if [ "$1" = --write-detached ]; then
	trap '' HUP PIPE INT TERM
	exec >> "$LOG" 2>&1
	echo "$(date): writer pid $$; writing $N into $F"
	dd if="$N" of="$F" bs=4096 conv=notrunc 2>/dev/null
	sync
	got=$(head -c "$NBYTES" "$F" | sha256sum | cut -d' ' -f1)
	if [ "$got" = "$NSHA" ]; then
		echo "$(date): VERIFIED ($got); rebooting"
	else
		echo "$(date): verify FAILED ($got); restoring the backup"
		dd if="$BK" of="$F" bs=4096 conv=notrunc 2>/dev/null
		sync
		echo "$(date): restored: $(head -c "$OLDBYTES" "$F" | sha256sum | cut -d' ' -f1) (want $OLDSHA); rebooting"
	fi
	sync
	sleep 2
	reboot
	exit 0
fi

[ "$1" = --check ] || [ "$1" = --install ] || die "usage: $0 --check|--install"
checks
if [ "$1" = --check ]; then
	echo "CHECK PASSED: --install would write the new shim ($NBYTES bytes) over the old one in $F and reboot"
	exit 0
fi
dd if="$F" of="$BK" bs=4096 count=$AREA_BLOCKS 2>/dev/null || die "backup failed"
[ "$(head -c "$OLDBYTES" "$BK" | sha256sum | cut -d' ' -f1)" = "$OLDSHA" ] || die "backup does not match"
echo "backup of the shim area: $BK"
: > "$LOG"
# The writer must outlive backboardd (which crashes once its mapped shim changes) and this SSH session:
# its own session when toybox has setsid, and hangups and broken pipes ignored (inherited across exec).
if [ "$DETACH" = setsid ]; then
	( trap '' HUP PIPE INT TERM; exec toybox setsid "$BIN/sh" "$0" --write-detached ) < /dev/null > /dev/null 2>&1 &
else
	( trap '' HUP PIPE INT TERM; exec "$BIN/sh" "$0" --write-detached ) < /dev/null > /dev/null 2>&1 &
fi
echo "INSTALL STARTED: the write runs on its own (log $LOG) and the phone reboots when it is done."
echo "Wait for the reboot, then: ssh root@192.168.7.2 \"cat $LOG\""
