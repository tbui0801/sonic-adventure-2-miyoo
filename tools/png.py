"""png.py FOLDER: turn the .ppm pictures of a run into .png, and lay them out on one sheet.png (at most 20, evenly picked)."""
import glob, struct, sys, zlib
def read(p):
    head, body = open(p, 'rb').read().split(b' 255\n', 1)
    w, h = map(int, head.split()[1:3])
    return w, h, body
def write(p, w, h, body):
    raw = b''.join(b'\0' + body[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, x: struct.pack('>I', len(x)) + t + x + struct.pack('>I', zlib.crc32(t + x))
    open(p, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 1)) + chunk(b'IEND', b''))
def main():
    names = sorted(glob.glob(sys.argv[1] + '/*.ppm'))
    pictures = {n: read(n) for n in names}
    for n in names: write(n[:-3] + 'png', *pictures[n])
    if names:
        some = names if len(names) <= 20 else [names[i * (len(names) - 1) // 19] for i in range(20)]
        w, h, _ = pictures[some[0]]; cols = 4; rows = (len(some) + cols - 1) // cols
        sheet = bytearray(w * cols * h * rows * 3)
        for i, n in enumerate(some):
            for y in range(h):
                at = ((i // cols * h + y) * w * cols + i % cols * w) * 3
                sheet[at:at + w * 3] = pictures[n][2][y * w * 3:(y + 1) * w * 3]
        write(sys.argv[1] + '/sheet.png', w * cols, h * rows, bytes(sheet))
        print(len(names), 'pictures; sheet:', ' '.join(n.split('/')[-1][:-4] for n in some))
if __name__ == '__main__': main()
