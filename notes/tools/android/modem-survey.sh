#!/system/bin/sh
# wp210 modem survey (Android, root, READ-ONLY). Run it within a few minutes of booting Android, so the
# kernel log still has the modem's start. Writes /sdcard/modem-survey.txt and /sdcard/modem-fdt.dtb.
# Long digit strings (IMEI-like, 14-17 digits) and the serial number are blanked in the text file.
O=/sdcard/modem-survey.txt
: > $O
sec() { echo "" >> $O; echo "===== $* =====" >> $O; }
run() { sec "$*"; sh -c "$*" >> $O 2>&1; }

run "uname -a; cat /proc/version; uptime"
run "cat /proc/cmdline"
run "getprop | grep -i -E 'ril|ccci|modem|gsm|radio|telephony|sim|\.md|md\.|mdlog|ims|volte|dpmaif|ccmni|mddp|ro.vendor.mtk|ro.board|ro.hardware|ro.product.board'"

run "lsmod | wc -l; lsmod | grep -i -E 'ccci|ccmni|dpmaif|ccif|cldma|md|modem|cpif|clkbuf|mtk_ril'"
run "ls -l /vendor/lib/modules | grep -i -E 'ccci|ccmni|dpmaif|ccif|cldma|md|modem|mddp'"
run "cat /proc/modules | grep -i -E 'ccci|ccmni|dpmaif|ccif|cldma|mddp|md_'"
run "dmesg | grep -i -E 'ccci|ccif|cldma|dpmaif|ccmni|md1|mdee|md_boot|modem|mdsys|mddp|md_cd|md_init|md_sys|mdreg|\[md|mdhw|mdpm|md_pwr|md_dev|ccmni|port_' | head -800"
run "dmesg | head -5; dmesg | tail -3"

run "ls -l /dev | grep -i -E 'ccci|ttyC|ccmni|md|eemcs|emd|radio'"
run "ls -l /dev/radio 2>/dev/null"
run "ls -R /sys/kernel/ccci 2>/dev/null | head -150"
for f in $(find /sys/kernel/ccci -type f 2>/dev/null | head -80); do
  echo "--- $f" >> $O; head -c 600 "$f" >> $O 2>&1; echo >> $O
done
run "ls /sys/class | grep -i -E 'ccci|md'; ls -l /sys/class/ccci_node 2>/dev/null | head -60"
run "cat /proc/interrupts | grep -i -E 'ccif|cldma|dpmaif|ccci|md|wdt'"
run "cat /proc/iomem | grep -i -E 'md|ccci|ccif|cldma|dpmaif|reserved|modem'"

run "ps -A -o PID,PPID,USER,ARGS | grep -i -E 'ccci|ril|gsm0710|mdinit|md_init|fsd|nvram|terservice|mdlog|emdlogger|atci|mtkfusion|radio|ims|mddp|wfca|volte|md_monitor|mdmi|meta' | grep -v grep"
run "grep -l -i -E 'ccci|md_init|mdinit|ccci_fsd|gsm0710|rild|mtkfusionrild' /vendor/etc/init/*.rc /system/etc/init/*.rc /odm/etc/init/*.rc 2>/dev/null"
for f in $(grep -l -i -E 'ccci|md_init|mdinit|ccci_fsd|gsm0710|rild|mtkfusionrild' /vendor/etc/init/*.rc 2>/dev/null | head -25); do
  sec "rc $f"; cat "$f" >> $O
done
run "ip -o link | grep -i -E 'ccmni|rmnet|ccemni|mdd'"

run "ls -l /dev/block/by-name | grep -i -E 'md1|nv|protect|mcf|proinfo|md_'"
run "dd if=/dev/block/by-name/md1img_a bs=1024 count=8 2>/dev/null | od -A x -t x1z | head -260"
run "ls -la /mnt/vendor /mnt/vendor/nvdata /mnt/vendor/nvcfg 2>/dev/null | head -60"
run "find /mnt/vendor/nvdata/md /mnt/vendor/nvdata/md_cmn /mnt/vendor/nvdata/APCFG 2>/dev/null -maxdepth 2 | head -120"
run "ls /vendor/firmware | grep -i -E 'md|modem|mcf|dsp' ; ls -la /vendor/etc/mdota /vendor/etc/firmware 2>/dev/null | head -40"

run "ls /proc/device-tree/reserved-memory"
run "find /proc/device-tree -maxdepth 3 \( -iname '*ccci*' -o -iname '*mddriver*' -o -iname '*ccif*' -o -iname '*dpmaif*' -o -iname '*cldma*' -o -iname 'md@*' -o -iname '*mdcldma*' -o -iname '*modem*' \)"
cat /sys/firmware/fdt > /sdcard/modem-fdt.dtb 2>/dev/null

run "cat /proc/pl_lk 2>/dev/null | grep -i -E 'md|ccci|modem|dsp|mpu|emi' | head -300"
run "ls /sys/fs/pstore 2>/dev/null; ls /proc | grep -i -E 'lk|pl_'"

run "logcat -b radio -d 2>/dev/null | head -250"
run "logcat -b radio -d 2>/dev/null | grep -i -E 'sim|radio_power|registration|error|fail|ready|modem' | tail -150"
run "logcat -d 2>/dev/null | grep -i -E 'ccci|mdinit|md_init|fsd|ccci_fsd|mtkfusionrild|gsm0710' | head -200"

# blank IMEI-like numbers and the serial number
sed -i -E 's/[0-9]{14,17}/<n>/g; s/(serialno=)[^ ]*/\1<x>/g; s/(ro\.serialno\]: \[)[^]]*/\1<x>/g' $O
echo "done: $(wc -l < $O) lines in $O, fdt $(ls -l /sdcard/modem-fdt.dtb 2>/dev/null | awk '{print $5}') bytes"
