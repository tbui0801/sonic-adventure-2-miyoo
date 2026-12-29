"""open_save.py BASE OUT: a main save with everything open, for tests: all 180 emblems, stages, missions, upgrades, stories, karts, bosses, Chao World.
BASE is any main save (SONIC2___S01); its records are not taken over. Layout: struct save_data of decomp/src/save/save.h."""
import struct, sys
SIZE, AT = 8524, 128 + 512
KEY, STEP, M = 0x5a455441, 0x4e414e41, 0xffffffff
STAGES, STAGE, CART, KART, BOSS, CHAO, PLAYED, FLAGS, BITS, AWARDS, DOWNLOAD = 108, 136, 6364, 6636, 6676, 7084, 7094, 7102, 7614, 7700, 7712
def cipher(b, off):
    w, k, o = struct.unpack('<%dI' % (SIZE // 4), b), KEY, []
    for v in w:
        o.append(((v ^ k) - STEP) & M if off else ((v + STEP) & M) ^ k)
        k = (k + STEP) & M
    return bytearray(struct.pack('<%dI' % len(o), *o))
def crc(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8): c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xffff
    return c
def opened(file):
    f = bytearray(file); d = cipher(bytes(f[AT:AT + SIZE]), True)
    if sum(d[4:]) & M != struct.unpack_from('<I', d)[0]: sys.exit('the save does not add up')
    return f, d
def stage(d, at, rank, minutes, missions=5):
    d[at:at + STAGE] = bytes(STAGE)
    for m in range(5):
        if m < missions and rank:
            d[at + m] = rank; struct.pack_into('<H', d, at + 6 + 2 * m, 1)
        for best in range(3): d[at + 16 + (m * 3 + best) * 8 + 4] = minutes + 10 * best
if __name__ == '__main__':
    f, d = opened(open(sys.argv[1], 'rb').read())
    struct.pack_into('<I', d, 4, 0x01010101)           # its date is how the game tells files apart
    d[10:13] = bytes(3)                                # the stories play from their start; the ends below open every chapter
    d[13], d[17] = 180, 0
    struct.pack_into('<2h', d, 28, 99, 99)             # lives
    struct.pack_into('<3I', d, 32, 0, 0, 0)            # place, time of the emblems, time played
    for i in range(46): stage(d, STAGES + i * STAGE, 5, 30)
    for i in range(2): stage(d, CART + i * STAGE, 5, 30)
    for i in range(3):
        d[KART + i * 13:KART + i * 13 + 13] = bytes((30, 0, 0, 0, 40, 0, 0, 0, 50, 0, 0, 0, 1))
        stage(d, BOSS + i * STAGE, 1, 60, 1)
    d[CHAO:CHAO + 10] = b'\1' * 10
    d[PLAYED:PLAYED + 8] = b'\1' * 8
    d[FLAGS:FLAGS + 512] = bytes(512)
    for i in range(30):
        if i not in (15, 29): d[FLAGS + i] = 1         # the upgrades
    for i in range(40, 60): d[FLAGS + i] = 255         # the music for the sound test
    for i in range(90, 99): d[FLAGS + i] = 1           # what save_award has given
    d[BITS:BITS + 86] = bytes(86)
    for b in (28, 131, 210): d[BITS + b // 8] |= 1 << b % 8   # the stories' ends
    d[AWARDS:AWARDS + 12] = b'\1' * 12
    for i in range(100): d[DOWNLOAD + i * 3:DOWNLOAD + i * 3 + 3] = bytes((30, 0, 0))
    struct.pack_into('<I', d, 0, sum(d[4:]) & M)
    f[AT:AT + SIZE] = cipher(bytes(d), False)
    struct.pack_into('<H', f, 70, 0); struct.pack_into('<H', f, 70, crc(f[:AT + SIZE]))
    assert opened(f)[1] == d
    open(sys.argv[2], 'wb').write(f)
    print('written', sys.argv[2])
