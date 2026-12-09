#!/bin/sh
# GPS test 13: the new sweetgps hands every fix to iOS's locationd (CLSimulationManager), so Maps should
# show the position while it runs. One 300-s run; results in /var/mobile/gps/run13 (run13/done at the end).
# sweetgps also turns Location Services on (Settings on this phone has no Location Services row) and logs
# what iOS thinks of the location hardware; the script saves the Settings code that shows/hides that row.
cd /var/mobile/gps || exit 1
rm -rf run13 log host.log nmea.txt
mkdir -p run13
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
grep -q '^init 0x64 255:2' gpshost.conf 2>/dev/null || echo "init 0x64 255:2" >> gpshost.conf
cp gpshost.conf run13/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 300 > run13/run.txt 2>&1
mv host.log run13/host.log
mv nmea.txt run13/nmea.txt
if [ -d log ]; then mv log run13/log; fi
ps ax > run13/ps.txt 2>&1
# Settings' Privacy & Security page (PrivacySettingsUI, from the shared cache .23 at 4 KiB block 19329, 87 blocks)
P=/System/Library/PrivateFrameworks/Settings/PrivacySettingsUI.framework
ls -la $P > run13/privacyui-ls.txt 2>&1
for f in $P/*.plist; do [ -f "$f" ] && cp "$f" "run13/privacyui-$(basename "$f")"; done
dd if=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64.23 of=run13/privacyui.bin bs=4096 skip=19329 count=87 > run13/dd.txt 2>&1
date > run13/done
