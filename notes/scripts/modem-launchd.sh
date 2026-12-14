#!/bin/sh
# Start the modem at boot: put launchd-modem.plist (= the phone's launchd.plist with the GPS job, plus the job
# com.sweet.modem, made by tools/launchd-add-sweetmodem.py) in place of /System/Library/xpc/launchd.plist.
# The job runs /var/mobile/modem/sweetfsd -l fsd.log -m autostart nv; sweetfsd starts the modem ("md 6") only
# while /var/mobile/modem/autostart exists (rm it to turn the autostart off, touch it to turn it on).
#
#   sh modem-launchd.sh check     looks only: both files are the expected ones, sweetfsd is new enough
#   sh modem-launchd.sh install   backup to /var/mobile/modem/launchd.plist.gps, then replace in one step (mv)
#   sh modem-launchd.sh undo      the backup back (in one step; the GPS job stays)
# After install or undo: reboot.
OLD=b7419fe178b8c96303068e8e37e4eb223d9da83d7a9a0481f7009b6f57d0e872
NEW=81ef813264288fdde6b6b261c25fb2e536f73f3166781c22a9717daff744dcbb
DIR=/System/Library/xpc
MD=/var/mobile/modem
sum() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
stop() { echo "STOP: $*"; exit 1; }
cur=$(sum $DIR/launchd.plist)
case "$1" in
check)
	ls -l $DIR/launchd.plist
	[ "$cur" = "$NEW" ] && { echo "the modem job is already in launchd.plist"; exit 0; }
	[ "$cur" = "$OLD" ] || stop "launchd.plist is not the expected one (sha256 $cur)"
	[ "$(sum $MD/launchd-modem.plist)" = "$NEW" ] || stop "$MD/launchd-modem.plist missing or not the expected one"
	[ -x $MD/sweetfsd ] || stop "$MD/sweetfsd missing"
	grep -a -q "modem autostart" $MD/sweetfsd || stop "$MD/sweetfsd is the old build (no -l / -m); install the new one first"
	[ -d $MD/nv/nvdata/md ] || stop "$MD/nv has no modem data"
	touch $DIR/.sweet-write-test 2>/dev/null && rm -f $DIR/.sweet-write-test || stop "$DIR is not writable"
	[ -e $MD/autostart ] && echo "autostart switch: on ($MD/autostart exists)" || echo "autostart switch: off (touch $MD/autostart to turn it on)"
	echo "CHECK PASSED: install would back up launchd.plist to $MD/launchd.plist.gps and put launchd-modem.plist in its place"
	;;
install)
	[ "$cur" = "$NEW" ] && { echo "already installed"; exit 0; }
	[ "$cur" = "$OLD" ] || stop "launchd.plist is not the expected one (sha256 $cur)"
	[ "$(sum $MD/launchd-modem.plist)" = "$NEW" ] || stop "$MD/launchd-modem.plist missing or not the expected one"
	grep -a -q "modem autostart" $MD/sweetfsd || stop "$MD/sweetfsd is the old build (no -l / -m)"
	[ -f $MD/launchd.plist.gps ] || cp $DIR/launchd.plist $MD/launchd.plist.gps
	[ "$(sum $MD/launchd.plist.gps)" = "$OLD" ] || stop "the backup $MD/launchd.plist.gps is not the current file"
	cp $MD/launchd-modem.plist $DIR/launchd.plist.new || stop "copy failed"
	chown 0:0 $DIR/launchd.plist.new
	chmod 644 $DIR/launchd.plist.new
	[ "$(sum $DIR/launchd.plist.new)" = "$NEW" ] || { rm -f $DIR/launchd.plist.new; stop "the copy differs"; }
	mv $DIR/launchd.plist.new $DIR/launchd.plist || stop "mv failed (launchd.plist unchanged)"
	sync
	[ "$(sum $DIR/launchd.plist)" = "$NEW" ] || stop "launchd.plist is not the new one after mv"
	ls -l $DIR/launchd.plist
	echo "INSTALLED: launchd.plist now starts sweetfsd (and with $MD/autostart the modem) at boot (backup $MD/launchd.plist.gps). Now: reboot"
	;;
undo)
	[ "$cur" = "$OLD" ] && { echo "launchd.plist has no modem job already"; exit 0; }
	[ "$(sum $MD/launchd.plist.gps)" = "$OLD" ] || stop "no good backup at $MD/launchd.plist.gps"
	cp $MD/launchd.plist.gps $DIR/launchd.plist.new || stop "copy failed"
	chown 0:0 $DIR/launchd.plist.new
	chmod 644 $DIR/launchd.plist.new
	[ "$(sum $DIR/launchd.plist.new)" = "$OLD" ] || { rm -f $DIR/launchd.plist.new; stop "the copy differs"; }
	mv $DIR/launchd.plist.new $DIR/launchd.plist || stop "mv failed"
	sync
	echo "UNDONE: launchd.plist is the GPS-only one again. Now: reboot"
	;;
*)
	echo "usage: sh modem-launchd.sh check|install|undo"
	exit 2
	;;
esac
