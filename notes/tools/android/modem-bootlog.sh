#!/system/bin/sh
# wp210 modem boot log (Android, root, READ-ONLY): the CCCI driver's own logs of how Android powered the modem on
# and did the boot handshake (they survive long after dmesg has moved on). Writes /sdcard/modem-bootlog.txt.
# IMEI-like numbers (14-17 digits) are blanked.
O=/sdcard/modem-bootlog.txt
: > $O
sec() { echo "" >> $O; echo "===== $* =====" >> $O; }
sec "uptime"; uptime >> $O 2>&1
sec "ls /proc | grep ccci"; ls -l /proc | grep -i ccci >> $O 2>&1
sec "/proc/ccci_dump"; cat /proc/ccci_dump >> $O 2>&1
sec "/proc/ccci_log (3 s)"; timeout 3 cat /proc/ccci_log >> $O 2>&1
sec "/sys/kernel/ccci/md_chn"; cat /sys/kernel/ccci/md_chn >> $O 2>&1
sec "/sys/kernel/ccci/boot, lk_md"; cat /sys/kernel/ccci/boot /sys/kernel/ccci/lk_md >> $O 2>&1
sed -i -E 's/[0-9]{14,17}/<n>/g' $O
echo "done: $(wc -l < $O) lines in $O"
