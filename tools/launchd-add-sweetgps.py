#!/usr/bin/env python3
"""Add the GPS service job (sweetgps serve) to iOS's launchd.plist, leaving every other job as it is.

  launchd-add-sweetgps.py IN.plist OUT.plist

IN is the phone's /System/Library/xpc/launchd.plist (binary plist, read by launchd at boot with
launchd_unsecure_cache=1; written by sweet-root-tweaks.py with plistlib, so a plistlib round trip is
byte-identical). The job runs /private/var/mobile/gps/sweetgps serve as root at boot and keeps it running
(KeepAlive, 60 s throttle), like wifid / fseventsd: GPS on demand for iOS's locationd (tools/sweetgps/serve.m).
Undo: put the original file back.
"""
import plistlib
import sys

KEY = '/System/Library/LaunchDaemons/com.sweet.gpsd.plist'
JOB = {
    'Label': 'com.sweet.gpsd',
    'ProgramArguments': ['/private/var/mobile/gps/sweetgps', 'serve'],
    'WorkingDirectory': '/private/var/mobile/gps',
    'RunAtLoad': True,
    'KeepAlive': True,
    'ThrottleInterval': 60,
    'POSIXSpawnType': 'Interactive',
    'EnablePressuredExit': False,
    'EnableTransactions': False,
}


def main():
    src, dst = sys.argv[1], sys.argv[2]
    raw = open(src, 'rb').read()
    plist = plistlib.loads(raw)
    assert plistlib.dumps(plist, fmt=plistlib.FMT_BINARY) == raw, f'{src}: plistlib round trip differs'
    daemons = plist['LaunchDaemons']
    assert KEY not in daemons, f'{KEY} is there already'
    assert not any(j.get('Label') == JOB['Label'] for j in daemons.values()), f'a job {JOB["Label"]} exists already'
    before = plistlib.loads(raw)
    daemons[KEY] = JOB
    out = plistlib.dumps(plist, fmt=plistlib.FMT_BINARY)
    check = plistlib.loads(out)
    assert check['LaunchDaemons'].pop(KEY) == JOB
    assert check == before, 'something else changed'
    open(dst, 'wb').write(out)
    print(f'{dst}: {len(out)} bytes (was {len(raw)}), {len(daemons)} launch daemons (was {len(daemons) - 1}), '
          f'added {JOB["Label"]}')


if __name__ == '__main__':
    main()
