#!/bin/sh
# Kernel 0313 GPS test: three 120-s sweetgps runs, with gpsx 0 (as Android), 1 (XO_RFCK1B clock
# forced on) and 3 (clock and the L1 LNA forced on). Results go to /var/mobile/gps/run5;
# run5/done appears when all three are finished (about 7 minutes).
cd /var/mobile/gps || exit 1
rm -rf run5 log host.log nmea.txt
mkdir -p run5
for x in 0 1 3; do
	echo "gpsx $x" > /dev/sweetctl
	sleep 1
	./sweetgps 120 > run5/run-$x.txt 2>&1
	mv host.log run5/host-$x.log
	mv nmea.txt run5/nmea-$x.txt
	if [ -d log ]; then mv log run5/log-$x; fi
	sleep 3
done
echo "gpsx 0" > /dev/sweetctl
date > run5/done
