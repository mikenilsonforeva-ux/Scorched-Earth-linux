import struct,sys,zlib
def decode(path):
    d=open(path,'rb').read()
    assert d[:2]==b'MT'
    w,yo,h,nc=struct.unpack('<4H',d[6:14])
    pal=[tuple(d[24+i*3:27+i*3]) for i in range(16)]
    p=72; cols=[]
    for x in range(w):
        n=struct.unpack('<H',d[p:p+2])[0]; p+=2
        nb=(n+1)//2; raw=d[p:p+nb]; p+=nb
        px=[]
        for v in raw: px+=[v>>4,v&15]
        cols.append(px[:n])
    return w,yo,h,pal,cols,len(d)-p
def png(path,w,h,rgb):
    raw=b''.join(b'\0'+bytes(rgb[y*w*3:(y+1)*w*3]) for y in range(h))
    def ch(t,c): 
        x=struct.pack('>I',len(c))+t+c; return x+struct.pack('>I',zlib.crc32(t+c)&0xffffffff)
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(raw))+ch(b'IEND',b''))
if __name__=='__main__':
    for f in sys.argv[1:]:
        w,yo,h,pal,cols,rest=decode(f)
        print(f,w,yo,h,'leftover',rest,'maxcol',max(len(c) for c in cols))
        H=max(len(c) for c in cols)
        img=bytearray([40,60,120]*(w*H))
        for x,c in enumerate(cols):
            for i,v in enumerate(c):
                y=H-len(c)+i
                img[(y*w+x)*3:(y*w+x)*3+3]=bytes(pal[v])
        png('/home/claude/'+f.split('/')[-1]+'.png',w,H,img)
