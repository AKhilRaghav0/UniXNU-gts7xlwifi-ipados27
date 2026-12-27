#!/usr/bin/env python3
"""Records the tablet's USB serial log. usage: usblog.py DIR SECONDS"""
import glob,os,sys,time,select,termios,tty
D=sys.argv[1];end=time.time()+float(sys.argv[2]);os.makedirs(D,exist_ok=True)
def ev(s): open(D+'/events.txt','a').write(time.strftime('%H:%M:%S ')+s+'\n')
ev('start')
while time.time()<end:
    p=glob.glob('/dev/cu.usbmodem*')
    if not p: time.sleep(.1);continue
    try:
        f=os.open(p[0],os.O_RDWR|os.O_NOCTTY|os.O_NONBLOCK);tty.setraw(f,termios.TCSANOW);ev('open '+p[0])
        with open(f'{D}/{int(time.time())}.log','ab',0) as o:
            while time.time()<end:
                if select.select([f],[],[],1)[0]:
                    b=os.read(f,65536)
                    if not b: break
                    o.write(b)
                elif not os.path.exists(p[0]): break
        os.close(f)
    except OSError as e: ev('closed '+str(e))
    time.sleep(.2)
