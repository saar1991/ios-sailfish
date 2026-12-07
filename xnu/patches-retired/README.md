# Retired xnu patches

0292-0301 were the diagnostics (standby heartbeat and watch, reset reason
and preloader/LK log dumps, PM / user client / driver power / PMIC write
logging, test switches) used to find why the WP210 restarted ~77 s after a
power key press: the MT6363's power key interrupt was never answered.

They are no longer applied. `xnu/patches/0302-wp210-standby-restart-fix.patch`
applies on top of 0291 and keeps only the fix (acknowledging the MT6363 key
interrupts), 0292's periodic sync, and 0300's raw-device copyout fix.
