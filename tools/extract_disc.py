#!/usr/bin/env python3
"""extract_disc.py TRACK3.BIN FOLDER: copies every file of a Dreamcast disc's data track (ISO 9660; raw 2352-byte sectors, or 2048)."""
import os, re, struct, sys
FIRST, DATA = 45000, 2048

def main(track, out):
    f = open(track, 'rb')
    f.seek(16 * DATA + 1)
    RAW, HEAD = (DATA, 0) if f.read(5) == b'CD001' else (2352, 16)
    def read(sector, size):
        n = -(-size // DATA)
        f.seek((sector - FIRST) * RAW)
        raw = f.read(n * RAW)
        if len(raw) != n * RAW:
            sys.exit('the image is cut short')
        return b''.join(raw[i * RAW + HEAD:i * RAW + HEAD + DATA] for i in range(n))[:size]
    vol = read(FIRST + 16, DATA)
    if vol[1:6] != b'CD001':
        sys.exit("not a Dreamcast data track")
    count = 0
    todo = [(struct.unpack_from('<I', vol, 158)[0], struct.unpack_from('<I', vol, 166)[0], out)]
    while todo:
        at, size, where = todo.pop()
        os.makedirs(where, exist_ok=True)
        d = read(at, size)
        for s in range(0, size, DATA):
            o = s
            while o < s + DATA and d[o]:
                n = d[o + 32]
                raw = d[o + 33:o + 33 + n]
                first, length = struct.unpack_from('<I', d, o + 2)[0], struct.unpack_from('<I', d, o + 10)[0]
                if raw not in (b'\0', b'\1'):
                    name = raw.decode('latin1').split(';')[0].upper()
                    if not re.fullmatch(r'[A-Z0-9_.\-]+', name) or set(name) == {'.'}:
                        sys.exit('unexpected name: %r' % name)
                    p = os.path.join(where, name)
                    if d[o + 25] & 2:
                        todo.append((first, length, p))
                    else:
                        with open(p, 'wb') as g:
                            g.write(read(first, length))
                        count += 1
                o += d[o]
    with open(os.path.join(out, 'IP.BIN'), 'wb') as g:
        g.write(read(FIRST, 16 * DATA))
    print(count, 'files')
main(*sys.argv[1:])
