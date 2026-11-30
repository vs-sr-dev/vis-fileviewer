/*
 * VIS File Viewer  -  Milestone F.1  (photo display)
 * --------------------------------------------------
 * A lightweight Modular Windows shell EXE meant to be bundled in the root of
 * any VIS CD/ISO. It enumerates the media files present on the disc (A:\) and
 * presents a hand-controller-navigable browser. Selecting a photo displays it
 * full-screen; audio/video handlers come in F.2+.
 *
 * F.0: boot as shell, 320x200x8, enumerate A:\ media, navigable list.
 * F.1: open a selected BMP/DIB full-screen via StretchDIBits + realized palette.
 * F.2: play a selected WAV/MID/RMI via MCI (waveaudio / sequencer).
 * F.3: play a selected FLC/FLIC (Autodesk) animation -- the real VIS video
 *       format (retail titles use FLC/RLE, never AVI; MCIAVI is vestigial).
 * F.3.2: FLC playback via DISPDIB DVA + direct A000 writes (~14-18 FPS) instead
 *        of GDI StretchDIBits (~5 FPS). Modal loop pumps messages for HC input.
 *
 * Build: large model Win16 NE (Open Watcom). See build_viewer.bat / link_viewer.lnk.
 */

#include <windows.h>
#include <dos.h>
#include <string.h>
#include <conio.h>
#include <mmsystem.h>

/* ---- VIS hand controller VK codes (empirical, range 0x70..0x79) ---------- */
#define VK_HC1_DOWN      0x70
#define VK_HC1_F1        0x71
#define VK_HC1_PRIMARY   0x72   /* "1" / A button  -> open */
#define VK_HC1_F3        0x73
#define VK_HC1_F4        0x74
#define VK_HC1_SECONDARY 0x75   /* "B" button      -> back/close */
#define VK_HC1_TOOLBAR   0x76
#define VK_HC1_LEFT      0x77
#define VK_HC1_UP        0x78
#define VK_HC1_RIGHT     0x79

/* HC.DLL must be statically referenced or WM_KEYDOWN is never routed to us. */
extern void FAR PASCAL hcGetCursorPos(LPPOINT lpp);

/* DISPDIB.DLL (ROM): DVA direct-A000 video path (~14-18 FPS vs ~5 via GDI). */
#define DD_MODE_320x200x8 0x0001
#define DD_NOCENTER       0x0040
#define DD_BEGIN          0x8000
#define DD_END            0x4000
WORD FAR PASCAL DisplayDib(LPBITMAPINFO lpbi, LPSTR lpBits, WORD wFlags);
extern WORD _A000H;   /* KERNEL __A000H: low WORD of &_A000H = video selector */

/* ---- media taxonomy ------------------------------------------------------ */
enum { MT_PHOTO, MT_AUDIO, MT_VIDEO, MT_OTHER };
static const char *MT_LABEL[] = { "PHOTO", "AUDIO", "VIDEO", "FILE " };

typedef struct {
    char  name[13];   /* 8.3 + NUL */
    int   type;
} MediaEntry;

#define MAX_FILES 128
static MediaEntry g_files[MAX_FILES];
static int        g_count = 0;
static int        g_sel   = 0;
static int        g_top   = 0;   /* first visible row (scroll) */
static char       g_status[64] = "";

/* ---- app mode ------------------------------------------------------------ */
enum { MODE_BROWSER, MODE_PHOTO, MODE_VIDEO };
static int g_mode = MODE_BROWSER;

/* ---- audio / video (MCI) ------------------------------------------------- */
static BOOL g_audioOpen = FALSE;   /* a device is open under alias "snd" */
static BOOL g_videoOpen = FALSE;   /* a device is open under alias "vid" */

/* ---- loaded photo (DIB) -------------------------------------------------- */
static HGLOBAL          g_hMem  = NULL;   /* whole BMP file in memory */
static BITMAPINFO FAR  *g_bmi   = NULL;   /* -> BITMAPINFOHEADER + palette  */
static BYTE       FAR  *g_bits  = NULL;   /* -> pixel data                  */
static HPALETTE         g_hPal  = NULL;
static int              g_pw = 0, g_ph = 0;

#define SCR_W 320
#define SCR_H 200
#define ROW_H 11
#define LIST_Y0 30
#define VIS_ROWS 13   /* rows that fit in the list viewport */

static const char szAppName[]    = "VISFileViewer";
static const char szWindowName[] = "VIS File Viewer";

/* ---- extension -> media type classifier ---------------------------------- */
static int ClassifyExt(const char *name)
{
    const char *dot = NULL;
    const char *p = name;
    while (*p) { if (*p == '.') dot = p; p++; }
    if (!dot) return -1;
    dot++;
    if (!strcmp(dot, "BMP") || !strcmp(dot, "DIB") || !strcmp(dot, "RLE"))
        return MT_PHOTO;
    if (!strcmp(dot, "WAV") || !strcmp(dot, "MID") || !strcmp(dot, "RMI"))
        return MT_AUDIO;
    if (!strcmp(dot, "FLC") || !strcmp(dot, "FLI"))
        return MT_VIDEO;            /* VIS video = FLC/FLIC, not AVI */
    return -1;
}

/* ---- scan A:\ for media files -------------------------------------------- */
static void ScanMedia(void)
{
    struct find_t fb;
    unsigned rc;
    int t;

    g_count = 0;
    rc = _dos_findfirst("A:\\*.*", _A_NORMAL | _A_RDONLY | _A_ARCH, &fb);
    while (rc == 0 && g_count < MAX_FILES) {
        t = ClassifyExt(fb.name);
        if (t >= 0) {
            lstrcpy((LPSTR)g_files[g_count].name, (LPSTR)fb.name);
            g_files[g_count].type = t;
            g_count++;
        }
        rc = _dos_findnext(&fb);
    }
}

/* ---- photo (DIB) loading ------------------------------------------------- */
static void FreePhoto(void)
{
    if (g_hPal) { DeleteObject(g_hPal); g_hPal = NULL; }
    if (g_hMem) { GlobalUnlock(g_hMem); GlobalFree(g_hMem); g_hMem = NULL; }
    g_bmi = NULL; g_bits = NULL; g_pw = g_ph = 0;
}

/* Build a realized-ready logical palette from the DIB's RGBQUAD table. */
static HPALETTE PaletteFromDib(BITMAPINFO FAR *bmi)
{
    LOGPALETTE FAR *lp;
    HGLOBAL    hlp;
    HPALETTE   hp;
    int        i, n;

    n = (int)bmi->bmiHeader.biClrUsed;
    if (n == 0) n = 256;        /* 8bpp default */
    if (n > 256) n = 256;

    hlp = GlobalAlloc(GMEM_MOVEABLE,
                      sizeof(LOGPALETTE) + (n - 1) * sizeof(PALETTEENTRY));
    if (!hlp) return NULL;
    lp = (LOGPALETTE FAR *)GlobalLock(hlp);
    lp->palVersion    = 0x300;
    lp->palNumEntries = n;
    for (i = 0; i < n; i++) {
        lp->palPalEntry[i].peRed   = bmi->bmiColors[i].rgbRed;
        lp->palPalEntry[i].peGreen = bmi->bmiColors[i].rgbGreen;
        lp->palPalEntry[i].peBlue  = bmi->bmiColors[i].rgbBlue;
        lp->palPalEntry[i].peFlags = PC_NOCOLLAPSE;
    }
    hp = CreatePalette(lp);
    GlobalUnlock(hlp);
    GlobalFree(hlp);
    return hp;
}

/* Load an 8/16/24-bit BMP from A:\NAME into memory; sets g_bmi/g_bits/g_hPal. */
static BOOL LoadPhoto(const char *name)
{
    char     path[20];
    OFSTRUCT of;
    HFILE    hf;
    LONG     size;
    BYTE FAR *buf;
    DWORD    offBits;

    FreePhoto();

    lstrcpy((LPSTR)path, "A:\\");
    lstrcat((LPSTR)path, (LPSTR)name);

    hf = OpenFile((LPSTR)path, &of, OF_READ);
    if (hf == HFILE_ERROR) {
        wsprintf((LPSTR)g_status, "OPEN FAIL: %s", (LPSTR)name);
        return FALSE;
    }
    size = _llseek(hf, 0L, 2);     /* SEEK_END -> file size */
    _llseek(hf, 0L, 0);
    if (size <= 0 || size > 0xFFF8L) {   /* one GlobalAlloc segment / one _lread (<64K) */
        _lclose(hf);
        wsprintf((LPSTR)g_status, "TOO BIG: %s (%ld)", (LPSTR)name, size);
        return FALSE;
    }

    g_hMem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!g_hMem) { _lclose(hf); lstrcpy((LPSTR)g_status, "OUT OF MEMORY"); return FALSE; }
    buf = (BYTE FAR *)GlobalLock(g_hMem);
    if (_lread(hf, (LPSTR)buf, (UINT)size) != (UINT)size) {
        _lclose(hf); FreePhoto();
        lstrcpy((LPSTR)g_status, "READ ERROR");
        return FALSE;
    }
    _lclose(hf);

    /* BITMAPFILEHEADER is 14 bytes; bfOffBits is the DWORD at offset 10. */
    if (buf[0] != 'B' || buf[1] != 'M') {
        FreePhoto();
        wsprintf((LPSTR)g_status, "NOT A BMP: %s", (LPSTR)name);
        return FALSE;
    }
    offBits = *(DWORD FAR *)(buf + 10);
    g_bmi   = (BITMAPINFO FAR *)(buf + 14);
    g_bits  = buf + offBits;
    g_pw    = (int)g_bmi->bmiHeader.biWidth;
    g_ph    = (int)g_bmi->bmiHeader.biHeight;
    if (g_ph < 0) g_ph = -g_ph;

    if (g_bmi->bmiHeader.biBitCount <= 8)
        g_hPal = PaletteFromDib(g_bmi);

    return TRUE;
}

/* ---- audio (MCI) playback ------------------------------------------------ */
static void StopAudio(void)
{
    if (g_audioOpen) {
        mciSendString((LPCSTR)"close snd", NULL, 0, NULL);
        g_audioOpen = FALSE;
    }
}

/* Open A:\NAME under the right MCI device and start async playback. */
static void PlayAudio(const char *name, int type)
{
    char cmd[96];
    const char *dev = (type == MT_AUDIO &&
                       (lstrlen((LPSTR)name) >= 4) &&
                       (name[lstrlen((LPSTR)name)-3] == 'W')) ? "waveaudio"
                                                              : "sequencer";
    DWORD rc;

    StopAudio();
    wsprintf((LPSTR)cmd, "open A:\\%s type %s alias snd", (LPSTR)name, (LPSTR)dev);
    rc = mciSendString((LPCSTR)cmd, NULL, 0, NULL);
    if (rc != 0) {
        wsprintf((LPSTR)g_status, "MCI open err %lu: %s", rc, (LPSTR)name);
        return;
    }
    g_audioOpen = TRUE;
    rc = mciSendString((LPCSTR)"play snd", NULL, 0, NULL);
    if (rc != 0) {
        wsprintf((LPSTR)g_status, "MCI play err %lu: %s", rc, (LPSTR)name);
        StopAudio();
        return;
    }
    wsprintf((LPSTR)g_status, "PLAYING (%s): %s", (LPSTR)dev, (LPSTR)name);
}

/* ---- video: Autodesk FLC player -----------------------------------------
 * VIS full-motion video is FLC/FLIC (and RLE/DIB sequences), NOT AVI/MCIAVI
 * (which is vestigial in ROM and returns err 6). In DVA mode we decode FLC
 * frames STRAIGHT into video memory at A000 (no canvas + memcpy).
 * Implemented chunks: COLOR256(0x04) COLOR64(0x0B) BRUN(0x0F) BLACK(0x0D)
 * COPY(0x10). Delta chunks LC(0x0C)/SS2(0x07) deferred (skipped → frame holds),
 * so keyframe FLCs play fully now.
 */
#define FLC_MAXPIX 64000U          /* 320x200 fits one segment */

static HFILE       g_flcFile = HFILE_ERROR;
static HGLOBAL     g_flcFrameH = NULL;
static BYTE  FAR  *g_fbuf = NULL;     /* one raw frame chunk's subchunk data */
static char        g_flcBmiBuf[sizeof(BITMAPINFOHEADER) + 256 * sizeof(RGBQUAD)];
static BITMAPINFO FAR *g_flcBmi = (BITMAPINFO FAR *)g_flcBmiBuf;
static WORD        g_flcW, g_flcH, g_flcN;
static DWORD       g_flcSpeed, g_flcOframe1;
static int         g_flcCur;

static WORD        g_a000sel;        /* video memory selector */
static BYTE __far *g_dstBase;        /* A000 + centering offset (decode target) */
static BOOL        g_flcStop;        /* set by WndProc to end the modal play loop */
static BOOL        g_flcPalOnly;     /* pre-scan pass: decode palette only, no pixels */

/* We decode FLC frames STRAIGHT into video memory (A000), no canvas + memcpy:
 * ~2x fewer byte-ops/frame, and delta chunks naturally update in place over the
 * previous frame already resident in video RAM. Row stride is the screen width. */
#define FLC_ROW(ly) (g_dstBase + (DWORD)(ly) * SCR_W)

/* VIS timing: GetTickCount/WM_TIMER are quantized to ~55 ms (BIOS 18.2 Hz) and
 * unusable for >18 fps pacing. Use the PIT directly: ~596 kHz on MAME-VIS.
 * CORRECTED 2026-11-30 (visPC session 5): the PIT runs at 1193182 Hz, on MAME
 * too (AT_MB clocks it at 4772720/4) and as the whole VIS ROM assumes. The
 * "596 kHz" came from the WolfVIS A.10.1 music scheduler, whose skip-the-gap
 * cap threw away real time (see WolfVIS A.27). With 596015 every video frame
 * waited half of its FLC time.                                              */
#define PIT_HZ 1193182UL   /* was 596015 */
static WORD ReadPit(void)
{
    BYTE lo, hi;
    outp(0x43, 0x00);          /* latch counter 0 (non-disruptive) */
    lo = (BYTE)inp(0x40);
    hi = (BYTE)inp(0x40);
    return ((WORD)hi << 8) | (WORD)lo;
}

static void CloseFlc(void)
{
    if (g_flcFile != HFILE_ERROR) { _lclose(g_flcFile); g_flcFile = HFILE_ERROR; }
    if (g_flcFrameH)  { GlobalUnlock(g_flcFrameH);  GlobalFree(g_flcFrameH);  g_flcFrameH = NULL; }
    g_fbuf = NULL;
    g_videoOpen = FALSE;
}

/* decode a COLOR chunk (scale=1 for 8-bit COLOR256, scale=4 for 6-bit COLOR64) */
static void FlcColor(BYTE FAR *p, int scale)
{
    WORD npkts;
    int  idx = 0, k, j;
    BYTE r, g, b;
    npkts = *(WORD FAR *)p; p += 2;
    for (k = 0; k < npkts; k++) {
        int skip = *p++;
        int cnt  = *p++;
        if (cnt == 0) cnt = 256;
        idx += skip;
        for (j = 0; j < cnt && idx < 256; j++, idx++) {
            r = *p++; g = *p++; b = *p++;
            if (scale != 1) { r = (BYTE)((r << 2) | (r >> 4));
                              g = (BYTE)((g << 2) | (g >> 4));
                              b = (BYTE)((b << 2) | (b >> 4)); }
            g_flcBmi->bmiColors[idx].rgbRed   = r;
            g_flcBmi->bmiColors[idx].rgbGreen = g;
            g_flcBmi->bmiColors[idx].rgbBlue  = b;
        }
    }
}

/* decode a BRUN chunk (full-frame byte-run RLE, +run / -literal, ffmpeg conv) */
static void FlcBrun(BYTE FAR *p)
{
    int y, x;
    signed char c;
    BYTE __far *dst;
    if (g_flcPalOnly) return;          /* pre-scan: skip pixels */
    for (y = 0; y < g_flcH; y++) {
        p++;                       /* per-line packet count, ignored */
        dst = FLC_ROW(y);
        x = 0;
        while (x < g_flcW) {
            c = (signed char)*p++;
            if (c > 0) { _fmemset(dst + x, *p++, (WORD)c); x += c; }      /* run */
            else       { int n = -c; _fmemcpy(dst + x, p, (WORD)n); p += n; x += n; } /* literal */
        }
    }
}

static void FlcCopy(BYTE FAR *p)
{
    int y;
    if (g_flcPalOnly) return;          /* pre-scan: skip pixels */
    for (y = 0; y < g_flcH; y++) {
        BYTE __far *dst = FLC_ROW(y);
        int x; for (x = 0; x < g_flcW; x++) dst[x] = *p++;
    }
}

static void FlcDecodeSubchunks(BYTE FAR *data, WORD nsub)
{
    DWORD o = 0; WORD k;
    for (k = 0; k < nsub; k++) {
        DWORD csz = *(DWORD FAR *)(data + o);
        WORD  ct  = *(WORD  FAR *)(data + o + 4);
        BYTE FAR *cd = data + o + 6;
        switch (ct) {
        case 0x04: FlcColor(cd, 1); break;   /* COLOR256 */
        case 0x0B: FlcColor(cd, 4); break;   /* COLOR64  */
        case 0x0F: FlcBrun(cd);     break;   /* BRUN     */
        case 0x10: FlcCopy(cd);     break;   /* COPY     */
        case 0x0D:                           /* BLACK: clear the image region */
            if (!g_flcPalOnly) { int y; for (y = 0; y < g_flcH; y++) _fmemset(FLC_ROW(y), 0, g_flcW); }
            break;
        /* 0x07 SS2 / 0x0C LC: delta, deferred (frame holds) */
        default: break;
        }
        o += csz;
    }
}

/* Read + decode the next FRAME chunk; skip PREFIX/other. Returns TRUE on frame. */
static BOOL FlcNextFrame(void)
{
    BYTE hdr[16];
    DWORD fsz; WORD ftype, nsub;

    for (;;) {
        if (_lread(g_flcFile, (LPSTR)hdr, 6) != 6) return FALSE;
        fsz   = *(DWORD *)hdr;
        ftype = *(WORD *)(hdr + 4);
        if (ftype == 0xF1FA) {                  /* FRAME */
            if (_lread(g_flcFile, (LPSTR)(hdr + 6), 10) != 10) return FALSE;
            nsub = *(WORD *)(hdr + 6);
            if (fsz > 16) {
                UINT body = (UINT)(fsz - 16);
                if (body > 0xFC00U) return FALSE;
                if (_lread(g_flcFile, (LPSTR)g_fbuf, body) != body) return FALSE;
                if (nsub) FlcDecodeSubchunks(g_fbuf, nsub);
            }
            return TRUE;
        }
        /* non-FRAME (e.g. 0xF100 PREFIX): skip its body */
        if (fsz <= 6) return FALSE;
        _llseek(g_flcFile, (LONG)(fsz - 6), 1);  /* SEEK_CUR */
    }
}

/* Modal FLC playback: decode frames STRAIGHT into A000 (no canvas/memcpy), pace
 * by the FLC speed via the PIT, pump messages so HC input (B = stop) works. */
static void OpenFlc(HWND hWnd, const char *name)
{
    char       path[20];
    OFSTRUCT   of;
    BYTE       hdr[128];
    WORD       magic, depth;
    int        i;
    BYTE __far *fb;
    MSG        msg;
    BOOL       quit = FALSE;
    DWORD      tpf, accum;
    WORD       ppit, npit;

    StopAudio();
    CloseFlc();
    FreePhoto();

    lstrcpy((LPSTR)path, "A:\\");
    lstrcat((LPSTR)path, (LPSTR)name);
    g_flcFile = OpenFile((LPSTR)path, &of, OF_READ);
    if (g_flcFile == HFILE_ERROR) { wsprintf((LPSTR)g_status, "OPEN FAIL: %s", (LPSTR)name); return; }

    if (_lread(g_flcFile, (LPSTR)hdr, 128) != 128) { CloseFlc(); lstrcpy((LPSTR)g_status, "FLC HDR ERR"); return; }
    magic = *(WORD *)(hdr + 4);
    if (magic != 0xAF12 && magic != 0xAF11) { CloseFlc(); wsprintf((LPSTR)g_status, "NOT FLC: %s", (LPSTR)name); return; }
    g_flcN     = *(WORD *)(hdr + 6);
    g_flcW     = *(WORD *)(hdr + 8);
    g_flcH     = *(WORD *)(hdr + 10);
    depth      = *(WORD *)(hdr + 12);
    g_flcSpeed = (magic == 0xAF12) ? *(DWORD *)(hdr + 16) : (DWORD)(*(WORD *)(hdr + 16)) * 1000 / 70;
    g_flcOframe1 = *(DWORD *)(hdr + 80);
    if (g_flcOframe1 == 0) g_flcOframe1 = 128;
    if (g_flcSpeed < 20) g_flcSpeed = 80;
    if (depth != 8 || g_flcW == 0 || g_flcH == 0 || g_flcW > SCR_W || g_flcH > SCR_H) {
        CloseFlc(); wsprintf((LPSTR)g_status, "FLC UNSUPP %ux%ux%u", g_flcW, g_flcH, depth); return;
    }

    g_flcFrameH = GlobalAlloc(GMEM_MOVEABLE, 0xFC00U);
    if (!g_flcFrameH) { CloseFlc(); lstrcpy((LPSTR)g_status, "OUT OF MEMORY"); return; }
    g_fbuf = (BYTE FAR *)GlobalLock(g_flcFrameH);

    /* BITMAPINFO: palette feeds DisplayDib BEGIN (it programs the hardware DAC) */
    g_flcBmi->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_flcBmi->bmiHeader.biWidth = g_flcW;
    g_flcBmi->bmiHeader.biHeight = g_flcH;
    g_flcBmi->bmiHeader.biPlanes = 1;
    g_flcBmi->bmiHeader.biBitCount = 8;
    g_flcBmi->bmiHeader.biCompression = BI_RGB;
    g_flcBmi->bmiHeader.biSizeImage = 0;
    g_flcBmi->bmiHeader.biClrUsed = 256;
    g_flcBmi->bmiHeader.biClrImportant = 0;
    for (i = 0; i < 256; i++) {
        g_flcBmi->bmiColors[i].rgbRed = g_flcBmi->bmiColors[i].rgbGreen =
        g_flcBmi->bmiColors[i].rgbBlue = 0; g_flcBmi->bmiColors[i].rgbReserved = 0;
    }

    /* PRE-SCAN frame 0 for its palette only (pixels need A000, not up yet) */
    g_flcPalOnly = TRUE;
    _llseek(g_flcFile, (LONG)g_flcOframe1, 0);
    if (!FlcNextFrame()) { CloseFlc(); g_flcPalOnly = FALSE; lstrcpy((LPSTR)g_status, "FLC FRAME ERR"); return; }
    g_flcPalOnly = FALSE;

    g_mode = MODE_VIDEO;
    g_videoOpen = TRUE;
    g_a000sel = (WORD)((DWORD)(LPVOID)&_A000H);

    DisplayDib((LPBITMAPINFO)g_flcBmi, NULL, DD_BEGIN | DD_MODE_320x200x8 | DD_NOCENTER);
    fb = (BYTE __far *)(((DWORD)g_a000sel) << 16);
    _fmemset(fb, 0, FLC_MAXPIX);          /* clear whole screen (margins) */
    g_dstBase = fb + (DWORD)((SCR_H - g_flcH) / 2) * SCR_W + (SCR_W - g_flcW) / 2;

    /* now play from frame 0, decoding pixels straight into A000 */
    _llseek(g_flcFile, (LONG)g_flcOframe1, 0);
    g_flcCur = 0;
    g_flcStop = FALSE;
    tpf   = g_flcSpeed * (PIT_HZ / 1000UL);   /* PIT ticks per frame */
    accum = tpf;                              /* draw frame 0 immediately */
    ppit  = ReadPit();
    while (!g_flcStop) {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_flcStop = TRUE; quit = TRUE; break; }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (g_flcStop) break;
        npit  = ReadPit();                    /* counter 0 counts DOWN */
        accum += (npit <= ppit) ? (DWORD)(ppit - npit)
                                : ((DWORD)ppit + (65536UL - (DWORD)npit));
        ppit = npit;
        if (accum >= tpf) {
            accum = 0;
            if (g_flcCur >= g_flcN) {         /* loop */
                _llseek(g_flcFile, (LONG)g_flcOframe1, 0);
                g_flcCur = 0;
            }
            if (FlcNextFrame()) g_flcCur++;   /* decodes directly to A000 */
            else g_flcCur = g_flcN;
        }
    }

    DisplayDib((LPBITMAPINFO)g_flcBmi, NULL, DD_END | DD_MODE_320x200x8 | DD_NOCENTER);
    CloseFlc();
    g_mode = MODE_BROWSER;
    g_status[0] = 0;
    InvalidateRect(hWnd, NULL, TRUE);
    if (quit) PostQuitMessage(0);
}

/* ---- list navigation ----------------------------------------------------- */
static void MoveSel(HWND hWnd, int delta)
{
    int n = g_count;
    if (n <= 0) return;
    g_sel += delta;
    if (g_sel < 0)   g_sel = 0;
    if (g_sel >= n)  g_sel = n - 1;
    if (g_sel < g_top)              g_top = g_sel;
    if (g_sel >= g_top + VIS_ROWS)  g_top = g_sel - VIS_ROWS + 1;
    InvalidateRect(hWnd, NULL, FALSE);
}

static void OpenSel(HWND hWnd)
{
    if (g_count <= 0) return;
    switch (g_files[g_sel].type) {
    case MT_PHOTO:
        if (LoadPhoto(g_files[g_sel].name)) {
            g_mode = MODE_PHOTO;
            g_status[0] = 0;
        }
        InvalidateRect(hWnd, NULL, TRUE);
        break;
    case MT_AUDIO:
        PlayAudio(g_files[g_sel].name, MT_AUDIO);
        InvalidateRect(hWnd, NULL, FALSE);
        break;
    case MT_VIDEO:
        OpenFlc(hWnd, g_files[g_sel].name);
        InvalidateRect(hWnd, NULL, FALSE);
        break;
    default:
        wsprintf((LPSTR)g_status, "%s: not supported",
                 (LPSTR)MT_LABEL[g_files[g_sel].type]);
        InvalidateRect(hWnd, NULL, FALSE);
        break;
    }
}

static void ClosePhoto(HWND hWnd)
{
    FreePhoto();
    g_mode = MODE_BROWSER;
    InvalidateRect(hWnd, NULL, TRUE);
}

/* ---- painting ------------------------------------------------------------ */
static void PaintBrowser(HWND hWnd, HDC hdc)
{
    RECT rc;
    int  i, row, y;
    char line[80];
    HBRUSH hbBack, hbBar;
    COLORREF clrText;

    GetClientRect(hWnd, &rc);
    hbBack = CreateSolidBrush(RGB(0, 0, 64));
    FillRect(hdc, &rc, hbBack);
    DeleteObject(hbBack);

    SetBkMode(hdc, TRANSPARENT);

    SetTextColor(hdc, RGB(255, 255, 0));
    TextOut(hdc, 6, 4, szWindowName, lstrlen(szWindowName));
    SetTextColor(hdc, RGB(160, 160, 160));
    wsprintf((LPSTR)line, "%d media file(s) on disc", g_count);
    TextOut(hdc, 6, 16, (LPSTR)line, lstrlen((LPSTR)line));

    hbBar = CreateSolidBrush(RGB(0, 0, 200));
    for (row = 0; row < VIS_ROWS; row++) {
        i = g_top + row;
        if (i >= g_count) break;
        y = LIST_Y0 + row * ROW_H;
        if (i == g_sel) {
            RECT br;
            br.left = 4; br.top = y - 1; br.right = SCR_W - 4; br.bottom = y + ROW_H - 2;
            FillRect(hdc, &br, hbBar);
            clrText = RGB(255, 255, 255);
        } else {
            clrText = RGB(200, 200, 200);
        }
        SetTextColor(hdc, clrText);
        wsprintf((LPSTR)line, "[%s]  %s",
                 (LPSTR)MT_LABEL[g_files[i].type], (LPSTR)g_files[i].name);
        TextOut(hdc, 10, y, (LPSTR)line, lstrlen((LPSTR)line));
    }
    DeleteObject(hbBar);

    if (g_count == 0) {
        SetTextColor(hdc, RGB(255, 128, 128));
        TextOut(hdc, 10, LIST_Y0 + 4, "No media files found on A:\\", 27);
    }

    SetTextColor(hdc, RGB(120, 200, 255));
    TextOut(hdc, 6, SCR_H - 24, "D-pad: move   (1): open/play   (B): stop", 40);
    if (g_status[0]) {
        SetTextColor(hdc, RGB(0, 255, 0));
        TextOut(hdc, 6, SCR_H - 12, (LPSTR)g_status, lstrlen((LPSTR)g_status));
    }
}

static void PaintPhoto(HWND hWnd, HDC hdc)
{
    RECT     rc;
    HPALETTE hOld = NULL;

    GetClientRect(hWnd, &rc);
    if (!g_bmi || !g_bits) {
        FillRect(hdc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return;
    }
    if (g_hPal) {
        hOld = SelectPalette(hdc, g_hPal, FALSE);
        RealizePalette(hdc);
    }
    /* center the image; clear margins to black */
    if (g_pw < rc.right || g_ph < rc.bottom)
        FillRect(hdc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));

    SetStretchBltMode(hdc, COLORONCOLOR);
    StretchDIBits(hdc,
                  (rc.right - g_pw) / 2, (rc.bottom - g_ph) / 2, g_pw, g_ph,
                  0, 0, g_pw, g_ph,
                  (LPSTR)g_bits, g_bmi, DIB_RGB_COLORS, SRCCOPY);

    if (hOld) SelectPalette(hdc, hOld, FALSE);
}

/* ---- window proc --------------------------------------------------------- */
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    HDC         hdc;
    PAINTSTRUCT ps;
    POINT       pt;

    switch (uMsg) {
    case WM_CREATE:
        ScanMedia();
        SetTimer(hWnd, 1, 50, NULL);   /* 20 Hz: HC routing keep-alive */
        return 0;

    case WM_TIMER:
        pt.x = 0; pt.y = 0;
        hcGetCursorPos((LPPOINT)&pt);          /* HC routing keep-alive */
        return 0;

    case WM_KEYDOWN:
        if (g_mode == MODE_PHOTO) {
            if (wParam == VK_HC1_SECONDARY || wParam == VK_ESCAPE ||
                wParam == VK_HC1_PRIMARY   || wParam == VK_RETURN)
                ClosePhoto(hWnd);
            return 0;
        }
        if (g_mode == MODE_VIDEO) {
            if (wParam == VK_HC1_SECONDARY || wParam == VK_ESCAPE ||
                wParam == VK_HC1_PRIMARY   || wParam == VK_RETURN)
                g_flcStop = TRUE;              /* the modal play loop will exit */
            return 0;
        }
        switch (wParam) {
        case VK_HC1_UP:
        case VK_UP:    MoveSel(hWnd, -1); break;
        case VK_HC1_DOWN:
        case VK_DOWN:  MoveSel(hWnd, +1); break;
        case VK_HC1_LEFT:
        case VK_LEFT:  MoveSel(hWnd, -VIS_ROWS); break;
        case VK_HC1_RIGHT:
        case VK_RIGHT: MoveSel(hWnd, +VIS_ROWS); break;
        case VK_HC1_PRIMARY:
        case VK_RETURN: OpenSel(hWnd); break;
        case VK_HC1_SECONDARY:
            StopAudio();
            g_status[0] = 0; InvalidateRect(hWnd, NULL, FALSE); break;
        }
        return 0;

    case WM_QUERYNEWPALETTE:
        if (g_hPal) {
            hdc = GetDC(hWnd);
            SelectPalette(hdc, g_hPal, FALSE);
            if (RealizePalette(hdc)) InvalidateRect(hWnd, NULL, FALSE);
            ReleaseDC(hWnd, hdc);
            return TRUE;
        }
        return FALSE;

    case WM_PALETTECHANGED:
        if ((HWND)wParam != hWnd && g_hPal) {
            hdc = GetDC(hWnd);
            SelectPalette(hdc, g_hPal, FALSE);
            if (RealizePalette(hdc)) InvalidateRect(hWnd, NULL, FALSE);
            ReleaseDC(hWnd, hdc);
        }
        return 0;

    case WM_SETCURSOR:
        SetCursor(NULL);
        return TRUE;

    case WM_PAINT:
        hdc = BeginPaint(hWnd, &ps);
        if (g_mode == MODE_PHOTO)      PaintPhoto(hWnd, hdc);
        else if (g_mode == MODE_VIDEO) { /* MCIAVI owns the pixels */ }
        else                           PaintBrowser(hWnd, hdc);
        EndPaint(hWnd, &ps);
        return 0;

    case WM_DESTROY:
        g_flcStop = TRUE;          /* unblock the modal FLC loop if running */
        KillTimer(hWnd, 1);
        StopAudio();
        FreePhoto();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

int PASCAL WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nCmdShow)
{
    WNDCLASS wc;
    HWND     hWnd;
    MSG      msg;

    if (!hPrevInstance) {
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = WndProc;
        wc.cbClsExtra    = 0;
        wc.cbWndExtra    = 0;
        wc.hInstance     = hInstance;
        wc.hIcon         = LoadIcon(NULL, IDI_APPLICATION);
        wc.hCursor       = NULL;
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszMenuName  = NULL;
        wc.lpszClassName = szAppName;
        if (!RegisterClass(&wc))
            return 0;
    }

    hWnd = CreateWindow(szAppName, szWindowName,
                        WS_POPUP | WS_VISIBLE,
                        0, 0,
                        GetSystemMetrics(SM_CXSCREEN),
                        GetSystemMetrics(SM_CYSCREEN),
                        NULL, NULL, hInstance, NULL);
    if (!hWnd) return 0;

    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);
    SetFocus(hWnd);
    SetActiveWindow(hWnd);
    ShowCursor(FALSE);

    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}
