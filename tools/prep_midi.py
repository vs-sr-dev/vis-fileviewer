#!/usr/bin/env python3
"""Stage a Standard MIDI File into cd_root/ for the VIS, injecting the General-MIDI-ON
SysEx as the first event (the VIS synth boots in base-level mode = channels 13-16 only,
so a normal GM file is silent/wrong without it).
Usage:  python tools/prep_midi.py <input.mid> [NAME8]
"""
import sys, pathlib, struct

CD = pathlib.Path(__file__).resolve().parent.parent / "cd_root"
GMON = bytes([0x00, 0xF0, 0x05, 0x7E, 0x7F, 0x09, 0x01, 0xF7])  # delta0 + GM System On

def main():
    if len(sys.argv) < 2:
        print(__doc__); return
    src = pathlib.Path(sys.argv[1])
    raw = (sys.argv[2] if len(sys.argv) > 2 else src.stem)
    name = "".join(c for c in raw.upper() if c.isalnum() or c == "_")[:8] or "TUNE"

    d = src.read_bytes()
    if d[:4] != b"MThd":
        print("!! not a Standard MIDI File (no MThd)"); return
    hlen = struct.unpack(">I", d[4:8])[0]
    p = 8 + hlen
    if d[p:p+4] != b"MTrk":
        print("!! unexpected layout (no MTrk after header)"); return
    tlen = struct.unpack(">I", d[p+4:p+8])[0]
    tdata = d[p+8:p+8+tlen]
    rest = d[p+8+tlen:]

    if b"\x7e\x7f\x09\x01" in tdata:
        new_tdata, note = tdata, "GM message already present (left as-is)"
    else:
        new_tdata, note = GMON + tdata, "GM-ON injected at start of track 1"

    newtrk = b"MTrk" + struct.pack(">I", len(new_tdata)) + new_tdata
    out = CD / (name + ".MID")
    out.write_bytes(d[:p] + newtrk + rest)
    print(f"WROTE {out}  ({out.stat().st_size} bytes)  — {note}")

if __name__ == "__main__":
    main()
