# VIS File Viewer — Sessions log

A lightweight Modular Windows shell EXE, bundlable in the root of any VIS CD/ISO,
that enumerates the media files on the disc and presents a hand-controller-navigable
browser. Photo / audio / video handlers leverage the native Modular Windows hooks
(DISPDIB for images, MCI for WAV/MID/AVI). No persistence (VIS is CD-only, no disk).

Tandy/Memorex Video Information System (MD-2500), 1992.
CPU 80286 @ 12 MHz, 1 MB RAM, Yamaha YMF262 OPL3 + 16-bit R-2R DAC stereo,
ADAC-1 video, Mitsumi 1x CD-ROM, Modular Windows 3.1 in 1 MB mask ROM.

Sibling pipeline: the **vis-wolf3d** project (Wolf3D port + Synth). Its session log and
project memories document every ISO/validation/rendering/input gotcha. This project
reuses that knowledge but stays self-contained (small assets copied here; the shared
Open Watcom + MAME toolchains are referenced read-only by absolute path).

---

## Session 1 — 2026-06-03 — Recon + Milestone F.0 (browser foundation)

**Scope:** scope out the file-viewer idea, mine the sibling VIS pipeline for the
relevant gotchas, then reach a bootable, file-enumerating browser foundation.

### Recon — native VIS media capabilities (from Modular Windows SDK)

- **Photos** → `DisplayDib` / `DisplayDibEx` (DISPDIB.DLL in ROM; direct-A000 path
  proven in sibling A.21). Formats: 8-bit palettized DIB (320x200 only), RGB555/565
  16-bit (320x200/400), YUV8/YUV16 (320x200/400, best quality on TV, from TGA via
  Convert24), RLE8 compressed.
- **Audio** → MCI: `wav=waveaudio`, `mid=sequencer`, `rmi=sequencer`. CD/wave/MIDI
  hardware mixer (default settings too low; app must raise them). MIDI defaults to
  Microsoft base-level mode; general MIDI via SysEx `F0 7E 7F 09 01 F7`.
- **Video** → MCI `AVI=AVIVideo`. **Microsoft RLE compressor only** (NOT Video 1),
  CD-ROM 150K/s target, frames padded, unfragmented on disc, 8-bit 11 kHz mono audio
  recommended.

**Key leverage:** MCI does the heavy lifting — the audio and video "players" are
essentially `mciSendString("play X")`. No decoder to write. The photo path reuses the
proven DISPDIB / StretchDIBits work from the sibling pipeline.

**Key constraint:** `DisplayDib` SUSPENDS GDI + MCI streaming audio while it holds the
display (DVA mode). So a DispDib photo + simultaneous MCI music cannot coexist in DVA
mode — either use the GDI StretchDIBits path (coexists with audio, slower) or alternate.

### F.0 — browser foundation

- `src/viewer.c` (~280 LOC): WS_POPUP fullscreen shell, 320x200x8, `_dos_findfirst`
  enumeration of `A:\*.*`, extension classifier (BMP/DIB/RLE→PHOTO, WAV/MID/RMI→AUDIO,
  AVI→VIDEO), GDI list render with selection highlight + scroll window, HC input wired
  (HC.DLL static import, SetFocus/SetActiveWindow, cursor triple-suppress, 50 ms timer
  hcGetCursorPos keep-alive, WM_KEYDOWN navigation). Open action echoes target (F.0).
- Build chain copied/adapted from sibling: `build_viewer.bat` (with -ox -s and the
  atomic cd_root staging copy), `link_viewer.lnk` (with HC import), `mkiso_viewer.py`.
- `cd_root/`: AUTOEXEC (`modwin a:`), SYSTEM.INI (`shell=a:\VIEWER.EXE` + `[tvvga]
  320x200x8`), CONTROL.TAT (cloned from Atlas template via sibling), 2 valid 8-bit BMPs
  (GRADIENT, CHECKER) + placeholder WAV/MID/AVI to populate the list.

### Result

`build/snap_f0/vis/0000.png`: browser boots as shell, lists 5 media files correctly
classified, selection bar on CHECKER.BMP, footer hints visible. CONTROL.TAT/SYSTEM.INI/
AUTOEXEC/VIEWER.EXE correctly filtered out. **Single-build, zero-fix** — recon-first held.

Boot + DOS enumeration + classification + 320x200x8 render all validated from the
headless snapshot. Input navigation NOT verifiable from a static snapshot (needs an
interactive run or input injection) — deferred to next session.

### Concrete results

- `src/viewer.c`, `src/link_viewer.lnk`, `src/build_viewer.bat`, `src/mkiso_viewer.py`
- `cd_root/` — full VIS-bootable staging
- `build/VIEWER.EXE` (3.9 KB NE), `build/viewer.iso` (192 KB)
- `vis.zip` (BIOS, copied here), `reverse/CONTROL.TAT.template`

### Trap / Gotcha / Eureka

- **Reuse win:** every sibling-pipeline gotcha applied cleanly — HC.DLL import,
  SetFocus, [tvvga] lowercase, atomic cd_root staging, ISO L1 dotted-extensionless
  names — zero rediscovery cost. The value of the sibling memory bank is concrete.
- **Eureka:** MCI native support collapses the audio + video player scope to thin
  `mciSendString` wrappers. The hard part of this project is the photo path (DIB
  formats + DVA mode) and UI polish, not media decode.

---

## Session 1 (cont.) — Milestone F.1 (photo display)

**Scope:** open a selected BMP/DIB full-screen from the browser; back returns.

- `src/viewer.c` extended: app mode state (MODE_BROWSER / MODE_PHOTO). `LoadPhoto`
  reads `A:\NAME` via OpenFile/_llseek/_lread into a GlobalAlloc buffer (capped <64K for
  single _lread), validates "BM", reads bfOffBits from byte offset 10 (avoids
  BITMAPFILEHEADER struct-padding ambiguity), points g_bmi at +14 and g_bits at +bfOffBits.
  `PaletteFromDib` builds a 256-entry LOGPALETTE (PC_NOCOLLAPSE) from the DIB RGBQUADs.
  `PaintPhoto` does SelectPalette+RealizePalette then centered StretchDIBits
  (DIB_RGB_COLORS, SRCCOPY). WM_QUERYNEWPALETTE / WM_PALETTECHANGED handled. PRIMARY on a
  PHOTO entry → display; SECONDARY/PRIMARY/ESC → back to browser. Audio/video entries echo
  "not yet (F.2+)".
- Build clean: VIEWER.EXE 5.6 KB NE, viewer.iso 194 KB.

**Handed to user for INTERACTIVE testing** (user enjoys this part).

**Trap (caught by user):** initial size cap `0xFE00` (65024) rejected the 65078-byte test
BMPs as "TOO BIG". `_lread` + a single-segment GlobalAlloc handle up to ~65535; bumped cap
to `0xFFF8`. (For >64K images later, switch to _hread + huge buffer in F.4.)

**CONFIRMED by user (S1):** photos open full-screen, colors exact, gradient ramps SMOOTH
(no banding) — palette realization (CreatePalette + RealizePalette + StretchDIBits
DIB_RGB_COLORS) works on the VIS display ROM, same bar A.2 set in the sibling pipeline.
The "line down the middle" of GRADIENT.BMP is a TEST-ASSET artifact (generator's green
channel `(i*2)&0xFF` wraps at index 128), not a viewer bug. **F.1 done.**

---

## Session 1 (cont.) — Milestone F.2 (audio via MCI)

**Scope:** play a selected WAV/MID/RMI via MCI — the project's main untested assumption.

- Recon: SDK says VIS mixer defaults are too low; the level-set routines live in the
  WinShell sample (no named API documented). Sibling pipeline used OPL3-direct/DMA, never
  MCI, so no inherited mixer code. Decision: try MCI playback WITHOUT mixer changes first
  (MAME likely doesn't model the hardware mixer's default attenuation; DAC + OPL3 were
  audible in sibling A.26/synth) — tackle the mixer only if silent.
- `src/viewer.c`: `#include <mmsystem.h>`, link `LIBRARY mmsystem` (both present in OW).
  `PlayAudio` picks device by extension (WAV→waveaudio else sequencer), `mciSendString
  "open A:\NAME type DEV alias snd"` (explicit type → no WIN.INI dependency) + async
  `"play snd"`. MCI return codes surfaced to the on-screen status for diagnostics.
  `StopAudio` ("close snd") on SECONDARY / new open / WM_DESTROY.
- Test assets regenerated valid: SONG.WAV (8-bit 11 kHz mono C-E-G-C arpeggio, 17 KB),
  TUNE.MID (SMF format-0, GM-ON SysEx + C-major notes on ch1, 69 B).
- Build clean: VIEWER.EXE 6.0 KB, viewer.iso 210 KB.

**Handed to user for INTERACTIVE audio test.** Key questions: anything audible (else
mixer-level issue → recover WinShell routines); any "MCI open/play err N"; WAV vs MID.

**Trap (user-caught, both WAV+MID):** `MCI open err 306` = MCIERR_DEVICE_NOT_INSTALLED.
Root cause: the SYSTEM.INI inherited from the Wolf3D port (OPL3-direct, no MCI) lacked the
MCI driver wiring. The canonical VIS SYSTEM.INI (SDK getting_started.txt ~L726) requires:
`[drivers] wave=vwavmidi.drv / midi=vwavmidi.drv` AND a `[mci]` section mapping
`WaveAudio=mciwave.drv / Sequencer=mciseq.drv / AVIVideo=mciavi.drv / CDAudio=mcicda.drv`
(all ROM-resident). Added both sections; re-mastered. Re-test pending. (EXE unchanged —
config-only fix, just re-ran mkiso.)

### Next steps (proposed ladder, easy→hard per raycaster-gentle)

1. ~~**F.1 — Photo display.**~~ DONE, user-confirmed (smooth palette, no banding).
2. **F.2 — Audio playback.** Built, awaiting interactive verdict (audible? MCI errs?).
3. **F.3 — Video playback.** Built, awaiting interactive verdict.
4. **F.4 — Polish.** Unified UI, held-key repeat nav, type icons, thumbnails, >64K images
   (_hread).

---

## Session 1 (cont.) — Milestone F.3 (video via MCI AVIVideo)

**Scope:** play a selected AVI via MCI avivideo — the last media type.

- Test asset authored with ffmpeg: `cd_root/INTRO.AVI` (71 KB) — PIL-generated 30-frame
  320x200 8-bit animation (bouncing ball + gradient + frame counter), encoded `-c:v msrle
  -pix_fmt pal8` (Microsoft RLE — Video 1 NOT supported on VIS) + `-c:a pcm_u8 -ar 11025
  -ac 1` (the SDK-recommended 8-bit 11 kHz mono). Build-time frames under build/aviframes.
- `src/viewer.c`: MODE_VIDEO + `PlayVideo`: `open A:\NAME type avivideo alias vid`, then
  best-effort `window vid handle <hwnd>` + `put vid destination` to render into our
  fullscreen window, then async `play vid`. `StopVideo` ("close vid") on SECONDARY/PRIMARY/
  ESC / new open / WM_DESTROY. WM_PAINT no-ops in MODE_VIDEO (MCIAVI owns the pixels).
  MCI return codes surfaced to status.
- Build clean: VIEWER.EXE 6.7 KB, viewer.iso 280 KB.

**Handed to user for INTERACTIVE video test.** Questions: video visible (anim+colors);
audio audible; rendered in our fullscreen window vs a separate popup; any open/play err.
Fallback plans if blank: drop the `window handle` (let MCIAVI use its own window) or try
`play vid fullscreen`.

**Trap (user-caught):** `MCI AVI open err 6` = MMSYSERR_NODRIVER (NOT an MCIERR ≥256) — the
avivideo driver failed to LOAD/init, distinct from the 306 device-not-installed we fixed
for audio. BIOS ROM recon (Python scan of p513bk1b.bin — `strings` is broken in this env,
returned nothing even for the known "control.tat"; use Python):
- `mciavi`/`AVIVideo`/`MSVIDEO`/`RLE`/`DISPDIB` ALL present in ROM — MCIAVI exists, imports
  MSVIDEO + DISPDIB.DLL (`*AVIVideo:[MCI] Microsoft Video for Windows` @0x312fc).
- ROM embeds the firmware's OWN default SYSTEM.INI @0x68c43: shell=cdplayer.exe, and a
  `[vwavmidi] channel=7/port=220/int=7` section + `[mci] ... AviVideo=mciavi.drv` that my
  config lacked. Aligned cd_root/SYSTEM.INI to it (added [vwavmidi]; matched casing).
- MCIAVI error-string table @0x3b980 reveals it is very video-mode sensitive: "Can't locate
  installable compressor", "256 color VGA mode not available", "cannot be played in full
  screen mode", "too big to be played in the selected VGA mode", "AVI file is not
  interleaved". Test AVI is biCompression=1 (BI_RLE8, DISPDIB-native) but ffmpeg sets
  fccHandler="MRLE" — possible installable-compressor lookup miss is a candidate if open
  starts succeeding.

Re-test pending with ROM-aligned SYSTEM.INI. If still err 6, MCIAVI likely won't init in
this MAME VIS env (mode-at-load rejection or incomplete emulation). Photo+audio — the
viewer core — are already solid; video may be documented as a hard/blocked path.

**Err 6 persisted with ROM-aligned config → pivoted. RETAIL-DISC RECON settled it:**
inspected all 3 sibling retail discs (reverse/inspect_real_disc.py over BIN/CUE):
- Atlas: 192 DIB + 1 RLE, 0 AVI, [mci] without AviVideo.
- Bible Lands: 581 RLE + 44 FLC, 0 AVI, [mci] WaveAudio only.
- Fitness: 88 FLC + 7 BMP, 0 AVI, [mci] registers AviVideo but ships 0 AVI.
**No retail title ships ANY AVI.** VIS full-motion video = Autodesk **FLC/FLIC** + RLE/DIB
sequences blitted via DisplayDib. MCIAVI is vestigial. → [[reference_vis_video_is_flc_not_avi]].

## Session 1 (cont.) — Milestone F.3-revised (FLC player, replaces MCIAVI)

- Dropped MCIAVI entirely. Classifier now FLC/FLI → MT_VIDEO (AVI no longer listed).
- `src/viewer.c`: full Autodesk FLC player. Streams frames from the open HFILE; decodes
  into a bottom-up 8bpp canvas (FLC_ROW macro maps logical line → bottom-up row, so the
  same positive-biHeight StretchDIBits + realized-palette path as F.1 photos is reused).
  Chunks: COLOR256(0x04), COLOR64(0x0B), BRUN(0x0F), COPY(0x10), BLACK(0x0D). Delta chunks
  LC(0x0C)/SS2(0x07) deferred to F.3.1 (skipped → frame holds; keyframe FLCs play fully).
  Frame pacing via the existing 50 ms WM_TIMER accumulator vs the FLC speed field; loops by
  re-seeking oframe1; SECONDARY/PRIMARY/ESC → CloseFlc + back to browser.
- Test asset (MIT-clean, ffmpeg has no FLC encoder): `reverse/flc_encode.py` emits
  `cd_root/MOVIE.FLC` (0xAF12, 24 frames 320x200 @ 80 ms, COLOR256 + BRUN), Python BRUN
  round-trip self-verified == source. Real FLC probed for format: Fitness PULSE.FLC = 0xAF12
  13f 272x232 8-bit 100 ms.
- C89 trap: decl-after-statement in FlcColor (`p+=2` before `int idx`) → E1077; declarations
  moved to top. Build clean: VIEWER.EXE 9.0 KB, viewer.iso 266 KB.

**Handed to user for INTERACTIVE FLC test.** Questions: animation moves + colors correct;
speed right (~12 fps) or half-rate (→ F.3.1 PIT timing); loop + (B) return work.

**User verdict F.3:** FLC plays + colors correct, but **~1 FPS** with StretchDIBits
DIB_RGB_COLORS (the A.2 gotcha — per-pixel color-match). **F.3.1 fix:** switched blit to
DIB_PAL_COLORS (WORD[256]={0..255} index table) → **~5 FPS** (user-confirmed, "fast
slideshow, not yet video"). Still GDI-bound.

## Session 1 (cont.) — Milestone F.3.2 (DVA direct-A000, real video speed)

GDI tops out ~5 FPS. Adopted the sibling A.21 path: **DISPDIB DVA + direct A000 writes**
(proven 14-18 FPS for wolfvis). Copied the exact incantation from
the sibling Wolf3D pipeline's proven DispDib A.21 reference + its link imports.
- `link_viewer.lnk`: `IMPORT DisplayDib DISPDIB.DISPLAYDIB` + `IMPORT __A000H KERNEL.__A000H`.
- `src/viewer.c`: FLC canvas now top-down (matches A000). `OpenFlc` rewritten as a MODAL
  player: decode frame 0 (fills bmi palette) → `DisplayDib BEGIN` (programs HW palette +
  mode) → `_fmemset(A000,0)` clear → per-frame `_fmemcpy` canvas→A000 centered, paced by
  GetTickCount vs FLC speed, PeekMessage pump so WM_TIMER hcGetCursorPos keep-alive + HC
  WM_KEYDOWN (B=stop via g_flcStop) keep working → `DisplayDib END` → repaint browser.
  Removed the GDI palette realize (FlcRebuildPalette/g_flcPal) — GDI is suspended in DVA;
  palette now flows through DisplayDib's bmi. Removed DIB_PAL_COLORS path + WM_TIMER frame
  stepping + CloseVideo. Reject FLC > 320x200 (would overflow A000).
  Build clean: VIEWER.EXE 8.9 KB, viewer.iso 266 KB.
- Limitation: palette is programmed once at BEGIN (frame-0 palette); mid-clip palette
  animation not yet reprogrammed. Delta chunks LC/SS2 still deferred (F.3.x).

**User verdict F.3.2 (A000):** still ~5-6 FPS, UNCHANGED from the GDI DIB_PAL_COLORS path.
**Key diagnosis:** since the fast A000 blit gave the SAME fps as slow GDI, the bottleneck
was never the blit — it was the **frame pacing clock**. Sibling memory `reference_pit_596khz_vis`
note: GetTickCount is quantized to ~55 ms (BIOS 18.2 Hz tick) and WM_TIMER follows it, so
sub-55 ms frame intervals are impossible → an 80 ms target rounds up to ~110 ms ≈ 6 fps.

**F.3.2 timing fix:** replaced GetTickCount pacing with **PIT-direct** (the same 596 kHz
clock the synth uses for IMF/SFX). `ReadPit()` latches counter 0 (out 0x43,0; in 0x40 x2);
accumulate the down-count delta; advance a frame when accum >= speed_ms * (PIT_HZ/1000).
PIT_HZ = 596015. Build clean: VIEWER.EXE 9.0 KB.

**User verdict (PIT):** ~6-7 fps (marginal gain). So timing was *a* limiter but now it's
**decode-bound**. Diagnostic: regenerated the test FLC at 160x100 (1/4 pixels) → **20-24 fps**
(user-confirmed). fps scales ~linearly with pixel count → the limit is raw per-pixel write
throughput (~390 px/ms), not I/O or pacing.

## Session 1 (cont.) — F.3.2 perf: decode-direct-to-A000 + rep-stos BRUN

- **Decode straight into A000** (removed the canvas buffer + 64000-byte/frame memcpy;
  FLC_ROW now points into video memory at the centered origin, stride = screen width).
  Required a palette PRE-SCAN pass of frame 0 (g_flcPalOnly: decode COLOR chunks only) so
  the bmi palette is set before DisplayDib BEGIN, since pixels now need A000 to exist.
  **User verdict: still ~6-7 fps** — the memcpy was NOT the bottleneck; the per-pixel
  video-memory writes are (and A000 writes are slower than RAM, offsetting the saving).
- **BRUN runs via `_fmemset` / literals via `_fmemcpy`** (rep stos/movs ~1 cyc/byte vs the
  ~5-8 of the C byte loop). **User verdict: "GRANDE miglioramento a schermo intero" — smooth
  fullscreen. F.3 DONE.**

**Reality:** a full-keyframe 320x200 frame is inherently heavy on a 12 MHz 286 (~390 px/ms
ceiling). The test FLC is worst-case (BRUN every frame). Real VIS FLCs use **deltas**
(SS2/LC: only changed pixels per frame, ~10-40%) and often sub-screen windows — both make
fullscreen smoother still. Windowed video runs 20-24 fps. SS2/LC delta decode is the clear
F.3.x; the decode-in-place architecture is ready for it.

---

## Session 1 — SUMMARY (VIS File Viewer core complete)

In one session, from empty dir to a complete VIS-bootable file viewer with all three native
media types, each user-tested interactively in MAME:
- **F.0** browser foundation (boot as shell, DOS FindFirst enumeration, navigable list).
- **F.1** photos — BMP/DIB fullscreen, StretchDIBits + realized palette (smooth, no banding).
- **F.2** audio — MCI WAV (DAC) + MID (OPL3). Discovered MCI needs the `[mci]`+`[drivers]`
  SYSTEM.INI sections (err 306 without). MIDI > WAV (real OPL3 FM).
- **F.3** video — discovered (retail-disc recon) that VIS video is **FLC, never AVI**
  (MCIAVI err 6, vestigial). Wrote an FLC player: DISPDIB DVA direct-A000 + PIT timing +
  rep-stos decode → smooth fullscreen.
Heavy reuse of the sibling VIS pipeline's gotchas (ISO/CONTROL.TAT, [tvvga], HC.DLL import,
DispDib/__A000H, PIT timing, StretchDIBits palette) — near-zero rediscovery cost.

**Next-session backlog:** F.3.x FLC SS2/LC deltas + >64K/>320x200 FLCs + per-frame palette;
F.4 polish (held-key repeat nav, type icons, thumbnails, fix LIST_Y0 subtitle clip); README
+ public repo (MIT); optional RLE/DIB-sequence "video" support (Atlas/Bible style).
