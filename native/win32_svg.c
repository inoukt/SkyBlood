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
#include <ctype.h>
#include <math.h>

extern int32_t sb_win_esc_down(void);
extern int32_t sb_win_soft_stop(void);
extern int32_t sb_win_ghost_active(void);
extern void    sb_ghost_set_svg_progress(int shape_num);
extern void    sb_gui_append_log(const uint8_t *ptr, uint64_t len);

static void svg_log_live(const char *msg) {
    if (msg && msg[0]) sb_gui_append_log((const uint8_t *)msg, (uint64_t)strlen(msg));
}
extern int32_t sb_gui_check_pause(void);
extern int32_t sb_win_click(int32_t x, int32_t y, int32_t button, int32_t count);
extern int32_t sb_win_drag(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t steps);
extern int32_t sb_win_path_str(const uint8_t *ptr, uint64_t len);
extern int32_t sb_win_arc(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t a1_deg, int32_t a2_deg);
extern int32_t sb_win_poly_str(const uint8_t *ptr, uint64_t len);
extern int32_t sb_win_click_label(const uint8_t *label_ptr, uint64_t label_len);
extern int32_t sb_win_press_combo(const uint8_t *ptr, uint64_t len);
extern int32_t sb_win_click_nearest_swatch(uint8_t r, uint8_t g, uint8_t b);
extern void    sb_win_ensure_focused_pub(void);
extern void    sb_cursor_pulse(void);
extern void    sb_cursor_set_dragging(int dragging);

/* ---------- Part 1: Native Windows Direct2D SVG Render -> Clipboard -> Paste ---------- */

typedef struct { float width, height; } SbD2DSizeF;
typedef struct { float r, g, b, a; } SbD2DColorF;
typedef struct { uint32_t format; uint32_t alphaMode; } SbD2DPixelFormat;
typedef struct {
    uint32_t type;
    SbD2DPixelFormat pixelFormat;
    float dpiX;
    float dpiY;
    uint32_t usage;
    uint32_t minLevel;
} SbD2DRenderTargetProps;

typedef HRESULT (WINAPI *D2D1CreateFactoryFn)(uint32_t, const GUID *, const void *, void **);
typedef IStream *(WINAPI *SHCreateMemStreamFn)(const BYTE *, UINT);

/* Exact standard Windows COM GUIDs (zero extra .lib dependencies needed) */
static const GUID kIidD2D1Factory = {
    0x06152247, 0x6f50, 0x465a, { 0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07 }
};
static const GUID kIidD2D1DeviceContext5 = {
    0x7836d248, 0x68cc, 0x4df6, { 0xb9, 0xe8, 0xde, 0x99, 0x1b, 0xf6, 0x2e, 0xb7 }
};

/* Verified x64 COM vtable slot indices for Direct2D 1.3 */
typedef HRESULT (STDMETHODCALLTYPE *ComQueryInterfaceFn)(void *, const GUID *, void **);
typedef ULONG   (STDMETHODCALLTYPE *ComReleaseFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *FacCreateWicRtFn)(void *, IWICBitmap *, const SbD2DRenderTargetProps *, void **);
typedef void    (STDMETHODCALLTYPE *RtClearFn)(void *, const SbD2DColorF *);
typedef void    (STDMETHODCALLTYPE *RtBeginDrawFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *RtEndDrawFn)(void *, uint64_t *, uint64_t *);
typedef HRESULT (STDMETHODCALLTYPE *Dc5CreateSvgFn)(void *, IStream *, SbD2DSizeF, void **);
typedef void    (STDMETHODCALLTYPE *Dc5DrawSvgFn)(void *, void *);

static void **vtbl_of(void *obj) {
    return *(void ***)obj;
}

static int copy_bgra_to_clipboard_dib24(const uint8_t *bgra, int w, int h) {
    int stride24 = ((w * 3) + 3) & ~3;
    size_t img_bytes = (size_t)stride24 * (size_t)h;
    size_t total = sizeof(BITMAPINFOHEADER) + img_bytes;

    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, total);
    if (!hmem) return -1;
    uint8_t *dst = (uint8_t *)GlobalLock(hmem);
    if (!dst) { GlobalFree(hmem); return -2; }

    BITMAPINFOHEADER *bi = (BITMAPINFOHEADER *)dst;
    memset(bi, 0, sizeof(*bi));
    bi->biSize = sizeof(BITMAPINFOHEADER);
    bi->biWidth = w;
    bi->biHeight = h; /* positive = bottom-up DIB for maximum Paint compatibility */
    bi->biPlanes = 1;
    bi->biBitCount = 24;
    bi->biCompression = BI_RGB;
    bi->biSizeImage = (DWORD)img_bytes;

    uint8_t *pix = dst + sizeof(BITMAPINFOHEADER);
    for (int y = 0; y < h; y++) {
        const uint8_t *srow = bgra + (size_t)(h - 1 - y) * (size_t)(w * 4);
        uint8_t *drow = pix + (size_t)y * (size_t)stride24;
        for (int x = 0; x < w; x++) {
            drow[x * 3 + 0] = srow[x * 4 + 0];
            drow[x * 3 + 1] = srow[x * 4 + 1];
            drow[x * 3 + 2] = srow[x * 4 + 2];
        }
    }
    GlobalUnlock(hmem);

    int opened = 0;
    for (int retry = 0; retry < 6; retry++) {
        if (OpenClipboard(NULL)) { opened = 1; break; }
        Sleep(15);
    }
    if (!opened) { GlobalFree(hmem); return -3; }
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, hmem)) {
        CloseClipboard();
        GlobalFree(hmem);
        return -4;
    }
    CloseClipboard();
    return 0;
}

int32_t sb_win_paste_svg(const uint8_t *svg_ptr, uint64_t svg_len, int32_t width, int32_t height) {
    if (!svg_ptr || svg_len < 12) return -1;
    if (width < 64) width = 680;
    if (height < 64) height = 680;
    if (width > 1600) width = 1600;
    if (height > 1200) height = 1200;

    static HMODULE h_d2d = NULL;
    static HMODULE h_shlw = NULL;
    static D2D1CreateFactoryFn fn_d2d = NULL;
    static SHCreateMemStreamFn fn_stream = NULL;
    if (!fn_d2d) {
        h_d2d = LoadLibraryW(L"d2d1.dll");
        if (h_d2d) fn_d2d = (D2D1CreateFactoryFn)(void *)GetProcAddress(h_d2d, "D2D1CreateFactory");
    }
    if (!fn_stream) {
        h_shlw = LoadLibraryW(L"shlwapi.dll");
        if (h_shlw) fn_stream = (SHCreateMemStreamFn)(void *)GetProcAddress(h_shlw, "SHCreateMemStream");
    }
    if (!fn_d2d || !fn_stream) return -2;

    HRESULT hr_com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_com = SUCCEEDED(hr_com);

    IWICImagingFactory *wic = NULL;
    IWICBitmap *bmp = NULL;
    void *fac = NULL;
    void *rt = NULL;
    void *dc5 = NULL;
    void *svg_doc = NULL;
    IStream *stream = NULL;
    uint8_t *bgra = NULL;
    int rc = -10;

    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&wic)) || !wic) goto done;
    if (FAILED(IWICImagingFactory_CreateBitmap(wic, (UINT)width, (UINT)height,
                                               &GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapCacheOnLoad, &bmp)) || !bmp) goto done;
    if (FAILED(fn_d2d(0 /* SINGLE_THREADED */, &kIidD2D1Factory, NULL, &fac)) || !fac) goto done;

    SbD2DRenderTargetProps props;
    props.type = 0; /* DEFAULT */
    props.pixelFormat.format = 87; /* DXGI_FORMAT_B8G8R8A8_UNORM */
    props.pixelFormat.alphaMode = 1; /* D2D1_ALPHA_MODE_PREMULTIPLIED */
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;
    props.usage = 0;
    props.minLevel = 0;

    FacCreateWicRtFn fn_rt = (FacCreateWicRtFn)vtbl_of(fac)[13];
    if (FAILED(fn_rt(fac, bmp, &props, &rt)) || !rt) goto done;

    ComQueryInterfaceFn fn_qi = (ComQueryInterfaceFn)vtbl_of(rt)[0];
    if (FAILED(fn_qi(rt, &kIidD2D1DeviceContext5, &dc5)) || !dc5) { rc = -11; goto done; }

    stream = fn_stream((const BYTE *)svg_ptr, (UINT)svg_len);
    if (!stream) { rc = -12; goto done; }

    SbD2DSizeF vp = { (float)width, (float)height };
    Dc5CreateSvgFn fn_create_svg = (Dc5CreateSvgFn)vtbl_of(dc5)[115];
    if (FAILED(fn_create_svg(dc5, stream, vp, &svg_doc)) || !svg_doc) { rc = -13; goto done; }

    RtBeginDrawFn fn_begin = (RtBeginDrawFn)vtbl_of(dc5)[48];
    RtClearFn     fn_clear = (RtClearFn)vtbl_of(dc5)[47];
    Dc5DrawSvgFn  fn_draw  = (Dc5DrawSvgFn)vtbl_of(dc5)[116];
    RtEndDrawFn   fn_end   = (RtEndDrawFn)vtbl_of(dc5)[49];

    SbD2DColorF white = { 1.0f, 1.0f, 1.0f, 1.0f };
    fn_begin(dc5);
    fn_clear(dc5, &white);
    fn_draw(dc5, svg_doc);
    if (FAILED(fn_end(dc5, NULL, NULL))) { rc = -14; goto done; }

    size_t buf_sz = (size_t)width * (size_t)height * 4;
    bgra = (uint8_t *)malloc(buf_sz);
    if (!bgra) { rc = -15; goto done; }
    WICRect wr = { 0, 0, width, height };
    if (FAILED(IWICBitmap_CopyPixels(bmp, &wr, (UINT)(width * 4), (UINT)buf_sz, bgra))) { rc = -16; goto done; }

    if (copy_bgra_to_clipboard_dib24(bgra, width, height) != 0) { rc = -17; goto done; }

    sb_win_ensure_focused_pub();
    Sleep(40);
    const char *combo = "ctrl+v";
    if (sb_win_press_combo((const uint8_t *)combo, 6) == 0) {
        Sleep(120);
        rc = 0;
    } else {
        rc = -18;
    }

done:
    if (bgra) free(bgra);
    if (svg_doc) ((ComReleaseFn)vtbl_of(svg_doc)[2])(svg_doc);
    if (stream) IStream_Release(stream);
    if (dc5) ((ComReleaseFn)vtbl_of(dc5)[2])(dc5);
    if (rt) ((ComReleaseFn)vtbl_of(rt)[2])(rt);
    if (fac) ((ComReleaseFn)vtbl_of(fac)[2])(fac);
    if (bmp) IWICBitmap_Release(bmp);
    if (wic) IWICImagingFactory_Release(wic);
    if (did_com) CoUninitialize();
    return rc;
}

/* ---------- Part 2: SVG -> Live Human Stroke Playback on Paint Canvas ---------- */

typedef struct {
    int valid;
    uint8_t r, g, b;
} SvgColor;

typedef struct {
    int tool; /* 1 = Brushes, 2 = Fill, 3 = Pencil */
    int size;
    SvgColor color;
} SvgPaintState;

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static SvgColor parse_svg_color(const char *s) {
    SvgColor c = { 0, 0, 0, 0 };
    if (!s) return c;
    while (*s == ' ' || *s == '\t') s++;
    if (_stricmp(s, "none") == 0 || _stricmp(s, "transparent") == 0 || strncmp(s, "url(", 4) == 0) return c;
    if (s[0] == '#') {
        size_t n = strlen(s + 1);
        if (n >= 6) {
            int r1 = hex_val(s[1]), r2 = hex_val(s[2]);
            int g1 = hex_val(s[3]), g2 = hex_val(s[4]);
            int b1 = hex_val(s[5]), b2 = hex_val(s[6]);
            if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
                c.valid = 1;
                c.r = (uint8_t)(r1 * 16 + r2);
                c.g = (uint8_t)(g1 * 16 + g2);
                c.b = (uint8_t)(b1 * 16 + b2);
                return c;
            }
        } else if (n == 3) {
            int r1 = hex_val(s[1]), g1 = hex_val(s[2]), b1 = hex_val(s[3]);
            if (r1 >= 0 && g1 >= 0 && b1 >= 0) {
                c.valid = 1;
                c.r = (uint8_t)(r1 * 17);
                c.g = (uint8_t)(g1 * 17);
                c.b = (uint8_t)(b1 * 17);
                return c;
            }
        }
        return c;
    }
    static const struct { const char *name; uint8_t r, g, b; } css[] = {
        { "black", 0, 0, 0 }, { "white", 255, 255, 255 }, { "red", 237, 28, 36 },
        { "darkred", 136, 0, 21 }, { "crimson", 220, 20, 60 }, { "orange", 255, 127, 39 },
        { "darkorange", 255, 127, 39 }, { "coral", 255, 127, 80 }, { "yellow", 255, 242, 0 },
        { "gold", 255, 201, 14 }, { "lightyellow", 239, 228, 176 }, { "cream", 239, 228, 176 },
        { "green", 34, 177, 76 }, { "darkgreen", 24, 120, 50 }, { "forestgreen", 34, 139, 34 },
        { "lime", 181, 230, 29 }, { "lightgreen", 181, 230, 29 }, { "blue", 0, 162, 232 },
        { "skyblue", 153, 217, 234 }, { "lightblue", 153, 217, 234 }, { "cyan", 0, 162, 232 },
        { "turquoise", 0, 162, 232 }, { "navy", 63, 72, 204 }, { "darkblue", 63, 72, 204 },
        { "midnightblue", 40, 50, 140 }, { "indigo", 63, 72, 204 }, { "purple", 163, 73, 164 },
        { "violet", 163, 73, 164 }, { "lavender", 200, 191, 231 }, { "pink", 255, 174, 201 },
        { "brown", 185, 122, 87 }, { "sienna", 160, 82, 45 }, { "saddlebrown", 139, 69, 19 },
        { "tan", 210, 180, 140 }, { "gray", 127, 127, 127 }, { "grey", 127, 127, 127 },
        { "darkgray", 127, 127, 127 }, { "lightgray", 195, 195, 195 }, { "silver", 195, 195, 195 },
    };
    for (int i = 0; i < (int)(sizeof(css) / sizeof(css[0])); i++) {
        if (_stricmp(s, css[i].name) == 0) {
            c.valid = 1; c.r = css[i].r; c.g = css[i].g; c.b = css[i].b;
            return c;
        }
    }
    return c;
}

static int extract_attr(const char *tag, size_t tag_len, const char *attr, char *out, size_t out_cap) {
    out[0] = '\0';
    size_t alen = strlen(attr);
    for (size_t i = 0; i + alen + 2 < tag_len; i++) {
        if (i > 0 && !isspace((unsigned char)tag[i - 1])) continue;
        if (_strnicmp(tag + i, attr, alen) != 0) continue;
        size_t j = i + alen;
        while (j < tag_len && isspace((unsigned char)tag[j])) j++;
        if (j >= tag_len || tag[j] != '=') continue;
        j++;
        while (j < tag_len && isspace((unsigned char)tag[j])) j++;
        if (j >= tag_len) return 0;
        char q = tag[j];
        if (q != '"' && q != '\'') continue;
        j++;
        size_t k = 0;
        while (j < tag_len && tag[j] != q && k + 1 < out_cap) {
            out[k++] = tag[j++];
        }
        out[k] = '\0';
        return (k > 0) ? 1 : 0;
    }
    return 0;
}

static double parse_num_advance(const char **pp) {
    const char *p = *pp;
    while (*p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
    char *end = NULL;
    double v = strtod(p, &end);
    *pp = (end && end != p) ? end : p;
    return v;
}

static int has_more_nums(const char *p) {
    while (*p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
    return (*p == '-' || *p == '+' || *p == '.' || (*p >= '0' && *p <= '9'));
}

typedef struct {
    double ox, oy, scale;
    int cl, ct, cr, cb;
} SvgMap;

static int map_x(const SvgMap *m, double x) {
    int cw = m->cr - m->cl;
    int lt_pad = (cw >= 120) ? 4 : 2;
    int rb_pad = (cw >= 120) ? 16 : 2;
    int v = (int)llround(m->ox + x * m->scale);
    if (v < m->cl + lt_pad) v = m->cl + lt_pad;
    if (v > m->cr - rb_pad) v = m->cr - rb_pad;
    return v;
}

static int map_y(const SvgMap *m, double y) {
    int ch = m->cb - m->ct;
    int lt_pad = (ch >= 120) ? 4 : 2;
    int rb_pad = (ch >= 120) ? 16 : 2;
    int v = (int)llround(m->oy + y * m->scale);
    if (v < m->ct + lt_pad) v = m->ct + lt_pad;
    if (v > m->cb - rb_pad) v = m->cb - rb_pad;
    return v;
}

static void select_paint_tool(const char *name, SvgPaintState *paint, int want_id) {
    if (paint->tool == want_id) return;
    sb_win_click_label((const uint8_t *)name, (uint64_t)strlen(name));
    Sleep(35);
    paint->tool = want_id;
    paint->color.valid = 0;
}

static void select_paint_color(SvgPaintState *paint, SvgColor color) {
    if (paint->color.valid && paint->color.r == color.r &&
        paint->color.g == color.g && paint->color.b == color.b) return;

    int rc = sb_win_click_nearest_swatch(color.r, color.g, color.b);
    color.valid = (rc == 0);
    paint->color = color;
    char clog[96];
    snprintf(clog, sizeof(clog), "    [SVG-COLOR] #%02x%02x%02x (%s)\n",
             (unsigned)color.r, (unsigned)color.g, (unsigned)color.b, (rc == 0) ? "ok" : "miss");
    svg_log_live(clog);
}

static HWND g_svg_target_hwnd = NULL;
static DWORD g_svg_target_pid = 0;

static int svg_aborted(void) {
    if (sb_win_esc_down()) return 1;
    if (sb_win_ghost_active()) return 0;
    if (!g_svg_target_hwnd || !IsWindow(g_svg_target_hwnd)) return 1;
    HWND fg = GetForegroundWindow();
    if (!fg) return 1;
    if (fg == g_svg_target_hwnd) return 0;
    DWORD fp = 0;
    GetWindowThreadProcessId(fg, &fp);
    return (fp == 0 || fp != g_svg_target_pid);
}

static void send_ctrl_vk(WORD vk, int repeat) {
    if (sb_win_ghost_active()) return;
    WORD sc_ctrl = (WORD)MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC);
    WORD sc_vk   = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    for (int i = 0; i < repeat; i++) {
        if (svg_aborted()) return;
        INPUT in[4];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL; in[0].ki.wScan = sc_ctrl;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk;         in[1].ki.wScan = sc_vk;
        in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = vk;         in[2].ki.wScan = sc_vk;   in[2].ki.dwFlags = KEYEVENTF_KEYUP;
        in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_CONTROL; in[3].ki.wScan = sc_ctrl; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, in, sizeof(INPUT));
        Sleep(12);
    }
}

static void select_paint_size(const char *px_label, SvgPaintState *paint, int want_sz) {
    (void)px_label;
    if (paint->size == want_sz || svg_aborted()) return;
    /* Classic Paint: Ctrl+Num- (with scan code) resets to 1px; Ctrl+Num+ steps 2->3px, 4->5px, 8->8px. */
    send_ctrl_vk(VK_SUBTRACT, 8);
    int ups = (want_sz >= 8) ? 8 : ((want_sz >= 5) ? 4 : ((want_sz >= 3) ? 2 : 0));
    if (ups > 0) send_ctrl_vk(VK_ADD, ups);
    paint->size = want_sz;
}

static void select_stroke_tool(double stroke_w, SvgPaintState *paint) {
    if (stroke_w > 0.0 && stroke_w <= 2.2) {
        select_paint_tool("Pencil", paint, 3);
    } else {
        select_paint_tool("Brushes", paint, 1);
        if (stroke_w >= 6.5) select_paint_size("8px", paint, 8);
        else select_paint_size("3px", paint, 3);
    }
}

/* Fast horizontal brush sweep (~5ms) inside an active timeBeginPeriod(1) block. */
static int fast_hline_brush(int x1, int x2, int y) {
    if (svg_aborted()) return -99;
    if (sb_win_ghost_active()) {
        int dist = abs(x2 - x1);
        int steps = (dist > 180) ? 4 : ((dist > 50) ? 2 : 1);
        return sb_win_drag(x1, y, x2, y, steps);
    }
    SetCursorPos(x1, y);
    Sleep(1);
    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = ((ULONG_PTR)0x534B5942UL);
    if (SendInput(1, &down, sizeof(INPUT)) != 1) return -1;
    int dist = abs(x2 - x1);
    int steps = (dist > 180) ? 4 : ((dist > 50) ? 2 : 1);
    for (int s = 1; s <= steps; s++) {
        int px = x1 + (int)((int64_t)(x2 - x1) * s / steps);
        SetCursorPos(px, y);
        Sleep(1);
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

/* Clipped zig-zag Brush scanline fill for ANY convex or concave polygon.
   100% immune to background horizon lines (never splits across hills/mountains) and never leaks! */
static void fill_poly_scanlines(const int *xs, const int *ys, int npts, SvgColor fill_c, SvgPaintState *paint) {
    if (npts < 3 || !fill_c.valid) return;
    int min_x = xs[0], max_x = xs[0], min_y = ys[0], max_y = ys[0];
    for (int i = 1; i < npts; i++) {
        if (xs[i] < min_x) min_x = xs[i];
        if (xs[i] > max_x) max_x = xs[i];
        if (ys[i] < min_y) min_y = ys[i];
        if (ys[i] > max_y) max_y = ys[i];
    }
    int bw = max_x - min_x;
    int bh = max_y - min_y;
    if (bw < 3 || bh < 3) return;

    select_paint_tool("Brushes", paint, 1);
    int use_big = (bw >= 18 && bh >= 16);
    if (use_big) select_paint_size("8px", paint, 8);
    else select_paint_size("3px", paint, 3);
    select_paint_color(paint, fill_c);

    int dy = use_big ? 5 : 2;
    int inset = use_big ? 3 : 1;
    int row_idx = 0;

    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);

    for (int y = min_y + (dy / 2) + 1; y <= max_y - 1; y += dy) {
        if (svg_aborted()) break;
        int ix[64];
        int ni = 0;
        for (int i = 0, j = npts - 1; i < npts && ni < 64; j = i++) {
            int y1 = ys[i], y2 = ys[j];
            if ((y1 <= y && y2 > y) || (y2 <= y && y1 > y)) {
                int x_int = xs[i] + (int)((int64_t)(y - y1) * (int64_t)(xs[j] - xs[i]) / (int64_t)(y2 - y1));
                ix[ni++] = x_int;
            }
        }
        /* Insertion sort intersections ascending */
        for (int a = 1; a < ni; a++) {
            int v = ix[a], b = a - 1;
            while (b >= 0 && ix[b] > v) { ix[b + 1] = ix[b]; b--; }
            ix[b + 1] = v;
        }
        for (int k = 0; k + 1 < ni; k += 2) {
            int lx = ix[k] + inset;
            int rx = ix[k + 1] - inset;
            if (rx < lx) {
                int mid = (ix[k] + ix[k + 1]) / 2;
                lx = mid; rx = mid;
            }
            if ((row_idx & 1) == 0) {
                if (fast_hline_brush(lx, rx, y) != 0) break;
            } else {
                if (fast_hline_brush(rx, lx, y) != 0) break;
            }
        }
        row_idx++;
    }

    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
}

static void build_ellipse_poly(int cx, int cy, int rx, int ry, int *xs, int *ys, int npts) {
    const double tau = 6.28318530717958647692;
    for (int i = 0; i < npts; i++) {
        double a = tau * ((double)i / (double)npts);
        xs[i] = cx + (int)llround((double)rx * cos(a));
        ys[i] = cy + (int)llround((double)ry * sin(a));
    }
}

static void emit_path_points(const int *xs, const int *ys, int npts, int closed) {
    if (npts < 2) return;
    if (npts == 2) {
        sb_win_drag(xs[0], ys[0], xs[1], ys[1], 10);
        return;
    }
    /* Downsample to at most 28 waypoints for crisp fast curves */
    char buf[512];
    size_t pos = 0;
    int step = (npts > 28) ? ((npts + 27) / 28) : 1;
    int emitted = 0;
    for (int i = 0; i < npts && emitted < 30; i += step) {
        int n = snprintf(buf + pos, sizeof(buf) - pos, "%s%d %d", (pos > 0 ? " " : ""), xs[i], ys[i]);
        if (n <= 0 || pos + (size_t)n >= sizeof(buf) - 20) break;
        pos += (size_t)n;
        emitted++;
    }
    if ((npts - 1) % step != 0 && emitted < 31) {
        int n = snprintf(buf + pos, sizeof(buf) - pos, " %d %d", xs[npts - 1], ys[npts - 1]);
        if (n > 0 && pos + (size_t)n < sizeof(buf) - 16) pos += (size_t)n;
    }
    if (closed && emitted < 32) {
        int n = snprintf(buf + pos, sizeof(buf) - pos, " %d %d", xs[0], ys[0]);
        if (n > 0 && pos + (size_t)n < sizeof(buf)) pos += (size_t)n;
    }
    if (closed && emitted <= 12) {
        sb_win_poly_str((const uint8_t *)buf, (uint64_t)pos);
    } else {
        sb_win_path_str((const uint8_t *)buf, (uint64_t)pos);
    }
}

/* Compact 5x7 vector stroke glyph table ("x1y1x2y2 ..." on 0..4 x 0..6 grid) so <text> renders
   crisply with the active Brush/Pencil without ever switching Paint away from the Home ribbon! */
static const char *glyph_strokes(unsigned char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - 32);
    switch (ch) {
        case '0': return "0110 1030 3041 4145 4536 3616 1605 0501 0541";
        case '1': return "1120 2026 1636";
        case '2': return "0110 1030 3041 4142 4206 0646";
        case '3': return "0110 1030 3041 4142 4223 2344 4445 4536 3616 1605";
        case '4': return "3630 3004 0444";
        case '5': return "4000 0003 0333 3344 4445 4536 3616 1605";
        case '6': return "3010 1002 0205 0516 1636 3645 4544 4433 3303";
        case '7': return "0040 4016";
        case '8': return "1030 3041 4133 3313 1301 0110 1304 0416 1636 3644 4433";
        case '9': return "4313 1302 0201 0110 1030 3041 4145 4536 3616";
        case 'A': return "0620 2046 1434";
        case 'B': return "0600 0030 3041 4133 3303 3344 4436 3606";
        case 'C': return "4130 3010 1001 0105 0516 1636 3645";
        case 'D': return "0600 0020 2042 4244 4426 2606";
        case 'E': return "4000 0006 0646 0333";
        case 'F': return "4000 0006 0333";
        case 'G': return "4130 3010 1001 0105 0516 1636 3645 4543 4323";
        case 'H': return "0006 4046 0343";
        case 'I': return "1030 2026 1636";
        case 'J': return "1040 3035 3526 2616 1605";
        case 'K': return "0006 4003 1346";
        case 'L': return "0006 0646";
        case 'M': return "0600 0023 2340 4046";
        case 'N': return "0600 0046 4640";
        case 'O': return "1030 3041 4145 4536 3616 1605 0501 0110";
        case 'P': return "0600 0030 3041 4142 4233 3303";
        case 'Q': return "1030 3041 4145 4536 3616 1605 0501 0110 2446";
        case 'R': return "0600 0030 3041 4142 4233 3303 2346";
        case 'S': return "4130 3010 1001 0113 1333 3345 4536 3616 1605";
        case 'T': return "0040 2026";
        case 'U': return "0005 0516 1636 3645 4540";
        case 'V': return "0026 2640";
        case 'W': return "0016 1623 2336 3640";
        case 'X': return "0046 4006";
        case 'Y': return "0023 4023 2326";
        case 'Z': return "0040 4006 0646";
        case '-': return "0343";
        case '+': return "0343 2125";
        case '=': return "0242 0444";
        case '/': return "0640";
        case '\\': return "0046";
        case ':': return "2222 2525";
        case '.': return "2526";
        case '!': return "2024 2626";
        case '?': return "0110 1030 3041 4123 2324 2626";
        case '<': return "4103 0345";
        case '>': return "0143 4305";
        case '[': return "3010 1016 1636";
        case ']': return "1030 3036 3616";
        case '_': return "0646";
        default: {
            /* Deterministic sleek digital glyphs for Katakana / Unicode code rain */
            static const char *kDig[] = {
                "0040 2026 0333",
                "0141 4126 1333",
                "0030 3035 0333 1545",
                "1016 0242 3236",
                "0040 4043 0343 1306",
                "0131 2025 0446"
            };
            return kDig[ch % 6];
        }
    }
}

static void draw_svg_text(
    const SvgMap *m,
    double x, double y, double font_sz,
    int anchor, /* 0=start, 1=middle, 2=end */
    const char *text,
    SvgColor col,
    SvgPaintState *paint
) {
    if (!text || !text[0] || !col.valid) return;
    /* Decode UTF-8 stream into compact glyph codes (cap at 28 visible glyphs for speed). */
    unsigned char glyphs[28];
    int ng = 0;
    const unsigned char *s = (const unsigned char *)text;
    while (*s && ng < 28) {
        if (*s < 0x80) {
            unsigned char c = *s++;
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            glyphs[ng++] = c;
        } else {
            /* Collapse multi-byte UTF-8 char (e.g. Katakana) into a deterministic high-bit hash */
            unsigned char h = *s++;
            while ((*s & 0xC0) == 0x80) { h = (unsigned char)((h * 31u) ^ *s++); }
            glyphs[ng++] = (unsigned char)(0x80 | (h & 0x7F));
        }
    }
    while (ng > 0 && glyphs[ng - 1] == ' ') ng--;
    int start = 0;
    while (start < ng && glyphs[start] == ' ') start++;
    int count = ng - start;
    if (count <= 0) return;

    double px_h = font_sz * m->scale;
    if (px_h < 10.0) px_h = 10.0;
    if (px_h > 110.0) px_h = 110.0;
    double gw = px_h * 0.54;
    double adv = px_h * 0.72;
    double total_w = (double)(count - 1) * adv + gw;

    double bx = m->ox + x * m->scale;
    double by = m->oy + y * m->scale - px_h * 0.85; /* SVG y is baseline */
    if (anchor == 1) bx -= total_w * 0.5;
    else if (anchor == 2) bx -= total_w;

    select_stroke_tool((px_h >= 34.0) ? 6.0 : 2.5, paint);
    select_paint_color(paint, col);

    int cw = m->cr - m->cl, ch = m->cb - m->ct;
    int lt_pad = (cw >= 120 && ch >= 120) ? 4 : 2;
    int rb_pad = (cw >= 120 && ch >= 120) ? 16 : 2;

    for (int gi = 0; gi < count; gi++) {
        if (svg_aborted() || sb_win_soft_stop()) break;
        unsigned char g = glyphs[start + gi];
        if (g == ' ') continue;
        const char *pat = glyph_strokes(g);
        double gx = bx + (double)gi * adv;
        const char *pp = pat;
        while (*pp) {
            while (*pp == ' ') pp++;
            if (!pp[0] || !pp[1] || !pp[2] || !pp[3]) break;
            int x1 = (int)llround(gx + ((double)(pp[0] - '0') / 4.0) * gw);
            int y1 = (int)llround(by + ((double)(pp[1] - '0') / 6.0) * px_h);
            int x2 = (int)llround(gx + ((double)(pp[2] - '0') / 4.0) * gw);
            int y2 = (int)llround(by + ((double)(pp[3] - '0') / 6.0) * px_h);
            pp += 4;
            if (x1 < m->cl + lt_pad) x1 = m->cl + lt_pad;
            if (x1 > m->cr - rb_pad) x1 = m->cr - rb_pad;
            if (x2 < m->cl + lt_pad) x2 = m->cl + lt_pad;
            if (x2 > m->cr - rb_pad) x2 = m->cr - rb_pad;
            if (y1 < m->ct + lt_pad) y1 = m->ct + lt_pad;
            if (y1 > m->cb - rb_pad) y1 = m->cb - rb_pad;
            if (y2 < m->ct + lt_pad) y2 = m->ct + lt_pad;
            if (y2 > m->cb - rb_pad) y2 = m->cb - rb_pad;
            if (x1 == x2 && y1 == y2) {
                sb_win_click(x1, y1, 0, 1);
            } else {
                sb_win_drag(x1, y1, x2, y2, 4);
            }
        }
    }
}

static void draw_svg_path_d(const SvgMap *m, const char *d, SvgColor fill_c, SvgColor stroke_c, double stroke_w, SvgPaintState *paint) {
    int xs[256], ys[256];
    int npts = 0;
    double cx = 0.0, cy = 0.0, sx = 0.0, sy = 0.0;
    int closed = 0;
    char cmd = 0;
    const char *p = d;

    while (*p) {
        if (svg_aborted()) return;
        while (*p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
        if (!*p) break;
        if (isalpha((unsigned char)*p)) {
            cmd = *p++;
        } else if (cmd == 0) {
            break;
        }
        int rel = islower((unsigned char)cmd);
        char uc = (char)toupper((unsigned char)cmd);

        if (uc == 'M') {
            if (npts >= 2) {
                if (closed && fill_c.valid && npts >= 3) {
                    fill_poly_scanlines(xs, ys, npts, fill_c, paint);
                }
                SvgColor col = stroke_c.valid ? stroke_c : fill_c;
                if (col.valid) {
                    select_stroke_tool(stroke_w, paint);
                    select_paint_color(paint, col);
                    emit_path_points(xs, ys, npts, closed);
                }
                npts = 0; closed = 0;
            }
            double x = parse_num_advance(&p);
            double y = parse_num_advance(&p);
            if (rel) { cx += x; cy += y; } else { cx = x; cy = y; }
            sx = cx; sy = cy;
            if (npts < 256) { xs[npts] = map_x(m, cx); ys[npts] = map_y(m, cy); npts++; }
            cmd = rel ? 'l' : 'L';
        } else if (uc == 'L') {
            double x = parse_num_advance(&p);
            double y = parse_num_advance(&p);
            if (rel) { cx += x; cy += y; } else { cx = x; cy = y; }
            if (npts < 256) { xs[npts] = map_x(m, cx); ys[npts] = map_y(m, cy); npts++; }
        } else if (uc == 'H') {
            double x = parse_num_advance(&p);
            cx = rel ? (cx + x) : x;
            if (npts < 256) { xs[npts] = map_x(m, cx); ys[npts] = map_y(m, cy); npts++; }
        } else if (uc == 'V') {
            double y = parse_num_advance(&p);
            cy = rel ? (cy + y) : y;
            if (npts < 256) { xs[npts] = map_x(m, cx); ys[npts] = map_y(m, cy); npts++; }
        } else if (uc == 'Q') {
            double x1 = parse_num_advance(&p), y1 = parse_num_advance(&p);
            double x2 = parse_num_advance(&p), y2 = parse_num_advance(&p);
            if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; }
            for (int k = 1; k <= 4; k++) {
                double t = (double)k / 4.0, it = 1.0 - t;
                double bx = it * it * cx + 2.0 * it * t * x1 + t * t * x2;
                double by = it * it * cy + 2.0 * it * t * y1 + t * t * y2;
                if (npts < 256) { xs[npts] = map_x(m, bx); ys[npts] = map_y(m, by); npts++; }
            }
            cx = x2; cy = y2;
        } else if (uc == 'C') {
            double x1 = parse_num_advance(&p), y1 = parse_num_advance(&p);
            double x2 = parse_num_advance(&p), y2 = parse_num_advance(&p);
            double x3 = parse_num_advance(&p), y3 = parse_num_advance(&p);
            if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x3 += cx; y3 += cy; }
            for (int k = 1; k <= 5; k++) {
                double t = (double)k / 5.0, it = 1.0 - t;
                double bx = it*it*it*cx + 3*it*it*t*x1 + 3*it*t*t*x2 + t*t*t*x3;
                double by = it*it*it*cy + 3*it*it*t*y1 + 3*it*t*t*y2 + t*t*t*y3;
                if (npts < 256) { xs[npts] = map_x(m, bx); ys[npts] = map_y(m, by); npts++; }
            }
            cx = x3; cy = y3;
        } else if (uc == 'Z') {
            closed = 1;
            cx = sx; cy = sy;
            cmd = 0;
        } else {
            /* Skip unsupported command numbers cleanly */
            if (has_more_nums(p)) (void)parse_num_advance(&p);
            else cmd = 0;
        }
    }

    if (npts >= 2) {
        if (closed && fill_c.valid && npts >= 3) {
            /* Clipped zig-zag Brush scanlines: 100% solid over ANY horizon/background, zero leaks! */
            fill_poly_scanlines(xs, ys, npts, fill_c, paint);
            SvgColor edge_col = stroke_c.valid ? stroke_c : fill_c;
            select_stroke_tool(stroke_c.valid ? stroke_w : 3.0, paint);
            select_paint_color(paint, edge_col);
            emit_path_points(xs, ys, npts, 1);
        } else {
            SvgColor outline_col = stroke_c.valid ? stroke_c : fill_c;
            if (outline_col.valid) {
                select_stroke_tool(stroke_w, paint);
                select_paint_color(paint, outline_col);
                emit_path_points(xs, ys, npts, closed);
            }
        }
    }
}

int32_t sb_win_canvas_has_art(int32_t cl, int32_t ct, int32_t cr, int32_t cb) {
    int cw = cr - cl;
    int ch = cb - ct;
    if (cw < 40 || ch < 40) return 0;

    /* In Ghost Desktop mode, GetDC(NULL) samples the user's main desktop (dark wallpaper/IDE),
       which would falsely flag a blank white Ghost Paint canvas as existing artwork! */
    if (sb_win_ghost_active()) return 0;

    HDC screen = GetDC(NULL);
    if (!screen) return 0;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, 24, 24) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return 0;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    /* Sample the inner canvas (avoid 10px frame borders) into a tiny 24x24 buffer (<0.3ms). */
    int pad = 12;
    int sw = cw - pad * 2;
    int sh = ch - pad * 2;
    if (sw < 16) { pad = 0; sw = cw; sh = ch; }
    SetStretchBltMode(mem, COLORONCOLOR);
    int non_white = 0;
    if (StretchBlt(mem, 0, 0, 24, 24, screen, cl + pad, ct + pad, sw, sh, SRCCOPY)) {
        BITMAPINFOHEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = 24;
        bi.biHeight = -24;
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        uint8_t px[24 * 24 * 3];
        if (GetDIBits(mem, bmp, 0, 24, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
            for (int i = 0; i < 24 * 24; i++) {
                uint8_t b = px[i * 3 + 0];
                uint8_t g = px[i * 3 + 1];
                uint8_t r = px[i * 3 + 2];
                if (r < 244 || g < 244 || b < 244) non_white++;
            }
        }
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return (non_white >= 20) ? 1 : 0; /* >= ~3.5% non-white pixels = existing drawing! */
}

int32_t sb_win_draw_svg_ex(const uint8_t *svg_ptr, uint64_t svg_len, int32_t cl, int32_t ct, int32_t cr, int32_t cb, int32_t additive) {
    if (!svg_ptr || svg_len < 12) return -1;
    if (cr - cl < 40 || cb - ct < 40) return -2;

    char *svg = (char *)malloc((size_t)svg_len + 1);
    if (!svg) return -3;
    memcpy(svg, svg_ptr, (size_t)svg_len);
    svg[svg_len] = '\0';

    double vx = 0.0, vy = 0.0, vw = 700.0, vh = 700.0;
    const char *svg_tag = strstr(svg, "<svg");
    if (svg_tag) {
        const char *gt = strchr(svg_tag, '>');
        if (gt) {
            char vb[128];
            if (extract_attr(svg_tag, (size_t)(gt - svg_tag), "viewBox", vb, sizeof(vb))) {
                const char *vp = vb;
                vx = parse_num_advance(&vp);
                vy = parse_num_advance(&vp);
                double w = parse_num_advance(&vp);
                double h = parse_num_advance(&vp);
                if (w > 10.0 && h > 10.0) { vw = w; vh = h; }
            } else {
                char wa[32], ha[32];
                if (extract_attr(svg_tag, (size_t)(gt - svg_tag), "width", wa, sizeof(wa)) &&
                    extract_attr(svg_tag, (size_t)(gt - svg_tag), "height", ha, sizeof(ha))) {
                    const char *wp = wa, *hp = ha;
                    double w = parse_num_advance(&wp);
                    double h = parse_num_advance(&hp);
                    if (w > 10.0 && h > 10.0) { vw = w; vh = h; }
                }
            }
        }
    }

    /* Keep SVG strokes safely inside right/bottom edges to avoid canvas resize handles (e.g. MS Paint). */
    int pad = (cr - cl >= 120 && cb - ct >= 120) ? 16 : 2;
    double avail_w = (double)(cr - cl - 2 * pad);
    double avail_h = (double)(cb - ct - 2 * pad);
    double sc_x = avail_w / vw;
    double sc_y = avail_h / vh;
    double scale = (sc_x < sc_y) ? sc_x : sc_y;
    SvgMap map;
    map.scale = scale;
    map.ox = (double)(cl + pad) + (avail_w - vw * scale) * 0.5 - vx * scale;
    map.oy = (double)(ct + pad) + (avail_h - vh * scale) * 0.5 - vy * scale;
    map.cl = cl; map.ct = ct; map.cr = cr; map.cb = cb;

    sb_win_ensure_focused_pub();
    Sleep(40);
    if (!sb_win_ghost_active()) {
        g_svg_target_hwnd = GetForegroundWindow();
        g_svg_target_pid = 0;
        if (g_svg_target_hwnd) GetWindowThreadProcessId(g_svg_target_hwnd, &g_svg_target_pid);
        if (!g_svg_target_hwnd || g_svg_target_pid == 0) { free(svg); return -5; }
    } else {
        g_svg_target_hwnd = NULL;
        g_svg_target_pid = 0;
    }
    SvgPaintState paint = {0};
    int in_defs = 0;
    int drawn = 0;

    const char *p = svg;
    while (*p && drawn < 120) {
        if (sb_win_ghost_active()) {
            sb_ghost_set_svg_progress(drawn + 1);
        }
        if (svg_aborted()) { free(svg); return -99; }
        if (sb_win_soft_stop()) { free(svg); return -99; }
        int prc = sb_gui_check_pause();
        if (prc < 0) { free(svg); return -99; }
        if (prc > 0) {
            paint.color.valid = 0;
            sb_win_ensure_focused_pub();
            Sleep(45);
        }
        const char *lt = strchr(p, '<');
        if (!lt) break;
        const char *gt = strchr(lt, '>');
        if (!gt) break;
        size_t tlen = (size_t)(gt - lt + 1);
        if (tlen > 1 && (_strnicmp(lt, "<rect", 5) == 0 || _strnicmp(lt, "<circle", 7) == 0 ||
            _strnicmp(lt, "<ellipse", 8) == 0 || _strnicmp(lt, "<line", 5) == 0 ||
            _strnicmp(lt, "<polygon", 8) == 0 || _strnicmp(lt, "<polyline", 9) == 0 ||
            _strnicmp(lt, "<path", 5) == 0 || _strnicmp(lt, "<text", 5) == 0)) {
            char tag_snip[80];
            size_t copy_n = (tlen < 72) ? tlen : 72;
            memcpy(tag_snip, lt, copy_n);
            tag_snip[copy_n] = '\0';
            for (size_t k = 0; k < copy_n; k++) {
                if (tag_snip[k] == '\r' || tag_snip[k] == '\n') tag_snip[k] = ' ';
            }
            char slog[128];
            snprintf(slog, sizeof(slog), "    [SVG #%d] %s%s\n", drawn + 1, tag_snip, (tlen > 72) ? "..." : "");
            svg_log_live(slog);
        }
        p = gt + 1;

        if (_strnicmp(lt, "<defs", 5) == 0) { in_defs = 1; continue; }
        if (_strnicmp(lt, "</defs", 6) == 0) { in_defs = 0; continue; }
        if (in_defs || lt[1] == '/' || lt[1] == '!' || lt[1] == '?') continue;

        char fill_s[64], stroke_s[64], sw_s[32], op_s[32];
        if (extract_attr(lt, tlen, "opacity", op_s, sizeof(op_s)) && strtod(op_s, NULL) < 0.35) continue;
        extract_attr(lt, tlen, "fill", fill_s, sizeof(fill_s));
        extract_attr(lt, tlen, "stroke", stroke_s, sizeof(stroke_s));
        double stroke_w = extract_attr(lt, tlen, "stroke-width", sw_s, sizeof(sw_s)) ? strtod(sw_s, NULL) : 3.0;
        SvgColor fill_c = parse_svg_color(fill_s);
        if (extract_attr(lt, tlen, "fill-opacity", op_s, sizeof(op_s)) && strtod(op_s, NULL) < 0.35) fill_c.valid = 0;
        SvgColor stroke_c = parse_svg_color(stroke_s);

        if (_strnicmp(lt, "<rect", 5) == 0 && (isspace((unsigned char)lt[5]) || lt[5] == '>')) {
            char sx[32], sy[32], sw[32], sh[32];
            double x = extract_attr(lt, tlen, "x", sx, sizeof(sx)) ? strtod(sx, NULL) : 0.0;
            double y = extract_attr(lt, tlen, "y", sy, sizeof(sy)) ? strtod(sy, NULL) : 0.0;
            double w = extract_attr(lt, tlen, "width", sw, sizeof(sw)) ? strtod(sw, NULL) : 0.0;
            double h = extract_attr(lt, tlen, "height", sh, sizeof(sh)) ? strtod(sh, NULL) : 0.0;
            if (w <= 1.0 || h <= 1.0) continue;
            int x1 = map_x(&map, x), y1 = map_y(&map, y);
            int x2 = map_x(&map, x + w), y2 = map_y(&map, y + h);
            if (w >= vw * 0.72 && h >= vh * 0.72 && fill_c.valid) {
                /* Never wipe an existing painting with a full-canvas background wash during continue/additive mode! */
                if (additive) continue;
                /* Full-canvas background wash via instant 1-click Fill with color */
                select_paint_tool("Fill with color", &paint, 2);
                select_paint_color(&paint, fill_c);
                sb_win_click((x1 + x2) / 2, (y1 + y2) / 2, 0, 1);
            } else {
                int rxs[4] = { x1, x2, x2, x1 };
                int rys[4] = { y1, y1, y2, y2 };
                if (fill_c.valid) {
                    fill_poly_scanlines(rxs, rys, 4, fill_c, &paint);
                }
                SvgColor ec = stroke_c.valid ? stroke_c : fill_c;
                if (ec.valid) {
                    char pb[128];
                    int n = snprintf(pb, sizeof(pb), "%d %d %d %d %d %d %d %d", x1, y1, x2, y1, x2, y2, x1, y2);
                    select_stroke_tool(stroke_c.valid ? stroke_w : 3.0, &paint);
                    select_paint_color(&paint, ec);
                    sb_win_poly_str((const uint8_t *)pb, (uint64_t)n);
                }
            }
            drawn++;
        } else if (_strnicmp(lt, "<circle", 7) == 0 && (isspace((unsigned char)lt[7]) || lt[7] == '>')) {
            char scx[32], scy[32], sr[32];
            double cx = extract_attr(lt, tlen, "cx", scx, sizeof(scx)) ? strtod(scx, NULL) : 0.0;
            double cy = extract_attr(lt, tlen, "cy", scy, sizeof(scy)) ? strtod(scy, NULL) : 0.0;
            double r  = extract_attr(lt, tlen, "r",  sr,  sizeof(sr))  ? strtod(sr,  NULL) : 0.0;
            if (r < 1.0) continue;
            int px = map_x(&map, cx), py = map_y(&map, cy);
            int pr = (int)llround(r * map.scale);
            if (pr < 2) pr = 2;
            if (fill_c.valid) {
                if (pr <= 4) {
                    select_paint_tool("Brushes", &paint, 1);
                    select_paint_size((pr >= 3) ? "8px" : "3px", &paint, (pr >= 3) ? 8 : 3);
                    select_paint_color(&paint, fill_c);
                    sb_win_click(px, py, 0, 1);
                } else {
                    int exs[28], eys[28];
                    build_ellipse_poly(px, py, pr, pr, exs, eys, 28);
                    fill_poly_scanlines(exs, eys, 28, fill_c, &paint);
                    SvgColor ec = stroke_c.valid ? stroke_c : fill_c;
                    select_stroke_tool(stroke_c.valid ? stroke_w : 3.0, &paint);
                    select_paint_color(&paint, ec);
                    sb_win_arc(px, py, pr, pr, 0, 360);
                }
            } else if (stroke_c.valid) {
                select_stroke_tool(stroke_w, &paint);
                select_paint_color(&paint, stroke_c);
                if (pr <= 3) sb_win_click(px, py, 0, 1);
                else sb_win_arc(px, py, pr, pr, 0, 360);
            }
            drawn++;
        } else if (_strnicmp(lt, "<ellipse", 8) == 0 && (isspace((unsigned char)lt[8]) || lt[8] == '>')) {
            char scx[32], scy[32], srx[32], sry[32];
            double cx = extract_attr(lt, tlen, "cx", scx, sizeof(scx)) ? strtod(scx, NULL) : 0.0;
            double cy = extract_attr(lt, tlen, "cy", scy, sizeof(scy)) ? strtod(scy, NULL) : 0.0;
            double rx = extract_attr(lt, tlen, "rx", srx, sizeof(srx)) ? strtod(srx, NULL) : 0.0;
            double ry = extract_attr(lt, tlen, "ry", sry, sizeof(sry)) ? strtod(sry, NULL) : 0.0;
            if (rx < 1.0 || ry < 1.0) continue;
            int px = map_x(&map, cx), py = map_y(&map, cy);
            int prx = (int)llround(rx * map.scale), pry = (int)llround(ry * map.scale);
            if (prx < 2) prx = 2; if (pry < 2) pry = 2;
            if (fill_c.valid) {
                int exs[28], eys[28];
                build_ellipse_poly(px, py, prx, pry, exs, eys, 28);
                fill_poly_scanlines(exs, eys, 28, fill_c, &paint);
                SvgColor ec = stroke_c.valid ? stroke_c : fill_c;
                select_stroke_tool(stroke_c.valid ? stroke_w : 3.0, &paint);
                select_paint_color(&paint, ec);
                sb_win_arc(px, py, prx, pry, 0, 360);
            } else if (stroke_c.valid) {
                select_stroke_tool(stroke_w, &paint);
                select_paint_color(&paint, stroke_c);
                sb_win_arc(px, py, prx, pry, 0, 360);
            }
            drawn++;
        } else if (_strnicmp(lt, "<line", 5) == 0 && (isspace((unsigned char)lt[5]) || lt[5] == '>')) {
            char sx1[32], sy1[32], sx2[32], sy2[32];
            double x1 = extract_attr(lt, tlen, "x1", sx1, sizeof(sx1)) ? strtod(sx1, NULL) : 0.0;
            double y1 = extract_attr(lt, tlen, "y1", sy1, sizeof(sy1)) ? strtod(sy1, NULL) : 0.0;
            double x2 = extract_attr(lt, tlen, "x2", sx2, sizeof(sx2)) ? strtod(sx2, NULL) : 0.0;
            double y2 = extract_attr(lt, tlen, "y2", sy2, sizeof(sy2)) ? strtod(sy2, NULL) : 0.0;
            SvgColor oc = stroke_c.valid ? stroke_c : fill_c;
            if (oc.valid) {
                select_stroke_tool(stroke_w, &paint);
                select_paint_color(&paint, oc);
                sb_win_drag(map_x(&map, x1), map_y(&map, y1), map_x(&map, x2), map_y(&map, y2), 10);
                drawn++;
            }
        } else if ((_strnicmp(lt, "<polygon", 8) == 0 || _strnicmp(lt, "<polyline", 9) == 0)) {
            int is_poly = (_strnicmp(lt, "<polygon", 8) == 0);
            char pts[512];
            if (extract_attr(lt, tlen, "points", pts, sizeof(pts))) {
                int xs[64], ys[64], npts = 0;
                const char *pp = pts;
                while (has_more_nums(pp) && npts < 64) {
                    double x = parse_num_advance(&pp);
                    if (!has_more_nums(pp)) break;
                    double y = parse_num_advance(&pp);
                    xs[npts] = map_x(&map, x);
                    ys[npts] = map_y(&map, y);
                    npts++;
                }
                if (npts >= 2) {
                    if (is_poly && fill_c.valid && npts >= 3) {
                        fill_poly_scanlines(xs, ys, npts, fill_c, &paint);
                        SvgColor ec = stroke_c.valid ? stroke_c : fill_c;
                        select_stroke_tool(stroke_c.valid ? stroke_w : 3.0, &paint);
                        select_paint_color(&paint, ec);
                        emit_path_points(xs, ys, npts, 1);
                    } else {
                        SvgColor oc = stroke_c.valid ? stroke_c : fill_c;
                        if (oc.valid) {
                            select_stroke_tool(stroke_w, &paint);
                            select_paint_color(&paint, oc);
                            emit_path_points(xs, ys, npts, is_poly);
                        }
                    }
                    drawn++;
                }
            }
        } else if (_strnicmp(lt, "<path", 5) == 0 && (isspace((unsigned char)lt[5]) || lt[5] == '>')) {
            char d[1024];
            if (extract_attr(lt, tlen, "d", d, sizeof(d))) {
                draw_svg_path_d(&map, d, fill_c, stroke_c, stroke_w, &paint);
                drawn++;
            }
        } else if (_strnicmp(lt, "<text", 5) == 0 && (isspace((unsigned char)lt[5]) || lt[5] == '>')) {
            char sx[32], sy[32], sfs[32], san[32];
            double tx = extract_attr(lt, tlen, "x", sx, sizeof(sx)) ? strtod(sx, NULL) : 0.0;
            double ty = extract_attr(lt, tlen, "y", sy, sizeof(sy)) ? strtod(sy, NULL) : 0.0;
            double fs = extract_attr(lt, tlen, "font-size", sfs, sizeof(sfs)) ? strtod(sfs, NULL) : 24.0;
            int anchor = 0;
            if (extract_attr(lt, tlen, "text-anchor", san, sizeof(san))) {
                if (_stricmp(san, "middle") == 0) anchor = 1;
                else if (_stricmp(san, "end") == 0) anchor = 2;
            }
            const char *close = strstr(p, "</text");
            if (close) {
                char txt[160];
                size_t n = 0;
                int in_tag = 0;
                for (const char *q = p; q < close && n + 1 < sizeof(txt); q++) {
                    if (*q == '<') { in_tag = 1; continue; }
                    if (*q == '>') { in_tag = 0; continue; }
                    if (!in_tag) txt[n++] = *q;
                }
                txt[n] = '\0';
                const char *end_gt = strchr(close, '>');
                p = end_gt ? (end_gt + 1) : close;
                SvgColor tc = fill_c.valid ? fill_c : stroke_c;
                if (tc.valid && n > 0) {
                    draw_svg_text(&map, tx, ty, fs, anchor, txt, tc, &paint);
                    drawn++;
                }
            }
        }
    }

    free(svg);
    return (drawn > 0) ? 0 : -4;
}

int32_t sb_win_draw_svg(const uint8_t *svg_ptr, uint64_t svg_len, int32_t cl, int32_t ct, int32_t cr, int32_t cb) {
    return sb_win_draw_svg_ex(svg_ptr, svg_len, cl, ct, cr, cb, 0);
}
