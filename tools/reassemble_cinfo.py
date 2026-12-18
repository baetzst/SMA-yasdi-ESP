import re,sys,glob,os,collections
def fcs(b):
    f=0xFFFF
    for x in b:
        f^=x
        for _ in range(8): f=(f>>1)^0x8408 if f&1 else f>>1
    return f
frames=[];cur=[];t0=None
for l in open(sys.argv[1],encoding='latin1'):
    m=re.match(r'\[ *(\d+)\] ((?:[0-9A-F]{2} ?)+)$',l.rstrip('\n'))
    if not m: continue
    for h in m.group(2).split():
        b=int(h,16)
        if b==0x7E:
            if len(cur)>=8:
                out=[];esc=False
                for x in cur:
                    if x==0x7D: esc=True; continue
                    out.append(x^0x20 if esc else x); esc=False
                if fcs(out)==0xF0B8: frames.append((int(m.group(1)),out[:-2]))
                else: print('FCS-Fehler bei',m.group(1))
            cur=[]
        else: cur.append(b)
print('gueltige Frames',len(frames))
def hdr(f): d=f[1]; return dict(src=d[4]|d[5]<<8,dst=d[6]|d[7]<<8,ctrl=d[8],cnt=d[9],cmd=d[10],pl=bytes(d[11:]))
streams=collections.defaultdict(list);times={}
for ts,d in frames:
    h=hdr((0,d))
    if h['cmd']==9 and h['ctrl']==0x40:
        streams[h['src']].append((h['cnt'],h['pl']));times.setdefault(h['src'],[ts,ts]);times[h['src']][1]=ts
caches={os.path.basename(p):open(p,'rb').read()[1:] for p in glob.glob('/home/claude/sma-in/sma-devices/*.bin')}
for a,fr in sorted(streams.items()):
    cnts=[c for c,_ in fr]
    ok=cnts==list(range(cnts[0],-1,-1))
    data=b''.join(p for _,p in fr)
    match=[n for n,c in caches.items() if c==data]
    print(f'Adresse {a}: {len(fr)} Stuecke, Zaehler {cnts[0]}..{cnts[-1]} lueckenlos={ok}, {len(data)} Byte, '
          f'{(times[a][1]-times[a][0])/1000:.0f} s, gleich Cache: {match or "NEIN"}')
print('--- 65535 Zaehler:',[c for c,_ in streams[65535]])
print('Chunkgroessen 65535:',collections.Counter(len(p) for _,p in streams[65535]))
# Reihenfolge/Zeit der CINFO-Anfragen
for ts,d in frames:
    h=hdr((0,d))
    if h['cmd']==9 and h['ctrl']==0x00 and h['cnt']==0 and not h['pl']: print('CINFO-Start an',h['dst'],'bei',ts)
