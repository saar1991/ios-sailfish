#!/usr/bin/env python3
"""Add a /arm-io/wlan node to an existing ADT, leaving every other byte as it was.

launchd starts wifid only if the device tree has a node named wlan (found on
the Pixel 1, see mkadt.py); the WP210 tree had none, so iOS showed Wi-Fi off.
The node is the Pixel's (device_type wlan); it gets the next free phandle so
no other node's phandle moves.  Usage: adt-add-wlan.py IN.adt OUT.adt
"""
import struct
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adt  # noqa: E402

cstr = lambda s: s.encode() + b'\0'


def walk(n):
    yield n
    for c in n.children:
        yield from walk(c)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    buf = open(src, 'rb').read()
    root, end = adt.parse(buf)
    assert end == len(buf), f'{src}: {len(buf) - end} trailing bytes'
    assert adt.serialize(root) == buf, f'{src}: does not round-trip'
    arm_io = [c for c in root.children if c.name == 'arm-io']
    assert len(arm_io) == 1, 'no single /arm-io'
    arm_io = arm_io[0]
    assert not any(c.name == 'wlan' for c in arm_io.children), '/arm-io/wlan exists already'
    phs = [struct.unpack('<I', n.prop('AAPL,phandle'))[0] for n in walk(root) if n.prop('AAPL,phandle') is not None]
    assert len(phs) == len(set(phs)), 'duplicate phandles'
    wlan = adt.Node()
    wlan.props = [('name', 0, cstr('wlan')),
                  ('AAPL,phandle', 0, struct.pack('<I', max(phs) + 1)),
                  ('device_type', 0, cstr('wlan')),
                  ('compatible', 0, cstr('wlan-pcie,sailfish'))]
    arm_io.children.append(wlan)
    out = adt.serialize(root)
    open(dst, 'wb').write(out)
    print(f'{dst}: {len(out)} bytes (was {len(buf)}), /arm-io/wlan phandle {max(phs) + 1}')


if __name__ == '__main__':
    main()
