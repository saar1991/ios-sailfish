#!/usr/bin/env python3
"""Where a process's time goes, from the kernel's sweetprof samples (PROF lines), by image.

usage: prof-images.py SWEETLOG.txt DYLD_CACHE_HEADER [--proc backboardd] [--syms SYMS.txt] [--rounds 2,3]
                      [--base 0x10b000000] [--slide 0xd4cc000] [--top 25]

  SWEETLOG.txt       strings of a sweetlog (strings -n 4 sweetlog.bin > sweetlog.txt)
  DYLD_CACHE_HEADER  the phone's dyld_shared_cache_arm64 main file (only its image list is read; 2705 images,
                     unslid, from 0x180000000). An Apple file: keep it off GitHub.
  --syms             SYM lines of the shim (sweetgl-llvmpipe workflow, hash_from_run=RUN: "SYM addr name"),
                     to name the shim's functions
  --base / --slide   default: from the shim's "sweetgl: images:" line (dylib base, cache slide), else the slide
                     of a UBT/SMP/CRASH line of the same boot

sweetprof (bsd/dev/sweet_sample.c): every 20 s, "PROF NAME[pid] round R samples N kernel K of all A", per-thread
lines, then the 640 most frequent pcs as "pc:count"; pcs with low bits set are callers (return addresses), the
others the leaf (where the CPU was). Callers are counted once per sample stack, so a caller's count is the
inclusive time of the call it is in.

Output: leaf share by image (self time), caller share by image (time below calls from that image), the top leaf
and caller addresses per image (unslid, for the workflow's dyld_a2s), and the shim's functions when --syms is
given.
"""
import argparse
import bisect
import collections
import re
import struct


def cache_images(path):
    d = open(path, 'rb').read()
    io, ic = struct.unpack_from('<II', d, 0x1c0)
    imgs = []
    for i in range(ic):
        a, _mt, _ino, po, _pad = struct.unpack_from('<QQQII', d, io + i * 32)
        name = d[po:d.index(b'\0', po)].decode()
        imgs.append((a, name.rsplit('/', 1)[-1]))
    imgs.sort()
    return imgs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('cache')
    ap.add_argument('--proc', default='backboardd')
    ap.add_argument('--syms')
    ap.add_argument('--rounds')
    ap.add_argument('--base')
    ap.add_argument('--slide')
    ap.add_argument('--top', type=int, default=25)
    a = ap.parse_args()

    lines = open(a.log, errors='replace').read().splitlines()
    base = int(a.base, 16) if a.base else None
    slide = int(a.slide, 16) if a.slide else None
    for l in lines:
        m = re.search(r'sweetgl: images: sweetgl\.dylib at (0x[0-9a-f]+); shared cache at (0x[0-9a-f]+).*slide (0x[0-9a-f]+)', l)
        if m:
            base = base if base is not None else int(m.group(1), 16)
            slide = slide if slide is not None else int(m.group(3), 16)
    if slide is None:
        for l in lines:
            m = re.search(r'^(?:UBT|SMP|CRASH)\b.*\bslide (0x[0-9a-f]+)', l)
            if m:
                slide = int(m.group(1), 16)
                break
    if slide is None:
        raise SystemExit('no slide: give --slide')
    imgs = cache_images(a.cache)
    iaddr = [x for x, _ in imgs]
    syms = []
    if a.syms:
        for l in open(a.syms, errors='replace'):
            m = re.match(r'(?:.*\s)?SYM ([0-9a-f]+) (\S+)', l.strip())
            if m:
                syms.append((int(m.group(1), 16), m.group(2)))
        syms.sort()
    saddr = [x for x, _ in syms]
    want = set(int(r) for r in a.rounds.split(',')) if a.rounds else None

    def where(pc):
        if pc >= 0xfffffe0000000000:
            return 'kernel', None
        u = pc - slide
        if 0x180000000 <= u < 0x180000000 + 0xaacf8000:
            i = bisect.bisect_right(iaddr, u) - 1
            return (imgs[i][1] if i >= 0 else 'cache?'), u
        if base is not None and base <= pc < base + 0x4000000:
            off = pc - base
            if syms:
                i = bisect.bisect_right(saddr, 0x100000000 + off) - 1
                j = bisect.bisect_right(saddr, off) - 1
                # nm addresses of a dylib start at 0 (or 0x100000000 for some layouts): try both
                if i >= 0 and saddr[i] >= 0x100000000:
                    return 'sweetgl', syms[i][1]
                if j >= 0:
                    return 'sweetgl', syms[j][1]
            return 'sweetgl', off
        return 'other', pc

    leaf = collections.Counter()
    call = collections.Counter()
    leaf_at = collections.defaultdict(collections.Counter)
    call_at = collections.defaultdict(collections.Counter)
    samples = 0
    threads = collections.Counter()
    cur = None
    for l in lines:
        m = re.match(r'PROF (\S+)\[\d+\] round (\d+) samples (\d+) kernel (\d+)', l)
        if m:
            cur = m.group(1) == a.proc and (want is None or int(m.group(2)) in want)
            if cur:
                samples += int(m.group(3))
            continue
        m = re.match(r'PROF round \d+ thread \d+ (.*): (\d+), by cpu', l)
        if m and cur:
            threads[m.group(1)] += int(m.group(2))
            continue
        if l.startswith('PROF ') and cur:
            for pcs, n in re.findall(r'\b([0-9a-f]{6,16}):(\d+)', l):
                pc = int(pcs, 16)
                n = int(n)
                img, at = where(pc & ~3)
                if pc & 3:
                    call[img] += n
                    call_at[img][at] += n
                else:
                    leaf[img] += n
                    leaf_at[img][at] += n
        elif not l.startswith('PROF'):
            pass
    tot = sum(leaf.values())
    print(f'{a.proc}: {samples} samples in the chosen rounds; {tot} leaf samples listed (top 640 pcs a round); '
          f'slide {slide:#x}, dylib base {base:#x}' if base else f'{a.proc}: {samples} samples; slide {slide:#x}, no dylib base')
    print('\nthreads (samples):')
    for t, n in threads.most_common(8):
        print(f'  {n:7d}  {t}')
    print('\nself time by image (% of listed leaf samples):')
    for img, n in leaf.most_common(a.top):
        print(f'  {100 * n / tot:5.1f}%  {img}')
    print('\ntime below calls from each image (callers, % of listed leaf samples; nested calls count in each):')
    for img, n in call.most_common(a.top):
        print(f'  {100 * n / tot:5.1f}%  {img}')
    for img, _ in leaf.most_common(6):
        print(f'\ntop leaf in {img}:')
        for at, n in leaf_at[img].most_common(12):
            s = at if isinstance(at, str) else (f'{at:#x}' if at is not None else '-')
            print(f'  {100 * n / tot:5.1f}%  {s}')
    for img in ['sweetgl', 'QuartzCore']:
        if call_at[img]:
            print(f'\ntop callers in {img} (inclusive):')
            for at, n in call_at[img].most_common(15):
                s = at if isinstance(at, str) else f'{at:#x}'
                print(f'  {100 * n / tot:5.1f}%  {s}')


if __name__ == '__main__':
    main()
