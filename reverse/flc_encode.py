#!/usr/bin/env python3
"""Minimal Autodesk FLC (0xAF12) encoder: COLOR256 + BRUN keyframes. 8-bit.
Generates an MIT-clean test animation for the VIS file viewer's FLC player.
Self-verifies by decoding BRUN frames back and comparing."""
import struct, math, pathlib

W, H, N = 320, 200, 24
SPEED = 80   # ms/frame

OUT = pathlib.Path(__file__).resolve().parent.parent / "cd_root" / "MOVIE.FLC"

# ---- palette: named lows + blue->cyan ramp -------------------------------
pal = bytearray(768)
def setp(i,r,g,b): pal[i*3]=r; pal[i*3+1]=g; pal[i*3+2]=b
setp(0,0,0,0); setp(1,255,255,255); setp(2,230,40,40); setp(3,50,220,90)
setp(4,70,100,255); setp(5,255,220,40)
for i in range(16,256):
    t=(i-16)/239.0; setp(i,int(20*t),int(40+120*t),int(120+135*t))

# ---- frames: gradient bg + bouncing ball + sweeping bar ------------------
def make_frame(f):
    buf = bytearray(W*H)
    for y in range(H):
        c = 16+int((y/H)*239)
        row = y*W
        for x in range(W): buf[row+x]=c
    # sweeping vertical bar (yellow)
    bx = int((W-6)*(f/(N-1)))
    for y in range(H):
        for x in range(bx,bx+6): buf[y*W+x]=5
    # bouncing ball (red, white outline)
    cx = int((W-40)*(0.5+0.5*math.sin(f/N*2*math.pi)))+20
    cy = int(H*0.5+60*math.sin(f/N*4*math.pi))
    for y in range(max(0,cy-16),min(H,cy+16)):
        for x in range(max(0,cx-16),min(W,cx+16)):
            d=(x-cx)**2+(y-cy)**2
            if d<=16*16: buf[y*W+x]=2 if d<14*14 else 1
    return buf

# ---- BRUN row encode (ffmpeg convention: +run repeats next byte, -lit copies) ----
def brun_row(row):
    pk = bytearray(); n=0; x=0
    while x < W:
        run=1
        while x+run<W and row[x+run]==row[x] and run<127: run+=1
        if run>=2:
            pk.append(run); pk.append(row[x]); x+=run; n+=1
        else:
            lit=bytearray()
            while x<W and len(lit)<127:
                if x+1<W and row[x+1]==row[x]: break
                lit.append(row[x]); x+=1
            pk.append((256-len(lit))&0xFF); pk.extend(lit); n+=1
    return bytes([n&0xFF])+bytes(pk)

def chunk(ctype, data):
    return struct.pack("<IH",6+len(data),ctype)+data

def color256_chunk():
    # 1 packet: skip=0, count=0 (==256), 256 RGB triples
    return chunk(0x04, struct.pack("<H",1)+bytes([0,0])+bytes(pal))

def brun_chunk(frame):
    body=bytearray()
    for y in range(H): body+=brun_row(frame[y*W:(y+1)*W])
    return chunk(0x0F, bytes(body))

def frame_chunk(subchunks):
    nsub=len(subchunks); data=b"".join(subchunks)
    # FRAME header: size(4) type(2)=0xF1FA nchunks(2) reserved(8)
    return struct.pack("<IHH",16+len(data),0xF1FA,nsub)+b"\0"*8+data

frames=[make_frame(f) for f in range(N)]
frame_blobs=[]
for i,fr in enumerate(frames):
    subs=[]
    if i==0: subs.append(color256_chunk())
    subs.append(brun_chunk(fr))
    frame_blobs.append(frame_chunk(subs))

# ---- assemble file ----
HDR=128
oframe1=HDR
body=b"".join(frame_blobs)
total=HDR+len(body)
hdr=bytearray(HDR)
struct.pack_into("<IHHHHHHI", hdr, 0, total, 0xAF12, N, W, H, 8, 3, SPEED)
struct.pack_into("<I", hdr, 80, oframe1)                 # oframe1
struct.pack_into("<I", hdr, 84, oframe1+len(frame_blobs[0]))  # oframe2 (loop point)
OUT.write_bytes(bytes(hdr)+body)
print(f"WROTE {OUT} ({total} bytes, {N} frames {W}x{H} @ {SPEED}ms)")

# ---- self-verify: decode BRUN frames back, compare to source ----
def decode(path):
    d=path.read_bytes()
    total,magic,frames_n,w,h,depth,flags,speed=struct.unpack("<IHHHHHHI", d[:20])
    assert magic==0xAF12, hex(magic)
    p=struct.unpack_from("<I",d,80)[0]
    canvas=bytearray(w*h); out=[]
    for fi in range(frames_n):
        fsz,ftype,nsub=struct.unpack_from("<IHH",d,p); cp=p+16
        for _ in range(nsub):
            csz,ctype=struct.unpack_from("<IH",d,cp); cd=cp+6
            if ctype==0x0F:  # BRUN
                q=cd
                for y in range(h):
                    q+=1  # ignore packet-count byte
                    x=0
                    while x<w:
                        c=d[q]; q+=1
                        if c<128:  # run
                            px=d[q]; q+=1
                            for k in range(c): canvas[y*w+x]=px; x+=1
                        else:      # literal
                            ln=256-c
                            for k in range(ln): canvas[y*w+x]=d[q]; q+=1; x+=1
            cp+=csz
        out.append(bytes(canvas)); p+=fsz
    return out, (w,h)

dec,(w,h)=decode(OUT)
ok=all(dec[i]==bytes(frames[i]) for i in range(N))
print("ROUND-TRIP BRUN decode matches source:", ok)
