import struct, zlib
S=48
rows=[]
for y in range(S):
    row=bytearray([0])
    for x in range(S):
        # dark navy field
        r,g,b=16,22,48
        # cyan diagonal band
        if abs((x+y)-46) < 5: r,g,b=64,200,220
        # amber diamond in the centre
        if abs(x-24)+abs(y-24) < 9: r,g,b=240,190,70
        # dark inner diamond
        if abs(x-24)+abs(y-24) < 4: r,g,b=20,26,52
        row += bytes((r,g,b))
    rows.append(bytes(row))
def chunk(t,d):
    c=struct.pack(">I",len(d))+t+d
    return c+struct.pack(">I",zlib.crc32(t+d)&0xffffffff)
ihdr=struct.pack(">IIBBBBB",S,S,8,2,0,0,0)
png=b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",ihdr)+chunk(b"IDAT",zlib.compress(b"".join(rows),9))+chunk(b"IEND",b"")
open("/tmp/dqix3ds-icon.png","wb").write(png)
print("wrote", len(png), "bytes")
