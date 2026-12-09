#!/bin/sh
# GPS test 11: as test 10, plus init_cfg+0x64 (sv_type_agps_set) = 255 as Android (we sent 0: only GPS was
# heard), and fresh assistance downloads (old stamps removed). One 300-s run, results in /var/mobile/gps/run11.
cd /var/mobile/gps || exit 1
rm -rf run11 log host.log nmea.txt
mkdir -p run11
rm -f agps-*.stamp
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
grep -q '^init 0x64 255:2' gpshost.conf 2>/dev/null || echo "init 0x64 255:2" >> gpshost.conf
cp gpshost.conf run11/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 300 > run11/run.txt 2>&1
mv host.log run11/host.log
mv nmea.txt run11/nmea.txt
if [ -d log ]; then mv log run11/log; fi
ls -l > run11/files.txt
date > run11/done
