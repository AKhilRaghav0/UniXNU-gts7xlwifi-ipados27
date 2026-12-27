import struct,subprocess,array,collections,re
W='/path/to/ipados-tab/w27/';K=W+'out/gts7xlwifi/ipados-27.0.1-24A446/gts7xlwifi_ipados27/kernel/';S='/tmp/unixnu-w27/'
new=open(K+'kernel.macho','rb').read();old=open(K+'kernel.macho.arm64e','rb').read()
segs=[];ents=[];o=32
for _ in range(struct.unpack_from('<I',new,16)[0]):
    c,s=struct.unpack_from('<II',new,o)
    if c==0x19:
        n=new[o+8:o+24].rstrip(b'\0').decode();va,vs,fo,fs=struct.unpack_from('<QQQQ',new,o+24);mx,ip,ns=struct.unpack_from('<iiI',new,o+56);segs.append((n,va,fo,fs,ip,ns))
    elif c==0x80000035:
        nm=o+struct.unpack_from('<I',new,o+24)[0];ents.append((struct.unpack_from('<Q',new,o+16)[0],new[nm:new.index(b'\0',nm)].decode()))
    o+=s
for s in segs:print(s[0],hex(s[1]),'file',hex(s[2]),hex(s[3]),'prot',s[4],'sects',s[5])
a=array.array('I');a.frombytes(old[:len(old)&~3]);b=array.array('I');b.frombytes(new[:len(new)&~3])
def seg(off):
    return next((s for s in segs if s[2]<=off<s[2]+s[3]),None)
ch=[i for i in range(len(a)) if a[i]!=b[i]];cc=collections.Counter(seg(i*4)[0] if seg(i*4) else '?' for i in ch);print('changed words by segment',dict(cc))
ex=[s for s in segs if s[4]&4 and s[3]]
cnt=collections.Counter();[cnt.update(b[s[2]//4:(s[2]+s[3])//4]) for s in ex]
u=list(cnt);print('exec words',sum(cnt.values()),'distinct',len(u))
open(S+'u.bin','wb').write(array.array('I',u).tobytes())
L='/opt/homebrew/opt/llvm/bin/'
subprocess.run([L+'llvm-objcopy','-I','binary','-O','elf64-littleaarch64','--rename-section','.data=.text,code',S+'u.bin',S+'u.elf'],check=True)
def dis(attr):return subprocess.Popen([L+'llvm-objdump','-d','--no-show-raw-insn','--no-leading-addr',attr,S+'u.elf'],stdout=subprocess.PIPE,text=True)
P=[dis('--mcpu=cortex-a77'),dis('--mattr=+all')];R=[p.communicate()[0].splitlines() for p in P]
R=[[l.strip() for l in r if l.startswith((' ','\t'))] for r in R];print('lines',[len(r) for r in R])
bad=collections.Counter();n=collections.Counter()
for w,x,y in zip(u,*R):
    if 'unknown' in x and 'unknown' not in y:
        m=y.split()[0];m+=' '+y.split()[-1] if m in('msr','mrs') else '';bad[m]+=cnt[w];n[m]+=1
print('needs more than A77:',bad.most_common(70))
pac=collections.Counter()
for w,y in zip(u,R[1]):
    m=y.split()[0] if y else ''
    if re.match(r'(pac|aut|xpac|reta|ereta|bra[ab]|blra|ldra)',m):pac[m]+=cnt[w]
print('pac left (hint forms run as NOP):',dict(pac))
