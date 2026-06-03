#!/usr/bin/env python3
"""Master a VIS-bootable ISO 9660 L1 from ../cd_root -> ../build/viewer.iso."""
import pathlib
import pycdlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "cd_root"
OUT = ROOT / "build" / "viewer.iso"

iso = pycdlib.PyCdlib()
iso.new(interchange_level=1, vol_ident="VIS_VIEWER", sys_ident="MODWIN")

for item in sorted(SRC.iterdir()):
    if not item.is_file():
        continue
    name = item.name.upper()
    # ISO 9660 L1: "NAME.EXT;VER"; extensionless files (AUTOEXEC) need a dot.
    iso_name = f"/{name};1" if "." in name else f"/{name}.;1"
    print(f"add: {item.name} -> {iso_name}")
    iso.add_file(str(item), iso_path=iso_name)

iso.write(str(OUT))
iso.close()

size = OUT.stat().st_size
print(f"\nWROTE {OUT} ({size} bytes, {size/1024:.1f} KB)")
