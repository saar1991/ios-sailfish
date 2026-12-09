#!/bin/sh
# GPS test 12 (kernel 0316 + sweetgps with L5): first a 15-s bring-up check of the L5 data link alone
# (/dev/gpsdl1: GPS common + L5 DSP up to its ROM answer, kernel log "L5 DSP ROM OKAY"), then one 300-s
# sweetgps run with L1 + L5 ("l5 1" in gpshost.conf for this run only). Results in /var/mobile/gps/run12;
# run12/done appears when it has finished (about 6 minutes).
cd /var/mobile/gps || exit 1
rm -rf run12 log host.log nmea.txt
mkdir -p run12
ls -l /dev/gpsdl0 /dev/gpsdl1 > run12/devs.txt 2>&1
echo "gpsx 0" > /dev/sweetctl
timeout 15 cat /dev/gpsdl1 > run12/l5-alone.bin 2>run12/l5-alone.err
sleep 2
cp gpshost.conf run12/gpshost.conf.orig
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
grep -q '^init 0x64 255:2' gpshost.conf 2>/dev/null || echo "init 0x64 255:2" >> gpshost.conf
echo "l5 1" >> gpshost.conf
cp gpshost.conf run12/gpshost.conf
./sweetgps 300 > run12/run.txt 2>&1
cp run12/gpshost.conf.orig gpshost.conf
mv host.log run12/host.log
mv nmea.txt run12/nmea.txt
if [ -d log ]; then mv log run12/log; fi
ls -l > run12/files.txt
date > run12/done
