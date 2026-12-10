#!/bin/sh
# Status of the GPS service (sweetgps serve), without the position: is serve running, is a GPS run active,
# what serve decided lately (serve.log) and what the current run handed to iOS.
# In service mode sweetgps's own lines carry no position; the t+ line is cut at the last comma anyway.
cd /var/mobile/gps || exit 1
echo "GPS programs running now:"
ps ax | grep -e '[s]weetgps' -e '[g]ps14.sh'
echo "serve.log (last 15 lines):"
[ -f serve.log ] && tail -n 15 serve.log
if [ -f serve-run.txt ]; then
	echo "current or last GPS run (serve-run.txt):"
	grep -e 'loc: CLSim' -e 'loc: fix' -e 'loc: no fix' -e 'loc: simulation' -e 'stopping (' -e 'stop:' -e 'mtk_gps_mnl_stop' -e 'handler was replaced' -e 'done:' -e 'another GPS run' serve-run.txt | tail -n 10
	last=""
	while read -r l; do case "$l" in *" t+"*) last="$l" ;; esac; done < serve-run.txt
	[ -n "$last" ] && echo "latest: ${last%, *}"
fi
