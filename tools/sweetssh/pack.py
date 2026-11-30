#!/usr/bin/env python3
"""Bundle for the sweetgl shim's unpacker (tools/sweetgl/sweet_ssh.c):
  "SWSSHB01", u32 count, u32 total bytes, 32-byte id (SHA-256 of the entries),
  then per entry: name[56] (NUL-padded, relative), u32 mode, u32 size, data
  padded to 8. Little-endian.
  A symlink is mode 0120777 with the target as its data.
usage: pack.py OUT name=path[:mode] ... name=@target ..."""
import sys, struct, hashlib
out = sys.argv[1]
body = b''
n = 0
for spec in sys.argv[2:]:
    name, rest = spec.split('=', 1)
    if rest.startswith('@'):
        mode, data = 0o120777, rest[1:].encode()
    else:
        path, _, mode = rest.partition(':')
        mode = int(mode or '755', 8)
        data = open(path, 'rb').read()
    nb = name.encode()
    assert len(nb) < 56
    body += nb.ljust(56, b'\0') + struct.pack('<II', mode, len(data)) + data + b'\0' * (-len(data) % 8)
    n += 1
    print(f"  {name:28s} {mode:o} {len(data)}")
hdr = b'SWSSHB01' + struct.pack('<II', n, 48 + len(body)) + hashlib.sha256(body).digest()
open(out, 'wb').write(hdr + body)
print(f"bundle {out}: {n} files, {48 + len(body)} bytes, id {hashlib.sha256(body).hexdigest()}")
