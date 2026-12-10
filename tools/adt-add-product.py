#!/usr/bin/env python3
"""Add a /product node to an existing ADT, leaving every other byte as it was.

MobileGestalt identifies the model by IODeviceTree:/product "product-id"
(20 bytes; libMobileGestalt matches it against its table of 372 Apple
products). Without it MGIsDeviceOfType is false for every model, so
locationd's hardware type stays unknown and it has no location providers
(not even the simulated one).

The properties come from the real iPhone 8 tree (D20AP, an Apple artifact:
keep it and the output out of git). By default only the identity is copied
(product-id, product-name, product-description); --all copies every /product
property and child node except the syscfg placeholders, with the display
gamut set to sRGB as in mkadt.py; --with=a,b/c adds single properties to the
identity (a = /product a, b/c = /product/b c, the child node made as needed).
New nodes get the next free phandles.

MobileGestalt reads /product through obfuscated property names
(base64(md5("MGCopyAnswer" + name)), like its question names), e.g.
gps = /product gps-capable, DeviceSupportsNavigation = /product/maps navigation
(libMobileGestalt question table, 2026-12-10).

Usage: adt-add-product.py IN.adt D20AP.adt OUT.adt [--all | --with=PROP,NODE/PROP,...]
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adt  # noqa: E402

IDENTITY = ('product-id', 'product-name', 'product-description')


def walk(n):
    yield n
    for c in n.children:
        yield from walk(c)


def load_tree(path):
    buf = adt.load(path)
    root, end = adt.parse(buf)
    assert end == len(buf), f'{path}: {len(buf) - end} trailing bytes'
    assert adt.serialize(root) == buf, f'{path}: does not round-trip'
    return buf, root


def strip(node, next_ph):
    """Copy of node without placeholder properties, with new phandles."""
    n = adt.Node()
    n.props = []
    for k, f, v in node.props:
        if f:
            continue
        if k == 'AAPL,phandle':
            v = struct.pack('<I', next_ph[0])
            next_ph[0] += 1
        elif k in ('artwork-display-gamut', 'display-gamut'):
            v = b'sRGB\0'
        n.props.append((k, 0, v))
    n.children = [strip(c, next_ph) for c in node.children]
    return n


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if len(args) != 3:
        raise SystemExit(__doc__)
    src, ref, dst = args
    buf, root = load_tree(src)
    _, d20 = load_tree(ref)
    assert d20.prop('target-sub-type') == b'D20AP\0', f'{ref} is not the D20AP tree'
    assert not any(c.name == 'product' for c in root.children), '/product exists already'
    prod = [c for c in d20.children if c.name == 'product']
    assert len(prod) == 1, f'{ref}: no single /product'
    prod = prod[0]
    pid = prod.prop('product-id')
    assert pid is not None and len(pid) == 20, 'product-id is not 20 bytes'

    phs = [struct.unpack('<I', n.prop('AAPL,phandle'))[0] for n in walk(root) if n.prop('AAPL,phandle') is not None]
    assert len(phs) == len(set(phs)), 'duplicate phandles'
    next_ph = [max(phs) + 1]
    if '--all' in sys.argv:
        node = strip(prod, next_ph)
    else:
        node = adt.Node()
        node.props = [('name', 0, b'product\0'), ('AAPL,phandle', 0, struct.pack('<I', next_ph[0]))]
        next_ph[0] += 1
        node.props += [(k, 0, prod.prop(k)) for k in IDENTITY if prod.prop(k) is not None]
        extra = [a.split('=', 1)[1] for a in sys.argv if a.startswith('--with=')]
        for item in (x for e in extra for x in e.split(',') if x):
            if '/' in item:
                child_name, k = item.split('/', 1)
                src = [c for c in prod.children if c.name == child_name]
                assert len(src) == 1, f'{ref}: no single /product/{child_name}'
                v = src[0].prop(k)
                assert v is not None and not any(f for kk, f, _ in src[0].props if kk == k), f'/product/{item}: missing or placeholder'
                tgt = [c for c in node.children if c.name == child_name]
                if not tgt:
                    c = adt.Node()
                    c.props = [('name', 0, child_name.encode() + b'\0'), ('AAPL,phandle', 0, struct.pack('<I', next_ph[0]))]
                    next_ph[0] += 1
                    node.children.append(c)
                    tgt = [c]
                tgt[0].props.append((k, 0, v))
            else:
                v = prod.prop(item)
                assert v is not None and not any(f for kk, f, _ in prod.props if kk == item), f'/product {item}: missing or placeholder'
                node.props.append((item, 0, v))
    root.children.append(node)
    out = adt.serialize(root)
    # Everything before the new node is unchanged except the root child count.
    assert out[8:len(buf)] == buf[8:], 'existing nodes changed'
    open(dst, 'wb').write(out)
    names = [k for k, _, _ in node.props if k not in ('name', 'AAPL,phandle')]
    for c in node.children:
        names += [f'{c.name}/{k}' for k, _, _ in c.props if k not in ('name', 'AAPL,phandle')]
    print(f'{dst}: {len(out)} bytes (was {len(buf)}), /product phandle {struct.unpack("<I", node.prop("AAPL,phandle"))[0]},'
          f' {len(names)} properties, {len(node.children)} child nodes, product-id {pid.hex()}')
    if len(names) < 20:
        print('  ' + ', '.join(names))


if __name__ == '__main__':
    main()
