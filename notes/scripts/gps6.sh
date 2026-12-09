#!/bin/sh
# Kernel 0314 GPS test: one 180-s sweetgps run as Android does it (gpsx 0). Results go to
# /var/mobile/gps/run6; run6/done appears when it has finished (about 3.5 minutes).
cd /var/mobile/gps || exit 1
rm -rf run6 log host.log nmea.txt
mkdir -p run6
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 180 > run6/run.txt 2>&1
mv host.log run6/host.log
mv nmea.txt run6/nmea.txt
if [ -d log ]; then mv log run6/log; fi
date > run6/done
