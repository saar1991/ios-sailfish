#!/bin/sh
# Location Services info (2026-12-09): Settings has no Location Services row and
# +[CLLocationManager setLocationServicesEnabled:YES] from sweetgps left it off.
# Saves the code that decides both (Settings' privacy page, CoreLocation, locationd) and locationd's
# settings files. Results in /var/mobile/gps/locinfo (locinfo/done at the end). Reads only, changes nothing.
O=/var/mobile/gps/locinfo
C=/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64
rm -rf $O
mkdir -p $O
# PrivacySettingsUI (cache .23, 4 KiB block 19329, 87 blocks), CoreLocation (.05, block 16806, 245 blocks)
dd if=$C.23 of=$O/privacyui.bin bs=4096 skip=19329 count=87 >> $O/err.txt 2>&1
dd if=$C.05 of=$O/corelocation.bin bs=4096 skip=16806 count=245 >> $O/err.txt 2>&1
P=/System/Library/PrivateFrameworks/Settings/PrivacySettingsUI.framework
ls -la $P > $O/privacyui-ls.txt 2>&1
for f in $P/*.plist; do [ -f "$f" ] && cp "$f" "$O/privacyui-$(basename "$f")"; done
A=/Applications/Preferences.app
ls -la $A > $O/prefsapp-ls.txt 2>&1
mkdir -p $O/prefsapp
for f in $A/*.plist; do [ -f "$f" ] && cp "$f" $O/prefsapp/; done
ls -l /usr/libexec/locationd > $O/locationd-ls.txt 2>&1
cp /usr/libexec/locationd $O/locationd >> $O/err.txt 2>&1
ps axo user,pid,comm > $O/ps.txt 2>&1
# locationd's settings files (only com.apple.locationd*.plist, no caches)
mkdir -p $O/prefs
for d in /var/root/Library/Preferences /var/mobile/Library/Preferences /private/var/db/locationd/Library/Preferences \
	/private/var/db/locationd/Library/Preferences/ByHost /var/root/Library/Preferences/ByHost; do
	ls -la $d >> $O/prefs-ls.txt 2>&1
	for f in $d/com.apple.locationd*.plist; do [ -f "$f" ] && cp "$f" "$O/prefs/$(echo "$d" | tr / _)_$(basename "$f")"; done
done
ls -la /private/var/db/locationd >> $O/prefs-ls.txt 2>&1
date > $O/done
