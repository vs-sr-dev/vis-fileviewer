# DEVLOG — VIS gotchas learned

Distilled, subsystem-by-subsystem notes from building the VIS File Viewer. Each entry is
**symptom → cause → fix**. For the chronological story see
[VIS_FILEVIEWER_sessions.md](VIS_FILEVIEWER_sessions.md).

Hardware: Intel 80286 @ 12 MHz, 1 MB RAM, Yamaha YMF262 (OPL3) + R-2R DAC, Mitsumi 1× CD,
Modular Windows 3.1 in mask ROM. Emulated on MAME `vis` driver (0.287).

---

## Boot / ISO / shell

- **"This disc cannot be used on this system"** → the CD root needs a valid `CONTROL.TAT`
  (a 474-byte VIS validation blob). It is **not** cryptographic — cloning a retail disc's
  CONTROL.TAT and changing only the title field passes validation.
- **"Please insert the main disc"** → `shell=` in `SYSTEM.INI` must be an **absolute** path
  (`shell=a:\VIEWER.EXE`), never relative.
- **"Errore di lancio PROGMAN.EXE"** → the configured shell EXE isn't on the disc. Stage the
  freshly built EXE into `cd_root/` before mastering (the build batch does this atomically).
- **256-color mode ignored** → the `SYSTEM.INI` section is `[tvvga]` **lowercase**
  (`resolution=320x200x8`); the parser is case-sensitive. Default is 640×400 16-color.
- **ISO 9660 Level 1** → uppercase 8.3 names with `;1` version; an extensionless file
  (`AUTOEXEC`) needs an explicit dot to be valid (`AUTOEXEC.;1`).

## Rendering (Win16 GDI, 320×200×8)

- **`SetDIBitsToDevice` returns 0 / draws nothing** → it fails silently on the VIS display
  ROM. Use **`StretchDIBits`** (even when src size == dst size).
- **Image upside-down** → DIBs must be **bottom-up** (positive `biHeight`); top-down is
  rejected. Watch the Y-flip when writing the framebuffer.
- **Gradient collapses to 3–4 bands** → in 8bpp you must realize the palette:
  `CreatePalette` (256 entries, `PC_NOCOLLAPSE`) + `SelectPalette` + `RealizePalette`, and
  handle `WM_QUERYNEWPALETTE`/`WM_PALETTECHANGED`. Without it GDI maps to ~20 system colors.
- **`StretchDIBits` too slow for animation** → `DIB_RGB_COLORS` ≈ 1 fps (per-pixel color
  match); `DIB_PAL_COLORS` with `bmiColors = WORD[256] = {0..255}` ≈ 5 fps (byte-for-byte).
  For real video neither is enough — see *Video* below.
- **"An error has occurred" past row 102** → `y * 320` overflows signed 16-bit int. Cast to
  `unsigned`/`DWORD` or walk row pointers.

## Input (hand controller)

- **No `WM_KEYDOWN` ever arrives** → two requirements: `SetFocus` + `SetActiveWindow` after
  `CreateWindow` (WS_POPUP doesn't auto-focus), **and** a static module reference to HC.DLL
  via `IMPORT hcGetCursorPos HC.HCGETCURSORPOS` in the link script. MW only routes HC events
  to apps that reference HC.DLL.
- **Key events stop after a few seconds** → call `hcGetCursorPos()` periodically (from a
  timer); the side effect keeps the HC dispatcher routing to you.
- **VK codes** → the HC maps to `VK_F1..VK_F10` (0x70–0x79): UP=0x78, DOWN=0x70, LEFT=0x77,
  RIGHT=0x79, PRIMARY("1")=0x72, SECONDARY("B")=0x75.
- **Held-key behavior caps at 1 step** → the VIS HC sends **one `WM_KEYDOWN` per press, no
  auto-repeat, no `WM_KEYUP`**. Poll `GetAsyncKeyState` for continuous input.
- **A system cursor draws over your framebuffer** → triple-suppress: `WNDCLASS.hCursor=NULL`
  + `WM_SETCURSOR`→`SetCursor(NULL)` + `ShowCursor(FALSE)`.

## Audio (MCI)

- **`mciSendString open` returns 306** (`MCIERR_DEVICE_NOT_INSTALLED`) → `SYSTEM.INI` lacks
  the MCI wiring. Add `[drivers] wave=vwavmidi.drv / midi=vwavmidi.drv` **and** an `[mci]`
  section mapping `WaveAudio=mciwave.drv / Sequencer=mciseq.drv / AviVideo=mciavi.drv /
  CDAudio=mcicda.drv` (all ROM-resident). A Wolf3D-style OPL3-direct SYSTEM.INI omits these.
- **MIDI is silent / wrong instruments** → the VIS synth boots in **base-level mode**
  (channels 13–16 only). Embed General-MIDI-On (`F0 7E 7F 09 01 F7`) as the first event to
  switch to full GM.
- **Open with explicit `type`** (`open A:\X.WAV type waveaudio alias snd`) to avoid a
  dependency on `WIN.INI [mci extensions]`.
- **Mixer** → the SDK warns VIS mixer defaults are too low, but MAME does not model that
  attenuation; no mixer raise was needed in emulation. (May matter on real hardware.)
- **MIDI sounds *better* than WAV** → that's the real OPL3 FM synth vs 8-bit/11 kHz PCM on
  the DAC. And it's tiny (a 69-byte SMF vs a 17 KB WAV).

## Video (FLC, not AVI)

- **AVI via MCI returns err 6** (`MMSYSERR_NODRIVER`) → `mciavi.drv` exists in ROM but won't
  init. Retail-disc recon: **no VIS title ships any AVI**; their video is **Autodesk FLC**
  and **RLE/DIB sequences**. Don't pursue MCIAVI — write an FLC player.
- **FLC decode** → magic `0xAF12` (FLC, ms-timed) / `0xAF11` (FLI, 70 ms); iterate `0xF1FA`
  FRAME chunks; subchunks COLOR256(0x04)/COLOR64(0x0B)/BRUN(0x0F)/COPY(0x10)/BLACK(0x0D);
  keep a persistent canvas (frames are deltas); LC(0x0C)/SS2(0x07) are the delta chunks.
- **~5 fps ceiling even with the fast GDI path** → the bottleneck was the **timer**:
  `GetTickCount`/`WM_TIMER`/`timeGetTime` are quantized to ~55 ms (BIOS 18.2 Hz), so any
  sub-55 ms frame interval is impossible. Pace frames off the **PIT directly** (latch
  counter 0 via ports 0x43/0x40; ~596 kHz on MAME-VIS).
- **Still ~6–7 fps fullscreen, but 20–24 fps at 160×100** → genuinely **decode-bound**
  (~390 px/ms). Levers: enter **DISPDIB DVA** (`DisplayDib` BEGIN/END + direct A000 writes
  via the `__A000H` selector) instead of GDI; **decode straight into A000** (no canvas +
  memcpy; deltas update in place); fill RLE runs with **`_fmemset`/`_fmemcpy`** (rep
  stos/movs ≈ 1 cyc/byte vs ~5–8 for a C byte loop) — the last one gave the big fullscreen
  win. Real FLCs also use deltas + sub-screen windows, both of which keep it smooth.
- **DVA suspends GDI + MCI audio** → run the playback as a modal `PeekMessage` loop so HC
  input (and the `hcGetCursorPos` keep-alive timer) still works; `DisplayDib` END returns to
  GDI for the browser.

## Toolchain (Open Watcom, Win16)

- **`wcl` chokes on the `.def`** → it passes the module-definition file to the C compiler.
  Use `wcc` + `wlink` separately with an explicit linker script.
- **`E1077: Missing '}'`** → Watcom Win16 is **C89**: declarations must precede statements in
  a block. No declaration after a statement.
- **`_lread` / single-segment buffer cap ~64 KB** → a `GlobalAlloc` block + `_lread` handle
  up to ~65535 bytes in one segment; a full 320×200×8 BMP (~65 KB) just fits. Larger files
  need `_hread` + a huge buffer.
- **Far memory ops** → `_fmemset`/`_fmemcpy` (far) are in `<string.h>`; `inp`/`outp` (PIT)
  in `<conio.h>`. Avoid `<math.h>` runtime calls (they pull in WIN87EM.DLL → load failure);
  use LUTs.

## Asset tooling

- **Pillow's median-cut ignores the `dither` flag** → `quantize(method=MEDIANCUT, dither=…)`
  produces identical output regardless of `dither`. To actually apply Floyd-Steinberg, build
  the adaptive palette first, then **remap onto it**: `img.quantize(palette=pal,
  dither=FLOYDSTEINBERG)`.
- **Warm, low-chroma photos quantize beautifully** to 256 colors — the adaptive palette can
  spend most entries on fine gradations of a few hues. Cool/varied regions band first.
