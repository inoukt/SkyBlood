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
    GREQ_TYPE,
    GREQ_KEY,
    GREQ_FOCUS,
    GREQ_VISUAL_HASH,
    GREQ_CAPTURE_BMP,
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
static int     g_vcur_x           = -1;
static int     g_vcur_y           = -1;
static DWORD   g_vcur_pulse_ms    = 0;
static HWND    g_pip_hwnd         = NULL;
static HWND    g_return_bar_hwnd  = NULL;

/* Cached Ghost UI snapshot elements for `#N` clicking */
typedef struct {
    int32_t cx, cy;
    wchar_t name[48];
} GhostElem;
static GhostElem g_ghost_elems[96];
static int       g_ghost_elem_cnt = 0;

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
    DWORD want_pid;
    wchar_t query[128];
} GhostFindCtx;

static BOOL CALLBACK enum_ghost_top_win(HWND h, LPARAM lp) {
    GhostFindCtx *ctx = (GhostFindCtx *)lp;
    if (!IsWindowVisible(h) || IsIconic(h) || is_return_bar(h)) return TRUE;
    RECT r;
    if (!GetWindowRect(h, &r)) return TRUE;
    if (r.right - r.left < 100 || r.bottom - r.top < 80) return TRUE;
    wchar_t t[128] = {0};
    if (GetWindowTextW(h, t, 128) <= 0) return TRUE;
    if (ctx->want_pid != 0) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == ctx->want_pid) {
            ctx->best = h;
            return FALSE;
        }
        return TRUE;
    }
    if (ctx->query[0]) {
        /* Case-insensitive substring search */
        size_t ql = wcslen(ctx->query), tl = wcslen(t);
        if (tl >= ql) {
            for (size_t i = 0; i <= tl - ql; i++) {
                if (_wcsnicmp(t + i, ctx->query, ql) == 0) {
                    ctx->best = h;
                    return FALSE;
                }
            }
        }
        return TRUE;
    }
    ctx->best = h;
    return FALSE;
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

    int dw = GHOST_PIP_W - 2;
    int dh = GHOST_PIP_H - GHOST_HDR_H - 2;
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

/* Map friendly app aliases -> launchable Windows executables inside Ghost Desktop */
static void resolve_ghost_app_cmd(const wchar_t *name, wchar_t *out, size_t cap) {
    if (_wcsicmp(name, L"paint") == 0 || _wcsicmp(name, L"mspaint") == 0 || _wcsicmp(name, L"ms paint") == 0) {
        wcscpy_s(out, cap, L"mspaint.exe");
    } else if (_wcsicmp(name, L"notepad") == 0 || _wcsicmp(name, L"bloc-notes") == 0) {
        wcscpy_s(out, cap, L"notepad.exe");
    } else if (_wcsicmp(name, L"calc") == 0 || _wcsicmp(name, L"calculator") == 0 || _wcsicmp(name, L"calculatrice") == 0) {
        wcscpy_s(out, cap, L"calc.exe");
    } else if (_wcsicmp(name, L"wordpad") == 0) {
        wcscpy_s(out, cap, L"write.exe");
    } else if (_wcsicmp(name, L"cmd") == 0 || _wcsicmp(name, L"terminal") == 0) {
        wcscpy_s(out, cap, L"cmd.exe");
    } else if (_wcsicmp(name, L"explorer") == 0 || _wcsicmp(name, L"files") == 0) {
        wcscpy_s(out, cap, L"explorer.exe");
    } else {
        wcsncpy_s(out, cap, name, _TRUNCATE);
    }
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
    if (strcmp(low, "enter") == 0 || strcmp(low, "return") == 0) {
        PostMessageW(target, WM_KEYDOWN, VK_RETURN, 0);
        PostMessageW(target, WM_CHAR, L'\r', 1);
        PostMessageW(target, WM_KEYUP, VK_RETURN, 0);
        return;
    }
    if (strcmp(low, "tab") == 0) { PostMessageW(target, WM_KEYDOWN, VK_TAB, 0); PostMessageW(target, WM_KEYUP, VK_TAB, 0); return; }
    if (strcmp(low, "esc") == 0 || strcmp(low, "escape") == 0) { PostMessageW(target, WM_KEYDOWN, VK_ESCAPE, 0); PostMessageW(target, WM_KEYUP, VK_ESCAPE, 0); return; }
    if (strcmp(low, "backspace") == 0) { PostMessageW(target, WM_KEYDOWN, VK_BACK, 0); PostMessageW(target, WM_KEYUP, VK_BACK, 0); return; }
    if (strcmp(low, "delete") == 0 || strcmp(low, "del") == 0) { PostMessageW(target, WM_KEYDOWN, VK_DELETE, 0); PostMessageW(target, WM_KEYUP, VK_DELETE, 0); return; }
}

static void handle_ghost_rpc(void) {
    g_rpc.rc = 0;
    g_rpc.str_out[0] = '\0';
    g_rpc.u64_out = 0;

    switch (g_rpc.kind) {
        case GREQ_OPEN_APP: {
            wchar_t wname[256], wcmd[512];
            ghost_utf8_to_wide(g_rpc.str_in, wname, 256);
            resolve_ghost_app_cmd(wname, wcmd, 512);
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
            for (int i = 0; i < 40 && !found_new; i++) {
                Sleep(100);
                GhostFindCtx fctx;
                memset(&fctx, 0, sizeof(fctx));
                fctx.want_pid = launched_pid;
                EnumDesktopWindows(g_ghost_desk, enum_ghost_top_win, (LPARAM)&fctx);
                found_new = fctx.best;
            }
            if (found_new) {
                g_ghost_target = found_new;
                ShowWindow(g_ghost_target, SW_SHOWNORMAL);
                SetForegroundWindow(g_ghost_target);
                Sleep(300);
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
            if (!g_rpc.str_out[0]) strcpy(g_rpc.str_out, "Ghost Desktop (empty)");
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
                strcpy(g_rpc.str_out, "  (no open windows on Ghost Desktop)\n");
            }
            break;
        }
        case GREQ_UI_SNAPSHOT: {
            g_ghost_elem_cnt = 0;
            HWND hw = ghost_pick_target();
            if (!hw) {
                strcpy(g_rpc.str_out, "Window: \"Ghost Desktop (empty)\" rect=(0,0)-(1280,720) size=1280x720\nRuntime: ghost-desktop\nControls:\n  (open an app first, e.g. `open notepad` or `open paint`)\n");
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
            }
            pos += (size_t)snprintf(g_rpc.str_out + pos, sizeof(g_rpc.str_out) - pos, "Controls:\n");
            GhostSnapCtx sctx = { g_rpc.str_out, sizeof(g_rpc.str_out), pos, 0 };
            EnumChildWindows(hw, enum_ghost_controls, (LPARAM)&sctx);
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
    for (int i = 0; i < g_ghost_proc_cnt; i++) {
        if (g_ghost_procs[i]) {
            TerminateProcess(g_ghost_procs[i], 0);
            WaitForSingleObject(g_ghost_procs[i], 800);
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

static LRESULT CALLBACK pip_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) {
        POINT pt = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        if (pt.y < GHOST_HDR_H && pt.x < GHOST_PIP_W - 104) return HTCAPTION;
        return HTCLIENT;
    }
    if (msg == WM_LBUTTONDOWN) {
        int x = (int)(short)LOWORD(lp);
        int y = (int)(short)HIWORD(lp);
        if (y < GHOST_HDR_H) {
            if (x >= GHOST_PIP_W - 32) {
                /* Close button [x] turns Ghost Mode off */
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (x >= GHOST_PIP_W - 100 && x < GHOST_PIP_W - 36) {
                /* [Enter] button jumps into Ghost Desktop (with Return Bar + F12 exit) */
                EnterCriticalSection(&g_rpc_cs);
                ghost_call_rpc(GREQ_ENTER_PREP);
                LeaveCriticalSection(&g_rpc_cs);
                if (g_ghost_desk) SwitchDesktop(g_ghost_desk);
                return 0;
            }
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

        /* Header bar */
        RECT hdr = { 0, 0, cw, GHOST_HDR_H };
        HBRUSH br_h = CreateSolidBrush(RGB(14, 20, 36));
        FillRect(mem, &hdr, br_h);
        DeleteObject(br_h);

        /* Live glowing dot */
        HBRUSH br_dot = CreateSolidBrush(RGB(34, 211, 238));
        HGDIOBJ ob = SelectObject(mem, br_dot);
        HGDIOBJ op = SelectObject(mem, GetStockObject(NULL_PEN));
        Ellipse(mem, 10, 11, 19, 20);
        SelectObject(mem, ob); SelectObject(mem, op);
        DeleteObject(br_dot);

        HFONT fnt = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HGDIOBJ of = SelectObject(mem, fnt);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(186, 230, 253));

        wchar_t title_line[160];
        EnterCriticalSection(&g_fb_cs);
        swprintf_s(title_line, 160, L"GHOST PORTAL  \x00B7  %.80s", g_fb_title);
        RECT rt = { 24, 0, cw - 108, GHOST_HDR_H };
        DrawTextW(mem, title_line, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        /* [Enter] & [x] mini pills */
        RECT r_ent = { cw - 98, 5, cw - 36, GHOST_HDR_H - 5 };
        HBRUSH br_e = CreateSolidBrush(RGB(26, 42, 74));
        HPEN pen_e = CreatePen(PS_SOLID, 1, RGB(56, 189, 248));
        ob = SelectObject(mem, br_e); op = SelectObject(mem, pen_e);
        RoundRect(mem, r_ent.left, r_ent.top, r_ent.right, r_ent.bottom, 8, 8);
        SelectObject(mem, ob); SelectObject(mem, op);
        DeleteObject(br_e); DeleteObject(pen_e);
        SetTextColor(mem, RGB(224, 242, 254));
        DrawTextW(mem, L"Enter", -1, &r_ent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        RECT r_x = { cw - 30, 5, cw - 8, GHOST_HDR_H - 5 };
        SetTextColor(mem, RGB(248, 113, 113));
        DrawTextW(mem, L"\x00D7", -1, &r_x, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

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
            StretchDIBits(mem, 1, GHOST_HDR_H + 1, cw - 2, ch - GHOST_HDR_H - 2,
                          0, 0, g_fb_w, g_fb_h, g_fb_bits, &bi, DIB_RGB_COLORS, SRCCOPY);
        }
        LeaveCriticalSection(&g_fb_cs);

        /* Luminous cyan/violet glass rim */
        HPEN rim = CreatePen(PS_SOLID, 2, RGB(56, 189, 248));
        op = SelectObject(mem, rim);
        ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, 1, 1, cw - 1, ch - 1);
        SelectObject(mem, ob); SelectObject(mem, op);
        DeleteObject(rim);

        SelectObject(mem, of);
        DeleteObject(fnt);
        BitBlt(hdc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_CLOSE) {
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
    int px = wa.right - GHOST_PIP_W - 18;
    int py = wa.bottom - GHOST_PIP_H - 96;

    g_pip_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"SkyBloodGhostPortal", L"SkyBlood Ghost Portal",
        WS_POPUP | WS_VISIBLE,
        px, py, GHOST_PIP_W, GHOST_PIP_H, NULL, NULL, hi, NULL);
    if (!g_pip_hwnd) return 1;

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

uint64_t sb_ghost_visual_hash(void) {
    EnterCriticalSection(&g_rpc_cs);
    ghost_call_rpc(GREQ_VISUAL_HASH);
    uint64_t h = g_rpc.u64_out;
    LeaveCriticalSection(&g_rpc_cs);
    return h;
}
