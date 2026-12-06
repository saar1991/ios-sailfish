#!/bin/bash
# dxb runs patches/*.sh from the XNU source root before applying *.patch.
#
# 0291: IONetworkInterface's link events (KEV_DL_LINK_ON / KEV_DL_LINK_OFF)
# for SWEET. Built into the kernel, kern_event_msg ends in a flexible array
# (MakeInc.def passes -DXNU_KERN_EVENT_DATA_IS_VLA), so the family's event
# struct {kern_event_msg header; uint32_t unit; char if_name[16];} put the
# unit over the family word and came out 44 bytes instead of 48. configd's
# KernelEventMonitor ignores a link event shorter than a net_event_data (24
# bytes after the header), so no Wi-Fi link change reached IPConfiguration:
# DHCP only ran when configd's 2-minute start-up poll happened to see the
# link (0287-0290). The message is laid out by hand here: header, family,
# unit, name, 48 bytes, as with the KPI layout Apple's kext is built with.
set -euo pipefail

[[ "${MACHINE_CONFIG:-}" == SWEET ]] || exit 0
f=iokit/IOKit/network/IONetworkInterface.cpp
[[ -f "$f" ]] || {
    echo "$f missing (0175-stage-ionetworking.sh stages it)" >&2
    exit 1
}

python3 - "$f" <<'PY'
import sys
from pathlib import Path

p = Path(sys.argv[1])
s = p.read_text(errors='surrogateescape')


def fix(old, new):
    global s
    if s.count(old) != 1:
        raise SystemExit('IONetworkInterface.cpp changed: ' + old.strip().splitlines()[0])
    s = s.replace(old, new)


fix('    struct {\n'
    '        kern_event_msg  header;\n'
    '        uint32_t        unit;\n'
    '        char            if_name[IFNAMSIZ];\n'
    '    } event;\n',
    '    /* SWEET 0291: header, family, unit, name (kern_event_msg is a VLA here) */\n'
    '    uint32_t evbuf[(KEV_MSG_HEADER_SIZE + 2 * sizeof(uint32_t) + IFNAMSIZ) / sizeof(uint32_t)];\n'
    '    kern_event_msg * evmsg = (kern_event_msg *) (void *) evbuf;\n'
    '    uint32_t * evdata = &evbuf[KEV_MSG_HEADER_SIZE / sizeof(uint32_t)];\n')

fix('\t\t\t\tbzero(&event, sizeof(event));\n'
    '                event.header.total_size    = sizeof(event);\n'
    '                event.header.vendor_code   = KEV_VENDOR_APPLE;\n'
    '                event.header.kev_class     = KEV_NETWORK_CLASS;\n'
    '                event.header.kev_subclass  = KEV_DL_SUBCLASS;\n'
    '                event.header.event_code    = (type == kIONetworkEventTypeLinkUp) ?\n'
    '                                             KEV_DL_LINK_ON : KEV_DL_LINK_OFF;\n'
    '\t\t\t\tevent.header.event_data[0] = ifnet_family(_backingIfnet);\n'
    '                event.unit                 = ifnet_unit(_backingIfnet);\n'
    '                strncpy(&event.if_name[0], ifnet_name(_backingIfnet), IFNAMSIZ);\n'
    '\n'
    '                ifnet_event(_backingIfnet, &event.header);\n',
    '                bzero(evbuf, sizeof(evbuf));\n'
    '                evmsg->total_size    = (u_int32_t) sizeof(evbuf);\n'
    '                evmsg->vendor_code   = KEV_VENDOR_APPLE;\n'
    '                evmsg->kev_class     = KEV_NETWORK_CLASS;\n'
    '                evmsg->kev_subclass  = KEV_DL_SUBCLASS;\n'
    '                evmsg->event_code    = (type == kIONetworkEventTypeLinkUp) ?\n'
    '                                       KEV_DL_LINK_ON : KEV_DL_LINK_OFF;\n'
    '                evdata[0]            = ifnet_family(_backingIfnet);\n'
    '                evdata[1]            = ifnet_unit(_backingIfnet);\n'
    '                strncpy((char *) &evdata[2], ifnet_name(_backingIfnet), IFNAMSIZ);\n'
    '\n'
    '                ifnet_event(_backingIfnet, evmsg);\n')

p.write_text(s, errors='surrogateescape')
PY

grep -q 'SWEET 0291' "$f"
echo "IONetworkInterface link events: 48-byte KPI layout (SWEET)"
