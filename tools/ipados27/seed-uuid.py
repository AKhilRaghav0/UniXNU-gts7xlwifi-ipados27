import sys,uuid
sys.path.insert(0,'/path/to/ipados-tab/UniXNU/drivers/DarwinBoot/Test')
import packed_ramdisk as p
for f in sys.argv[1:]:
    L,e=p.regions(open(f,'rb').read());s=set()
    for o,d in e:
        for a in range(0,len(d),4096):
            if bytes(d[a+32:a+36])==b'APSB':s.add(str(uuid.UUID(bytes=bytes(d[a+240:a+256]))).upper())
    print(f,L,s)
