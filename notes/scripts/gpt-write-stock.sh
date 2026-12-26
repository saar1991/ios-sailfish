#!/system/bin/sh
# Give userdata its stock size back: write the ORIGINAL GPT copies saved on 2026-11-12 (gpt_main.bin = LBA 1-4,
# gpt_tail.bin = LBA 124960760-124960767 of /dev/block/sdc, 4 KiB sectors) over the iOS-layout ones.
# gpt-restore-userdata.py recomputed the stock table from today's dump and got exactly these bytes.
#   sh gpt-write-stock.sh check     read only: device, current table = the iOS layout, the two files are the originals
#   sh gpt-write-stock.sh install   check, then backup copy first, then primary, each read back and compared
# Afterwards: reboot, then factory reset (Settings) so Android formats userdata at full size (this erases iOS).
D=${D:-/dev/block/sdc}
T=${T:-/data/local/tmp}
BB=${BB:-/data/adb/magisk/busybox}
MAIN_OLD=e934ebd68a3b73019849612704b495e587a7bca5434511b27404d56f270d71b3   # LBA 1-4 now (gpt_main_new.bin)
TAIL_OLD=be3a63c4967c297f988fa536a31f8bed6f4cfd3f6801743681821ffd35797811   # LBA 124960760-767 now (gpt_tail_new.bin)
MAIN_NEW=6bbe90eade660d829edbb6ac6270ece0cbc5a0dd1cac1dd5843fe108df2090cf   # gpt_main.bin (original)
TAIL_NEW=c18f676ba596afe98cebc23cbbe117aaff13ea30fd59a54590d08dec86e49fb7   # gpt_tail.bin (original)
TAIL_LBA=124960760
stop() { echo "STOP: $*"; exit 1; }
rd() { $BB dd if=$D bs=4096 skip=$1 count=$2 iflag=direct 2>/dev/null | $BB sha256sum | cut -d' ' -f1; }
fsum() { $BB sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
check() {
	[ -x $BB ] || stop "$BB missing (Magisk's busybox, for direct reads)"
	[ -b $D ] || stop "$D is not a block device"
	# Android's sh does 32-bit arithmetic: use the 512-byte sector count (fits), not the byte size
	sectors=$(blockdev --getsz $D) || stop "blockdev failed"
	blocks=$((sectors / 8))
	echo "sdc: $sectors sectors of 512 bytes = $blocks blocks of 4 KiB"
	[ $blocks -ge $((TAIL_LBA + 8)) ] || stop "sdc is smaller than the GPT says"
	[ "$(fsum $T/gpt_main.bin)" = "$MAIN_NEW" ] || stop "$T/gpt_main.bin missing or not the original"
	[ "$(fsum $T/gpt_tail.bin)" = "$TAIL_NEW" ] || stop "$T/gpt_tail.bin missing or not the original"
	m=$(rd 1 4); t=$(rd $TAIL_LBA 8)
	if [ "$m" = "$MAIN_NEW" ] && [ "$t" = "$TAIL_NEW" ]; then echo "the stock table is already on the phone"; exit 0; fi
	[ "$m" = "$MAIN_OLD" ] || stop "LBA 1-4 are not the iOS-layout table (sha256 $m)"
	[ "$t" = "$TAIL_OLD" ] || stop "LBA $TAIL_LBA-$((TAIL_LBA + 7)) are not the iOS-layout backup table (sha256 $t)"
	echo "current table: iOS layout (userdata 3553280-119713535), primary and backup as written on 2026-11-12"
}
case "$1" in
check)
	check
	echo "CHECK PASSED: install would write gpt_tail.bin at LBA $TAIL_LBA and gpt_main.bin at LBA 1 (userdata back to 3553280-124956663)"
	;;
install)
	check
	$BB dd if=$T/gpt_tail.bin of=$D bs=4096 seek=$TAIL_LBA count=8 conv=notrunc,fsync 2>/dev/null || stop "backup write failed (primary untouched)"
	[ "$(rd $TAIL_LBA 8)" = "$TAIL_NEW" ] || stop "backup copy reads back wrong (primary untouched); send me this output"
	echo "backup table written and verified"
	$BB dd if=$T/gpt_main.bin of=$D bs=4096 seek=1 count=4 conv=notrunc,fsync 2>/dev/null || stop "primary write failed; send me this output"
	[ "$(rd 1 4)" = "$MAIN_NEW" ] || stop "primary reads back wrong; send me this output"
	sync
	echo "INSTALLED: both GPT copies are the stock ones again (userdata 3553280-124956663). Now: reboot, then factory reset."
	;;
*)
	echo "usage: sh gpt-write-stock.sh check|install"
	exit 2
	;;
esac
