"""where.py: for each missing function, the files that define it and whether the body there is assembly."""
import re,sys,glob,collections
miss=sys.stdin.read().split()
src={f:open(f,errors='ignore').read() for d in ('src','modules/shared','modules/stg13','sdk/ninja','sdk/shinobi','sdk/runtime','sdk/include','engine/dc') for f in glob.glob(d+'/**/*',recursive=True) if f.endswith(('.c','.h','.src','.inc'))}
out=collections.defaultdict(list)
for n in miss:
    hit=None
    for f,t in src.items():
        if f.endswith('.src'):
            m=re.search(r'^_'+re.escape(n)+r':',t,re.M)
            if m: hit=hit or 'ASM '+f
        else:
            m=re.search(r'^[A-Za-z_][\w \t\*]*\b'+re.escape(n)+r'\s*\([^;{]*\)\s*\n?\{',t,re.M)
            if m:
                b=t[m.end():m.end()+3000].split('\n}')[0]
                kind='asm' if '__asm__' in b or re.search(r'^\s+(mov|fmov|sts|ftrv)\S*\s',b,re.M) else 'C'
                hit=(hit+' | ' if hit else '')+kind+' '+f
    out[hit or '?'].append(n)
for k in sorted(out): print(k,':',' '.join(out[k]))
