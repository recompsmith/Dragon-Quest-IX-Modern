# Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later
"""DS texture decoding, exactly as tools/textures-rom.c does it (same colours),
and its HD pack key (FNV-1a 64), to find the HD version of a texture."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "npc3d"))
import numpy as np, struct
import nsbmd
u16=lambda d,o: struct.unpack_from('<H',d,o)[0]
u32=lambda d,o: struct.unpack_from('<I',d,o)[0]
def c8(c): r=c&31; g=(c>>5)&31; b=(c>>10)&31; return (r<<3|r>>2, g<<3|g>>2, b<<3|b>>2)
def decode(d, tx, paloff, base):
    w,h,fmt=tx['w'],tx['h'],tx['fmt']; n=w*h; out=np.zeros((h*w,4),np.uint8)
    pdat=d; P=base['paldata']+(paloff or 0)
    if '_pal' in base: pdat,P=base['_pal']
    N=len(pdat)
    def PAL(i): return u16(pdat,P+2*i) if P+2*i+2<=N else 0
    a0=0 if (tx['param']>>29)&1 else 31; off=tx['off']
    def put(i,c,a5):
        r,g,b=c8(c); out[i]=(r,g,b,a5<<3|a5>>2)
    if fmt==5:
        ct=base['cdata']+off; ci=base['cinfo']+off//2
        for bi in range(n//16):
            bx=bi%(w//4); by=bi//(w//4); v=u32(d,ct+4*bi); info=u16(d,ci+2*bi)
            po=(info&0x3FFF)*2; mode=info>>14; c0=PAL(po); c1=PAL(po+1); c=[c0,c1,0,0]; al3=31
            if mode==1: c[2]=(((c0&0x1F)+(c1&0x1F))>>1)|((((c0&0x3E0)+(c1&0x3E0))>>1)&0x3E0)|((((c0&0x7C00)+(c1&0x7C00))>>1)&0x7C00)
            elif mode==3: c[2]=(((c0&0x1F)*5+(c1&0x1F)*3)>>3)|((((c0&0x3E0)*5+(c1&0x3E0)*3)>>3)&0x3E0)|((((c0&0x7C00)*5+(c1&0x7C00)*3)>>3)&0x7C00)
            else: c[2]=PAL(po+2)
            if mode==2: c[3]=PAL(po+3)
            elif mode==3: c[3]=(((c0&0x1F)*3+(c1&0x1F)*5)>>3)|((((c0&0x3E0)*3+(c1&0x3E0)*5)>>3)&0x3E0)|((((c0&0x7C00)*3+(c1&0x7C00)*5)>>3)&0x7C00)
            else: c[3]=0; al3=0
            for yy in range(4):
                for xx in range(4):
                    k=(v>>(8*yy+2*xx))&3; put((by*4+yy)*w+bx*4+xx,c[k],al3 if k==3 else 31)
        return out.reshape(h,w,4)
    s=base['texdata']+off
    if fmt==7:
        a=np.frombuffer(d,'<u2',n,s)
        for i in range(n): put(i,int(a[i])&0x7FFF,31 if a[i]&0x8000 else 0)
        return out.reshape(h,w,4)
    bits={1:8,2:2,3:4,4:8,6:8}[fmt]
    raw=np.frombuffer(d,np.uint8,n*bits//8,s)
    if bits==8: px=raw.astype(int)
    elif bits==4: px=np.stack([raw&15,raw>>4],-1).reshape(-1).astype(int)
    else: px=np.stack([raw&3,raw>>2&3,raw>>4&3,raw>>6],-1).reshape(-1).astype(int)
    if fmt==1: idx=px&31; a=((px>>3)&0x1C)+(px>>6)
    elif fmt==6: idx=px&7; a=px>>3
    else: idx=px; a=np.where(px==0,a0,31)
    m=int(idx.max())+1; pal=np.array([c8(PAL(i)) for i in range(m)],np.uint8)
    out[:,:3]=pal[idx]; a=np.asarray(a); out[:,3]=(a<<3|a>>2).astype(np.uint8)
    return out.reshape(h,w,4)
def key(img):
    h,w=img.shape[:2]; k=0xCBF29CE484222325; M=(1<<64)-1
    for bb in struct.pack('<II',w,h): k=((k^bb)*0x100000001B3)&M
    v=img.reshape(-1,4).copy(); v[v[:,3]==0]=0
    for bb in v.reshape(-1).tobytes(): k=((k^bb)*0x100000001B3)&M
    return k
nsbmd.decode=decode
