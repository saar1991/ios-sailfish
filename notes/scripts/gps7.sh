#!/bin/sh
# GPS test 7 (kernel 0314, sweetgps f388e67): run 6 again with one change, init_cfg+0x2c = 0x800002d0
# as Android sends it (chip version 0x2d0 | mnl.prop ACC_SNR mode 1 -> 0x80000000); we sent 0xc00002d0.
# Results go to /var/mobile/gps/run7; run7/done appears when it has finished (about 3.5 minutes).
cd /var/mobile/gps || exit 1
rm -rf run7 log host.log nmea.txt
mkdir -p run7
if [ -f gpshost.conf ]; then cp gpshost.conf run7/gpshost.conf.orig; fi
echo "init 0x2c 0x800002d0" >> gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 180 > run7/run.txt 2>&1
if [ -f run7/gpshost.conf.orig ]; then cp run7/gpshost.conf.orig gpshost.conf; else rm -f gpshost.conf; fi
mv host.log run7/host.log
mv nmea.txt run7/nmea.txt
if [ -d log ]; then mv log run7/log; fi
date > run7/done
