#!/usr/bin/env python3
"""Inspect retail VIS discs (BIN/CUE): does ANY ship AVI / reference AviVideo, or is
video done via DIB/RLE + DisplayDib? Reads the discs read-only.
Usage:  python reverse/inspect_real_disc.py <dir-with-*.bin>   (default: ./isos)
"""
import io, sys, collections, pathlib, re
import pycdlib

ISOS = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path("isos")

def bin2iso(bin_path):
    raw = bin_path.read_bytes()
    n = len(raw) // 2352
    buf = bytearray(n * 2048)
    for i in range(n):
        buf[i*2048:(i+1)*2048] = raw[i*2352+16 : i*2352+16+2048]
    return bytes(buf)

def walk(iso, path="/"):
    out = []
    for ch in iso.list_children(iso_path=path):
        if ch is None or ch.is_dot() or ch.is_dotdot():
            continue
        ident = ch.file_identifier().decode("ascii","replace")
        full = path.rstrip("/") + "/" + ident
        if ch.is_dir():
            out += walk(iso, full)
        else:
            out.append((full, ch.get_data_length()))
    return out

def read_file(iso, p):
    o = io.BytesIO(); iso.get_file_from_iso_fp(o, iso_path=p); return o.getvalue()

for binf in sorted(ISOS.glob("*.bin")):
    print("\n" + "="*78 + "\n" + binf.name + "\n" + "="*78)
    try:
        iso = pycdlib.PyCdlib(); iso.open_fp(io.BytesIO(bin2iso(binf)))
        files = walk(iso)
        hist = collections.Counter(f.rsplit(".",1)[-1].split(";")[0].upper()
                                   for f,_ in files if "." in f.rsplit("/",1)[-1])
        media = {k:hist.get(k,0) for k in ("DIB","BMP","RLE","WAV","MID","RMI","AVI","FLI","FLC","MOV")}
        print("FILE COUNT:", len(files), " MEDIA EXTS:", media)
        avis = [f for f,_ in files if f.upper().split(";")[0].endswith(".AVI")]
        print("AVI FILES:", avis if avis else "NONE")
        # SYSTEM.INI [mci] + does it mention AviVideo anywhere?
        for f,sz in files:
            bare = f.rsplit("/",1)[-1].split(";")[0].upper()
            if bare == "SYSTEM.INI":
                txt = read_file(iso, f).decode("latin-1")
                m = re.search(r"\[mci\].*?(?=\n\[|\Z)", txt, re.S|re.I)
                print("[mci] section:", repr(m.group().strip()) if m else "ABSENT")
                print("mentions AviVideo:", "AVIVIDEO" in txt.upper())
        iso.close()
    except Exception as e:
        print("  ERROR:", type(e).__name__, e)
