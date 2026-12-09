#!/bin/sh
# GPS status while a test runs, without the position: which test is running, what was handed to iOS
# (the loc: lines) and the latest 5-second summary with the position cut off.
cd /var/mobile/gps || exit 1
for d in run13 run14; do [ -d $d ] && echo "$d:" $(ls $d); done
[ -f busy14.txt ] && cat busy14.txt
echo "GPS programs running now:"
ps ax | grep -e '[s]weetgps' -e '[g]ps14.sh'
R=""
for d in run14 run13; do
	if [ -f $d/run.txt ] && [ ! -f $d/done ] && ps ax | grep -q '[s]weetgps [0-9]'; then R=$d/run.txt; break; fi
done
if [ -z "$R" ]; then echo "no GPS test running now"; exit 0; fi
echo "running: $R"
grep -e 'loc: Location' -e 'loc: Maps' -e 'loc: CLSim' -e 'loc: fix' -e 'loc: simulation' -e 'loc: CoreLocation' -e 'locwatch:' -e 'cs first fix' $R
last=""
while read -r l; do case "$l" in *" t+"*) last="$l" ;; esac; done < $R
echo "latest: ${last%, *}"
