#!/bin/sh
# The launchd job com.sweet.modem runs this at boot with the ssh bundle's dash
# (/var/mobile/Library/sweetssh/bin/sh /var/mobile/modem/modem-boot.sh; iOS has no /bin/sh): the modem's file
# service sweetfsd (any build), logging to fsd.log (the previous boot's in fsd.log.1), and - only while
# /var/mobile/modem/autostart exists - the modem itself ("md 6", 3 s after sweetfsd starts, so /dev/sweetccci
# is open by then; a request that came earlier would wait in its ring anyway). The radio stays off (CFUN 0).
# touch /var/mobile/modem/autostart = on, rm it = off (sweetfsd still runs, the modem stays off).
PATH=/var/mobile/Library/sweetssh/bin:/usr/bin:/bin:/usr/sbin:/sbin   # toybox mv, sleep, date (launchd's PATH has none)
export PATH
cd /var/mobile/modem || exit 1
[ -f fsd.log ] && mv -f fsd.log fsd.log.1
exec >fsd.log 2>&1
if [ -e autostart ]; then
	(
		sleep 3
		if echo md 6 > /dev/sweetctl; then
			echo "$(date +%H:%M:%S) modem autostart: md 6 started the modem service"
		else
			echo "$(date +%H:%M:%S) modem autostart: md 6 failed (already started in this boot?)"
		fi
	) &
else
	echo "$(date +%H:%M:%S) modem autostart is off (touch /var/mobile/modem/autostart to turn it on)"
fi
exec ./sweetfsd /var/mobile/modem/nv
