#!/usr/bin/env python3
"""The HMAC of libcorecrypto's __text after nopac_rewrite_words(), for apollo-hot-paths.patch. usage: seal27.py CC27.PY RW.DYLIB"""
import sys,os,ctypes,hmac,hashlib,importlib.util,struct
sp=importlib.util.spec_from_file_location('cc',sys.argv[1]);c=importlib.util.module_from_spec(sp);sp.loader.exec_module(c)
l=ctypes.CDLL(os.path.abspath(sys.argv[2]));l.nopac_rewrite_words.restype=ctypes.c_size_t;l.nopac_rewrite_words.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
a=[k for k,n in c.imgs.items() if n.endswith('/libcorecrypto.dylib')][0];s=c.secs(a)
t=[x for x in s if x[1]=='__text'][0];h=[x for x in s if x[1]=='__fips_hmacs'][0]
stored=c.rd(h[2],32);text=c.rd(t[2],t[3]);H=lambda b:hmac.new(b'\0',b,hashlib.sha256).digest()
assert H(text)==stored,'original does not verify'
b=ctypes.create_string_buffer(text,len(text));n=l.nopac_rewrite_words(b,len(text)//4)
print('in page',hex(h[2]&0xfff),'aligned',(t[2]&3)==0,'words changed',n);print('old',stored.hex());print('new',H(b.raw).hex())
