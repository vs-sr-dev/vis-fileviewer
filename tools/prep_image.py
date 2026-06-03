#!/usr/bin/env python3
"""Convert any image into a VIS-ready 8-bit BMP (<=320x200, 256 colors) in cd_root/.
Usage:  python tools/prep_image.py <input-image> [NAME8] [--nodither]
        NAME8      optional 8.3 base name (uppercased, alnum/_). Defaults to file stem.
        --nodither flat nearest-color quantization (default is Floyd-Steinberg dither).
"""
import sys, pathlib
from PIL import Image

CD = pathlib.Path(__file__).resolve().parent.parent / "cd_root"

def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    nodither = "--nodither" in sys.argv
    if not args:
        print(__doc__); return
    src = pathlib.Path(args[0])
    raw = args[1] if len(args) > 1 else src.stem
    name = "".join(c for c in raw.upper() if c.isalnum() or c == "_")[:8] or "IMG"

    img = Image.open(src).convert("RGB")
    img.thumbnail((320, 200))                                   # fit, keep aspect
    # median-cut IGNORES the dither flag, so build the adaptive palette first,
    # then remap onto it WITH (or without) Floyd-Steinberg error diffusion.
    pal = img.quantize(colors=256, method=Image.Quantize.MEDIANCUT)
    dither = Image.Dither.NONE if nodither else Image.Dither.FLOYDSTEINBERG
    img = img.quantize(palette=pal, dither=dither)
    out = CD / (name + ".BMP")
    img.save(out, "BMP")                                        # uncompressed BI_RGB

    sz = out.stat().st_size
    w, h = img.size
    print(f"WROTE {out}  ({w}x{h}, {sz} bytes, "
          f"{'no-dither' if nodither else 'Floyd-Steinberg'})  " +
          ("OK" if sz < 65528 else "!! TOO BIG — shrink the image"))

if __name__ == "__main__":
    main()
