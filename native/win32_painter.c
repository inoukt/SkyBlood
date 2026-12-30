#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <wincodec.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

extern int32_t sb_win_esc_down(void);
extern int32_t sb_win_soft_stop(void);
extern int32_t sb_gui_check_pause(void);
extern int32_t sb_win_click(int32_t x, int32_t y, int32_t button, int32_t count);
extern int32_t sb_win_click_label(const uint8_t *label_ptr, uint64_t label_len);
extern int32_t sb_win_get_live_swatches(int32_t *out_rgb_xy5, int32_t max_count);
extern void    sb_win_ensure_focused_pub(void);
extern void    sb_cursor_pulse(void);
extern void    sb_cursor_set_dragging(int dragging);

static HWND  g_pt_hwnd = NULL;
static DWORD g_pt_pid  = 0;

static int painter_aborted(void) {
    if (sb_win_esc_down() || sb_win_soft_stop()) return 1;
    if (!g_pt_hwnd || !IsWindow(g_pt_hwnd)) return 1;
    HWND fg = GetForegroundWindow();
    if (!fg) return 1;
    if (fg == g_pt_hwnd) return 0;
    DWORD fp = 0;
    GetWindowThreadProcessId(fg, &fp);
    return (fp == 0 || fp != g_pt_pid);
}

static int utf8_to_wide_local(const uint8_t *src, uint64_t len, wchar_t *dst, int cap) {
    if (!src || len == 0 || !dst || cap <= 1) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, dst, cap - 1);
    if (n <= 0) return 0;
    dst[n] = L'\0';
    return n;
}

static void pt_send_ctrl_vk(WORD vk, int repeat) {
    WORD sc_ctrl = (WORD)MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC);
    WORD sc_vk   = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    for (int i = 0; i < repeat; i++) {
        if (painter_aborted()) return;
        INPUT in[4];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL; in[0].ki.wScan = sc_ctrl;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk;         in[1].ki.wScan = sc_vk;
        in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = vk;         in[2].ki.wScan = sc_vk;   in[2].ki.dwFlags = KEYEVENTF_KEYUP;
        in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_CONTROL; in[3].ki.wScan = sc_ctrl; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, in, sizeof(INPUT));
        Sleep(10);
    }
}

static void pt_set_brush_size(int want_px, int *cur_sz) {
    if (*cur_sz == want_px || painter_aborted()) return;
    pt_send_ctrl_vk(VK_SUBTRACT, 8);
    int ups = (want_px >= 8) ? 8 : ((want_px >= 5) ? 4 : ((want_px >= 3) ? 2 : 0));
    if (ups > 0) pt_send_ctrl_vk(VK_ADD, ups);
    *cur_sz = want_px;
}

static int pt_fast_hline(int x1, int x2, int y) {
    if (painter_aborted()) return -99;
    SetCursorPos(x1, y);
    Sleep(1);
    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = ((ULONG_PTR)0x534B5942UL);
    if (SendInput(1, &down, sizeof(INPUT)) != 1) return -1;
    int dist = abs(x2 - x1);
    if (dist > 0) {
        int steps = (dist > 180) ? 4 : ((dist > 50) ? 2 : 1);
        for (int s = 1; s <= steps; s++) {
            int px = x1 + (int)((int64_t)(x2 - x1) * s / steps);
            SetCursorPos(px, y);
            Sleep(1);
        }
    }
    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = ((ULONG_PTR)0x534B5942UL);
    SendInput(1, &up, sizeof(INPUT));
    Sleep(1);
    return 0;
}

/* Decode ANY image (PNG/JPEG/BMP/WebP/GIF) via Windows WIC into a tightly packed RGB24 buffer scaled to fit (max_w, max_h). */
static uint8_t *load_image_rgb_fit(const wchar_t *wpath, int max_w, int max_h, int *out_w, int *out_h) {
    *out_w = 0; *out_h = 0;
    IWICImagingFactory *fac = NULL;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&fac)) || !fac) {
        return NULL;
    }
    IWICBitmapDecoder *dec = NULL;
    uint8_t *rgb = NULL;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(fac, wpath, NULL, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec)) && dec) {
        IWICBitmapFrameDecode *frame = NULL;
        if (SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &frame)) && frame) {
            UINT sw = 0, sh = 0;
            if (SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &sw, &sh)) && sw > 0 && sh > 0) {
                double scx = (double)max_w / (double)sw;
                double scy = (double)max_h / (double)sh;
                double sc = (scx < scy) ? scx : scy;
                int dw = (int)llround((double)sw * sc);
                int dh = (int)llround((double)sh * sc);
                if (dw < 2) dw = 2;
                if (dh < 2) dh = 2;

                IWICBitmapScaler *scaler = NULL;
                if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(fac, &scaler)) && scaler) {
                    if (SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)frame, (UINT)dw, (UINT)dh, WICBitmapInterpolationModeFant))) {
                        IWICFormatConverter *conv = NULL;
                        if (SUCCEEDED(IWICImagingFactory_CreateFormatConverter(fac, &conv)) && conv) {
                            if (SUCCEEDED(IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)scaler, &GUID_WICPixelFormat24bppBGR,
                                    WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom))) {
                                int stride = ((dw * 3) + 3) & ~3;
                                uint8_t *bgr = (uint8_t *)malloc((size_t)stride * (size_t)dh);
                                rgb = (uint8_t *)malloc((size_t)dw * (size_t)dh * 3);
                                if (bgr && rgb && SUCCEEDED(IWICFormatConverter_CopyPixels(conv, NULL, (UINT)stride, (UINT)(stride * dh), bgr))) {
                                    for (int y = 0; y < dh; y++) {
                                        for (int x = 0; x < dw; x++) {
                                            rgb[(y * dw + x) * 3 + 0] = bgr[y * stride + x * 3 + 2]; /* R */
                                            rgb[(y * dw + x) * 3 + 1] = bgr[y * stride + x * 3 + 1]; /* G */
                                            rgb[(y * dw + x) * 3 + 2] = bgr[y * stride + x * 3 + 0]; /* B */
                                        }
                                    }
                                    *out_w = dw;
                                    *out_h = dh;
                                } else {
                                    free(rgb); rgb = NULL;
                                }
                                free(bgr);
                            }
                            IWICFormatConverter_Release(conv);
                        }
                    }
                    IWICBitmapScaler_Release(scaler);
                }
            }
            IWICBitmapFrameDecode_Release(frame);
        }
        IWICBitmapDecoder_Release(dec);
    }
    IWICImagingFactory_Release(fac);
    return rgb;
}

static int nearest_palette_idx(uint8_t r, uint8_t g, uint8_t b, const int32_t *sw, int nsw) {
    int best = 0;
    int best_d = 100000000;
    for (int i = 0; i < nsw; i++) {
        int dr = (int)r - sw[i * 5 + 0];
        int dg = (int)g - sw[i * 5 + 1];
        int db = (int)b - sw[i * 5 + 2];
        int d = dr * dr + dg * dg + db * db;
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static void pt_click_swatch(int x, int y) {
    SetCursorPos(x, y);
    Sleep(25);
    sb_win_click(x, y, 0, 1);
    Sleep(25);
}

/* Paint ANY local PNG/JPEG/BMP/WebP image live stroke-by-stroke onto the active canvas app
   using the app's REAL pixel-detected live swatches (0 LLM tokens during painting!). */
int32_t sb_win_paint_image(const uint8_t *path_ptr, uint64_t path_len, int32_t cl, int32_t ct, int32_t cr, int32_t cb) {
    wchar_t wpath[512];
    if (utf8_to_wide_local(path_ptr, path_len, wpath, 512) <= 0) return -1;
    int cw = cr - cl;
    int ch = cb - ct;
    if (cw < 40 || ch < 40) return -2;

    int32_t swatches[32 * 5];
    int nsw = sb_win_get_live_swatches(swatches, 32);
    if (nsw < 2) return -3; /* Requires live detected swatch palette from ui_snapshot */

    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_co = SUCCEEDED(hr_co);

    int iw = 0, ih = 0;
    /* Keep painted strokes safely inside right/bottom edges away from canvas resize handles. */
    int pad = (cw >= 120 && ch >= 120) ? 16 : 2;
    uint8_t *rgb = load_image_rgb_fit(wpath, cw - pad * 2, ch - pad * 2, &iw, &ih);
    if (!rgb || iw < 8 || ih < 8) {
        free(rgb);
        if (did_co) CoUninitialize();
        return -4;
    }

    int ox = cl + pad + ((cw - pad * 2) - iw) / 2;
    int oy = ct + pad + ((ch - pad * 2) - ih) / 2;

    /* Quantize every pixel to the live swatch palette */
    uint8_t *qidx = (uint8_t *)malloc((size_t)iw * (size_t)ih);
    if (!qidx) {
        free(rgb);
        if (did_co) CoUninitialize();
        return -5;
    }
    int counts[32];
    memset(counts, 0, sizeof(counts));
    for (int i = 0; i < iw * ih; i++) {
        int idx = nearest_palette_idx(rgb[i * 3 + 0], rgb[i * 3 + 1], rgb[i * 3 + 2], swatches, nsw);
        qidx[i] = (uint8_t)idx;
        counts[idx]++;
    }
    /* Pick dominant color as base fill so we skip ~40-60% of horizontal strokes! */
    int bg_idx = 0;
    for (int i = 1; i < nsw; i++) {
        if (counts[i] > counts[bg_idx]) bg_idx = i;
    }

    sb_win_ensure_focused_pub();
    Sleep(45);
    g_pt_hwnd = GetForegroundWindow();
    g_pt_pid = 0;
    if (g_pt_hwnd) GetWindowThreadProcessId(g_pt_hwnd, &g_pt_pid);
    if (!g_pt_hwnd || g_pt_pid == 0) {
        free(qidx); free(rgb);
        if (did_co) CoUninitialize();
        return -6;
    }

    /* 1-click background flood fill with dominant color */
    const char *fill_lbl = "Fill with color";
    sb_win_click_label((const uint8_t *)fill_lbl, (uint64_t)strlen(fill_lbl));
    Sleep(35);
    pt_click_swatch(swatches[bg_idx * 5 + 3], swatches[bg_idx * 5 + 4]);
    sb_win_click(cl + cw / 2, ct + ch / 2, 0, 1);
    Sleep(45);

    const char *brush_lbl = "Brushes";
    sb_win_click_label((const uint8_t *)brush_lbl, (uint64_t)strlen(brush_lbl));
    Sleep(40);
    int cur_sz = 0;

    /* Pass 1: Coarse run-length strokes (8px brush, dy=5) grouped BY SWATCH (clicks each swatch ONCE!) */
    pt_set_brush_size(8, &cur_sz);
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);

    int aborted = 0;
    for (int c = 0; c < nsw && !aborted; c++) {
        if (c == bg_idx || counts[c] < 16) continue;
        if (painter_aborted()) { aborted = 1; break; }
        int prc = sb_gui_check_pause();
        if (prc < 0) { aborted = 1; break; }
        if (prc > 0) { sb_win_ensure_focused_pub(); Sleep(45); }

        pt_click_swatch(swatches[c * 5 + 3], swatches[c * 5 + 4]);

        for (int y = 2; y < ih - 2 && !aborted; y += 5) {
            if (painter_aborted()) { aborted = 1; break; }
            int x = 0;
            while (x < iw) {
                while (x < iw && qidx[y * iw + x] != (uint8_t)c) x++;
                if (x >= iw) break;
                int x1 = x;
                while (x < iw && qidx[y * iw + x] == (uint8_t)c) x++;
                int x2 = x - 1;
                if (x2 - x1 >= 3) {
                    if (pt_fast_hline(ox + x1, ox + x2, oy + y) != 0) { aborted = 1; break; }
                }
            }
        }
    }

    /* Pass 2: Fine detail/edge refinement (3px brush, dy=3) only where color transitions cleanly! */
    if (!aborted) {
        pt_set_brush_size(3, &cur_sz);
        for (int c = 0; c < nsw && !aborted; c++) {
            if (counts[c] < 8) continue;
            if (painter_aborted()) { aborted = 1; break; }
            int prc = sb_gui_check_pause();
            if (prc < 0) { aborted = 1; break; }
            if (prc > 0) { sb_win_ensure_focused_pub(); Sleep(45); }

            int picked = 0;
            for (int y = 1; y < ih - 1 && !aborted; y += 3) {
                if (painter_aborted()) { aborted = 1; break; }
                int x = 1;
                while (x < iw - 1) {
                    uint8_t cur = qidx[y * iw + x];
                    int is_edge = (cur == (uint8_t)c) && (
                        qidx[y * iw + (x - 1)] != cur ||
                        qidx[y * iw + (x + 1)] != cur ||
                        qidx[(y - 1) * iw + x] != cur ||
                        qidx[(y + 1) * iw + x] != cur
                    );
                    if (!is_edge) { x++; continue; }
                    int x1 = x;
                    while (x < iw - 1 && qidx[y * iw + x] == (uint8_t)c && (x - x1) < 18) x++;
                    int x2 = x - 1;
                    if (!picked) {
                        pt_click_swatch(swatches[c * 5 + 3], swatches[c * 5 + 4]);
                        picked = 1;
                    }
                    if (pt_fast_hline(ox + x1, ox + x2, oy + y) != 0) { aborted = 1; break; }
                }
            }
        }
    }

    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    free(qidx);
    free(rgb);
    if (did_co) CoUninitialize();
    return aborted ? -99 : 0;
}

/* Stitch 1-4 reference images ("path1|path2|path3|path4") into ONE compact JPEG moodboard grid
   (~75% fewer Vision tokens than sending 4 separate images!). */
int32_t sb_win_stitch_moodboard(const uint8_t *paths_ptr, uint64_t paths_len, const uint8_t *out_ptr, uint64_t out_len, int32_t max_edge) {
    wchar_t wout[512];
    if (utf8_to_wide_local(out_ptr, out_len, wout, 512) <= 0) return -1;
    if (!paths_ptr || paths_len == 0) return -2;
    if (max_edge < 256) max_edge = 256;
    if (max_edge > 1024) max_edge = 1024;

    wchar_t wlist[4][512];
    int count = 0;
    uint64_t start = 0;
    for (uint64_t i = 0; i <= paths_len && count < 4; i++) {
        if (i == paths_len || paths_ptr[i] == '|') {
            if (i > start) {
                if (utf8_to_wide_local(paths_ptr + start, i - start, wlist[count], 512) > 0) {
                    count++;
                }
            }
            start = i + 1;
        }
    }
    if (count == 0) return -3;

    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_co = SUCCEEDED(hr_co);

    int cols = (count == 1) ? 1 : 2;
    int rows = (count <= 2) ? 1 : 2;
    int gap = 6;
    int gw = max_edge;
    int gh = (rows == 1 && cols == 2) ? (max_edge / 2) : max_edge;
    int cell_w = (gw - gap * (cols + 1)) / cols;
    int cell_h = (gh - gap * (rows + 1)) / rows;
    int stride = ((gw * 3) + 3) & ~3;
    uint8_t *canvas = (uint8_t *)malloc((size_t)stride * (size_t)gh);
    if (!canvas) { if (did_co) CoUninitialize(); return -4; }
    /* Dark neutral slate background so bright/dark refs both stand out cleanly */
    for (int y = 0; y < gh; y++) {
        uint8_t *row = canvas + y * stride;
        for (int x = 0; x < gw; x++) {
            row[x * 3 + 0] = 28; row[x * 3 + 1] = 22; row[x * 3 + 2] = 18; /* BGR */
        }
    }

    int placed = 0;
    for (int i = 0; i < count; i++) {
        int iw = 0, ih = 0;
        uint8_t *rgb = load_image_rgb_fit(wlist[i], cell_w, cell_h, &iw, &ih);
        if (!rgb) continue;
        int col = i % cols;
        int row = i / cols;
        int dx = gap + col * (cell_w + gap) + (cell_w - iw) / 2;
        int dy = gap + row * (cell_h + gap) + (cell_h - ih) / 2;
        for (int y = 0; y < ih; y++) {
            uint8_t *dst = canvas + (dy + y) * stride + dx * 3;
            const uint8_t *src = rgb + y * iw * 3;
            for (int x = 0; x < iw; x++) {
                dst[x * 3 + 0] = src[x * 3 + 2]; /* B */
                dst[x * 3 + 1] = src[x * 3 + 1]; /* G */
                dst[x * 3 + 2] = src[x * 3 + 0]; /* R */
            }
        }
        free(rgb);
        placed++;
    }

    int rc = -5;
    if (placed > 0) {
        IWICImagingFactory *fac = NULL;
        if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&fac)) && fac) {
            IWICStream *stream = NULL;
            if (SUCCEEDED(IWICImagingFactory_CreateStream(fac, &stream)) && stream) {
                if (SUCCEEDED(IWICStream_InitializeFromFilename(stream, wout, GENERIC_WRITE))) {
                    IWICBitmapEncoder *enc = NULL;
                    if (SUCCEEDED(IWICImagingFactory_CreateEncoder(fac, &GUID_ContainerFormatJpeg, NULL, &enc)) && enc) {
                        if (SUCCEEDED(IWICBitmapEncoder_Initialize(enc, (IStream *)stream, WICBitmapEncoderNoCache))) {
                            IWICBitmapFrameEncode *fenc = NULL;
                            if (SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(enc, &fenc, NULL)) && fenc) {
                                if (SUCCEEDED(IWICBitmapFrameEncode_Initialize(fenc, NULL))) {
                                    IWICBitmapFrameEncode_SetSize(fenc, (UINT)gw, (UINT)gh);
                                    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
                                    IWICBitmapFrameEncode_SetPixelFormat(fenc, &pf);
                                    if (SUCCEEDED(IWICBitmapFrameEncode_WritePixels(fenc, (UINT)gh, (UINT)stride, (UINT)(stride * gh), canvas))) {
                                        if (SUCCEEDED(IWICBitmapFrameEncode_Commit(fenc)) &&
                                            SUCCEEDED(IWICBitmapEncoder_Commit(enc))) {
                                            rc = 0;
                                        }
                                    }
                                }
                                IWICBitmapFrameEncode_Release(fenc);
                            }
                        }
                        IWICBitmapEncoder_Release(enc);
                    }
                }
                IWICStream_Release(stream);
            }
            IWICImagingFactory_Release(fac);
        }
    }

    free(canvas);
    if (did_co) CoUninitialize();
    return rc;
}
