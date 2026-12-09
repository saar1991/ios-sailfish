#!/bin/sh
# GPS test 9 (kernel 0315): the crystal trim as Android's modem sets it (MT6685 CAPID 0x92 = 146; the preloader
# leaves 0x88 because it cannot read the modem's calibration: "md_capid: 0x0"), Android's fresh GPS state
# files (copied by the user into /var/mobile/gps/android), one 300-s run. Results in /var/mobile/gps/run9;
# run9/done appears when it has finished (about 5.5 minutes). The CAPID stays set until the next boot.
cd /var/mobile/gps || exit 1
rm -rf run9 log host.log nmea.txt
mkdir -p run9/old
echo "capid 146" > /dev/sweetctl
if [ -f android/mtkgps.dat ]; then
	for f in mtkgps.dat cache.dat EPO.DAT QEPO.DAT QEPO_BD.DAT QEPO_GA.DAT MTKNAV.DAT MTKNAV.MD5; do
		if [ -f "$f" ]; then cp "$f" run9/old/; fi
		if [ -f "android/$f" ]; then cp "android/$f" "$f"; fi
	done
fi
grep -q '^init 0x2c 0x800002d0' gpshost.conf 2>/dev/null || echo "init 0x2c 0x800002d0" >> gpshost.conf
cp gpshost.conf run9/gpshost.conf
echo "gpsx 0" > /dev/sweetctl
sleep 1
./sweetgps 300 > run9/run.txt 2>&1
mv host.log run9/host.log
mv nmea.txt run9/nmea.txt
if [ -d log ]; then mv log run9/log; fi
date > run9/done
