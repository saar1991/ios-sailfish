#!/bin/sh
# GPS test 10: the new sweetgps (sets CAPID 146 itself, downloads the assistance data from MediaTek over
# Wi-Fi and hands it to libmnl), one 300-s run. Results in /var/mobile/gps/run10; run10/done appears when
# it has finished (about 6 minutes, the downloads take up to 25 s first).
cd /var/mobile/gps || exit 1
rm -rf run10 log host.log nmea.txt
mkdir -p run10
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
cp gpshost.conf run10/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 300 > run10/run.txt 2>&1
mv host.log run10/host.log
mv nmea.txt run10/nmea.txt
if [ -d log ]; then mv log run10/log; fi
ls -l > run10/files.txt
date > run10/done
