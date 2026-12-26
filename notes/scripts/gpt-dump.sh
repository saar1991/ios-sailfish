#!/system/bin/sh
# Read-only: copy the GPT of UFS LUN 2 (/dev/block/sdc, 4 KiB sectors: userdata and the iOS volume live there)
# to /data/local/tmp, for tools/gpt-restore-userdata.py on the PC. Writes nothing to the device.
#   adb push gpt-dump.sh /data/local/tmp/ && adb shell "su -c 'sh /data/local/tmp/gpt-dump.sh'"
#   adb pull /data/local/tmp/gpt-primary.bin && adb pull /data/local/tmp/gpt-backup.bin
D=/dev/block/sdc
O=/data/local/tmp
sectors=$(blockdev --getsz $D) || { echo "STOP: blockdev failed"; exit 1; }   # 512-byte sectors: fits 32-bit sh math
blocks=$((sectors / 8))
echo "sdc: $sectors sectors = $blocks blocks of 4 KiB, last LBA $((blocks - 1))"
dd if=$D of=$O/gpt-primary.bin bs=4096 count=8 2>/dev/null || { echo "STOP: primary read failed"; exit 1; }
dd if=$D of=$O/gpt-backup.bin bs=4096 skip=$((blocks - 8)) count=8 2>/dev/null || { echo "STOP: backup read failed"; exit 1; }
chmod 644 $O/gpt-primary.bin $O/gpt-backup.bin
ls -l $O/gpt-primary.bin $O/gpt-backup.bin
sha256sum $O/gpt-primary.bin $O/gpt-backup.bin
echo "DONE (read only)"
