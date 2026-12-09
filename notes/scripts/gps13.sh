#!/bin/sh
# GPS test 13: the new sweetgps hands every fix to iOS's locationd (CLSimulationManager), so Maps should
# show the position while it runs. One 300-s run; results in /var/mobile/gps/run13 (run13/done at the end).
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
date > run13/done
