#!/usr/bin/env python3
"""Undo the iOS space: give userdata its stock size again in the GPT of UFS LUN 2 (4 KiB sectors).

  gpt-restore-userdata.py gpt-primary.bin gpt-backup.bin [OUTDIR]

The inputs come from gpt-dump.sh (primary = LBA 0-7, backup = the last 8 LBAs of /dev/block/sdc). For the iOS
port, userdata (GPT entry 70) was shrunk from 3553280-124956663 to 3553280-119713535 by changing only that entry's
last LBA and the CRCs (wp210/README.md, "The iOS root"). This puts the last LBA back to 124956663, recomputes the
entry-array and header CRCs of both copies, and checks that nothing else differs. It writes
gpt-primary-restored.bin / gpt-backup-restored.bin (same size and position as the inputs) and prints the sha256 of
inputs and outputs. It refuses if anything is not exactly as expected.
"""
import hashlib
import os
import struct
import sys
import zlib

SECTOR = 4096
ENTRY = 70                  # GPT entry number (1-based)
FIRST = 3553280
SHRUNK_LAST = 119713535
STOCK_LAST = 124956663


def stop(msg):
    print('STOP:', msg)
    sys.exit(1)


def header(blob, off):
    h = bytearray(blob[off:off + SECTOR])
    if h[:8] != b'EFI PART':
        stop(f'no GPT header at byte {off}')
    hsize, hcrc = struct.unpack_from('<II', h, 12)
    my, alt, fu, lu = struct.unpack_from('<QQQQ', h, 24)
    elba, nent, esize, ecrc = struct.unpack_from('<QIII', h, 72)
    t = bytearray(h[:hsize])
    t[16:20] = b'\0\0\0\0'
    if zlib.crc32(t) & 0xffffffff != hcrc:
        stop(f'header CRC wrong at byte {off}')
    return dict(raw=h, hsize=hsize, my=my, alt=alt, fu=fu, lu=lu, elba=elba, nent=nent, esize=esize, ecrc=ecrc)


def entries(blob, start, h):
    n = h['nent'] * h['esize']
    e = bytearray(blob[start:start + n])
    if len(e) != n:
        stop('entry array outside the dump')
    if zlib.crc32(e) & 0xffffffff != h['ecrc']:
        stop('entry array CRC wrong')
    return e


def parts(e, h):
    out = []
    for i in range(h['nent']):
        r = e[i * h['esize']:(i + 1) * h['esize']]
        if r[:16] == b'\0' * 16:
            continue
        first, last = struct.unpack_from('<QQ', r, 32)
        name = r[56:128].decode('utf-16-le').split('\0')[0]
        out.append((i + 1, name, first, last))
    return out


def fix(blob, hoff, eoff, h, e):
    b = bytearray(blob)
    i = (ENTRY - 1) * h['esize']
    struct.pack_into('<Q', e, i + 40, STOCK_LAST)
    b[eoff:eoff + len(e)] = e
    hh = bytearray(h['raw'])
    struct.pack_into('<I', hh, 88, zlib.crc32(e) & 0xffffffff)
    t = bytearray(hh[:h['hsize']])
    t[16:20] = b'\0\0\0\0'
    struct.pack_into('<I', hh, 16, zlib.crc32(t) & 0xffffffff)
    b[hoff:hoff + SECTOR] = hh
    return bytes(b)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    pri, bak = (open(p, 'rb').read() for p in sys.argv[1:3])
    out = sys.argv[3] if len(sys.argv) > 3 else '.'
    if len(pri) != 8 * SECTOR or len(bak) != 8 * SECTOR:
        stop('each dump must be 8 blocks of 4096 bytes (gpt-dump.sh)')
    ph = header(pri, SECTOR)
    if ph['my'] != 1:
        stop(f'primary header says it is at LBA {ph["my"]}')
    last_lba = ph['alt']
    bstart = last_lba - 7                       # LBA of the first block of the backup dump
    bh = header(bak, 7 * SECTOR)
    if bh['my'] != last_lba or bh['alt'] != 1:
        stop('backup header position does not match the primary')
    if ph['elba'] + (ph['nent'] * ph['esize'] + SECTOR - 1) // SECTOR > 8:
        stop('primary entry array is not inside LBA 0-7')
    if not (bstart <= bh['elba'] and bh['elba'] + (bh['nent'] * bh['esize'] + SECTOR - 1) // SECTOR <= last_lba):
        stop('backup entry array is not inside the backup dump')
    pe = entries(pri, ph['elba'] * SECTOR, ph)
    be = entries(bak, (bh['elba'] - bstart) * SECTOR, bh)
    if pe != be:
        stop('primary and backup entry arrays differ')
    for k in ('fu', 'lu', 'nent', 'esize'):
        if ph[k] != bh[k]:
            stop(f'primary and backup headers differ in {k}')
    ps = parts(pe, ph)
    byno = {p[0]: p for p in ps}
    if ENTRY not in byno:
        stop(f'no GPT entry {ENTRY}')
    no, name, first, last = byno[ENTRY]
    print(f'entry {no}: {name} {first}-{last}  (disk last LBA {last_lba}, usable {ph["fu"]}-{ph["lu"]})')
    if name != 'userdata' or first != FIRST:
        stop('entry 70 is not userdata starting at 3553280')
    if last == STOCK_LAST:
        print('userdata already has its stock size: nothing to do')
        sys.exit(0)
    if last != SHRUNK_LAST:
        stop(f'userdata ends at {last}, expected {SHRUNK_LAST} (the iOS layout)')
    if ph['lu'] < STOCK_LAST:
        stop('the last usable LBA is below the stock end of userdata')
    for p in ps:
        if p[0] != ENTRY and p[2] <= STOCK_LAST and p[3] > SHRUNK_LAST:
            stop(f'entry {p[0]} ({p[1]} {p[2]}-{p[3]}) overlaps the space userdata gets back')
    npri = fix(pri, SECTOR, ph['elba'] * SECTOR, ph, bytearray(pe))
    nbak = fix(bak, 7 * SECTOR, (bh['elba'] - bstart) * SECTOR, bh, bytearray(be))
    # recheck the results from scratch
    for blob, hoff, base in ((npri, SECTOR, 0), (nbak, 7 * SECTOR, bstart)):
        h = header(blob, hoff)
        e = entries(blob, (h['elba'] - base) * SECTOR, h)
        q = {p[0]: p for p in parts(e, h)}
        if q[ENTRY][3] != STOCK_LAST or {k: v for k, v in q.items() if k != ENTRY} != {k: v for k, v in byno.items() if k != ENTRY}:
            stop('self-check failed')
    diff = lambda a, b: [i // SECTOR for i in range(0, len(a), SECTOR) if a[i:i + SECTOR] != b[i:i + SECTOR]]
    print(f'changed blocks: primary LBA {[x for x in diff(pri, npri)]}, backup LBA {[bstart + x for x in diff(bak, nbak)]}')
    for path, data in (('gpt-primary-restored.bin', npri), ('gpt-backup-restored.bin', nbak)):
        open(os.path.join(out, path), 'wb').write(data)
    sha = lambda d: hashlib.sha256(d).hexdigest()
    print(f'primary  {sha(pri)} -> {sha(npri)}')
    print(f'backup   {sha(bak)} -> {sha(nbak)}  (backup dump starts at LBA {bstart})')
    print(f'userdata: {FIRST}-{SHRUNK_LAST} -> {FIRST}-{STOCK_LAST} ({(STOCK_LAST - FIRST + 1) * SECTOR / 2**30:.2f} GiB)')


if __name__ == '__main__':
    main()
