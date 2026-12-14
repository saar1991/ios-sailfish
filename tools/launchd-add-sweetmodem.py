#!/usr/bin/env python3
"""Add the modem job (modem-boot.sh: sweetfsd, and the modem start) to iOS's launchd.plist, leaving every other job as it is.

  launchd-add-sweetmodem.py IN.plist OUT.plist

IN is the phone's /System/Library/xpc/launchd.plist (binary plist, read by launchd at boot with
launchd_unsecure_cache=1; a plistlib round trip must be byte-identical). The job runs
/private/var/mobile/Library/sweetssh/bin/sh (the ssh bundle's dash; iOS has no /bin/sh)
/private/var/mobile/modem/modem-boot.sh as root at boot and keeps it running (KeepAlive, 60 s
throttle), like the GPS service (launchd-add-sweetgps.py). modem-boot.sh (notes/scripts) rotates fsd.log,
starts the modem ("md 6", xnu 0341) 3 s later if /var/mobile/modem/autostart exists, and execs sweetfsd
(any build), so removing that file turns the modem autostart off without touching launchd.plist. The
radio stays off (AT+CFUN=0) until something switches it on.
Undo: put the original file back.
"""
import plistlib
import sys

KEY = '/System/Library/LaunchDaemons/com.sweet.modem.plist'
D = '/private/var/mobile/modem'
JOB = {
    'Label': 'com.sweet.modem',
    'ProgramArguments': ['/private/var/mobile/Library/sweetssh/bin/sh', f'{D}/modem-boot.sh'],
    'WorkingDirectory': D,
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
