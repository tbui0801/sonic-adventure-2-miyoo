"""sheet.py OUT.png WIDE IN.ppm...: the pictures of a run on one sheet, WIDE in a row, each 320 dots wide"""
import subprocess, sys
def read(p):
    d = open(p, 'rb').read(); h, rest = d.split(b'\n', 1); w, t = map(int, h.split()[1:3]); k = w // 320
    return [b''.join(rest[(y * w + x) * 3:(y * w + x) * 3 + 3] for x in range(0, w, k)) for y in range(0, t, k)]
out, wide, ins = sys.argv[1], int(sys.argv[2]), [read(p) for p in sys.argv[3:]]
while len(ins) % wide: ins.append([bytes(960)] * 240)
rows = [b''.join(i[y] for i in ins[r:r + wide]) for r in range(0, len(ins), wide) for y in range(240)]
open(out + '.ppm', 'wb').write(b'P6 %d %d 255\n' % (320 * wide, len(rows)) + b''.join(rows))
subprocess.run(['sips', '-s', 'format', 'png', out + '.ppm', '--out', out], capture_output=True)
