#!/bin/sh
# GPS test 14 (= 13, but 600 s): the new sweetgps hands every fix to iOS's locationd (CLSimulationManager), so Maps should
# show the position while it runs. One 600-s run; results in /var/mobile/gps/run14 (run14/done at the end).
cd /var/mobile/gps || exit 1
# only one GPS run at a time: a second sweetgps on the same GPS links breaks both (2026-12-09)
if ps ax | grep -q '[s]weetgps [0-9]'; then
	echo "$(date): not started, another sweetgps is running:" > busy14.txt
	ps ax | grep '[s]weetgps' >> busy14.txt
	exit 1
fi
rm -f busy14.txt
rm -rf run14 log host.log nmea.txt
mkdir -p run14
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
grep -q '^init 0x64 255:2' gpshost.conf 2>/dev/null || echo "init 0x64 255:2" >> gpshost.conf
cp gpshost.conf run14/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 600 > run14/run.txt 2>&1
mv host.log run14/host.log
mv nmea.txt run14/nmea.txt
if [ -d log ]; then mv log run14/log; fi
ps ax > run14/ps.txt 2>&1
date > run14/done
