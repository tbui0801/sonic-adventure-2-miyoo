"""wav.py FILE: the loudness of each second of a recording, left and right, and how much of it is cut off at the top"""
import array, sys
data = open(sys.argv[1], 'rb').read()[44:]
s = array.array('h', data[:len(data) // 4 * 4])
rate = 48000
for t in range(0, len(s) // 2, rate):
    part = s[t * 2:(t + rate) * 2]
    l, r = (max(1, sum(v * v for v in part[c::2]) * 2 / max(1, len(part))) ** .5 for c in (0, 1))
    print('%3d s  left %6d  right %6d  peak %6d  cut %d' % (t // rate, l, r, max(map(abs, part)), sum(1 for v in part if abs(v) >= 32767)))
