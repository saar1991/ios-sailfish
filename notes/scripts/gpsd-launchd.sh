#!/bin/sh
# Start the GPS service (sweetgps serve) at boot: put launchd-gps.plist (= the phone's launchd.plist plus the job
# com.sweet.gpsd, made by tools/launchd-add-sweetgps.py) in place of /System/Library/xpc/launchd.plist.
#
#   sh gpsd-launchd.sh check     looks only: both files are the expected ones, the folder is writable
#   sh gpsd-launchd.sh install   backup to /var/mobile/gps/launchd.plist.orig, then replace in one step (mv)
#   sh gpsd-launchd.sh undo      the backup back (in one step)
# After install or undo: reboot.
OLD=ad3551b254f9d1e2feb50085d65688b0334875de864496b29bcc7cb2367f185c
NEW=b7419fe178b8c96303068e8e37e4eb223d9da83d7a9a0481f7009b6f57d0e872
DIR=/System/Library/xpc
GPS=/var/mobile/gps
sum() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
stop() { echo "STOP: $*"; exit 1; }
cur=$(sum $DIR/launchd.plist)
case "$1" in
check)
	ls -l $DIR/launchd.plist
	[ "$cur" = "$NEW" ] && { echo "the GPS service is already in launchd.plist"; exit 0; }
	[ "$cur" = "$OLD" ] || stop "launchd.plist is not the expected one (sha256 $cur)"
	[ "$(sum $GPS/launchd-gps.plist)" = "$NEW" ] || stop "$GPS/launchd-gps.plist missing or not the expected one"
	[ -x $GPS/sweetgps ] || stop "$GPS/sweetgps missing"
	touch $DIR/.sweet-write-test 2>/dev/null && rm -f $DIR/.sweet-write-test || stop "$DIR is not writable"
	echo "CHECK PASSED: install would back up launchd.plist to $GPS/launchd.plist.orig and put launchd-gps.plist in its place"
	;;
install)
	[ "$cur" = "$NEW" ] && { echo "already installed"; exit 0; }
	[ "$cur" = "$OLD" ] || stop "launchd.plist is not the expected one (sha256 $cur)"
	[ "$(sum $GPS/launchd-gps.plist)" = "$NEW" ] || stop "$GPS/launchd-gps.plist missing or not the expected one"
	[ -f $GPS/launchd.plist.orig ] || cp $DIR/launchd.plist $GPS/launchd.plist.orig
	[ "$(sum $GPS/launchd.plist.orig)" = "$OLD" ] || stop "the backup $GPS/launchd.plist.orig is not the original"
	cp $GPS/launchd-gps.plist $DIR/launchd.plist.new || stop "copy failed"
	chown 0:0 $DIR/launchd.plist.new
	chmod 644 $DIR/launchd.plist.new
	[ "$(sum $DIR/launchd.plist.new)" = "$NEW" ] || { rm -f $DIR/launchd.plist.new; stop "the copy differs"; }
	mv $DIR/launchd.plist.new $DIR/launchd.plist || stop "mv failed (launchd.plist unchanged)"
	sync
	[ "$(sum $DIR/launchd.plist)" = "$NEW" ] || stop "launchd.plist is not the new one after mv"
	ls -l $DIR/launchd.plist
	echo "INSTALLED: launchd.plist now starts sweetgps serve at boot (backup $GPS/launchd.plist.orig). Now: reboot"
	;;
undo)
	[ "$cur" = "$OLD" ] && { echo "launchd.plist is the original already"; exit 0; }
	[ "$(sum $GPS/launchd.plist.orig)" = "$OLD" ] || stop "no good backup at $GPS/launchd.plist.orig"
	cp $GPS/launchd.plist.orig $DIR/launchd.plist.new || stop "copy failed"
	chown 0:0 $DIR/launchd.plist.new
	chmod 644 $DIR/launchd.plist.new
	[ "$(sum $DIR/launchd.plist.new)" = "$OLD" ] || { rm -f $DIR/launchd.plist.new; stop "the copy differs"; }
	mv $DIR/launchd.plist.new $DIR/launchd.plist || stop "mv failed"
	sync
	echo "UNDONE: launchd.plist is the original again. Now: reboot"
	;;
*)
	echo "usage: sh gpsd-launchd.sh check|install|undo"
	exit 2
	;;
esac
