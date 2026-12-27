#!/usr/bin/env python3
"""sym.py KERNEL [ADDR...]: names of addresses in the joined kernel (symbols of com.apple.kernel; other kexts by range)."""
import struct,sys,bisect,re
d=open(sys.argv[1],'rb').read();S=[];R=[];TOP=[]
def cmds(h):
    o=h+32
    for _ in range(struct.unpack_from('<I',d,h+16)[0]):
        c,s=struct.unpack_from('<II',d,o);yield c,o;o+=s
for c,o in cmds(0):
    if c==0x19:TOP.append(struct.unpack_from('<QQQQ',d,o+24))
    if c==0x80000035:
        n=o+struct.unpack_from('<I',d,o+24)[0];n=d[n:d.index(b'\0',n)].decode();h=struct.unpack_from('<Q',d,o+16)[0]
        for cc,q in cmds(h):
            if cc==0x19 and struct.unpack_from('<i',d,q+60)[0]&4:
                va,sz=struct.unpack_from('<QQ',d,q+24);R.append((va,va+sz,n))
            if cc==2:
                so,ns,st,_=struct.unpack_from('<IIII',d,q+8)
                for i in range(ns):
                    x,t,_,_,v=struct.unpack_from('<IBBHQ',d,so+16*i)
                    if v and not t&0xe0 and t&0xe==0xe:S.append((v,d[st+x:d.index(b'\0',st+x)].decode(errors='replace')))
S.sort();A=[s[0] for s in S]
def name(a):
    k=[r for r in R if r[0]<=a<r[1]]
    i=bisect.bisect(A,a)-1
    if i>=0 and a-A[i]<0x20000 and (not k or k[0][2]=='com.apple.kernel'):return f'{S[i][1]}+{a-A[i]:#x}'
    return k[0][2] if k else '?'
def off(a):
    for va,vs,fo,fs in TOP:
        if va<=a<va+fs:return fo+a-va
def text(a,n=200):
    o=off(a);return d[o:o+n].split(b'\0')[0] if o is not None else None
if __name__=='__main__':
    print(len(S),'symbols')
    for a in sys.argv[2:]:
        a=int(a,16);t=text(a);print(hex(a),name(a),t[:120] if t and len(t)>3 and all(31<c<127 or c in(9,10) for c in t) else '')
