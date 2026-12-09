#!/bin/sh
# GPS test 8: a 10-minute sweetgps run with Android's ACC_SNR mode (init_cfg+0x2c = 0x800002d0), to see
# whether the fix settles and whether GLONASS/Galileo/BeiDou appear. The init line is added to gpshost.conf
# if missing and kept (it is the right value; sweetgps 721de69 and later use it by default).
# Results go to /var/mobile/gps/run8; run8/done appears when it has finished (about 10.5 minutes).
cd /var/mobile/gps || exit 1
rm -rf run8 log host.log nmea.txt
mkdir -p run8
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
cp gpshost.conf run8/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 600 > run8/run.txt 2>&1
mv host.log run8/host.log
mv nmea.txt run8/nmea.txt
if [ -d log ]; then mv log run8/log; fi
date > run8/done
