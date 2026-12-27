import struct,array,collections,bisect,subprocess
W='/path/to/ipados-tab/w27/';K=W+'out/gts7xlwifi/ipados-27.0.1-24A446/gts7xlwifi_ipados27/kernel/'
d=open(K+'kernel.macho','rb').read()
R=[];o=32;SEG=[]
for _ in range(struct.unpack_from('<I',d,16)[0]):
    c,s=struct.unpack_from('<II',d,o)
    if c==0x19:SEG.append(struct.unpack_from('<QQQQ',d,o+24))
    if c==0x80000035:
        nm=o+struct.unpack_from('<I',d,o+24)[0];n=d[nm:d.index(b'\0',nm)].decode();h=struct.unpack_from('<Q',d,o+16)[0];q=h+32
        for _ in range(struct.unpack_from('<I',d,h+16)[0]):
            cc,ss=struct.unpack_from('<II',d,q)
            if cc==0x19 and struct.unpack_from('<i',d,q+60)[0]&4:
                _,_,fo,fs=struct.unpack_from('<QQQQ',d,q+24);R.append((fo,fo+fs,n))
            q+=ss
    o+=s
R.sort();st=[r[0] for r in R]
def own(x):
    i=bisect.bisect(st,x)-1;return R[i][2] if i>=0 and x<R[i][1] else '(unlisted original code)'
F=[('ctz',0x7FFFFC00,0x5AC01800,0),('cnt',0x7FFFFC00,0x5AC01C00,0),('abs',0x7FFFFC00,0x5AC02000,0),('minmax reg',0x7FE0F000,0x1AC06000,0),('minmax imm',0x7FF00000,0x11C00000,0),('ldapur/stlur',0x3F200C00,0x19000000,0)]
a=array.array('I');S,E=0x14fc000,0x14fc000+0x31ac000;a.frombytes(d[S:E]);out=collections.defaultdict(collections.Counter);ex={}
for i,w in enumerate(a):
    if w==0:continue
    for n,m,v,_ in F:
        if w&m==v:
            k=own(S+4*i);out[n][k]+=1;ex.setdefault((n,k),hex(S+4*i))
for n in out:print(n,sum(out[n].values()),out[n].most_common(12))

for (n,k),v in ex.items():
    if not k.startswith('('):print(n,k,v)
def fw(o):return struct.unpack_from('<I',d,o)[0]
