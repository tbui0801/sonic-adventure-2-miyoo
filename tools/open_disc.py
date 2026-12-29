"""open_disc.py GIVEN WORK OUT: finds the Dreamcast data track in a disc image (.gdi, .cue, .chd, .7z, .zip, or a folder with one) and copies its files to OUT."""
import os, subprocess, sys
given, work, out = sys.argv[1:]
given = os.path.normpath(given)
here = os.path.dirname(os.path.abspath(__file__))
def is_track(p):
    """the high-density area's first track: ISO 9660, its root behind sector 45000"""
    size = os.path.getsize(p)
    if size < 100 << 20: return False
    with open(p, 'rb') as f:
        for raw, head in ((2352, 16), (2048, 0)):
            f.seek(16 * raw + head); v = f.read(2048)
            if v[1:6] == b'CD001' and int.from_bytes(v[158:162], 'little') >= 45000: return True
    return False
def files(where):
    if os.path.isfile(where): return [where]
    skip = os.path.realpath(out)
    return [os.path.join(d, f) for d, _, fs in os.walk(where) if not os.path.realpath(d).startswith(skip) for f in sorted(fs)]
def track(where): return next((p for p in files(where) if is_track(p)), None)
def ending(where, *ends): return [p for p in files(where) if p.lower().endswith(ends) and not os.path.basename(p).startswith('.')]
def call(*a):
    if subprocess.run(a, stdout=subprocess.DEVNULL).returncode: sys.exit('could not open ' + given)
where = os.path.dirname(given) if given.lower().endswith(('.gdi', '.cue')) else given
found = track(where)
if not found:
    os.makedirs(work, exist_ok=True)
    chds = ending(where, '.chd')
    if not chds:
        packed = ending(where, '.7z', '.zip')
        if not packed: sys.exit('no disc image in ' + given)
        for p in packed:
            print('unpacking', os.path.basename(p), flush=True)
            call('7z', 'x', '-y', '-o' + work, p)
        found = track(work)
        chds = [] if found else ending(work, '.chd')
    for p in chds:
        if found: break
        print('unpacking', os.path.basename(p), flush=True)
        call('chdman', 'extractcd', '-f', '-i', p, '-o', os.path.join(work, 'disc.gdi'))
        found = track(work)
if not found: sys.exit('no Dreamcast data track in ' + given + ' (a .cdi has too little of the disc)')
print('reading', os.path.basename(found), flush=True)
sys.exit(subprocess.run([sys.executable, os.path.join(here, 'extract_disc.py'), found, out]).returncode)
