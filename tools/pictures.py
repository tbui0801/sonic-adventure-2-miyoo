"""pictures.py SHOTS ICON PORTS: the last picture of a run (the title) as a 74x74 icon and a 250x170 picture."""
import glob, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import png
shots, icon, ports = sys.argv[1:]
names = sorted(glob.glob(shots + '/*.ppm'))
if not names: sys.exit('no pictures')
w, h, body = png.read(names[-1])
if max(body) < 100: sys.exit('the title is black')
def cut(x0, y0, x1, y1, tw, th):
    out = bytearray()
    for y in range(th):
        ya = y0 + (y1 - y0) * y // th; yb = max(ya + 1, y0 + (y1 - y0) * (y + 1) // th)
        for x in range(tw):
            xa = x0 + (x1 - x0) * x // tw; xb = max(xa + 1, x0 + (x1 - x0) * (x + 1) // tw)
            for c in range(3): out.append(sum(body[(j * w + i) * 3 + c] for j in range(ya, yb) for i in range(xa, xb)) // ((yb - ya) * (xb - xa)))
    return bytes(out)
def part(a, b, c, d): return round(a * w), round(b * h), round(c * w), round(d * h)
png.write(icon, 74, 74, cut(*part(0.20, 0.08, 0.80, 0.88), 74, 74))
png.write(ports, 250, 170, cut(*part(0, 0.04, 1, 0.947), 250, 170))
