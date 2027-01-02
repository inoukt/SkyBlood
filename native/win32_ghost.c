#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>
#include <math.h>
#include <ctype.h>

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

/* ============================================================================
   SkyBlood Ghost Desktop — True Parallel Background Windows Agent (Zero VM)
   - Uses native Windows CreateDesktopW("SkyBloodGhost") + SetThreadDesktop.
   - Runs real Windows apps invisibly in parallel while user uses main desktop.
   - Live Picture-in-Picture (PiP) glass portal streams PrintWindow frames at
     ~15 FPS with a glowing virtual cursor & click ripple!
   - Safety-first Enter/Return portal bar so user can never get trapped.
   ============================================================================ */

#define GHOST_PIP_W       460
#define GHOST_PIP_H       308
#define GHOST_HDR_H       32
#define GHOST_MAX_PROCS   16
#define GHOST_BTN_ENTER   401
#define GHOST_BTN_CLOSE   402
#define GHOST_TIMER_PIP   1

typedef struct {
    int32_t cx;
    int32_t cy;
    char text[96];
} SbGhostOcrItem;

extern int sb_ocr_scan_bmp_file(const wchar_t *bmp_p, int off_x, int off_y, SbGhostOcrItem *out, int max_out);
extern int32_t sb_win_save_hbmp_img(HBITMAP bmp, const wchar_t *wpath);

typedef enum {
    GREQ_NONE = 0,
    GREQ_OPEN_APP,
    GREQ_ACTIVE_TITLE,
    GREQ_LIST_WINDOWS,
    GREQ_UI_SNAPSHOT,
    GREQ_CLICK,
    GREQ_DRAG,
    GREQ_PATH,
    GREQ_ARC,
    GREQ_POLY,
    GREQ_SCROLL,
    GREQ_TYPE,
    GREQ_KEY,
    GREQ_FOCUS,
    GREQ_WINDOW_ACTION,
    GREQ_VISUAL_HASH,
    GREQ_CAPTURE_IMG,
    GREQ_CLICK_SWATCH,
    GREQ_ENTER_PREP,
    GREQ_QUIT
} GhostReqKind;

typedef struct {
    GhostReqKind kind;
    int32_t  a, b, c, d, e, f;
    char     str_in[4096];
    char     str_out[16384];
    uint64_t u64_out;
    int32_t  rc;
} GhostRpc;

static volatile LONG g_ghost_on   = 0;
static HDESK   g_orig_desk        = NULL;
static HDESK   g_ghost_desk       = NULL;
static HANDLE  g_worker_thread    = NULL;
static HANDLE  g_pip_thread       = NULL;
static HANDLE  g_req_evt          = NULL;
static HANDLE  g_done_evt         = NULL;
static CRITICAL_SECTION g_rpc_cs;
static CRITICAL_SECTION g_fb_cs;
static int     g_cs_init          = 0;
static GhostRpc g_rpc;

/* Tracked child processes spawned inside Ghost Desktop (terminated cleanly on exit) */
static HANDLE  g_ghost_procs[GHOST_MAX_PROCS];
static int     g_ghost_proc_cnt   = 0;
static HWND    g_ghost_target     = NULL;

/* Shared live framebuffer for PiP Portal (BGRA, top-down, sized to GHOST_PIP_W x (GHOST_PIP_H - GHOST_HDR_H)) */
static uint32_t *g_fb_bits        = NULL;
static int     g_fb_w             = 0;
static int     g_fb_h             = 0;
static wchar_t g_fb_title[128]    = L"Empty — ask SkyBlood to open an app";
static wchar_t g_ghost_status[256] = L"";
static wchar_t g_ghost_model[80]   = L"SkyBlood";
static wchar_t g_ghost_prompt[140] = L"";
static int     g_ghost_status_state = 0; /* 0=idle, 1=waiting, 2=acting, 3=error, 4=thinking */
static int     g_vcur_x           = -1;
static int     g_vcur_y           = -1;
static DWORD   g_vcur_pulse_ms    = 0;
static HWND    g_pip_hwnd         = NULL;
static HWND    g_return_bar_hwnd  = NULL;

/* Live PiP Portal UI state (size preset, opacity, collapsed tab mode) */
#define GHOST_FB_W 720
#define GHOST_FB_H 440
#define GHOST_TAB_W 126
#define GHOST_TAB_H 34
static int     g_pip_size_idx     = 1;   /* 0=S (360x242), 1=M (500x332), 2=L (720x472) */
static int     g_pip_alpha_pct    = 100; /* 30..100% */
static int     g_pip_collapsed    = 0;
static RECT    g_pip_saved_rect   = {0, 0, 0, 0};

/* Cached Ghost UI snapshot elements for `#N` clicking */
typedef struct {
    int32_t cx, cy;
    wchar_t name[48];
} GhostElem;
static GhostElem g_ghost_elems[96];
static int       g_ghost_elem_cnt = 0;

/* Dynamic Ghost color swatch scanner (zero hardcoded palette coordinates):
   Scans toolbar bands via PrintWindow for bordered solid color tiles (works across
   Classic Paint, Win11 Paint, web art apps, GIMP, etc. at any size or DPI). */
typedef struct {
    uint8_t r, g, b;
    int32_t rx, ry;
} GhostSwatch;
static GhostSwatch g_ghost_swatches[128];
static int         g_ghost_swatch_cnt = 0;
static HWND        g_ghost_swatch_hwnd = NULL;
static int         g_ghost_swatch_w = 0;
static int         g_ghost_swatch_h = 0;

static void ghost_scan_band_swatches(const uint32_t *bits, int sw, int sh, int x0, int y0, int x1, int y1) {
    if (x0 < 10) x0 = 10;
    if (y0 < 10) y0 = 10;
    if (x1 > sw - 11) x1 = sw - 11;
    if (y1 > sh - 11) y1 = sh - 11;
    for (int y = y0; y <= y1 && g_ghost_swatch_cnt < 128; y += 3) {
        for (int x = x0; x <= x1 && g_ghost_swatch_cnt < 128; x += 3) {
            uint32_t c0 = bits[y * sw + x];
            int r0 = (int)((c0 >> 16) & 0xFF);
            int g0 = (int)((c0 >> 8)  & 0xFF);
            int b0 = (int)(c0 & 0xFF);
            int mx = r0; if (g0 > mx) mx = g0; if (b0 > mx) mx = b0;
            int mn = r0; if (g0 < mn) mn = g0; if (b0 < mn) mn = b0;
            int sat = mx - mn;
            /* Skip flat light-gray UI chrome (keep saturated colors, dark/black, mid-grays, and pure white) */
            if (sat < 10 && mx > 205 && mx < 252) continue;

            /* 1. Require a uniform 9x9 interior */
            int uniform = 1;
            static const int inner[4][2] = { {-4,-4}, {4,-4}, {-4,4}, {4,4} };
            for (int k = 0; k < 4; k++) {
                uint32_t ck = bits[(y + inner[k][1]) * sw + (x + inner[k][0])];
                int rk = (int)((ck >> 16) & 0xFF);
                int gk = (int)((ck >> 8)  & 0xFF);
                int bk = (int)(ck & 0xFF);
                if (abs(rk - r0) > 3 || abs(gk - g0) > 3 || abs(bk - b0) > 3) { uniform = 0; break; }
            }
            if (!uniform) continue;

            /* 2. Require a contrasting tile edge within 6..12px on at least 3 sides (filters out flat backgrounds) */
            int edges = 0;
            static const int dirs[4][2] = { {-1,0}, {1,0}, {0,-1}, {0,1} };
            for (int d = 0; d < 4; d++) {
                int hit_edge = 0;
                for (int r = 6; r <= 12; r += 2) {
                    int ex = x + dirs[d][0] * r;
                    int ey = y + dirs[d][1] * r;
                    if (ex < 0 || ex >= sw || ey < 0 || ey >= sh) break;
                    uint32_t ce = bits[ey * sw + ex];
                    int re = (int)((ce >> 16) & 0xFF);
                    int ge = (int)((ce >> 8)  & 0xFF);
                    int be = (int)(ce & 0xFF);
                    if (abs(re - r0) + abs(ge - g0) + abs(be - b0) >= 30) { hit_edge = 1; break; }
                }
                if (hit_edge) edges++;
            }
            if (edges < 3) continue;

            /* 3. Deduplicate same-tile pixels only (keep all distinct tiles for cluster filtering!) */
            int dup = 0;
            for (int i = 0; i < g_ghost_swatch_cnt; i++) {
                if (abs(g_ghost_swatches[i].rx - x) < 14 && abs(g_ghost_swatches[i].ry - y) < 14) {
                    dup = 1; break;
                }
            }
            if (dup) continue;

            g_ghost_swatches[g_ghost_swatch_cnt].r = (uint8_t)r0;
            g_ghost_swatches[g_ghost_swatch_cnt].g = (uint8_t)g0;
            g_ghost_swatches[g_ghost_swatch_cnt].b = (uint8_t)b0;
            g_ghost_swatches[g_ghost_swatch_cnt].rx = x;
            g_ghost_swatches[g_ghost_swatch_cnt].ry = y;
            g_ghost_swatch_cnt++;
        }
    }
}

/* Keep only tiles belonging to a real palette grid/strip (>=2 neighbor tiles within 44px),
   so isolated colored buttons like Paint's blue "File" tab are NEVER clicked as colors! */
static void ghost_filter_palette_cluster(void) {
    if (g_ghost_swatch_cnt < 4) return;
    GhostSwatch kept[128];
    int kcnt = 0;
    for (int i = 0; i < g_ghost_swatch_cnt; i++) {
        int nbrs = 0;
        for (int j = 0; j < g_ghost_swatch_cnt; j++) {
            if (i == j) continue;
            int dx = abs(g_ghost_swatches[i].rx - g_ghost_swatches[j].rx);
            int dy = abs(g_ghost_swatches[i].ry - g_ghost_swatches[j].ry);
            if (dx <= 44 && dy <= 44) nbrs++;
        }
        if (nbrs >= 2) {
            kept[kcnt++] = g_ghost_swatches[i];
        }
    }
    if (kcnt >= 4) {
        memcpy(g_ghost_swatches, kept, (size_t)kcnt * sizeof(GhostSwatch));
        g_ghost_swatch_cnt = kcnt;
    }
}

static void ghost_scan_ribbon_swatches(HWND hw, int sw, int sh) {
    if (g_ghost_swatch_hwnd == hw && g_ghost_swatch_w == sw && g_ghost_swatch_h == sh && g_ghost_swatch_cnt >= 8) {
        return;
    }
    g_ghost_swatch_cnt = 0;
    g_ghost_swatch_hwnd = hw;
    g_ghost_swatch_w = sw;
    g_ghost_swatch_h = sh;
    if (sw < 240 || sh < 160) return;

    HDC screen = GetDC(NULL);
    if (!screen) return;
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = sw;
    bi.bmiHeader.biHeight = -sh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    uint32_t *bits = NULL;
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (dc && bmp && bits) {
        HGDIOBJ old = SelectObject(dc, bmp);
        BOOL ok = PrintWindow(hw, dc, PW_RENDERFULLCONTENT);
        if (!ok) ok = PrintWindow(hw, dc, 0);
        if (ok) {
            /* Scan full top toolbar band first (no hardcoded horizontal region) */
            int top_h = sh / 4;
            if (top_h > 220) top_h = 220;
            if (top_h < 120) top_h = (sh < 120) ? sh : 120;
            ghost_scan_band_swatches(bits, sw, sh, 10, 32, sw - 10, top_h);
            ghost_filter_palette_cluster();
            /* If app keeps its palette on left or right dock instead of top ribbon, scan sidebars too */
            if (g_ghost_swatch_cnt < 6) {
                int side_w = sw / 4;
                if (side_w > 260) side_w = 260;
                ghost_scan_band_swatches(bits, sw, sh, 10, top_h, side_w, sh - 24);
                ghost_scan_band_swatches(bits, sw, sh, sw - side_w, top_h, sw - 10, sh - 24);
                ghost_filter_palette_cluster();
            }
        }
        SelectObject(dc, old);
    }
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    ReleaseDC(NULL, screen);
}

void sb_ghost_shutdown(void);

static void ghost_cs_ensure(void) {
    if (!g_cs_init) {
        InitializeCriticalSection(&g_rpc_cs);
        InitializeCriticalSection(&g_fb_cs);
        g_cs_init = 1;
        atexit(sb_ghost_shutdown);
    }
}

static int ghost_utf8_to_wide(const char *s, wchar_t *out, int cap) {
    if (!s || !s[0] || !out || cap < 2) { if (out && cap > 0) out[0] = L'\0'; return 0; }
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap);
    if (n <= 0) { out[0] = L'\0'; return 0; }
    return n - 1;
}

static int ghost_wide_to_utf8(const wchar_t *w, char *out, int cap) {
    if (!w || !w[0] || !out || cap < 2) { if (out && cap > 0) out[0] = '\0'; return 0; }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
    if (n <= 0) { out[0] = '\0'; return 0; }
    return n - 1;
}

static int is_return_bar(HWND h) {
    if (!h) return 0;
    if (h == g_return_bar_hwnd) return 1;
    wchar_t cls[64] = {0};
    GetClassNameW(h, cls, 64);
    return (wcsncmp(cls, L"SkyBloodGhost", 13) == 0);
}

typedef struct {
    HWND best;
    int64_t best_area;
    DWORD want_pid;
    wchar_t query[128];
} GhostFindCtx;

static BOOL CALLBACK enum_ghost_top_win(HWND h, LPARAM lp) {
    GhostFindCtx *ctx = (GhostFindCtx *)lp;
    if (!IsWindowVisible(h) || IsIconic(h) || is_return_bar(h)) return TRUE;
    RECT r;
    if (!GetWindowRect(h, &r)) return TRUE;
    int rw = r.right - r.left, rh = r.bottom - r.top;
    if (rw < 100 || rh < 80) return TRUE;
    wchar_t t[128] = {0};
    if (GetWindowTextW(h, t, 128) <= 0) return TRUE;
    if (_wcsicmp(t, L"Restore pages?") == 0) return TRUE;
    int64_t area = (int64_t)rw * (int64_t)rh;
    if (ctx->want_pid != 0) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == ctx->want_pid && area > ctx->best_area) {
            ctx->best = h;
            ctx->best_area = area;
        }
        return TRUE;
    }
    if (ctx->query[0]) {
        /* Case-insensitive substring search (prefer largest matching window) */
        size_t ql = wcslen(ctx->query), tl = wcslen(t);
        if (tl >= ql) {
            for (size_t i = 0; i <= tl - ql; i++) {
                if (_wcsnicmp(t + i, ctx->query, ql) == 0) {
                    if (area > ctx->best_area) {
                        ctx->best = h;
                        ctx->best_area = area;
                    }
                    break;
                }
            }
        }
        return TRUE;
    }
    if (area > ctx->best_area) {
        ctx->best = h;
        ctx->best_area = area;
    }
    return TRUE;
}

static HWND ghost_pick_target(void) {
    if (g_ghost_target && IsWindow(g_ghost_target) && IsWindowVisible(g_ghost_target) && !is_return_bar(g_ghost_target)) {
        return g_ghost_target;
    }
    GhostFindCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&ctx);
    g_ghost_target = ctx.best;
    return g_ghost_target;
}

static HWND ghost_deepest_child(HWND root, POINT screen_pt) {
    HWND cur = root;
    for (int d = 0; d < 16; d++) {
        POINT cl = screen_pt;
        ScreenToClient(cur, &cl);
        HWND ch = ChildWindowFromPointEx(cur, cl, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED);
        if (!ch || ch == cur) break;
        cur = ch;
    }
    return cur;
}

static BOOL CALLBACK find_edit_child(HWND h, LPARAM lp) {
    HWND *out = (HWND *)lp;
    if (!IsWindowVisible(h) || !IsWindowEnabled(h)) return TRUE;
    wchar_t c[64] = {0};
    GetClassNameW(h, c, 64);
    if (_wcsicmp(c, L"Edit") == 0 || _wcsicmp(c, L"RichEditD2DPT") == 0 ||
        wcsstr(c, L"RichEdit") != NULL || _wcsicmp(c, L"Scintilla") == 0) {
        *out = h;
        return FALSE;
    }
    return TRUE;
}

static BOOL CALLBACK find_canvas_child(HWND h, LPARAM lp) {
    HWND *out = (HWND *)lp;
    if (!IsWindowVisible(h)) return TRUE;
    wchar_t c[64] = {0};
    GetClassNameW(h, c, 64);
    if (wcsstr(c, L"Afx:") != NULL) {
        RECT r;
        if (GetWindowRect(h, &r) && (r.right - r.left) > 200 && (r.bottom - r.top) > 150) {
            *out = h;
            return FALSE;
        }
    }
    return TRUE;
}

/* Capture live frame of active Ghost window into shared PiP framebuffer + draw glowing virtual cursor */
static void ghost_capture_pip_frame(void) {
    HWND hw = ghost_pick_target();
    if (!hw) {
        EnterCriticalSection(&g_fb_cs);
        wcscpy_s(g_fb_title, 128, L"Ready — open an app (Paint, Notepad, Calc...)");
        if (g_fb_bits && g_fb_w > 0 && g_fb_h > 0) {
            for (int i = 0; i < g_fb_w * g_fb_h; i++) g_fb_bits[i] = 0xFF0E1420u;
        }
        LeaveCriticalSection(&g_fb_cs);
        return;
    }

    RECT wr;
    if (!GetWindowRect(hw, &wr)) return;
    int sw = wr.right - wr.left;
    int sh = wr.bottom - wr.top;
    if (sw < 64 || sh < 64) return;

    wchar_t wt[128] = {0};
    GetWindowTextW(hw, wt, 128);

    HDC screen = GetDC(NULL);
    if (!screen) return;
    HDC src_dc = CreateCompatibleDC(screen);
    HBITMAP src_bmp = src_dc ? CreateCompatibleBitmap(screen, sw, sh) : NULL;
    if (!src_dc || !src_bmp) {
        if (src_bmp) DeleteObject(src_bmp);
        if (src_dc) DeleteDC(src_dc);
        ReleaseDC(NULL, screen);
        return;
    }
    HGDIOBJ old_s = SelectObject(src_dc, src_bmp);
    BOOL ok = PrintWindow(hw, src_dc, PW_RENDERFULLCONTENT);
    if (!ok) ok = PrintWindow(hw, src_dc, 0);

    int dw = GHOST_FB_W;
    int dh = GHOST_FB_H;
    HDC dst_dc = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = dw;
    bi.bmiHeader.biHeight = -dh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *dbits = NULL;
    HBITMAP dst_bmp = dst_dc ? CreateDIBSection(dst_dc, &bi, DIB_RGB_COLORS, &dbits, NULL, 0) : NULL;

    if (ok && dst_dc && dst_bmp && dbits) {
        HGDIOBJ old_d = SelectObject(dst_dc, dst_bmp);
        SetStretchBltMode(dst_dc, HALFTONE);
        SetBrushOrgEx(dst_dc, 0, 0, NULL);
        StretchBlt(dst_dc, 0, 0, dw, dh, src_dc, 0, 0, sw, sh, SRCCOPY);

        /* Composite glowing emerald/cyan virtual cursor & click ripple into PiP frame! */
        uint32_t *px = (uint32_t *)dbits;
        int vx = g_vcur_x, vy = g_vcur_y;
        if (vx >= wr.left && vx <= wr.right && vy >= wr.top && vy <= wr.bottom) {
            int cx = (int)(((int64_t)(vx - wr.left) * dw) / sw);
            int cy = (int)(((int64_t)(vy - wr.top) * dh) / sh);
            DWORD age = GetTickCount() - g_vcur_pulse_ms;
            int rip_r = (age < 450) ? (6 + (int)(age * 16 / 450)) : 0;
            for (int y = cy - 22; y <= cy + 22; y++) {
                if (y < 0 || y >= dh) continue;
                for (int x = cx - 22; x <= cx + 22; x++) {
                    if (x < 0 || x >= dw) continue;
                    int dx = x - cx, dy = y - cy;
                    int d2 = dx * dx + dy * dy;
                    if (d2 <= 16) {
                        /* Bright emerald core dot */
                        px[y * dw + x] = 0xFF22D3EEu;
                    } else if (d2 <= 42) {
                        /* Crisp dark outline ring */
                        px[y * dw + x] = 0xFF10B981u;
                    } else if (rip_r > 0) {
                        int d = (int)sqrt((double)d2);
                        if (abs(d - rip_r) <= 1) px[y * dw + x] = 0xFF38BDF8u;
                    }
                }
            }
        }

        EnterCriticalSection(&g_fb_cs);
        if (!g_fb_bits || g_fb_w != dw || g_fb_h != dh) {
            free(g_fb_bits);
            g_fb_bits = (uint32_t *)malloc((size_t)dw * (size_t)dh * 4);
            g_fb_w = dw;
            g_fb_h = dh;
        }
        if (g_fb_bits) memcpy(g_fb_bits, dbits, (size_t)dw * (size_t)dh * 4);
        if (wt[0]) wcsncpy_s(g_fb_title, 128, wt, _TRUNCATE);
        LeaveCriticalSection(&g_fb_cs);

        SelectObject(dst_dc, old_d);
    }

    if (dst_bmp) DeleteObject(dst_bmp);
    if (dst_dc) DeleteDC(dst_dc);
    SelectObject(src_dc, old_s);
    DeleteObject(src_bmp);
    DeleteDC(src_dc);
    ReleaseDC(NULL, screen);
}

/* Ghost-desktop floating Return Bar (shown ONLY when user clicks [Enter] to jump into Ghost Desktop) */
static LRESULT CALLBACK return_bar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(RGB(14, 24, 42));
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(34, 211, 238));
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, 1, 1, rc.right - 1, rc.bottom - 1);
        SelectObject(hdc, ob); SelectObject(hdc, op);
        DeleteObject(pen);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(224, 242, 254));
        DrawTextW(hdc, L"\x2190  RETURN TO MAIN DESKTOP   (Click anywhere on this bar or press F12)", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || (msg == WM_KEYDOWN && (wp == VK_F12 || wp == VK_ESCAPE))) {
        if (g_orig_desk) SwitchDesktop(g_orig_desk);
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    if (msg == WM_HOTKEY && wp == 1) {
        if (g_orig_desk) SwitchDesktop(g_orig_desk);
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ensure_return_bar_on_ghost(void) {
    if (g_return_bar_hwnd && IsWindow(g_return_bar_hwnd)) {
        ShowWindow(g_return_bar_hwnd, SW_SHOW);
        SetWindowPos(g_return_bar_hwnd, HWND_TOPMOST, (GetSystemMetrics(SM_CXSCREEN) - 520) / 2, 10, 520, 40, SWP_SHOWWINDOW);
        return;
    }
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = return_bar_proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
    wc.lpszClassName = L"SkyBloodGhostReturnBar";
    RegisterClassExW(&wc);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    g_return_bar_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"SkyBloodGhostReturnBar", L"Return to Main Desktop",
        WS_POPUP | WS_VISIBLE,
        (sw - 520) / 2, 10, 520, 40, NULL, NULL, hi, NULL);
    if (g_return_bar_hwnd) {
        RegisterHotKey(g_return_bar_hwnd, 1, 0, VK_F12);
    }
}

static int file_exists_w(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static int find_ghost_browser_exe(wchar_t *out, size_t cap) {
    static const wchar_t *kFixed[] = {
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe"
    };
    for (int i = 0; i < 4; i++) {
        if (file_exists_w(kFixed[i])) {
            wcscpy_s(out, cap, kFixed[i]);
            return 1;
        }
    }
    wchar_t local[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) > 0) {
        wchar_t cand[MAX_PATH];
        swprintf_s(cand, MAX_PATH, L"%s\\Google\\Chrome\\Application\\chrome.exe", local);
        if (file_exists_w(cand)) { wcscpy_s(out, cap, cand); return 1; }
    }
    return 0;
}

static int looks_like_url_or_web(const wchar_t *s) {
    if (!s || !s[0]) return 0;
    if (_wcsnicmp(s, L"http://", 7) == 0 || _wcsnicmp(s, L"https://", 8) == 0 ||
        _wcsnicmp(s, L"file://", 7) == 0 || _wcsnicmp(s, L"www.", 4) == 0) return 1;
    if (wcsstr(s, L".com") || wcsstr(s, L".app") || wcsstr(s, L".io") || wcsstr(s, L".org") || wcsstr(s, L".net") || wcsstr(s, L".dev") || wcsstr(s, L".video")) {
        if (!wcsstr(s, L".exe") && !wcsstr(s, L".cmd") && !wcsstr(s, L".bat") && !wcsstr(s, L"\\")) return 1;
    }
    return 0;
}

/* Map friendly app aliases & web URLs -> launchable Windows executables inside Ghost Desktop.
   Browsers launch with an isolated `--user-data-dir` so they NEVER hijack tabs on the main desktop! */
static int resolve_ghost_app_cmd(const wchar_t *name, wchar_t *out, size_t cap) {
    const wchar_t *url = NULL;
    wchar_t url_buf[512] = {0};

    if (_wcsicmp(name, L"excalidraw") == 0) {
        url = L"https://excalidraw.com";
    } else if (_wcsicmp(name, L"chrome") == 0 || _wcsicmp(name, L"google chrome") == 0 ||
               _wcsicmp(name, L"edge") == 0 || _wcsicmp(name, L"microsoft edge") == 0 ||
               _wcsicmp(name, L"browser") == 0) {
        url = L"about:blank";
    } else if (_wcsnicmp(name, L"chrome ", 7) == 0) {
        url = name + 7;
    } else if (_wcsnicmp(name, L"edge ", 5) == 0) {
        url = name + 5;
    } else if (_wcsnicmp(name, L"browser ", 8) == 0) {
        url = name + 8;
    } else if (looks_like_url_or_web(name)) {
        if (_wcsnicmp(name, L"http://", 7) == 0 || _wcsnicmp(name, L"https://", 8) == 0 ||
            _wcsnicmp(name, L"file://", 7) == 0) {
            url = name;
        } else {
            swprintf_s(url_buf, 512, L"https://%s", name);
            url = url_buf;
        }
    }

    if (url) {
        while (*url == L' ') url++;
        wchar_t browser[MAX_PATH] = {0};
        if (!find_ghost_browser_exe(browser, MAX_PATH)) return 0;
        wchar_t exe_dir[MAX_PATH] = {0};
        DWORD el = GetModuleFileNameW(NULL, exe_dir, MAX_PATH);
        if (el > 0 && el < MAX_PATH) {
            wchar_t *sl = wcsrchr(exe_dir, L'\\');
            if (sl) *sl = L'\0';
        } else {
            wcscpy_s(exe_dir, MAX_PATH, L".");
        }
        swprintf_s(out, cap,
            L"\"%s\" --user-data-dir=\"%s\\.ghost-browser\" --remote-debugging-port=9229 --remote-allow-origins=* --no-first-run --no-default-browser-check --disable-session-crashed-bubble --hide-crash-restore-bubble --window-size=1280,820 --new-window \"%s\"",
            browser, exe_dir, url);
        return 2; /* 2 = browser launch */
    }

    if (_wcsicmp(name, L"paint") == 0 || _wcsicmp(name, L"mspaint") == 0 || _wcsicmp(name, L"ms paint") == 0) {
        wcscpy_s(out, cap, L"mspaint.exe");
    } else if (_wcsicmp(name, L"notepad") == 0 || _wcsicmp(name, L"bloc-notes") == 0) {
        wcscpy_s(out, cap, L"notepad.exe");
    } else if (_wcsicmp(name, L"calc") == 0 || _wcsicmp(name, L"calculator") == 0 || _wcsicmp(name, L"calculatrice") == 0) {
        wcscpy_s(out, cap, L"calc.exe");
    } else if (_wcsicmp(name, L"wordpad") == 0) {
        wcscpy_s(out, cap, L"write.exe");
    } else if (_wcsicmp(name, L"cmd") == 0 || _wcsicmp(name, L"cmd.exe") == 0 || _wcsicmp(name, L"command prompt") == 0 || _wcsicmp(name, L"terminal") == 0) {
        wcscpy_s(out, cap, L"cmd.exe");
    } else if (_wcsicmp(name, L"explorer") == 0 || _wcsicmp(name, L"files") == 0) {
        wcscpy_s(out, cap, L"explorer.exe");
    } else {
        wcsncpy_s(out, cap, name, _TRUNCATE);
    }
    return 1;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t pos;
    int count;
} GhostSnapCtx;

static BOOL CALLBACK enum_ghost_controls(HWND h, LPARAM lp) {
    GhostSnapCtx *ctx = (GhostSnapCtx *)lp;
    if (!IsWindowVisible(h) || ctx->count >= 64 || g_ghost_elem_cnt >= 96) return TRUE;
    RECT r;
    if (!GetWindowRect(h, &r)) return TRUE;
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (w < 8 || ht < 8) return TRUE;

    wchar_t wt[64] = {0}, wc[48] = {0};
    GetWindowTextW(h, wt, 64);
    GetClassNameW(h, wc, 48);

    const char *role = NULL;
    if (_wcsicmp(wc, L"Button") == 0) role = "Btn";
    else if (_wcsicmp(wc, L"Edit") == 0 || wcsstr(wc, L"RichEdit") != NULL) role = "Edit";
    else if (_wcsicmp(wc, L"ComboBox") == 0) role = "Combo";
    else if (wt[0]) role = "Ctrl";
    if (!role) return TRUE;

    int cx = (r.left + r.right) / 2;
    int cy = (r.top + r.bottom) / 2;
    int id = g_ghost_elem_cnt + 1;
    g_ghost_elems[g_ghost_elem_cnt].cx = cx;
    g_ghost_elems[g_ghost_elem_cnt].cy = cy;
    wcsncpy_s(g_ghost_elems[g_ghost_elem_cnt].name, 48, wt[0] ? wt : wc, _TRUNCATE);
    g_ghost_elem_cnt++;
    ctx->count++;

    char nm[96] = {0};
    ghost_wide_to_utf8(wt[0] ? wt : wc, nm, (int)sizeof(nm));
    int m = snprintf(ctx->buf + ctx->pos, ctx->cap - ctx->pos, "  #%d [%s] \"%s\" @ (%d,%d)\n", id, role, nm, cx, cy);
    if (m > 0 && ctx->pos + (size_t)m < ctx->cap) ctx->pos += (size_t)m;
    return TRUE;
}

static void ghost_do_click(int x, int y, int btn, int count) {
    HWND hw = ghost_pick_target();
    if (!hw) return;
    g_vcur_x = x; g_vcur_y = y; g_vcur_pulse_ms = GetTickCount();

    POINT sp = { x, y };
    HWND target = ghost_deepest_child(hw, sp);
    POINT cl = sp;
    ScreenToClient(target, &cl);

    DWORD ptid = GetWindowThreadProcessId(target, NULL);
    DWORD mytid = GetCurrentThreadId();
    BOOL att = (ptid && ptid != mytid) ? AttachThreadInput(mytid, ptid, TRUE) : FALSE;
    SetForegroundWindow(hw);
    SetFocus(target);

    UINT dn = (btn == 1) ? WM_RBUTTONDOWN : WM_LBUTTONDOWN;
    UINT up = (btn == 1) ? WM_RBUTTONUP   : WM_LBUTTONUP;
    WPARAM mk = (btn == 1) ? MK_RBUTTON : MK_LBUTTON;
    if (count < 1) count = 1;
    if (count > 3) count = 3;
    for (int i = 0; i < count; i++) {
        SendMessageW(target, WM_MOUSEMOVE, 0, MAKELPARAM(cl.x, cl.y));
        SendMessageW(target, dn, mk, MAKELPARAM(cl.x, cl.y));
        Sleep(18);
        SendMessageW(target, up, 0, MAKELPARAM(cl.x, cl.y));
        if (i + 1 < count) Sleep(35);
    }
    if (att) AttachThreadInput(mytid, ptid, FALSE);
}

static void ghost_do_drag(int x1, int y1, int x2, int y2, int steps) {
    HWND hw = ghost_pick_target();
    if (!hw) return;
    if (steps < 6) steps = 6;
    if (steps > 60) steps = 60;

    POINT sp1 = { x1, y1 }, sp2 = { x2, y2 };
    HWND target = ghost_deepest_child(hw, sp1);
    POINT c1 = sp1, c2 = sp2;
    ScreenToClient(target, &c1);
    ScreenToClient(target, &c2);

    DWORD ptid = GetWindowThreadProcessId(target, NULL);
    DWORD mytid = GetCurrentThreadId();
    BOOL att = (ptid && ptid != mytid) ? AttachThreadInput(mytid, ptid, TRUE) : FALSE;
    SetForegroundWindow(hw);
    SetFocus(target);

    g_vcur_x = x1; g_vcur_y = y1; g_vcur_pulse_ms = GetTickCount();
    SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(c1.x, c1.y));
    for (int i = 1; i <= steps; i++) {
        int cx = c1.x + (int)((int64_t)(c2.x - c1.x) * i / steps);
        int cy = c1.y + (int)((int64_t)(c2.y - c1.y) * i / steps);
        g_vcur_x = x1 + (int)((int64_t)(x2 - x1) * i / steps);
        g_vcur_y = y1 + (int)((int64_t)(y2 - y1) * i / steps);
        SendMessageW(target, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cx, cy));
        Sleep(3);
    }
    SendMessageW(target, WM_LBUTTONUP, 0, MAKELPARAM(c2.x, c2.y));
    if (att) AttachThreadInput(mytid, ptid, FALSE);
}

static void ghost_do_type(const char *u8) {
    HWND hw = ghost_pick_target();
    if (!hw || !u8 || !u8[0]) return;
    wchar_t wt[2048];
    int n = ghost_utf8_to_wide(u8, wt, 2048);
    if (n <= 0) return;

    HWND ed = NULL;
    EnumChildWindows(hw, find_edit_child, (LPARAM)&ed);
    HWND target = ed ? ed : hw;
    for (int i = 0; i < n; i++) {
        if (wt[i] == L'\n') {
            PostMessageW(target, WM_KEYDOWN, VK_RETURN, 0);
            PostMessageW(target, WM_CHAR, L'\r', 1);
            PostMessageW(target, WM_KEYUP, VK_RETURN, 0);
        } else {
            PostMessageW(target, WM_CHAR, (WPARAM)wt[i], 1);
        }
        Sleep(2);
    }
}

static void ghost_do_key(const char *combo) {
    HWND hw = ghost_pick_target();
    if (!hw || !combo || !combo[0]) return;
    HWND ed = NULL;
    EnumChildWindows(hw, find_edit_child, (LPARAM)&ed);
    HWND target = ed ? ed : hw;

    char low[64];
    size_t n = strlen(combo);
    if (n >= sizeof(low)) n = sizeof(low) - 1;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)combo[i]);
    low[n] = '\0';

    if (strcmp(low, "ctrl+a") == 0 && ed) { SendMessageW(ed, EM_SETSEL, 0, -1); return; }
    if (strcmp(low, "ctrl+z") == 0 && ed) { SendMessageW(ed, WM_UNDO, 0, 0); return; }

    int has_ctrl = 0, has_alt = 0, has_shift = 0;
    const char *p = low;
    while (1) {
        if (strncmp(p, "ctrl+", 5) == 0 || strncmp(p, "control+", 8) == 0) {
            has_ctrl = 1;
            p = strchr(p, '+') + 1;
        } else if (strncmp(p, "alt+", 4) == 0) {
            has_alt = 1;
            p += 4;
        } else if (strncmp(p, "shift+", 6) == 0) {
            has_shift = 1;
            p += 6;
        } else {
            break;
        }
    }

    UINT vk = 0;
    wchar_t ch = 0;
    if (strcmp(p, "enter") == 0 || strcmp(p, "return") == 0) { vk = VK_RETURN; ch = L'\r'; }
    else if (strcmp(p, "tab") == 0) { vk = VK_TAB; }
    else if (strcmp(p, "esc") == 0 || strcmp(p, "escape") == 0) { vk = VK_ESCAPE; }
    else if (strcmp(p, "backspace") == 0 || strcmp(p, "back") == 0) { vk = VK_BACK; }
    else if (strcmp(p, "delete") == 0 || strcmp(p, "del") == 0) { vk = VK_DELETE; }
    else if (strcmp(p, "space") == 0) { vk = VK_SPACE; ch = L' '; }
    else if (strcmp(p, "up") == 0) vk = VK_UP;
    else if (strcmp(p, "down") == 0) vk = VK_DOWN;
    else if (strcmp(p, "left") == 0) vk = VK_LEFT;
    else if (strcmp(p, "right") == 0) vk = VK_RIGHT;
    else if (strcmp(p, "home") == 0) vk = VK_HOME;
    else if (strcmp(p, "end") == 0) vk = VK_END;
    else if (strcmp(p, "pgup") == 0 || strcmp(p, "pageup") == 0) vk = VK_PRIOR;
    else if (strcmp(p, "pgdn") == 0 || strcmp(p, "pagedown") == 0) vk = VK_NEXT;
    else if (p[0] == 'f' && p[1] >= '1' && p[1] <= '9') {
        int fn = atoi(p + 1);
        if (fn >= 1 && fn <= 24) vk = (UINT)(VK_F1 + fn - 1);
    } else if (p[0] >= 'a' && p[0] <= 'z' && p[1] == '\0') {
        vk = (UINT)('A' + (p[0] - 'a'));
        if (!has_ctrl && !has_alt) ch = has_shift ? (wchar_t)('A' + (p[0] - 'a')) : (wchar_t)p[0];
    } else if (p[0] >= '0' && p[0] <= '9' && p[1] == '\0') {
        vk = (UINT)p[0];
        if (!has_ctrl && !has_alt) ch = (wchar_t)p[0];
    }
    if (vk == 0) return;

    DWORD ptid = GetWindowThreadProcessId(target, NULL);
    DWORD mytid = GetCurrentThreadId();
    BOOL att = (ptid && ptid != mytid) ? AttachThreadInput(mytid, ptid, TRUE) : FALSE;
    SetForegroundWindow(hw);
    SetFocus(target);

    BYTE old_ks[256], ks[256];
    int changed_ks = 0;
    if (has_ctrl || has_alt || has_shift) {
        if (GetKeyboardState(old_ks)) {
            memcpy(ks, old_ks, 256);
            if (has_ctrl)  { ks[VK_CONTROL] = 0x80; ks[VK_LCONTROL] = 0x80; }
            if (has_alt)   { ks[VK_MENU]    = 0x80; ks[VK_LMENU]    = 0x80; }
            if (has_shift) { ks[VK_SHIFT]   = 0x80; ks[VK_LSHIFT]   = 0x80; }
            SetKeyboardState(ks);
            changed_ks = 1;
        }
    }
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    LPARAM ldn = (LPARAM)(1 | (sc << 16));
    LPARAM lup = (LPARAM)(1 | (sc << 16) | (1u << 30) | (1u << 31));
    if (has_ctrl)  PostMessageW(target, WM_KEYDOWN, VK_CONTROL, 1 | (MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC) << 16));
    if (has_alt)   PostMessageW(target, WM_KEYDOWN, VK_MENU,    1 | (MapVirtualKeyW(VK_MENU, MAPVK_VK_TO_VSC) << 16));
    if (has_shift) PostMessageW(target, WM_KEYDOWN, VK_SHIFT,   1 | (MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC) << 16));
    PostMessageW(target, WM_KEYDOWN, vk, ldn);
    if (ch != 0) PostMessageW(target, WM_CHAR, (WPARAM)ch, ldn);
    Sleep(18);
    PostMessageW(target, WM_KEYUP, vk, lup);
    if (has_shift) PostMessageW(target, WM_KEYUP, VK_SHIFT,   1 | (1u << 30) | (1u << 31));
    if (has_alt)   PostMessageW(target, WM_KEYUP, VK_MENU,    1 | (1u << 30) | (1u << 31));
    if (has_ctrl)  PostMessageW(target, WM_KEYUP, VK_CONTROL, 1 | (1u << 30) | (1u << 31));
    Sleep(20);
    if (changed_ks) SetKeyboardState(old_ks);
    if (att) AttachThreadInput(mytid, ptid, FALSE);
}

static void ghost_do_poly_pts(const int32_t *xs, const int32_t *ys, int npts, int close_loop) {
    if (npts < 2) return;
    HWND hw = ghost_pick_target();
    if (!hw) return;
    POINT sp0 = { xs[0], ys[0] };
    HWND target = ghost_deepest_child(hw, sp0);
    DWORD ptid = GetWindowThreadProcessId(target, NULL);
    DWORD mytid = GetCurrentThreadId();
    BOOL att = (ptid && ptid != mytid) ? AttachThreadInput(mytid, ptid, TRUE) : FALSE;
    SetForegroundWindow(hw);
    SetFocus(target);

    POINT c0 = sp0; ScreenToClient(target, &c0);
    g_vcur_x = xs[0]; g_vcur_y = ys[0]; g_vcur_pulse_ms = GetTickCount();
    SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(c0.x, c0.y));
    int segs = close_loop ? npts : (npts - 1);
    for (int s = 0; s < segs; s++) {
        int i1 = s, i2 = (s + 1) % npts;
        POINT a = { xs[i1], ys[i1] }, b = { xs[i2], ys[i2] };
        ScreenToClient(target, &a); ScreenToClient(target, &b);
        for (int k = 1; k <= 6; k++) {
            int cx = a.x + ((b.x - a.x) * k) / 6;
            int cy = a.y + ((b.y - a.y) * k) / 6;
            g_vcur_x = xs[i1] + ((xs[i2] - xs[i1]) * k) / 6;
            g_vcur_y = ys[i1] + ((ys[i2] - ys[i1]) * k) / 6;
            SendMessageW(target, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cx, cy));
            Sleep(2);
        }
    }
    POINT ce = { xs[close_loop ? 0 : (npts - 1)], ys[close_loop ? 0 : (npts - 1)] };
    ScreenToClient(target, &ce);
    SendMessageW(target, WM_LBUTTONUP, 0, MAKELPARAM(ce.x, ce.y));
    if (att) AttachThreadInput(mytid, ptid, FALSE);
}

static int ghost_save_window_image(HWND hw, const wchar_t *wpath, int max_edge) {
    if (!hw || !wpath || !wpath[0]) return -1;
    RECT wr;
    if (!GetWindowRect(hw, &wr)) return -2;
    int sw = wr.right - wr.left, sh = wr.bottom - wr.top;
    if (sw < 32 || sh < 32) return -3;

    int dw = sw, dh = sh;
    if (max_edge > 64 && (dw > max_edge || dh > max_edge)) {
        if (dw >= dh) { dh = (int)((int64_t)dh * max_edge / dw); dw = max_edge; }
        else          { dw = (int)((int64_t)dw * max_edge / dh); dh = max_edge; }
        if (dw < 16) dw = 16;
        if (dh < 16) dh = 16;
    }

    HDC sc = GetDC(NULL);
    if (!sc) return -4;
    HDC src_dc = CreateCompatibleDC(sc);
    HBITMAP src_bmp = src_dc ? CreateCompatibleBitmap(sc, sw, sh) : NULL;
    HDC dst_dc = CreateCompatibleDC(sc);
    HBITMAP dst_bmp = dst_dc ? CreateCompatibleBitmap(sc, dw, dh) : NULL;
    int rc = -5;
    if (src_dc && src_bmp && dst_dc && dst_bmp) {
        HGDIOBJ os = SelectObject(src_dc, src_bmp);
        BOOL ok = PrintWindow(hw, src_dc, PW_RENDERFULLCONTENT);
        if (!ok) ok = PrintWindow(hw, src_dc, 0);
        if (ok) {
            HGDIOBJ od = SelectObject(dst_dc, dst_bmp);
            SetStretchBltMode(dst_dc, HALFTONE);
            SetBrushOrgEx(dst_dc, 0, 0, NULL);
            StretchBlt(dst_dc, 0, 0, dw, dh, src_dc, 0, 0, sw, sh, SRCCOPY);
            SelectObject(dst_dc, od);
            rc = sb_win_save_hbmp_img(dst_bmp, wpath);
        }
        SelectObject(src_dc, os);
    }
    if (dst_bmp) DeleteObject(dst_bmp);
    if (dst_dc)  DeleteDC(dst_dc);
    if (src_bmp) DeleteObject(src_bmp);
    if (src_dc)  DeleteDC(src_dc);
    ReleaseDC(NULL, sc);
    return rc;
}

static void handle_ghost_rpc(void) {
    g_rpc.rc = 0;
    g_rpc.str_out[0] = '\0';
    g_rpc.u64_out = 0;

    switch (g_rpc.kind) {
        case GREQ_OPEN_APP: {
            wchar_t wname[512], wcmd[1024];
            ghost_utf8_to_wide(g_rpc.str_in, wname, 512);
            int kind = resolve_ghost_app_cmd(wname, wcmd, 1024);
            if (kind == 0) {
                g_rpc.rc = -2;
                break;
            }
            STARTUPINFOW si;
            PROCESS_INFORMATION pi;
            memset(&si, 0, sizeof(si));
            memset(&pi, 0, sizeof(pi));
            si.cb = sizeof(si);
            si.lpDesktop = L"WinSta0\\SkyBloodGhost";
            if (!CreateProcessW(NULL, wcmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                g_rpc.rc = -2;
                break;
            }
            DWORD launched_pid = pi.dwProcessId;
            CloseHandle(pi.hThread);
            if (g_ghost_proc_cnt < GHOST_MAX_PROCS) {
                g_ghost_procs[g_ghost_proc_cnt++] = pi.hProcess;
            } else {
                CloseHandle(pi.hProcess);
            }
            HWND found_new = NULL;
            int max_polls = (kind == 2) ? 65 : 40;
            for (int i = 0; i < max_polls && !found_new; i++) {
                Sleep(100);
                GhostFindCtx fctx;
                memset(&fctx, 0, sizeof(fctx));
                fctx.want_pid = launched_pid;
                EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&fctx);
                found_new = fctx.best;
                /* Chrome/Edge multi-process or existing Ghost browser instance fallback */
                if (!found_new && kind == 2 && i >= 12) {
                    memset(&fctx, 0, sizeof(fctx));
                    wcscpy_s(fctx.query, 128, L"Chrome");
                    EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&fctx);
                    if (!fctx.best) {
                        wcscpy_s(fctx.query, 128, L"Edge");
                        EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&fctx);
                    }
                    found_new = fctx.best;
                }
            }
            if (found_new) {
                g_ghost_target = found_new;
                ShowWindow(g_ghost_target, SW_SHOWNORMAL);
                SetForegroundWindow(g_ghost_target);
                if (kind == 2) {
                    /* Wait briefly for browser navigation to finish leaving Untitled / New Tab */
                    for (int w = 0; w < 35; w++) {
                        wchar_t wt[128] = {0};
                        GetWindowTextW(g_ghost_target, wt, 128);
                        if (wt[0] && wcsstr(wt, L"Untitled") == NULL && wcsstr(wt, L"New Tab") == NULL &&
                            wcsstr(wt, L"about:blank") == NULL && _wcsicmp(wt, L"Google Chrome") != 0 &&
                            _wcsicmp(wt, L"Microsoft Edge") != 0) {
                            break;
                        }
                        Sleep(100);
                    }
                    Sleep(400);
                } else {
                    Sleep(300);
                }
            } else {
                ghost_pick_target();
            }
            ghost_capture_pip_frame();
            g_rpc.rc = g_ghost_target ? 0 : -3;
            break;
        }
        case GREQ_ACTIVE_TITLE: {
            HWND hw = ghost_pick_target();
            if (hw) {
                wchar_t wt[256] = {0};
                if (GetWindowTextW(hw, wt, 256) > 0) {
                    ghost_wide_to_utf8(wt, g_rpc.str_out, (int)sizeof(g_rpc.str_out));
                }
            }
            if (!g_rpc.str_out[0]) snprintf(g_rpc.str_out, sizeof(g_rpc.str_out), "Ghost Desktop (empty)");
            break;
        }
        case GREQ_LIST_WINDOWS: {
            HWND hw = ghost_pick_target();
            if (hw) {
                wchar_t wt[256] = {0};
                GetWindowTextW(hw, wt, 256);
                char u8[256] = {0};
                ghost_wide_to_utf8(wt, u8, (int)sizeof(u8));
                RECT r; GetWindowRect(hw, &r);
                snprintf(g_rpc.str_out, sizeof(g_rpc.str_out), "  [Ghost] \"%s\" (%ldx%ld)\n",
                         u8, (long)(r.right - r.left), (long)(r.bottom - r.top));
            } else {
                snprintf(g_rpc.str_out, sizeof(g_rpc.str_out), "  (no open windows on Ghost Desktop)\n");
            }
            break;
        }
        case GREQ_UI_SNAPSHOT: {
            g_ghost_elem_cnt = 0;
            HWND hw = ghost_pick_target();
            if (!hw) {
                snprintf(g_rpc.str_out, sizeof(g_rpc.str_out), "Window: \"Ghost Desktop (empty)\" rect=(0,0)-(1280,720) size=1280x720\nRuntime: ghost-desktop\nControls:\n  (open an app first, e.g. `open notepad` or `open paint`)\n");
                break;
            }
            wchar_t wt[256] = {0};
            GetWindowTextW(hw, wt, 256);
            char u8[256] = {0};
            ghost_wide_to_utf8(wt, u8, (int)sizeof(u8));
            RECT wr; GetWindowRect(hw, &wr);
            int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
            size_t pos = (size_t)snprintf(g_rpc.str_out, sizeof(g_rpc.str_out),
                "Window: \"%s\" rect=(%ld,%ld)-(%ld,%ld) size=%dx%d\nRuntime: ghost-desktop (parallel background desktop)\n",
                u8, (long)wr.left, (long)wr.top, (long)wr.right, (long)wr.bottom, ww, wh);

            HWND cv = NULL;
            EnumChildWindows(hw, find_canvas_child, (LPARAM)&cv);
            if (cv) {
                RECT cr;
                if (GetWindowRect(cv, &cr)) {
                    pos += (size_t)snprintf(g_rpc.str_out + pos, sizeof(g_rpc.str_out) - pos,
                        "Content: rect=(%ld,%ld)-(%ld,%ld) size=%ldx%ld center=(%ld,%ld)\n",
                        (long)cr.left, (long)cr.top, (long)cr.right, (long)cr.bottom,
                        (long)(cr.right - cr.left), (long)(cr.bottom - cr.top),
                        (long)((cr.left + cr.right) / 2), (long)((cr.top + cr.bottom) / 2));
                }
            } else if (wcsstr(wt, L"Chrome") != NULL || wcsstr(wt, L"Edge") != NULL) {
                long cl = wr.left + 8, ct = wr.top + 88, cr = wr.right - 8, cb = wr.bottom - 8;
                if (cr - cl > 100 && cb - ct > 100) {
                    pos += (size_t)snprintf(g_rpc.str_out + pos, sizeof(g_rpc.str_out) - pos,
                        "Content: rect=(%ld,%ld)-(%ld,%ld) size=%ldx%ld center=(%ld,%ld)\n",
                        cl, ct, cr, cb, cr - cl, cb - ct, (cl + cr) / 2, (ct + cb) / 2);
                }
            }
            pos += (size_t)snprintf(g_rpc.str_out + pos, sizeof(g_rpc.str_out) - pos, "Controls:\n");
            GhostSnapCtx sctx = { g_rpc.str_out, sizeof(g_rpc.str_out), pos, 0 };
            EnumChildWindows(hw, enum_ghost_controls, (LPARAM)&sctx);
            /* For Chrome / Excalidraw / opaque canvas apps on Ghost Desktop, inject 0-token Windows OCR controls! */
            if (sctx.count <= 2) {
                wchar_t exe_p[MAX_PATH], ocr_p[MAX_PATH];
                DWORD el = GetModuleFileNameW(NULL, exe_p, MAX_PATH);
                if (el > 0 && el < MAX_PATH) {
                    wchar_t *sl = wcsrchr(exe_p, L'\\');
                    if (sl) *sl = L'\0';
                    swprintf_s(ocr_p, MAX_PATH, L"%s\\sb_ocr_ghost.png", exe_p);
                } else {
                    wcscpy_s(ocr_p, MAX_PATH, L"sb_ocr_ghost.png");
                }
                if (ghost_save_window_image(hw, ocr_p, 0) == 0) {
                    SbGhostOcrItem oitems[36];
                    int no = sb_ocr_scan_bmp_file(ocr_p, wr.left, wr.top, oitems, 36);
                    DeleteFileW(ocr_p);
                    for (int oi = 0; oi < no && g_ghost_elem_cnt < 96; oi++) {
                        int id = g_ghost_elem_cnt + 1;
                        g_ghost_elems[g_ghost_elem_cnt].cx = oitems[oi].cx;
                        g_ghost_elems[g_ghost_elem_cnt].cy = oitems[oi].cy;
                        ghost_utf8_to_wide(oitems[oi].text, g_ghost_elems[g_ghost_elem_cnt].name, 48);
                        g_ghost_elem_cnt++;
                        sctx.count++;
                        int m = snprintf(sctx.buf + sctx.pos, sctx.cap - sctx.pos,
                            "  #%d [OCR] \"%s\" @ (%d,%d)\n", id, oitems[oi].text, oitems[oi].cx, oitems[oi].cy);
                        if (m > 0 && sctx.pos + (size_t)m < sctx.cap) sctx.pos += (size_t)m;
                    }
                }
            }
            if (sctx.count == 0) {
                snprintf(g_rpc.str_out + sctx.pos, sizeof(g_rpc.str_out) - sctx.pos, "  (use click/drag/type inside Window/Content rect)\n");
            }
            break;
        }
        case GREQ_CLICK:
            ghost_do_click(g_rpc.a, g_rpc.b, g_rpc.c, g_rpc.d);
            ghost_capture_pip_frame();
            break;
        case GREQ_DRAG:
            ghost_do_drag(g_rpc.a, g_rpc.b, g_rpc.c, g_rpc.d, g_rpc.e);
            ghost_capture_pip_frame();
            break;
        case GREQ_PATH:
        case GREQ_POLY: {
            int32_t xs[32], ys[32];
            int npts = 0;
            const char *pp = g_rpc.str_in;
            while (*pp && npts < 32) {
                while (*pp == ' ' || *pp == '\t' || *pp == ',') pp++;
                if (!*pp) break;
                char *e1 = NULL, *e2 = NULL;
                long vx = strtol(pp, &e1, 10);
                if (e1 == pp) break;
                pp = e1;
                while (*pp == ' ' || *pp == '\t' || *pp == ',') pp++;
                long vy = strtol(pp, &e2, 10);
                if (e2 == pp) break;
                pp = e2;
                xs[npts] = (int32_t)vx;
                ys[npts] = (int32_t)vy;
                npts++;
            }
            ghost_do_poly_pts(xs, ys, npts, g_rpc.kind == GREQ_POLY);
            ghost_capture_pip_frame();
            break;
        }
        case GREQ_ARC: {
            int32_t cx = g_rpc.a, cy = g_rpc.b, rx = g_rpc.c, ry = g_rpc.d, a1 = g_rpc.e, a2 = g_rpc.f;
            if (rx < 1) rx = 1;
            if (ry < 1) ry = 1;
            double span = (double)(a2 - a1);
            if (span == 0.0) span = 360.0;
            int steps = 24;
            int32_t xs[28], ys[28];
            const double d2r = 3.14159265358979323846 / 180.0;
            for (int i = 0; i <= steps; i++) {
                double ang = ((double)a1 + span * ((double)i / (double)steps)) * d2r;
                xs[i] = cx + (int32_t)llround((double)rx * cos(ang));
                ys[i] = cy + (int32_t)llround((double)ry * sin(ang));
            }
            ghost_do_poly_pts(xs, ys, steps + 1, 0);
            ghost_capture_pip_frame();
            break;
        }
        case GREQ_SCROLL: {
            HWND hw = ghost_pick_target();
            if (hw) {
                RECT wr; GetWindowRect(hw, &wr);
                int cx = (wr.left + wr.right) / 2, cy = (wr.top + wr.bottom) / 2;
                POINT sp = { cx, cy };
                HWND target = ghost_deepest_child(hw, sp);
                PostMessageW(target, WM_MOUSEWHEEL, MAKEWPARAM(0, (short)(g_rpc.b * WHEEL_DELTA)), MAKELPARAM(cx, cy));
                Sleep(40);
                ghost_capture_pip_frame();
            }
            break;
        }
        case GREQ_CAPTURE_IMG: {
            HWND hw = ghost_pick_target();
            wchar_t wp[512];
            ghost_utf8_to_wide(g_rpc.str_in, wp, 512);
            g_rpc.rc = ghost_save_window_image(hw, wp, g_rpc.a);
            break;
        }
        case GREQ_TYPE:
            ghost_do_type(g_rpc.str_in);
            Sleep(60);
            ghost_capture_pip_frame();
            break;
        case GREQ_KEY:
            ghost_do_key(g_rpc.str_in);
            Sleep(50);
            ghost_capture_pip_frame();
            break;
        case GREQ_FOCUS: {
            GhostFindCtx ctx;
            memset(&ctx, 0, sizeof(ctx));
            ghost_utf8_to_wide(g_rpc.str_in, ctx.query, 128);
            EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&ctx);
            if (ctx.best) {
                g_ghost_target = ctx.best;
                SetForegroundWindow(ctx.best);
                ghost_capture_pip_frame();
                g_rpc.rc = 0;
            } else {
                g_rpc.rc = -2;
            }
            break;
        }
        case GREQ_WINDOW_ACTION: {
            HWND hw = ghost_pick_target();
            if (!hw) { g_rpc.rc = -2; break; }
            if (_stricmp(g_rpc.str_in, "maximize") == 0)      ShowWindow(hw, SW_MAXIMIZE);
            else if (_stricmp(g_rpc.str_in, "minimize") == 0) ShowWindow(hw, SW_MINIMIZE);
            else if (_stricmp(g_rpc.str_in, "restore") == 0)  ShowWindow(hw, SW_RESTORE);
            else if (_stricmp(g_rpc.str_in, "close") == 0)    PostMessageW(hw, WM_CLOSE, 0, 0);
            else { g_rpc.rc = -3; break; }
            Sleep(120);
            ghost_capture_pip_frame();
            g_rpc.rc = 0;
            break;
        }
        case GREQ_VISUAL_HASH: {
            ghost_capture_pip_frame();
            uint64_t h = 14695981039346656037ULL;
            EnterCriticalSection(&g_fb_cs);
            if (g_fb_bits && g_fb_w > 0 && g_fb_h > 0) {
                int step = 7;
                int total = g_fb_w * g_fb_h;
                for (int i = 0; i < total; i += step) {
                    h ^= (uint64_t)(g_fb_bits[i] & 0x00F8F8F8u);
                    h *= 1099511628211ULL;
                }
            }
            LeaveCriticalSection(&g_fb_cs);
            g_rpc.u64_out = h;
            break;
        }
        case GREQ_CLICK_SWATCH: {
            HWND hw = ghost_pick_target();
            if (!hw) { g_rpc.rc = -2; break; }
            RECT wr;
            if (!GetWindowRect(hw, &wr)) { g_rpc.rc = -2; break; }
            int sw = wr.right - wr.left;
            int sh = wr.bottom - wr.top;
            ghost_scan_ribbon_swatches(hw, sw, sh);
            if (g_ghost_swatch_cnt <= 0) { g_rpc.rc = -3; break; }
            int tr = g_rpc.a, tg = g_rpc.b, tb = g_rpc.c;
            int best = 0;
            int best_d = 0x7FFFFFFF;
            for (int i = 0; i < g_ghost_swatch_cnt; i++) {
                int dr = (int)g_ghost_swatches[i].r - tr;
                int dg = (int)g_ghost_swatches[i].g - tg;
                int db = (int)g_ghost_swatches[i].b - tb;
                int d = dr * dr + dg * dg + db * db;
                if (d < best_d) { best_d = d; best = i; }
            }
            ghost_do_click(wr.left + g_ghost_swatches[best].rx, wr.top + g_ghost_swatches[best].ry, 0, 1);
            Sleep(20);
            g_rpc.rc = 0;
            break;
        }
        case GREQ_ENTER_PREP:
            ensure_return_bar_on_ghost();
            break;
        default:
            break;
    }
}

static DWORD WINAPI ghost_worker_proc(LPVOID unused) {
    (void)unused;
    if (!SetThreadDesktop(g_ghost_desk)) return 1;

    DWORD last_cap = 0;
    MSG msg;
    while (InterlockedCompareExchange(&g_ghost_on, 0, 0) != 0) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (WaitForSingleObject(g_req_evt, 25) == WAIT_OBJECT_0) {
            ResetEvent(g_req_evt);
            if (g_rpc.kind == GREQ_QUIT) {
                SetEvent(g_done_evt);
                break;
            }
            handle_ghost_rpc();
            SetEvent(g_done_evt);
        }
        DWORD now = GetTickCount();
        if (now - last_cap >= 85) {
            ghost_capture_pip_frame();
            last_cap = now;
        }
    }

    if (g_return_bar_hwnd) {
        UnregisterHotKey(g_return_bar_hwnd, 1);
        DestroyWindow(g_return_bar_hwnd);
        g_return_bar_hwnd = NULL;
    }
    if (g_ghost_target && IsWindow(g_ghost_target)) {
        PostMessageW(g_ghost_target, WM_CLOSE, 0, 0);
    }
    for (int i = 0; i < g_ghost_proc_cnt; i++) {
        if (g_ghost_procs[i]) {
            if (WaitForSingleObject(g_ghost_procs[i], 500) != WAIT_OBJECT_0) {
                TerminateProcess(g_ghost_procs[i], 0);
                WaitForSingleObject(g_ghost_procs[i], 600);
            }
            CloseHandle(g_ghost_procs[i]);
            g_ghost_procs[i] = NULL;
        }
    }
    g_ghost_proc_cnt = 0;
    g_ghost_target = NULL;
    return 0;
}

static int ghost_call_rpc(GhostReqKind kind) {
    if (InterlockedCompareExchange(&g_ghost_on, 0, 0) == 0 || !g_req_evt || !g_done_evt) return -1;
    g_rpc.kind = kind;
    ResetEvent(g_done_evt);
    SetEvent(g_req_evt);
    if (WaitForSingleObject(g_done_evt, 8000) != WAIT_OBJECT_0) return -2;
    return g_rpc.rc;
}

/* ---------- Live Floating Glass Ghost Portal (PiP Window on Main Desktop) ---------- */

static void pip_ini_path(wchar_t *out, size_t cap) {
    out[0] = L'\0';
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) { out[0] = L'\0'; return; }
    wchar_t *sl = wcsrchr(out, L'\\');
    if (sl) sl[1] = L'\0';
    wcscat_s(out, cap, L"skyblood-ghost.ini");
}

static void pip_save_prefs(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    wchar_t ini[MAX_PATH];
    pip_ini_path(ini, MAX_PATH);
    if (!ini[0]) return;
    wchar_t buf[32];
    if (!g_pip_collapsed) {
        RECT r;
        if (GetWindowRect(hwnd, &r) && (r.right - r.left) >= 240 && (r.bottom - r.top) >= 160) {
            swprintf_s(buf, 32, L"%ld", (long)r.left);              WritePrivateProfileStringW(L"portal", L"x", buf, ini);
            swprintf_s(buf, 32, L"%ld", (long)r.top);               WritePrivateProfileStringW(L"portal", L"y", buf, ini);
            swprintf_s(buf, 32, L"%ld", (long)(r.right - r.left));  WritePrivateProfileStringW(L"portal", L"w", buf, ini);
            swprintf_s(buf, 32, L"%ld", (long)(r.bottom - r.top));  WritePrivateProfileStringW(L"portal", L"h", buf, ini);
        }
    }
    swprintf_s(buf, 32, L"%d", g_pip_size_idx);  WritePrivateProfileStringW(L"portal", L"size_idx", buf, ini);
    swprintf_s(buf, 32, L"%d", g_pip_alpha_pct); WritePrivateProfileStringW(L"portal", L"alpha", buf, ini);
}

static void pip_apply_alpha(HWND hwnd) {
    if (!hwnd) return;
    if (g_pip_alpha_pct < 30) g_pip_alpha_pct = 30;
    if (g_pip_alpha_pct > 100) g_pip_alpha_pct = 100;
    BYTE a = (BYTE)((g_pip_alpha_pct * 255) / 100);
    SetLayeredWindowAttributes(hwnd, 0, a, LWA_ALPHA);
}

static void pip_enter_fullscreen(void) {
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_ENTER_PREP);
    LeaveCriticalSection(&g_rpc_cs);
    if (g_ghost_desk) SwitchDesktop(g_ghost_desk);
}

static void pip_toggle_collapse(HWND hwnd) {
    if (!hwnd) return;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (!g_pip_collapsed) {
        GetWindowRect(hwnd, &g_pip_saved_rect);
        g_pip_collapsed = 1;
        int ty = g_pip_saved_rect.top;
        if (ty < wa.top + 8) ty = wa.top + 8;
        if (ty + GHOST_TAB_H > wa.bottom - 8) ty = wa.bottom - GHOST_TAB_H - 8;
        int tx = wa.right - GHOST_TAB_W - 8;
        SetWindowPos(hwnd, HWND_TOPMOST, tx, ty, GHOST_TAB_W, GHOST_TAB_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        g_pip_collapsed = 0;
        int fw = g_pip_saved_rect.right - g_pip_saved_rect.left;
        int fh = g_pip_saved_rect.bottom - g_pip_saved_rect.top;
        if (fw < 280 || fh < 190) { fw = 500; fh = 332; }
        int fx = g_pip_saved_rect.left;
        int fy = g_pip_saved_rect.top;
        if (fx + fw > wa.right) fx = wa.right - fw - 14;
        if (fy + fh > wa.bottom) fy = wa.bottom - fh - 14;
        if (fx < wa.left) fx = wa.left + 8;
        if (fy < wa.top) fy = wa.top + 8;
        SetWindowPos(hwnd, HWND_TOPMOST, fx, fy, fw, fh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static void pip_cycle_size(HWND hwnd) {
    static const int kW[3] = { 360, 500, 720 };
    static const int kH[3] = { 242, 332, 472 };
    g_pip_size_idx = (g_pip_size_idx + 1) % 3;
    int nw = kW[g_pip_size_idx];
    int nh = kH[g_pip_size_idx];
    RECT wr, wa;
    GetWindowRect(hwnd, &wr);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    /* Keep bottom-right corner anchored nicely when resizing */
    int nx = wr.right - nw;
    int ny = wr.bottom - nh;
    if (nx < wa.left + 8) nx = wa.left + 8;
    if (ny < wa.top + 8) ny = wa.top + 8;
    if (nx + nw > wa.right - 8) nx = wa.right - nw - 8;
    if (ny + nh > wa.bottom - 8) ny = wa.bottom - nh - 8;
    SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, nw, nh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void pip_cycle_alpha(HWND hwnd) {
    if (g_pip_alpha_pct > 86) g_pip_alpha_pct = 82;
    else if (g_pip_alpha_pct > 65) g_pip_alpha_pct = 60;
    else if (g_pip_alpha_pct > 42) g_pip_alpha_pct = 38;
    else g_pip_alpha_pct = 100;
    pip_apply_alpha(hwnd);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void draw_mini_pill(HDC hdc, RECT r, const wchar_t *txt, COLORREF bg, COLORREF bd, COLORREF fg) {
    HBRUSH br = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, bd);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, 7, 7);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
    SetTextColor(hdc, fg);
    DrawTextW(hdc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void sb_ghost_set_context(const wchar_t *model, const wchar_t *prompt) {
    ghost_cs_ensure();
    EnterCriticalSection(&g_fb_cs);
    if (model && model[0]) wcsncpy_s(g_ghost_model, 80, model, _TRUNCATE);
    if (prompt) wcsncpy_s(g_ghost_prompt, 140, prompt, _TRUNCATE);
    LeaveCriticalSection(&g_fb_cs);
    if (g_pip_hwnd && IsWindow(g_pip_hwnd)) InvalidateRect(g_pip_hwnd, NULL, FALSE);
}

void sb_ghost_set_svg_progress(int shape_num) {
    ghost_cs_ensure();
    EnterCriticalSection(&g_fb_cs);
    if (g_ghost_prompt[0]) {
        swprintf_s(g_ghost_status, 256, L"%.48s, drawing in Paint: %.110s (shape %d)", g_ghost_model, g_ghost_prompt, shape_num);
    } else {
        swprintf_s(g_ghost_status, 256, L"%.48s, drawing in Paint (shape %d)", g_ghost_model, shape_num);
    }
    g_ghost_status_state = 2;
    LeaveCriticalSection(&g_fb_cs);
    if (g_pip_hwnd && IsWindow(g_pip_hwnd)) InvalidateRect(g_pip_hwnd, NULL, FALSE);
}

void sb_ghost_set_status(const wchar_t *text, int state) {
    ghost_cs_ensure();
    EnterCriticalSection(&g_fb_cs);
    if (text && text[0]) {
        wcsncpy_s(g_ghost_status, 256, text, _TRUNCATE);
    } else {
        g_ghost_status[0] = L'\0';
    }
    g_ghost_status_state = state;
    LeaveCriticalSection(&g_fb_cs);
    if (g_pip_hwnd && IsWindow(g_pip_hwnd)) {
        InvalidateRect(g_pip_hwnd, NULL, FALSE);
    }
}

static COLORREF ghost_state_dot_color(int state) {
    if (state == 2) return RGB(52, 211, 153);  /* emerald: acting */
    if (state == 3) return RGB(248, 113, 113); /* crimson: error */
    if (state == 4) return RGB(251, 191, 36);  /* gold: thinking/reasoning */
    if (state == 1) return RGB(56, 189, 248);  /* sky-blue: waiting/planning */
    return RGB(34, 211, 238);                  /* cyan: idle */
}

static COLORREF ghost_state_text_color(int state) {
    if (state == 2) return RGB(167, 243, 208); /* soft emerald */
    if (state == 3) return RGB(254, 202, 202); /* soft crimson */
    if (state == 4) return RGB(254, 240, 138); /* soft gold */
    if (state == 1) return RGB(224, 242, 254); /* crisp sky-white */
    return RGB(186, 230, 253);                 /* calm cyan-white */
}

static LRESULT CALLBACK pip_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_GETMINMAXINFO) {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        if (!g_pip_collapsed) {
            mmi->ptMinTrackSize.x = 280;
            mmi->ptMinTrackSize.y = 190;
            mmi->ptMaxTrackSize.x = 1200;
            mmi->ptMaxTrackSize.y = 780;
        }
        return 0;
    }
    if (msg == WM_NCHITTEST) {
        RECT rc; GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
        POINT pt = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        if (g_pip_collapsed) return HTCLIENT;
        /* Bottom-right corner drag-resize handle (16x16) */
        if (pt.x >= cw - 16 && pt.y >= ch - 16) return HTBOTTOMRIGHT;
        /* Draggable title bar to the left of the 4 header pills (142px cluster) */
        if (pt.y < GHOST_HDR_H && pt.x < cw - 144) return HTCAPTION;
        return HTCLIENT;
    }
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) {
        SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND));
        return TRUE;
    }
    if (msg == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        g_pip_alpha_pct += (delta > 0) ? 10 : -10;
        pip_apply_alpha(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc; GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
        int x = (int)(short)LOWORD(lp);
        int y = (int)(short)HIWORD(lp);
        if (g_pip_collapsed) {
            /* Right side of collapsed tab [x] closes; rest expands cleanly */
            if (x >= cw - 24) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            } else {
                pip_toggle_collapse(hwnd);
            }
            return 0;
        }
        if (y < GHOST_HDR_H) {
            /* Right-aligned pills: [S/M/L] [100%] [-] [x] */
            int x_close = cw - 30;
            int x_tab   = x_close - 28;
            int x_alpha = x_tab - 46;
            int x_size  = x_alpha - 32;
            if (x >= x_close) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            } else if (x >= x_tab) {
                pip_toggle_collapse(hwnd);
            } else if (x >= x_alpha) {
                pip_cycle_alpha(hwnd);
            } else if (x >= x_size) {
                pip_cycle_size(hwnd);
            }
            return 0;
        }
        /* Click anywhere inside the live Ghost preview -> jump into full-screen Ghost Desktop! */
        if (x < cw - 16 || y < ch - 16) {
            pip_enter_fullscreen();
        }
        return 0;
    }
    if (msg == WM_TIMER && wp == GHOST_TIMER_PIP) {
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left, ch = rc.bottom - rc.top;

        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, cw, ch);
        HGDIOBJ old = SelectObject(mem, bmp);

        HFONT fnt = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HFONT fnt_sm = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HGDIOBJ of = SelectObject(mem, fnt);
        SetBkMode(mem, TRANSPARENT);

        if (g_pip_collapsed) {
            /* Sleek collapsed edge tab: [● GHOST ⤢  ×] */
            HBRUSH br_t = CreateSolidBrush(RGB(14, 22, 40));
            FillRect(mem, &rc, br_t);
            DeleteObject(br_t);

            EnterCriticalSection(&g_fb_cs);
            int st_col = g_ghost_status_state;
            LeaveCriticalSection(&g_fb_cs);
            HBRUSH br_d = CreateSolidBrush(ghost_state_dot_color(st_col));
            HGDIOBJ ob = SelectObject(mem, br_d);
            HGDIOBJ op = SelectObject(mem, GetStockObject(NULL_PEN));
            Ellipse(mem, 10, (ch - 9) / 2, 19, (ch + 9) / 2);
            SelectObject(mem, ob); SelectObject(mem, op);
            DeleteObject(br_d);

            SetTextColor(mem, RGB(224, 242, 254));
            RECT rt = { 24, 0, cw - 24, ch };
            DrawTextW(mem, L"GHOST \x2922", -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SetTextColor(mem, RGB(248, 113, 113));
            RECT rx = { cw - 24, 0, cw - 4, ch };
            DrawTextW(mem, L"\x00D7", -1, &rx, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            HPEN rim = CreatePen(PS_SOLID, 2, RGB(56, 189, 248));
            op = SelectObject(mem, rim);
            ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
            Rectangle(mem, 1, 1, cw - 1, ch - 1);
            SelectObject(mem, ob); SelectObject(mem, op);
            DeleteObject(rim);
        } else {
            /* Header bar */
            RECT hdr = { 0, 0, cw, GHOST_HDR_H };
            HBRUSH br_h = CreateSolidBrush(RGB(14, 20, 36));
            FillRect(mem, &hdr, br_h);
            DeleteObject(br_h);

            /* Live glowing dot + human-readable title bar status */
            wchar_t title_line[288];
            int st_now = 0;
            EnterCriticalSection(&g_fb_cs);
            st_now = g_ghost_status_state;
            if (g_ghost_status[0]) {
                wcsncpy_s(title_line, 288, g_ghost_status, _TRUNCATE);
            } else {
                swprintf_s(title_line, 288, L"%.64s -IDLE-  \x00B7  %.70s", g_ghost_model, g_fb_title);
            }

            HBRUSH br_dot = CreateSolidBrush(ghost_state_dot_color(st_now));
            HGDIOBJ ob = SelectObject(mem, br_dot);
            HGDIOBJ op = SelectObject(mem, GetStockObject(NULL_PEN));
            Ellipse(mem, 10, 11, 19, 20);
            SelectObject(mem, ob); SelectObject(mem, op);
            DeleteObject(br_dot);

            SetTextColor(mem, ghost_state_text_color(st_now));
            RECT rt = { 24, 0, cw - 146, GHOST_HDR_H };
            DrawTextW(mem, title_line, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Header control pills: [S/M/L] [100%] [-] [x] */
            int x_close = cw - 30;
            int x_tab   = x_close - 28;
            int x_alpha = x_tab - 46;
            int x_size  = x_alpha - 32;

            SelectObject(mem, fnt_sm);
            const wchar_t *sz_lbl = (g_pip_size_idx == 0) ? L"S" : ((g_pip_size_idx == 2) ? L"L" : L"M");
            RECT r_sz = { x_size, 5, x_size + 28, GHOST_HDR_H - 5 };
            draw_mini_pill(mem, r_sz, sz_lbl, RGB(24, 36, 62), RGB(62, 92, 138), RGB(224, 242, 254));

            wchar_t al_lbl[16];
            swprintf_s(al_lbl, 16, L"%d%%", g_pip_alpha_pct);
            RECT r_al = { x_alpha, 5, x_alpha + 42, GHOST_HDR_H - 5 };
            draw_mini_pill(mem, r_al, al_lbl, RGB(24, 36, 62), RGB(62, 92, 138), RGB(186, 230, 253));

            RECT r_tb = { x_tab, 5, x_tab + 24, GHOST_HDR_H - 5 };
            draw_mini_pill(mem, r_tb, L"\x2013", RGB(24, 36, 62), RGB(62, 92, 138), RGB(224, 242, 254));

            RECT r_x = { x_close, 5, cw - 6, GHOST_HDR_H - 5 };
            draw_mini_pill(mem, r_x, L"\x00D7", RGB(52, 22, 32), RGB(165, 58, 72), RGB(254, 202, 202));

            /* Blit live Ghost framebuffer below header */
            if (g_fb_bits && g_fb_w > 0 && g_fb_h > 0) {
                BITMAPINFO bi;
                memset(&bi, 0, sizeof(bi));
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = g_fb_w;
                bi.bmiHeader.biHeight = -g_fb_h;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                SetStretchBltMode(mem, HALFTONE);
                SetBrushOrgEx(mem, 0, 0, NULL);
                StretchDIBits(mem, 1, GHOST_HDR_H + 1, cw - 2, ch - GHOST_HDR_H - 2,
                              0, 0, g_fb_w, g_fb_h, g_fb_bits, &bi, DIB_RGB_COLORS, SRCCOPY);
            }
            LeaveCriticalSection(&g_fb_cs);

            /* Subtle bottom-left "Click to enter" badge */
            RECT r_hint = { 8, ch - 24, 152, ch - 6 };
            draw_mini_pill(mem, r_hint, L"\x2922 Click to enter Ghost", RGB(14, 22, 38), RGB(56, 189, 248), RGB(186, 230, 253));

            /* Bottom-right diagonal resize grip lines */
            HPEN gpen = CreatePen(PS_SOLID, 1, RGB(125, 211, 252));
            op = SelectObject(mem, gpen);
            MoveToEx(mem, cw - 13, ch - 3, NULL); LineTo(mem, cw - 3, ch - 13);
            MoveToEx(mem, cw - 9,  ch - 3, NULL); LineTo(mem, cw - 3, ch - 9);
            MoveToEx(mem, cw - 5,  ch - 3, NULL); LineTo(mem, cw - 3, ch - 5);
            SelectObject(mem, op);
            DeleteObject(gpen);

            /* Luminous cyan glass rim */
            HPEN rim = CreatePen(PS_SOLID, 2, RGB(56, 189, 248));
            op = SelectObject(mem, rim);
            ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
            Rectangle(mem, 1, 1, cw - 1, ch - 1);
            SelectObject(mem, ob); SelectObject(mem, op);
            DeleteObject(rim);
        }

        SelectObject(mem, of);
        DeleteObject(fnt);
        DeleteObject(fnt_sm);
        BitBlt(hdc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_EXITSIZEMOVE) {
        pip_save_prefs(hwnd);
        return 0;
    }
    if (msg == WM_CLOSE) {
        pip_save_prefs(hwnd);
        KillTimer(hwnd, GHOST_TIMER_PIP);
        DestroyWindow(hwnd);
        g_pip_hwnd = NULL;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI pip_thread_proc(LPVOID unused) {
    (void)unused;
    g_pip_collapsed = 0;

    wchar_t ini[MAX_PATH];
    pip_ini_path(ini, MAX_PATH);
    int saved_idx   = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"size_idx", 1, ini) : 1;
    int saved_alpha = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"alpha", 100, ini) : 100;
    if (saved_idx < 0 || saved_idx > 2) saved_idx = 1;
    if (saved_alpha < 30 || saved_alpha > 100) saved_alpha = 100;
    g_pip_size_idx = saved_idx;
    g_pip_alpha_pct = saved_alpha;

    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = pip_wnd_proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"SkyBloodGhostPortal";
    RegisterClassExW(&wc);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int init_w = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"w", 500, ini) : 500;
    int init_h = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"h", 332, ini) : 332;
    if (init_w < 240) init_w = 240;
    if (init_h < 160) init_h = 160;
    int max_w = (int)(wa.right - wa.left);
    int max_h = (int)(wa.bottom - wa.top);
    if (init_w > max_w) init_w = max_w;
    if (init_h > max_h) init_h = max_h;
    int def_x = (int)wa.right - init_w - 18;
    int def_y = (int)wa.bottom - init_h - 96;
    int px = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"x", def_x, ini) : def_x;
    int py = ini[0] ? (int)GetPrivateProfileIntW(L"portal", L"y", def_y, ini) : def_y;
    if (px < (int)wa.left) px = (int)wa.left;
    if (py < (int)wa.top) py = (int)wa.top;
    if (px + init_w > (int)wa.right) px = (int)wa.right - init_w;
    if (py + init_h > (int)wa.bottom) py = (int)wa.bottom - init_h;

    g_pip_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"SkyBloodGhostPortal", L"SkyBlood Ghost Portal",
        WS_POPUP | WS_VISIBLE,
        px, py, init_w, init_h, NULL, NULL, hi, NULL);
    if (!g_pip_hwnd) return 1;

    pip_apply_alpha(g_pip_hwnd);
    int corner = 2;
    DwmSetWindowAttribute(g_pip_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetTimer(g_pip_hwnd, GHOST_TIMER_PIP, 80, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    /* If user closed the Portal [x], turn Ghost Mode off cleanly */
    if (InterlockedCompareExchange(&g_ghost_on, 0, 0) != 0) {
        InterlockedExchange(&g_ghost_on, 0);
        if (g_req_evt) SetEvent(g_req_evt);
    }
    return 0;
}

/* ---------- Public C / FFI Entry Points ---------- */

int32_t sb_win_ghost_active(void) {
    return (InterlockedCompareExchange(&g_ghost_on, 0, 0) != 0) ? 1 : 0;
}

void sb_ghost_shutdown(void) {
    if (!g_cs_init) return;
    if (g_orig_desk) SwitchDesktop(g_orig_desk);
    if (InterlockedExchange(&g_ghost_on, 0) == 0 && !g_worker_thread && !g_ghost_desk) return;

    if (g_pip_hwnd && IsWindow(g_pip_hwnd)) {
        PostMessageW(g_pip_hwnd, WM_CLOSE, 0, 0);
    }
    if (g_pip_thread) {
        WaitForSingleObject(g_pip_thread, 1500);
        CloseHandle(g_pip_thread);
        g_pip_thread = NULL;
    }
    if (g_worker_thread) {
        if (g_req_evt) {
            g_rpc.kind = GREQ_QUIT;
            SetEvent(g_req_evt);
        }
        WaitForSingleObject(g_worker_thread, 2500);
        CloseHandle(g_worker_thread);
        g_worker_thread = NULL;
    }
    if (g_req_evt)  { CloseHandle(g_req_evt);  g_req_evt = NULL; }
    if (g_done_evt) { CloseHandle(g_done_evt); g_done_evt = NULL; }
    if (g_ghost_desk) { CloseDesktop(g_ghost_desk); g_ghost_desk = NULL; }

    EnterCriticalSection(&g_fb_cs);
    free(g_fb_bits);
    g_fb_bits = NULL;
    g_fb_w = 0; g_fb_h = 0;
    LeaveCriticalSection(&g_fb_cs);
}

int32_t sb_win_ghost_set(int32_t enable) {
    ghost_cs_ensure();
    if (!enable) {
        sb_ghost_shutdown();
        return 0;
    }
    if (InterlockedCompareExchange(&g_ghost_on, 0, 0) != 0) return 1;

    g_orig_desk = GetThreadDesktop(GetCurrentThreadId());
    g_ghost_desk = CreateDesktopW(L"SkyBloodGhost", NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!g_ghost_desk) return -1;

    g_req_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_done_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_req_evt || !g_done_evt) {
        sb_ghost_shutdown();
        return -2;
    }

    InterlockedExchange(&g_ghost_on, 1);
    g_worker_thread = CreateThread(NULL, 0, ghost_worker_proc, NULL, 0, NULL);
    if (!g_worker_thread) {
        sb_ghost_shutdown();
        return -3;
    }
    g_pip_thread = CreateThread(NULL, 0, pip_thread_proc, NULL, 0, NULL);
    Sleep(120);
    return 1;
}

/* Bridge forwarding helpers called by win32_bridge.c when sb_win_ghost_active() == 1 */

int32_t sb_ghost_open_app(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n);
    g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_OPEN_APP);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

uint64_t sb_ghost_active_window(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_ACTIVE_TITLE);
    size_t n = strlen(g_rpc.str_out);
    if (n > (size_t)cap) n = (size_t)cap;
    memcpy(buf, g_rpc.str_out, n);
    LeaveCriticalSection(&g_rpc_cs);
    return (uint64_t)n;
}

uint64_t sb_ghost_list_windows(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_LIST_WINDOWS);
    size_t n = strlen(g_rpc.str_out);
    if (n > (size_t)cap) n = (size_t)cap;
    memcpy(buf, g_rpc.str_out, n);
    LeaveCriticalSection(&g_rpc_cs);
    return (uint64_t)n;
}

uint64_t sb_ghost_ui_snapshot(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_UI_SNAPSHOT);
    size_t n = strlen(g_rpc.str_out);
    if (n >= (size_t)cap) n = (size_t)cap - 1;
    memcpy(buf, g_rpc.str_out, n);
    buf[n] = '\0';
    LeaveCriticalSection(&g_rpc_cs);
    return (uint64_t)n;
}

int32_t sb_ghost_click(int32_t x, int32_t y, int32_t btn, int32_t count) {
    EnterCriticalSection(&g_rpc_cs);
    g_rpc.a = x; g_rpc.b = y; g_rpc.c = btn; g_rpc.d = count;
    int rc = ghost_call_rpc(GREQ_CLICK);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_click_element(int32_t id, int32_t btn, int32_t count) {
    if (id < 1 || id > g_ghost_elem_cnt) return -1;
    return sb_ghost_click(g_ghost_elems[id - 1].cx, g_ghost_elems[id - 1].cy, btn, count);
}

int32_t sb_ghost_click_label(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    char u8[128];
    size_t n = (len < sizeof(u8) - 1) ? (size_t)len : (sizeof(u8) - 1);
    memcpy(u8, ptr, n); u8[n] = '\0';
    wchar_t wl[128];
    if (ghost_utf8_to_wide(u8, wl, 128) <= 0) return -1;
    for (int i = 0; i < g_ghost_elem_cnt; i++) {
        if (_wcsicmp(g_ghost_elems[i].name, wl) == 0) {
            return sb_ghost_click(g_ghost_elems[i].cx, g_ghost_elems[i].cy, 0, 1);
        }
    }
    return -2;
}

int32_t sb_ghost_drag(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t steps) {
    EnterCriticalSection(&g_rpc_cs);
    g_rpc.a = x1; g_rpc.b = y1; g_rpc.c = x2; g_rpc.d = y2; g_rpc.e = steps;
    int rc = ghost_call_rpc(GREQ_DRAG);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_path_str(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n); g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_PATH);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_poly_str(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n); g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_POLY);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_arc(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t a1, int32_t a2) {
    EnterCriticalSection(&g_rpc_cs);
    g_rpc.a = cx; g_rpc.b = cy; g_rpc.c = rx; g_rpc.d = ry; g_rpc.e = a1; g_rpc.f = a2;
    int rc = ghost_call_rpc(GREQ_ARC);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_scroll(int32_t dx, int32_t dy) {
    EnterCriticalSection(&g_rpc_cs);
    g_rpc.a = dx; g_rpc.b = dy;
    int rc = ghost_call_rpc(GREQ_SCROLL);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_capture_png(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge) {
    if (!path_ptr || path_len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (path_len < sizeof(g_rpc.str_in) - 1) ? (size_t)path_len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, path_ptr, n); g_rpc.str_in[n] = '\0';
    g_rpc.a = max_edge;
    int rc = ghost_call_rpc(GREQ_CAPTURE_IMG);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_type(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n);
    g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_TYPE);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_key(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n);
    g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_KEY);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_focus(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n);
    g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_FOCUS);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

int32_t sb_ghost_window_action(const uint8_t *ptr, uint64_t len) {
    if (!ptr || len == 0) return -1;
    EnterCriticalSection(&g_rpc_cs);
    size_t n = (len < sizeof(g_rpc.str_in) - 1) ? (size_t)len : (sizeof(g_rpc.str_in) - 1);
    memcpy(g_rpc.str_in, ptr, n);
    g_rpc.str_in[n] = '\0';
    int rc = ghost_call_rpc(GREQ_WINDOW_ACTION);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}

uint64_t sb_ghost_visual_hash(void) {
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_VISUAL_HASH);
    uint64_t h = g_rpc.u64_out;
    LeaveCriticalSection(&g_rpc_cs);
    return h;
}

int32_t sb_ghost_click_swatch(uint8_t r, uint8_t g, uint8_t b) {
    EnterCriticalSection(&g_rpc_cs);
    g_rpc.a = (int32_t)r; g_rpc.b = (int32_t)g; g_rpc.c = (int32_t)b;
    int rc = ghost_call_rpc(GREQ_CLICK_SWATCH);
    LeaveCriticalSection(&g_rpc_cs);
    return rc;
}
