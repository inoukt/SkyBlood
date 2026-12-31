#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <ole2.h>
#include <uiautomation.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <ctype.h>
#include <wctype.h>
#include <math.h>

/* Tag injected events so low-level hooks can recognize SkyBlood input. */
#define SKYBLOOD_TAG ((ULONG_PTR)0x534B5942UL)

extern void sb_cursor_pulse(void);
extern void sb_cursor_set_dragging(int dragging);

typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(DPI_AWARENESS_CONTEXT);

void sb_win_init_dpi(void) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) return;
    SetProcessDpiAwarenessContextFn fn =
        (SetProcessDpiAwarenessContextFn)(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
    if (fn) {
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    } else {
        SetProcessDPIAware();
    }
}

static int utf8_to_wide_buf(const uint8_t *src, size_t len, wchar_t *dst, int dst_cap) {
    if (!dst || dst_cap <= 0) return 0;
    if (!src || len == 0) {
        dst[0] = L'\0';
        return 0;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, dst, dst_cap - 1);
    if (n <= 0) {
        dst[0] = L'\0';
        return 0;
    }
    dst[n] = L'\0';
    return n;
}

static uint64_t wide_to_utf8_buf(const wchar_t *src, uint8_t *dst, uint64_t cap) {
    if (!src || !dst || cap == 0) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, (char *)dst, (int)cap, NULL, NULL);
    if (n <= 1) return 0;
    return (uint64_t)(n - 1);
}

extern volatile LONG g_sb_stop_flag;
extern volatile LONG g_sb_pause_flag;
extern volatile LONG g_sb_stop_reason;
extern void sb_hud_reset_turn_flags(void);

void sb_win_reset_stop(void) {
    InterlockedExchange(&g_sb_stop_flag, 0);
    InterlockedExchange(&g_sb_pause_flag, 0);
    sb_hud_reset_turn_flags();
    /* Clear any latched VK_ESCAPE bit from before this turn started. */
    GetAsyncKeyState(VK_ESCAPE);
}

extern int32_t sb_win_ghost_active(void);

int32_t sb_win_esc_down(void) {
    if (InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0) return 1;
    /* In Ghost Desktop mode, let the user press Esc freely on their main desktop;
       use SkyBlood's Stop button or Ctrl+Shift+X to stop Ghost runs. */
    if (sb_win_ghost_active()) return 0;
    /* Check both currently-down (0x8000) and tapped-since-last-check (0x0001). */
    SHORT st = GetAsyncKeyState(VK_ESCAPE);
    if ((st & 0x8000) || (st & 0x0001)) {
        InterlockedExchange(&g_sb_stop_flag, 1);
        InterlockedCompareExchange(&g_sb_stop_reason, 4, 0);
        return 1;
    }
    return 0;
}

uint64_t sb_win_exe_dir(uint8_t *buf, uint64_t cap) {
    if (!buf || cap < 4) return 0;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return 0;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash) *slash = L'\0';
    return wide_to_utf8_buf(path, buf, cap);
}

void sb_win_sleep(int32_t ms) {
    if (ms <= 0) return;
    if (ms > 10000) ms = 10000;
    int32_t left = ms;
    while (left > 0) {
        if (sb_win_esc_down() || InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) break;
        int32_t chunk = left > 50 ? 50 : left;
        Sleep((DWORD)chunk);
        left -= chunk;
    }
}

int64_t sb_win_screen_size(void) {
    int64_t w = (int64_t)GetSystemMetrics(SM_CXSCREEN);
    int64_t h = (int64_t)GetSystemMetrics(SM_CYSCREEN);
    return (w << 32) | (h & 0xFFFFFFFFLL);
}

int64_t sb_win_cursor_pos(void) {
    POINT pt = {0, 0};
    if (!GetCursorPos(&pt)) return 0;
    return (((int64_t)pt.x) << 32) | (((int64_t)pt.y) & 0xFFFFFFFFLL);
}

static HWND active_target_hwnd(void);

extern int32_t  sb_win_ghost_active(void);
extern int32_t  sb_ghost_open_app(const uint8_t *ptr, uint64_t len);
extern uint64_t sb_ghost_active_window(uint8_t *buf, uint64_t cap);
extern uint64_t sb_ghost_list_windows(uint8_t *buf, uint64_t cap);
extern uint64_t sb_ghost_ui_snapshot(uint8_t *buf, uint64_t cap);
extern int32_t  sb_ghost_click(int32_t x, int32_t y, int32_t btn, int32_t count);
extern int32_t  sb_ghost_click_element(int32_t id, int32_t btn, int32_t count);
extern int32_t  sb_ghost_click_label(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_drag(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t steps);
extern int32_t  sb_ghost_path_str(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_arc(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t a1, int32_t a2);
extern int32_t  sb_ghost_poly_str(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_scroll(int32_t dx, int32_t dy);
extern int32_t  sb_ghost_capture_png(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge);
extern int32_t  sb_ghost_type(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_key(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_focus(const uint8_t *ptr, uint64_t len);
extern int32_t  sb_ghost_window_action(const uint8_t *ptr, uint64_t len);
extern uint64_t sb_ghost_visual_hash(void);

uint64_t sb_win_active_window(uint8_t *buf, uint64_t cap) {
    if (sb_win_ghost_active()) return sb_ghost_active_window(buf, cap);
    if (!buf || cap == 0) return 0;
    HWND hwnd = active_target_hwnd();
    if (!hwnd) return 0;
    wchar_t title[512];
    int len = GetWindowTextW(hwnd, title, 512);
    if (len <= 0) return 0;
    return wide_to_utf8_buf(title, buf, cap);
}

/* ---------- Smart window management (list, focus, restore, snap) ---------- */

static int wcs_contains_ci(const wchar_t *haystack, const wchar_t *needle);

static int is_skyblood_window(HWND hwnd) {
    if (!hwnd) return 0;
    wchar_t cls[128];
    if (GetClassNameW(hwnd, cls, 128) > 0) {
        if (wcscmp(cls, L"SkyBloodMainWindow") == 0 || wcscmp(cls, L"SkyBloodQRWindow") == 0 ||
            wcscmp(cls, L"SkyBloodCursorAura") == 0 || wcscmp(cls, L"SkyBloodHudOverlay") == 0) return 1;
    }
    return 0;
}

static int is_window_cloaked(HWND hwnd) {
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return 0;
}

static int is_real_app_window(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd)) return 0;
    if (is_skyblood_window(hwnd)) return 0;
    if (is_window_cloaked(hwnd)) return 0;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return 0;
    wchar_t title[256];
    if (GetWindowTextW(hwnd, title, 256) <= 0) return 0;
    /* Skip OS shell chrome that isn't a real user app. */
    if (_wcsicmp(title, L"Microsoft Text Input Application") == 0 ||
        _wcsicmp(title, L"Program Manager") == 0 ||
        _wcsicmp(title, L"Windows Input Experience") == 0) {
        return 0;
    }
    RECT r = {0, 0, 0, 0};
    GetWindowRect(hwnd, &r);
    /* Minimized windows report tiny/negative rects; keep them. */
    if (!IsIconic(hwnd) && (r.right - r.left < 80 || r.bottom - r.top < 60)) return 0;
    return 1;
}

typedef struct {
    wchar_t query[256];
    HWND exact;
    HWND sub;
} FindWinCtx;

static BOOL CALLBACK enum_find_window(HWND hwnd, LPARAM lp) {
    FindWinCtx *ctx = (FindWinCtx *)lp;
    if (!is_real_app_window(hwnd)) return TRUE;
    wchar_t title[256];
    if (GetWindowTextW(hwnd, title, 256) <= 0) return TRUE;
    if (_wcsicmp(title, ctx->query) == 0) {
        ctx->exact = hwnd;
        return FALSE;
    }
    if (!ctx->sub && wcs_contains_ci(title, ctx->query)) {
        ctx->sub = hwnd;
    }
    return TRUE;
}

static const wchar_t *app_window_hint(const wchar_t *wname) {
    if (_wcsicmp(wname, L"paint") == 0 || _wcsicmp(wname, L"mspaint") == 0 || _wcsicmp(wname, L"mspaint.exe") == 0 || _wcsicmp(wname, L"ms paint") == 0 || _wcsicmp(wname, L"microsoft paint") == 0) {
        return L"Paint";
    }
    if (_wcsicmp(wname, L"notepad") == 0 || _wcsicmp(wname, L"notepad.exe") == 0 || _wcsicmp(wname, L"bloc-notes") == 0) return L"Notepad";
    if (_wcsicmp(wname, L"calculator") == 0 || _wcsicmp(wname, L"calc") == 0 || _wcsicmp(wname, L"calc.exe") == 0 || _wcsicmp(wname, L"calculatrice") == 0) return L"Calculat";
    if (_wcsicmp(wname, L"chrome") == 0 || _wcsicmp(wname, L"google chrome") == 0 || _wcsicmp(wname, L"chrome.exe") == 0) return L"Google Chrome";
    if (_wcsicmp(wname, L"edge") == 0 || _wcsicmp(wname, L"microsoft edge") == 0 || _wcsicmp(wname, L"msedge.exe") == 0) return L"Edge";
    if (_wcsicmp(wname, L"explorer") == 0 || _wcsicmp(wname, L"files") == 0 || _wcsicmp(wname, L"file explorer") == 0 || _wcsicmp(wname, L"explorateur") == 0) return L"Explor";
    if (_wcsicmp(wname, L"settings") == 0 || _wcsicmp(wname, L"windows settings") == 0 || _wcsicmp(wname, L"system settings") == 0 || _wcsicmp(wname, L"paramètres") == 0 || _wcsicmp(wname, L"parametres") == 0) return L"Param";
    if (_wcsicmp(wname, L"task manager") == 0 || _wcsicmp(wname, L"taskmgr") == 0) return L"Task Manager";
    if (_wcsicmp(wname, L"snipping tool") == 0 || _wcsicmp(wname, L"snip") == 0) return L"Snipping";
    if (_wcsicmp(wname, L"wordpad") == 0 || _wcsicmp(wname, L"wordpad.exe") == 0) return L"WordPad";
    if (_wcsicmp(wname, L"charmap") == 0 || _wcsicmp(wname, L"charmap.exe") == 0 || _wcsicmp(wname, L"character map") == 0) return L"Character Map";
    if (_wcsicmp(wname, L"msinfo32") == 0 || _wcsicmp(wname, L"msinfo32.exe") == 0 || _wcsicmp(wname, L"system information") == 0) return L"System Information";
    if (_wcsicmp(wname, L"vscode") == 0 || _wcsicmp(wname, L"vs code") == 0 || _wcsicmp(wname, L"code") == 0) return L"Visual Studio Code";
    return wname;
}

static HWND find_window_by_query(const wchar_t *query);

static HWND find_window_for_app(const wchar_t *wname) {
    const wchar_t *hint = app_window_hint(wname);
    HWND h = find_window_by_query(hint);
    if (!h && hint != wname) h = find_window_by_query(wname);
    if (!h && _wcsicmp(wname, L"notepad") == 0) h = find_window_by_query(L"Bloc-notes");
    if (!h && (_wcsicmp(wname, L"settings") == 0 || _wcsicmp(wname, L"windows settings") == 0 || _wcsicmp(wname, L"system settings") == 0)) h = find_window_by_query(L"Settings");
    if (!h && _wcsicmp(wname, L"explorer") == 0) h = find_window_by_query(L"File Explorer");
    return h;
}

static HWND find_window_by_query(const wchar_t *query) {
    if (!query || !query[0]) return NULL;
    FindWinCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    wcsncpy_s(ctx.query, 256, query, _TRUNCATE);
    EnumWindows(enum_find_window, (LPARAM)&ctx);
    return ctx.exact ? ctx.exact : ctx.sub;
}

typedef struct {
    int32_t cx;
    int32_t cy;
    char text[96];
} SbOcrItem;

extern int sb_ocr_scan_rect(RECT rc, SbOcrItem *out, int max_out);
extern int sb_ocr_find_label_in_hwnd(HWND hwnd, const char *needle_u8, int32_t *out_x, int32_t *out_y);

static HWND g_last_target_hwnd = NULL;
static HWND g_locked_hwnd      = NULL;

int32_t sb_win_is_locked(void) {
    if (g_locked_hwnd && IsWindow(g_locked_hwnd) && !is_skyblood_window(g_locked_hwnd)) {
        return 1;
    }
    g_locked_hwnd = NULL;
    return 0;
}

uint64_t sb_win_locked_title(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    if (!sb_win_is_locked()) return 0;
    wchar_t wt[256];
    int n = GetWindowTextW(g_locked_hwnd, wt, 256);
    if (n <= 0) return 0;
    int u8 = WideCharToMultiByte(CP_UTF8, 0, wt, n, (char *)buf, (int)cap, NULL, NULL);
    return (u8 > 0) ? (uint64_t)u8 : 0;
}

static BOOL CALLBACK enum_topmost_non_skyblood(HWND hwnd, LPARAM lp) {
    HWND *out = (HWND *)lp;
    if (*out) return FALSE;
    if (!is_real_app_window(hwnd)) return TRUE;
    if (IsIconic(hwnd)) return TRUE;
    *out = hwnd;
    return FALSE;
}

static HWND topmost_real_window_behind_skyblood(void) {
    HWND found = NULL;
    EnumWindows(enum_topmost_non_skyblood, (LPARAM)&found);
    return found;
}

static HWND active_target_hwnd(void) {
    if (sb_win_is_locked()) {
        g_last_target_hwnd = g_locked_hwnd;
        return g_locked_hwnd;
    }
    HWND fg = GetForegroundWindow();
    if (fg && !is_skyblood_window(fg) && !is_window_cloaked(fg) && is_real_app_window(fg)) {
        g_last_target_hwnd = fg;
        return fg;
    }
    /* When SkyBlood GUI (Full or Mini) has focus, inspect the topmost visible app window
       right behind SkyBlood in Z-order so manually-opened or previously-used apps work seamlessly. */
    HWND behind = topmost_real_window_behind_skyblood();
    if (behind) {
        g_last_target_hwnd = behind;
        return behind;
    }
    if (g_last_target_hwnd && IsWindow(g_last_target_hwnd) && !is_skyblood_window(g_last_target_hwnd) && !is_window_cloaked(g_last_target_hwnd)) {
        return g_last_target_hwnd;
    }
    return fg;
}

static int force_foreground(HWND hwnd) {
    if (!hwnd) return -1;
    if (!is_skyblood_window(hwnd)) g_last_target_hwnd = hwnd;
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else if (!IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_SHOW);
    }
    HWND fg = GetForegroundWindow();
    if (fg == hwnd) return 0;

    AllowSetForegroundWindow(ASFW_ANY);
    DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    DWORD tgt_tid = GetWindowThreadProcessId(hwnd, NULL);
    DWORD cur_tid = GetCurrentThreadId();
    BOOL att1 = (fg_tid && fg_tid != cur_tid) ? AttachThreadInput(cur_tid, fg_tid, TRUE) : FALSE;
    BOOL att2 = (tgt_tid && tgt_tid != cur_tid && tgt_tid != fg_tid) ? AttachThreadInput(cur_tid, tgt_tid, TRUE) : FALSE;

    /* Briefly toggle topmost to surface reliably even when invoked from a console/background process. */
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);

    if (att2) AttachThreadInput(cur_tid, tgt_tid, FALSE);
    if (att1) AttachThreadInput(cur_tid, fg_tid, FALSE);

    for (int i = 0; i < 12; i++) {
        if (GetForegroundWindow() == hwnd) return 0;
        Sleep(50);
    }
    return 0;
}

extern int32_t sb_win_soft_stop(void);
extern int32_t sb_hud_is_armed(void);
extern void    sb_hud_trigger_auto_pause(int32_t reason);
extern int32_t sb_gui_check_pause(void);
static int same_process_hwnd(HWND a, HWND b);

static void ensure_target_focused(void) {
    if (sb_gui_check_pause() < 0) return;
    HWND fg = GetForegroundWindow();
    if (!fg || is_skyblood_window(fg)) {
        HWND target = active_target_hwnd();
        if (target && !is_skyblood_window(target)) {
            force_foreground(target);
            Sleep(40);
        }
        return;
    }
    /* Respect manual window switch: if user deliberately switched to a different app while running,
       auto-pause and wait for [Space] Resume instead of yanking focus away from them! */
    if (sb_hud_is_armed() &&
        g_last_target_hwnd && IsWindow(g_last_target_hwnd) &&
        !is_skyblood_window(g_last_target_hwnd) &&
        fg != g_last_target_hwnd && !same_process_hwnd(fg, g_last_target_hwnd) &&
        is_real_app_window(fg)) {
        sb_hud_trigger_auto_pause(3);
        int prc = sb_gui_check_pause();
        if (prc >= 0 && !sb_win_esc_down() && !sb_win_soft_stop()) {
            if (IsWindow(g_last_target_hwnd) && !is_skyblood_window(g_last_target_hwnd)) {
                force_foreground(g_last_target_hwnd);
                Sleep(40);
            }
        }
    }
}

void sb_win_ensure_focused_pub(void) {
    ensure_target_focused();
}

HWND sb_win_active_target_hwnd_pub(void) {
    return active_target_hwnd();
}

/* Resolve the UIA Name of the element at screen point `pt` (called off-hook by win32_record.c). */
int sb_win_uia_name_at_point(POINT pt, char *out_u8, int cap) {
    if (!out_u8 || cap < 2) return 0;
    out_u8[0] = '\0';
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_co = SUCCEEDED(hr);
    IUIAutomation *uia = NULL;
    int found = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation, (void **)&uia)) && uia) {
        IUIAutomationElement *el = NULL;
        if (SUCCEEDED(IUIAutomation_ElementFromPoint(uia, pt, &el)) && el) {
            BSTR bname = NULL;
            if (SUCCEEDED(IUIAutomationElement_get_CurrentName(el, &bname)) && bname && bname[0]) {
                int n = WideCharToMultiByte(CP_UTF8, 0, bname, -1, out_u8, cap, NULL, NULL);
                if (n > 1) found = 1;
            }
            if (bname) SysFreeString(bname);
            IUIAutomationElement_Release(el);
        }
        IUIAutomation_Release(uia);
    }
    if (did_co) CoUninitialize();
    return found;
}

int32_t sb_win_set_lock(int32_t lock_on) {
    if (!lock_on) {
        g_locked_hwnd = NULL;
        return 0;
    }
    HWND target = active_target_hwnd();
    if (!target || is_skyblood_window(target) || !IsWindow(target)) {
        g_locked_hwnd = NULL;
        return -1;
    }
    g_locked_hwnd = target;
    g_last_target_hwnd = target;
    return 1;
}

int32_t sb_win_focus_window(const uint8_t *query_ptr, uint64_t query_len) {
    if (sb_win_ghost_active()) return sb_ghost_focus(query_ptr, query_len);
    wchar_t wq[256];
    if (utf8_to_wide_buf(query_ptr, (size_t)query_len, wq, 256) <= 0) return -1;
    HWND hwnd = find_window_by_query(wq);
    if (!hwnd) hwnd = find_window_for_app(wq);
    if (!hwnd) return -2;
    if (sb_win_is_locked() && hwnd != g_locked_hwnd && !same_process_hwnd(hwnd, g_locked_hwnd)) {
        return -97;
    }
    return force_foreground(hwnd);
}

int32_t sb_win_window_action(const uint8_t *act_ptr, uint64_t act_len) {
    if (sb_win_ghost_active()) return sb_ghost_window_action(act_ptr, act_len);
    char act[64];
    if (!act_ptr || act_len == 0 || act_len >= 64) return -1;
    for (uint64_t i = 0; i < act_len; i++) act[i] = (char)tolower(act_ptr[i]);
    act[act_len] = '\0';

    HWND hwnd = GetForegroundWindow();
    if ((!hwnd || is_skyblood_window(hwnd)) && g_last_target_hwnd && IsWindow(g_last_target_hwnd) && !is_skyblood_window(g_last_target_hwnd)) {
        hwnd = g_last_target_hwnd;
    }
    if (!hwnd || is_skyblood_window(hwnd)) return -2;

    RECT wa;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (hmon && GetMonitorInfoW(hmon, &mi)) {
        wa = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    }
    int ww = wa.right - wa.left;
    int wh = wa.bottom - wa.top;

    if (strcmp(act, "maximize") == 0 || strcmp(act, "max") == 0) {
        ShowWindow(hwnd, SW_MAXIMIZE);
    } else if (strcmp(act, "minimize") == 0 || strcmp(act, "min") == 0) {
        ShowWindow(hwnd, SW_MINIMIZE);
    } else if (strcmp(act, "restore") == 0) {
        ShowWindow(hwnd, SW_RESTORE);
    } else if (strcmp(act, "left") == 0) {
        ShowWindow(hwnd, SW_RESTORE);
        MoveWindow(hwnd, wa.left, wa.top, ww / 2, wh, TRUE);
    } else if (strcmp(act, "right") == 0) {
        ShowWindow(hwnd, SW_RESTORE);
        MoveWindow(hwnd, wa.left + ww / 2, wa.top, ww / 2, wh, TRUE);
    } else if (strcmp(act, "center") == 0) {
        ShowWindow(hwnd, SW_RESTORE);
        int cw = (ww * 4) / 5;
        int ch = (wh * 4) / 5;
        MoveWindow(hwnd, wa.left + (ww - cw) / 2, wa.top + (wh - ch) / 2, cw, ch, TRUE);
    } else {
        return -3;
    }
    Sleep(150);
    return 0;
}

static void buf_append(uint8_t *buf, uint64_t cap, uint64_t *pos, const char *s, size_t len);
static void buf_append_cstr(uint8_t *buf, uint64_t cap, uint64_t *pos, const char *s);
static void buf_append_int(uint8_t *buf, uint64_t cap, uint64_t *pos, int32_t v);
static void buf_append_wide_sanitized(uint8_t *buf, uint64_t cap, uint64_t *pos, const wchar_t *ws, int max_chars);

typedef struct {
    uint8_t *buf;
    uint64_t cap;
    uint64_t pos;
    int count;
    int max_count;
} ListWinCtx;

static BOOL CALLBACK enum_list_windows(HWND hwnd, LPARAM lp) {
    ListWinCtx *ctx = (ListWinCtx *)lp;
    if (ctx->count >= ctx->max_count || ctx->pos >= ctx->cap - 140) return FALSE;
    if (!is_real_app_window(hwnd)) return TRUE;

    wchar_t title[256];
    if (GetWindowTextW(hwnd, title, 256) <= 0) return TRUE;
    const char *state = IsIconic(hwnd) ? "min" : (IsZoomed(hwnd) ? "max" : "norm");
    RECT r = {0, 0, 0, 0};
    GetWindowRect(hwnd, &r);

    buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, "  - \"");
    buf_append_wide_sanitized(ctx->buf, ctx->cap, &ctx->pos, title, 52);
    buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, "\" [");
    buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, state);
    if (!IsIconic(hwnd)) {
        buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, " ");
        buf_append_int(ctx->buf, ctx->cap, &ctx->pos, r.right - r.left);
        buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, "x");
        buf_append_int(ctx->buf, ctx->cap, &ctx->pos, r.bottom - r.top);
    }
    buf_append_cstr(ctx->buf, ctx->cap, &ctx->pos, "]\n");
    ctx->count++;
    return TRUE;
}

uint64_t sb_win_list_windows(uint8_t *buf, uint64_t cap) {
    if (sb_win_ghost_active()) return sb_ghost_list_windows(buf, cap);
    if (!buf || cap < 32) return 0;
    ListWinCtx ctx;
    ctx.buf = buf;
    ctx.cap = cap;
    ctx.pos = 0;
    ctx.count = 0;
    ctx.max_count = 14;
    buf[0] = '\0';
    EnumWindows(enum_list_windows, (LPARAM)&ctx);
    return ctx.pos;
}

int32_t sb_win_open_app(const uint8_t *name_ptr, uint64_t name_len) {
    if (sb_win_ghost_active()) return sb_ghost_open_app(name_ptr, name_len);
    wchar_t wname[512];
    if (utf8_to_wide_buf(name_ptr, (size_t)name_len, wname, 512) <= 0) return -1;
    if (sb_win_is_locked()) {
        HWND existing = find_window_for_app(wname);
        if (existing && (existing == g_locked_hwnd || same_process_hwnd(existing, g_locked_hwnd))) {
            force_foreground(g_locked_hwnd);
            return 0;
        }
        return -97;
    }
    /* Clear previous target so intentionally opening a new app never triggers focus-switch auto-pause. */
    g_last_target_hwnd = NULL;

    /* Support launching a folder path directly (e.g. "explorer D:\..." or "D:\..."). */
    const wchar_t *exp_arg = NULL;
    if (_wcsnicmp(wname, L"explorer ", 9) == 0 && wname[9] != L'\0') {
        exp_arg = wname + 9;
    } else if (_wcsnicmp(wname, L"explorer.exe ", 13) == 0 && wname[13] != L'\0') {
        exp_arg = wname + 13;
    } else if (((wname[0] >= L'A' && wname[0] <= L'Z') || (wname[0] >= L'a' && wname[0] <= L'z')) &&
               wname[1] == L':' && (wname[2] == L'\\' || wname[2] == L'/')) {
        exp_arg = wname;
    }
    if (exp_arg) {
        while (*exp_arg == L' ') exp_arg++;
        /* Focus existing Explorer window if that exact folder is already open. */
        HWND existing_dir = find_window_by_query(exp_arg);
        if (existing_dir) {
            force_foreground(existing_dir);
            return 0;
        }
        HWND prev_fg = GetForegroundWindow();
        HINSTANCE r = ShellExecuteW(NULL, L"open", L"explorer.exe", exp_arg, NULL, SW_SHOWNORMAL);
        if ((INT_PTR)r <= 32) return -2;
        for (int i = 0; i < 35; i++) {
            if (sb_win_esc_down()) return -99;
            HWND fg = GetForegroundWindow();
            if (fg && fg != prev_fg && is_real_app_window(fg)) {
                force_foreground(fg);
                Sleep(250);
                return 0;
            }
            Sleep(100);
        }
        return 0;
    }

    /* Smart focus-first: reuse and restore an already-open window instead of duplicating. */
    if (_wcsicmp(wname, L"browser") != 0) {
        HWND existing = find_window_for_app(wname);
        if (existing) {
            force_foreground(existing);
            return 0;
        }
    }

    HWND prev_fg = GetForegroundWindow();
    const wchar_t *target = wname;
    if (_wcsicmp(wname, L"browser") == 0) {
        target = L"https://www.google.com";
    } else if (_wcsicmp(wname, L"calculator") == 0 || _wcsicmp(wname, L"calc") == 0 || _wcsicmp(wname, L"calculatrice") == 0) {
        target = L"calc.exe";
    } else if (_wcsicmp(wname, L"notepad") == 0 || _wcsicmp(wname, L"bloc-notes") == 0) {
        target = L"notepad.exe";
    } else if (_wcsicmp(wname, L"paint") == 0 || _wcsicmp(wname, L"ms paint") == 0 || _wcsicmp(wname, L"microsoft paint") == 0) {
        target = L"mspaint.exe";
    } else if (_wcsicmp(wname, L"explorer") == 0 || _wcsicmp(wname, L"files") == 0 || _wcsicmp(wname, L"file explorer") == 0 || _wcsicmp(wname, L"explorateur") == 0) {
        target = L"explorer.exe";
    } else if (_wcsicmp(wname, L"terminal") == 0 || _wcsicmp(wname, L"windows terminal") == 0) {
        target = L"wt.exe";
    } else if (_wcsicmp(wname, L"settings") == 0 || _wcsicmp(wname, L"windows settings") == 0 || _wcsicmp(wname, L"system settings") == 0 || _wcsicmp(wname, L"paramètres") == 0 || _wcsicmp(wname, L"parametres") == 0) {
        target = L"ms-settings:";
    } else if (_wcsicmp(wname, L"edge") == 0 || _wcsicmp(wname, L"microsoft edge") == 0) {
        target = L"msedge.exe";
    } else if (_wcsicmp(wname, L"chrome") == 0 || _wcsicmp(wname, L"google chrome") == 0) {
        target = L"chrome.exe";
    } else if (_wcsicmp(wname, L"task manager") == 0 || _wcsicmp(wname, L"taskmgr") == 0) {
        target = L"taskmgr.exe";
    } else if (_wcsicmp(wname, L"snipping tool") == 0 || _wcsicmp(wname, L"snip") == 0) {
        target = L"snippingtool.exe";
    } else if (_wcsicmp(wname, L"wordpad") == 0) {
        target = L"wordpad.exe";
    } else if (_wcsicmp(wname, L"charmap") == 0 || _wcsicmp(wname, L"character map") == 0) {
        target = L"charmap.exe";
    } else if (_wcsicmp(wname, L"msinfo32") == 0 || _wcsicmp(wname, L"system information") == 0) {
        target = L"msinfo32.exe";
    } else if (_wcsicmp(wname, L"vscode") == 0 || _wcsicmp(wname, L"vs code") == 0) {
        target = L"code";
    }
    HINSTANCE r = NULL;
    {
        size_t tlen = wcslen(target);
        static const wchar_t *const bad_ext[] = { L".bat", L".cmd", L".ps1", L".vbs", L".vbe", L".js", L".jse", L".wsf", L".hta", L".scr", L".reg", NULL };
        for (int bi = 0; bad_ext[bi]; bi++) {
            size_t el = wcslen(bad_ext[bi]);
            if (tlen >= el && _wcsicmp(target + tlen - el, bad_ext[bi]) == 0) return -3;
        }
        if (_wcsnicmp(target, L"javascript:", 11) == 0 || _wcsnicmp(target, L"vbscript:", 9) == 0 || _wcsnicmp(target, L"ms-msdt:", 8) == 0) {
            return -3;
        }
    }
    r = ShellExecuteW(NULL, L"open", target, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) return -2;

    /* Wait intelligently for the launched window (or any new foreground app) to appear (up to 3.5s). */
    for (int i = 0; i < 35; i++) {
        if (sb_win_esc_down()) return -99;
        HWND found = find_window_for_app(wname);
        if (!found) {
            HWND fg = GetForegroundWindow();
            if (fg && fg != prev_fg && is_real_app_window(fg)) found = fg;
        }
        if (found) {
            force_foreground(found);
            Sleep(250);
            return 0;
        }
        Sleep(100);
    }
    return 0;
}

/* Non-blocking speculative pre-open for safe local apps while the user is still speaking (0ms stall). */
void sb_win_speculative_open(const wchar_t *app_name) {
    if (!app_name || !app_name[0]) return;
    HWND existing = find_window_for_app(app_name);
    if (existing) {
        force_foreground(existing);
        return;
    }
    const wchar_t *target = NULL;
    if (_wcsicmp(app_name, L"paint") == 0) target = L"mspaint.exe";
    else if (_wcsicmp(app_name, L"calculator") == 0) target = L"calc.exe";
    else if (_wcsicmp(app_name, L"notepad") == 0) target = L"notepad.exe";
    else if (_wcsicmp(app_name, L"settings") == 0) target = L"ms-settings:";
    else if (_wcsicmp(app_name, L"explorer") == 0) target = L"explorer.exe";
    else if (_wcsicmp(app_name, L"wordpad") == 0) target = L"wordpad.exe";
    if (target) {
        ShellExecuteW(NULL, L"open", target, NULL, NULL, SW_SHOWNORMAL);
    }
}

int32_t sb_win_move(int32_t x, int32_t y) {
    return SetCursorPos(x, y) ? 0 : -1;
}

extern int32_t sb_win_soft_stop(void);

/* Last detected drawable Content: rect from sb_win_ui_snapshot — used to keep drags/strokes
   away from right/bottom canvas resize handles (e.g. MS Paint) without affecting toolbar clicks. */
static RECT g_last_content_rect = {0, 0, 0, 0};
static HWND g_last_content_hwnd = NULL;
static int  g_last_content_valid = 0;

static int locked_fg_blocked(void) {
    if (!sb_win_is_locked()) return 0;
    HWND fg = GetForegroundWindow();
    if (fg == g_locked_hwnd || same_process_hwnd(fg, g_locked_hwnd)) return 0;
    return 1;
}

static void clamp_locked_point(int32_t *x, int32_t *y) {
    if (!sb_win_is_locked() || !x || !y) return;
    RECT wr;
    if (!GetWindowRect(g_locked_hwnd, &wr)) return;
    if (wr.right - wr.left < 20 || wr.bottom - wr.top < 20) return;
    if (*x < wr.left + 2) *x = wr.left + 2;
    if (*x > wr.right - 2) *x = wr.right - 2;
    if (*y < wr.top + 2) *y = wr.top + 2;
    if (*y > wr.bottom - 2) *y = wr.bottom - 2;
}

static void clamp_canvas_point(int32_t *x, int32_t *y) {
    clamp_locked_point(x, y);
    if (!g_last_content_valid || !g_last_content_hwnd || !x || !y) return;
    HWND fg = GetForegroundWindow();
    if (fg != g_last_content_hwnd) return;
    int cl = g_last_content_rect.left;
    int ct = g_last_content_rect.top;
    int cr = g_last_content_rect.right;
    int cb = g_last_content_rect.bottom;
    int cw = cr - cl;
    int ch = cb - ct;
    if (cw < 120 || ch < 120) return;
    /* Only clamp points touching the canvas or its right/bottom resize-handle hotzone. */
    if (*x >= cl - 4 && *x <= cr + 18 && *y >= ct - 4 && *y <= cb + 18) {
        int lt_pad = 4;
        int rb_pad = 16;
        if (*x < cl + lt_pad) *x = cl + lt_pad;
        if (*x > cr - rb_pad) *x = cr - rb_pad;
        if (*y < ct + lt_pad) *y = ct + lt_pad;
        if (*y > cb - rb_pad) *y = cb - rb_pad;
    }
}

int32_t sb_win_drag(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t steps) {
    if (sb_win_ghost_active()) return sb_ghost_drag(x1, y1, x2, y2, steps);
    if (steps < 4) steps = 4;
    if (steps > 80) steps = 80;
    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    ensure_target_focused();
    if (sb_gui_check_pause() < 0) return -99;
    if (locked_fg_blocked()) return -97;
    HWND drag_hwnd = GetForegroundWindow();
    clamp_canvas_point(&x1, &y1);
    clamp_canvas_point(&x2, &y2);
    if (!SetCursorPos(x1, y1)) return -1;
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);
    Sleep(10);

    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = SKYBLOOD_TAG;
    if (SendInput(1, &down, sizeof(INPUT)) != 1) { timeEndPeriod(1); sb_cursor_set_dragging(0); return -2; }

    int rc = 0;
    for (int i = 1; i <= steps; i++) {
        if (sb_win_esc_down() || sb_win_soft_stop()) {
            rc = -99;
            break;
        }
        if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
            rc = -98;
            break;
        }
        if (drag_hwnd && GetForegroundWindow() != drag_hwnd) {
            rc = -98;
            break;
        }
        int cx = x1 + (int)((int64_t)(x2 - x1) * i / steps);
        int cy = y1 + (int)((int64_t)(y2 - y1) * i / steps);
        SetCursorPos(cx, cy);
        Sleep(3);
    }

    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = SKYBLOOD_TAG;
    SendInput(1, &up, sizeof(INPUT));
    Sleep(8);
    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    return rc;
}

/* Smooth continuous multi-point freehand stroke / Catmull-Rom curve in ONE single press-drag-release.
   Accepts whitespace-separated "x1 y1 x2 y2 ..." (up to 32 waypoints). */
int32_t sb_win_path_str(const uint8_t *ptr, uint64_t len) {
    if (sb_win_ghost_active()) return sb_ghost_path_str(ptr, len);
    if (!ptr || len == 0) return -1;
    int32_t xs[32], ys[32];
    int npts = 0;
    uint64_t i = 0;
    while (i < len && npts < 32) {
        while (i < len && (ptr[i] == ' ' || ptr[i] == '\t' || ptr[i] == ',')) i++;
        if (i >= len) break;
        int neg = 0;
        if (ptr[i] == '-') { neg = 1; i++; }
        if (i >= len || ptr[i] < '0' || ptr[i] > '9') return -2;
        int32_t vx = 0;
        while (i < len && ptr[i] >= '0' && ptr[i] <= '9') { vx = vx * 10 + (ptr[i] - '0'); i++; }
        if (neg) vx = -vx;

        while (i < len && (ptr[i] == ' ' || ptr[i] == '\t' || ptr[i] == ',')) i++;
        if (i >= len) break;
        neg = 0;
        if (ptr[i] == '-') { neg = 1; i++; }
        if (i >= len || ptr[i] < '0' || ptr[i] > '9') return -2;
        int32_t vy = 0;
        while (i < len && ptr[i] >= '0' && ptr[i] <= '9') { vy = vy * 10 + (ptr[i] - '0'); i++; }
        if (neg) vy = -vy;

        xs[npts] = vx;
        ys[npts] = vy;
        npts++;
    }
    if (npts < 2) return -3;

    ensure_target_focused();
    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    HWND drag_hwnd = GetForegroundWindow();
    for (int k = 0; k < npts; k++) clamp_canvas_point(&xs[k], &ys[k]);
    if (!SetCursorPos(xs[0], ys[0])) return -4;
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);
    Sleep(8);

    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = SKYBLOOD_TAG;
    if (SendInput(1, &down, sizeof(INPUT)) != 1) { timeEndPeriod(1); sb_cursor_set_dragging(0); return -5; }
    Sleep(6);

    int rc = 0;
    const int sub = (npts >= 3) ? 5 : 10;
    for (int seg = 0; seg < npts - 1; seg++) {
        int i0 = (seg > 0) ? (seg - 1) : 0;
        int i1 = seg;
        int i2 = seg + 1;
        int i3 = (seg + 2 < npts) ? (seg + 2) : (npts - 1);
        double x0 = (double)xs[i0], y0 = (double)ys[i0];
        double x1 = (double)xs[i1], y1 = (double)ys[i1];
        double x2 = (double)xs[i2], y2 = (double)ys[i2];
        double x3 = (double)xs[i3], y3 = (double)ys[i3];

        for (int s = 1; s <= sub; s++) {
            if (sb_win_esc_down() || sb_win_soft_stop()) { rc = -99; break; }
            if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) { rc = -98; break; }
            if (drag_hwnd && GetForegroundWindow() != drag_hwnd) { rc = -98; break; }
            double t = (double)s / (double)sub;
            double t2 = t * t;
            double t3 = t2 * t;
            double cx = 0.5 * ((2.0 * x1) + (-x0 + x2) * t + (2.0 * x0 - 5.0 * x1 + 4.0 * x2 - x3) * t2 + (-x0 + 3.0 * x1 - 3.0 * x2 + x3) * t3);
            double cy = 0.5 * ((2.0 * y1) + (-y0 + y2) * t + (2.0 * y0 - 5.0 * y1 + 4.0 * y2 - y3) * t2 + (-y0 + 3.0 * y1 - 3.0 * y2 + y3) * t3);
            int32_t px = (int32_t)(cx + 0.5);
            int32_t py = (int32_t)(cy + 0.5);
            clamp_canvas_point(&px, &py);
            SetCursorPos(px, py);
            Sleep(3);
        }
        if (rc != 0) break;
    }
    Sleep(6);

    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = SKYBLOOD_TAG;
    SendInput(1, &up, sizeof(INPUT));
    Sleep(8);
    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    return rc;
}

/* Smooth elliptical arc / circle stroke (degrees: 0=right, 90=down, 180=left, 270=up).
   For full circles (|a2-a1| >= 355), adds a small 10-deg overlap for crisp closure. */
int32_t sb_win_arc(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t a1_deg, int32_t a2_deg) {
    if (sb_win_ghost_active()) return sb_ghost_arc(cx, cy, rx, ry, a1_deg, a2_deg);
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    double span = (double)(a2_deg - a1_deg);
    if (span == 0.0) span = 360.0;
    int is_full = (fabs(span) >= 355.0);
    if (is_full) span = (span > 0.0) ? 370.0 : -370.0;
    int steps = (int)(fabs(span) / 13.0) + 6;
    if (steps < 10) steps = 10;
    if (steps > 36) steps = 36;

    const double d2r = 3.14159265358979323846 / 180.0;
    double rad0 = (double)a1_deg * d2r;
    int x0 = cx + (int)llround((double)rx * cos(rad0));
    int y0 = cy + (int)llround((double)ry * sin(rad0));

    ensure_target_focused();
    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    HWND drag_hwnd = GetForegroundWindow();
    clamp_canvas_point(&x0, &y0);
    if (!SetCursorPos(x0, y0)) return -1;
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);
    Sleep(8);

    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = SKYBLOOD_TAG;
    if (SendInput(1, &down, sizeof(INPUT)) != 1) { timeEndPeriod(1); sb_cursor_set_dragging(0); return -2; }
    Sleep(6);

    int rc = 0;
    for (int i = 1; i <= steps; i++) {
        if (sb_win_esc_down() || sb_win_soft_stop()) { rc = -99; break; }
        if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) { rc = -98; break; }
        if (drag_hwnd && GetForegroundWindow() != drag_hwnd) { rc = -98; break; }
        double ang = ((double)a1_deg + span * ((double)i / (double)steps)) * d2r;
        int32_t px = cx + (int32_t)llround((double)rx * cos(ang));
        int32_t py = cy + (int32_t)llround((double)ry * sin(ang));
        clamp_canvas_point(&px, &py);
        SetCursorPos(px, py);
        Sleep(3);
    }
    Sleep(6);

    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = SKYBLOOD_TAG;
    SendInput(1, &up, sizeof(INPUT));
    Sleep(8);
    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    return rc;
}

/* Closed straight-edged polygon stroke in ONE continuous mouse gesture (auto-closes to start). */
int32_t sb_win_poly_str(const uint8_t *ptr, uint64_t len) {
    if (sb_win_ghost_active()) return sb_ghost_poly_str(ptr, len);
    if (!ptr || len == 0) return -1;
    int32_t xs[32], ys[32];
    int npts = 0;
    uint64_t i = 0;
    while (i < len && npts < 32) {
        while (i < len && (ptr[i] == ' ' || ptr[i] == '\t' || ptr[i] == ',')) i++;
        if (i >= len) break;
        int neg = 0;
        if (ptr[i] == '-') { neg = 1; i++; }
        if (i >= len || ptr[i] < '0' || ptr[i] > '9') return -2;
        int32_t vx = 0;
        while (i < len && ptr[i] >= '0' && ptr[i] <= '9') { vx = vx * 10 + (ptr[i] - '0'); i++; }
        if (neg) vx = -vx;

        while (i < len && (ptr[i] == ' ' || ptr[i] == '\t' || ptr[i] == ',')) i++;
        if (i >= len) break;
        neg = 0;
        if (ptr[i] == '-') { neg = 1; i++; }
        if (i >= len || ptr[i] < '0' || ptr[i] > '9') return -2;
        int32_t vy = 0;
        while (i < len && ptr[i] >= '0' && ptr[i] <= '9') { vy = vy * 10 + (ptr[i] - '0'); i++; }
        if (neg) vy = -vy;

        xs[npts] = vx;
        ys[npts] = vy;
        npts++;
    }
    if (npts < 3) return -3;

    ensure_target_focused();
    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    HWND drag_hwnd = GetForegroundWindow();
    for (int k = 0; k < npts; k++) clamp_canvas_point(&xs[k], &ys[k]);
    if (!SetCursorPos(xs[0], ys[0])) return -4;
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);
    Sleep(8);

    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = SKYBLOOD_TAG;
    if (SendInput(1, &down, sizeof(INPUT)) != 1) { timeEndPeriod(1); sb_cursor_set_dragging(0); return -5; }
    Sleep(6);

    int rc = 0;
    const int sub = 6;
    for (int seg = 0; seg < npts; seg++) {
        int x1 = xs[seg], y1 = ys[seg];
        int x2 = xs[(seg + 1) % npts], y2 = ys[(seg + 1) % npts];
        for (int s = 1; s <= sub; s++) {
            if (sb_win_esc_down() || sb_win_soft_stop()) { rc = -99; break; }
            if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) { rc = -98; break; }
            if (drag_hwnd && GetForegroundWindow() != drag_hwnd) { rc = -98; break; }
            int cx = x1 + (int)((int64_t)(x2 - x1) * s / sub);
            int cy = y1 + (int)((int64_t)(y2 - y1) * s / sub);
            SetCursorPos(cx, cy);
            Sleep(3);
        }
        if (rc != 0) break;
    }
    Sleep(6);

    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = SKYBLOOD_TAG;
    SendInput(1, &up, sizeof(INPUT));
    Sleep(8);
    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    return rc;
}

int32_t sb_win_click(int32_t x, int32_t y, int32_t button, int32_t count) {
    if (sb_win_ghost_active()) return sb_ghost_click(x, y, button, count);
    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    ensure_target_focused();
    if (sb_gui_check_pause() < 0) return -99;
    if (locked_fg_blocked()) return -97;
    clamp_locked_point(&x, &y);
    if (!SetCursorPos(x, y)) return -1;
    Sleep(18);
    sb_cursor_pulse();
    if (count < 1) count = 1;
    if (count > 3) count = 3;
    DWORD down_flag = MOUSEEVENTF_LEFTDOWN;
    DWORD up_flag = MOUSEEVENTF_LEFTUP;
    if (button == 1) {
        down_flag = MOUSEEVENTF_RIGHTDOWN;
        up_flag = MOUSEEVENTF_RIGHTUP;
    } else if (button == 2) {
        down_flag = MOUSEEVENTF_MIDDLEDOWN;
        up_flag = MOUSEEVENTF_MIDDLEUP;
    }
    for (int i = 0; i < count; i++) {
        if (sb_win_esc_down()) return -99;
        INPUT in[2];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_MOUSE;
        in[0].mi.dwFlags = down_flag;
        in[0].mi.dwExtraInfo = SKYBLOOD_TAG;
        in[1].type = INPUT_MOUSE;
        in[1].mi.dwFlags = up_flag;
        in[1].mi.dwExtraInfo = SKYBLOOD_TAG;
        if (SendInput(2, in, sizeof(INPUT)) != 2) return -2;
        if (i + 1 < count) Sleep(35);
    }
    Sleep(14);
    return 0;
}

int32_t sb_win_scroll(int32_t dx, int32_t dy) {
    if (sb_win_ghost_active()) return sb_ghost_scroll(dx, dy);
    ensure_target_focused();
    /* If cursor isn't over the target app window, move it to window center so scroll hits the app. */
    HWND fg = active_target_hwnd();
    if (fg && !is_skyblood_window(fg)) {
        RECT wr = {0, 0, 0, 0};
        POINT pt = {0, 0};
        if (GetWindowRect(fg, &wr) && GetCursorPos(&pt)) {
            if (pt.x < wr.left || pt.x > wr.right || pt.y < wr.top || pt.y > wr.bottom) {
                SetCursorPos((wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2);
                Sleep(20);
            }
        }
    }
    if (dy != 0) {
        INPUT in;
        memset(&in, 0, sizeof(in));
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_WHEEL;
        in.mi.mouseData = (DWORD)(dy * WHEEL_DELTA);
        in.mi.dwExtraInfo = SKYBLOOD_TAG;
        if (SendInput(1, &in, sizeof(INPUT)) != 1) return -1;
    }
    if (dx != 0) {
        INPUT in;
        memset(&in, 0, sizeof(in));
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_HWHEEL;
        in.mi.mouseData = (DWORD)(dx * WHEEL_DELTA);
        in.mi.dwExtraInfo = SKYBLOOD_TAG;
        if (SendInput(1, &in, sizeof(INPUT)) != 1) return -2;
    }
    return 0;
}

static BOOL open_clipboard_retry(void) {
    for (int i = 0; i < 6; i++) {
        if (OpenClipboard(NULL)) return TRUE;
        Sleep(15);
    }
    return FALSE;
}

int32_t sb_win_paste_text(const uint8_t *utf8_ptr, uint64_t utf8_len) {
    if (sb_win_ghost_active()) return sb_ghost_type(utf8_ptr, utf8_len);
    if (!utf8_ptr || utf8_len == 0) return 0;
    if (sb_win_esc_down()) return -99;
    ensure_target_focused();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8_ptr, (int)utf8_len, NULL, 0);
    if (wlen <= 0) return -1;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)(wlen + 1) * sizeof(wchar_t));
    if (!hmem) return -2;
    wchar_t *dst = (wchar_t *)GlobalLock(hmem);
    if (!dst) {
        GlobalFree(hmem);
        return -2;
    }
    MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8_ptr, (int)utf8_len, dst, wlen);
    dst[wlen] = L'\0';
    GlobalUnlock(hmem);

    /* Preserve existing clipboard Unicode text so `ctrl+c` -> `paste "prefix"` -> `ctrl+v`
       (and the user's own clipboard) is never clobbered by SkyBlood's paste helper. */
    wchar_t *saved_clip = NULL;
    size_t saved_chars = 0;

    if (!open_clipboard_retry()) {
        GlobalFree(hmem);
        return -3;
    }
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE hprev = GetClipboardData(CF_UNICODETEXT);
        if (hprev) {
            const wchar_t *ps = (const wchar_t *)GlobalLock(hprev);
            if (ps) {
                saved_chars = wcslen(ps);
                if (saved_chars > 0 && saved_chars < 65536) {
                    saved_clip = (wchar_t *)malloc((saved_chars + 1) * sizeof(wchar_t));
                    if (saved_clip) {
                        memcpy(saved_clip, ps, (saved_chars + 1) * sizeof(wchar_t));
                    }
                }
                GlobalUnlock(hprev);
            }
        }
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hmem)) {
        CloseClipboard();
        GlobalFree(hmem);
        if (saved_clip) free(saved_clip);
        return -4;
    }
    CloseClipboard();

    Sleep(20);
    INPUT ins[4];
    memset(ins, 0, sizeof(ins));
    ins[0].type = INPUT_KEYBOARD; ins[0].ki.wVk = VK_CONTROL; ins[0].ki.dwExtraInfo = SKYBLOOD_TAG;
    ins[1].type = INPUT_KEYBOARD; ins[1].ki.wVk = 'V';        ins[1].ki.dwExtraInfo = SKYBLOOD_TAG;
    ins[2].type = INPUT_KEYBOARD; ins[2].ki.wVk = 'V';        ins[2].ki.dwFlags = KEYEVENTF_KEYUP; ins[2].ki.dwExtraInfo = SKYBLOOD_TAG;
    ins[3].type = INPUT_KEYBOARD; ins[3].ki.wVk = VK_CONTROL; ins[3].ki.dwFlags = KEYEVENTF_KEYUP; ins[3].ki.dwExtraInfo = SKYBLOOD_TAG;
    UINT sent = SendInput(4, ins, sizeof(INPUT));
    /* Wait so target app reads CF_UNICODETEXT before restoring the prior clipboard. */
    Sleep(120);

    if (saved_clip) {
        if (open_clipboard_retry()) {
            HGLOBAL hrest = GlobalAlloc(GMEM_MOVEABLE, (saved_chars + 1) * sizeof(wchar_t));
            if (hrest) {
                wchar_t *rdst = (wchar_t *)GlobalLock(hrest);
                if (rdst) {
                    memcpy(rdst, saved_clip, (saved_chars + 1) * sizeof(wchar_t));
                    GlobalUnlock(hrest);
                    EmptyClipboard();
                    if (!SetClipboardData(CF_UNICODETEXT, hrest)) {
                        GlobalFree(hrest);
                    }
                } else {
                    GlobalFree(hrest);
                }
            }
            CloseClipboard();
        }
        free(saved_clip);
    }
    return (sent == 4) ? 0 : -5;
}

static int is_extended_vk(WORD vk) {
    switch (vk) {
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT:
        case VK_UP: case VK_DOWN: case VK_NUMLOCK: case VK_DIVIDE:
        case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN:
        case VK_APPS: case VK_CANCEL:
            return 1;
        default:
            return 0;
    }
}

static void init_vk_input(INPUT *in, WORD vk, int keyup) {
    memset(in, 0, sizeof(*in));
    in->type = INPUT_KEYBOARD;
    in->ki.wVk = vk;
    in->ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in->ki.dwFlags = (keyup ? KEYEVENTF_KEYUP : 0) | (is_extended_vk(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    in->ki.dwExtraInfo = SKYBLOOD_TAG;
}

static int str_contains_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = wcslen(needle);
    for (const wchar_t *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && towlower(p[i]) == towlower(needle[i])) i++;
        if (i == nlen) return 1;
    }
    return 0;
}

static int is_legacy_terminal_hwnd(HWND h) {
    if (!h) return 0;
    wchar_t cls[128] = {0}, title[256] = {0};
    GetClassNameW(h, cls, 127);
    GetWindowTextW(h, title, 255);
    static const wchar_t *const cls_hits[] = {
        L"ConsoleWindowClass", L"PuTTY", L"SDL_app", L"DOSBox",
        L"TN3270", L"TN5250", L"3270", L"5250", L"Rumba", L"ACU", NULL
    };
    for (int i = 0; cls_hits[i]; i++) {
        if (str_contains_ci(cls, cls_hits[i])) return 1;
    }
    static const wchar_t *const title_hits[] = {
        L"cobol", L"3270", L"5250", L"as/400", L"as400", L"ibm i",
        L"rumba", L"attachmate", L"dosbox", L"mainframe", NULL
    };
    for (int i = 0; title_hits[i]; i++) {
        if (str_contains_ci(title, title_hits[i])) return 1;
    }
    return 0;
}

static volatile LONG g_low_uia_mode = 0;

typedef BOOL (WINAPI *OpenProcessTokenFn)(HANDLE, DWORD, PHANDLE);
typedef BOOL (WINAPI *GetTokenInformationFn)(HANDLE, TOKEN_INFORMATION_CLASS, LPVOID, DWORD, PDWORD);

static int query_process_elevated(HANDLE hp) {
    static OpenProcessTokenFn pOpen = NULL;
    static GetTokenInformationFn pInfo = NULL;
    static int s_init = 0;
    if (!s_init) {
        s_init = 1;
        HMODULE h = GetModuleHandleW(L"advapi32.dll");
        if (!h) h = LoadLibraryW(L"advapi32.dll");
        if (h) {
            pOpen = (OpenProcessTokenFn)(void *)GetProcAddress(h, "OpenProcessToken");
            pInfo = (GetTokenInformationFn)(void *)GetProcAddress(h, "GetTokenInformation");
        }
    }
    if (!pOpen || !pInfo || !hp) return 0;
    HANDLE tok = NULL;
    int elev_flag = 0;
    if (pOpen(hp, TOKEN_QUERY, &tok) && tok) {
        TOKEN_ELEVATION elev;
        DWORD cb = sizeof(elev);
        if (pInfo(tok, TokenElevation, &elev, sizeof(elev), &cb)) {
            elev_flag = elev.TokenIsElevated ? 1 : 0;
        }
        CloseHandle(tok);
    }
    return elev_flag;
}

static int self_is_elevated(void) {
    static int s_cached = -1;
    if (s_cached >= 0) return s_cached;
    s_cached = query_process_elevated(GetCurrentProcess());
    return s_cached;
}

static int hwnd_is_elevated(HWND hwnd) {
    if (!hwnd) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid || pid == GetCurrentProcessId()) return 0;
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return 0;
    int elev_flag = query_process_elevated(hp);
    CloseHandle(hp);
    return elev_flag;
}

static const char *detect_window_runtime(HWND hwnd) {
    if (!hwnd) return NULL;
    wchar_t cls[128] = {0};
    GetClassNameW(hwnd, cls, 127);
    if (str_contains_ci(cls, L"ConsoleWindowClass")) return "console-host";
    if (str_contains_ci(cls, L"CASCADIA_HOSTING_WINDOW_CLASS")) return "modern-terminal";
    if (str_contains_ci(cls, L"TSSHELLWND") || str_contains_ci(cls, L"TscShellContainer") ||
        str_contains_ci(cls, L"Transparent Windows Client") || str_contains_ci(cls, L"VMware") ||
        str_contains_ci(cls, L"WUIconClass") || str_contains_ci(cls, L"CTX")) return "remote-desktop";
    if (str_contains_ci(cls, L"XLMAIN")) return "spreadsheet";
    if (str_contains_ci(cls, L"Chrome_WidgetWin")) return "web/chromium";
    if (str_contains_ci(cls, L"MozillaWindowClass")) return "web/gecko";
    if (str_contains_ci(cls, L"SunAwtFrame") || str_contains_ci(cls, L"GLFW") ||
        str_contains_ci(cls, L"SDL_app") || str_contains_ci(cls, L"DOSBox")) return "cross-platform/canvas";
    if (str_contains_ci(cls, L"ApplicationFrameWindow") || str_contains_ci(cls, L"Windows.UI.Core")) return "modern-winui";
    return NULL;
}

int32_t sb_win_type_text(const uint8_t *utf8_ptr, uint64_t utf8_len) {
    if (sb_win_ghost_active()) return sb_ghost_type(utf8_ptr, utf8_len);
    if (!utf8_ptr || utf8_len == 0) return 0;
    ensure_target_focused();
    int legacy_term = is_legacy_terminal_hwnd(GetForegroundWindow());
    int use_scancode = legacy_term || (InterlockedCompareExchange(&g_low_uia_mode, 0, 0) != 0);
    int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8_ptr, (int)utf8_len, NULL, 0);
    if (wlen <= 0) return -1;
    wchar_t *wbuf = (wchar_t *)malloc((size_t)(wlen + 1) * sizeof(wchar_t));
    if (!wbuf) return -2;
    MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8_ptr, (int)utf8_len, wbuf, wlen);

    int rc = 0;
    for (int i = 0; i < wlen; i++) {
        if (sb_win_esc_down()) {
            rc = -99;
            break;
        }
        wchar_t ch = wbuf[i];
        if (ch == L'\r') continue;
        if (ch == L'\n') {
            INPUT down, up;
            init_vk_input(&down, VK_RETURN, 0);
            init_vk_input(&up, VK_RETURN, 1);
            if (SendInput(1, &down, sizeof(INPUT)) != 1) { rc = -3; break; }
            if (use_scancode) Sleep(legacy_term ? 14 : 10);
            if (SendInput(1, &up, sizeof(INPUT)) != 1) { rc = -3; break; }
            Sleep(legacy_term ? 22 : 15);
            continue;
        }
        if (use_scancode && ch >= 0x20 && ch <= 0x7E) {
            SHORT vks = VkKeyScanW(ch);
            if (vks != -1) {
                WORD vk = (WORD)(vks & 0xFF);
                int shift_state = (vks >> 8) & 0xFF;
                INPUT mods_down[3], mods_up[3], kd, ku;
                int mc = 0;
                if (shift_state & 1) init_vk_input(&mods_down[mc++], VK_SHIFT, 0);
                if (shift_state & 2) init_vk_input(&mods_down[mc++], VK_CONTROL, 0);
                if (shift_state & 4) init_vk_input(&mods_down[mc++], VK_MENU, 0);
                init_vk_input(&kd, vk, 0);
                init_vk_input(&ku, vk, 1);
                if (mc > 0) SendInput((UINT)mc, mods_down, sizeof(INPUT));
                if (SendInput(1, &kd, sizeof(INPUT)) != 1) { rc = -3; break; }
                Sleep(legacy_term ? 10 : 6);
                if (SendInput(1, &ku, sizeof(INPUT)) != 1) { rc = -3; break; }
                int uc = 0;
                if (shift_state & 4) init_vk_input(&mods_up[uc++], VK_MENU, 1);
                if (shift_state & 2) init_vk_input(&mods_up[uc++], VK_CONTROL, 1);
                if (shift_state & 1) init_vk_input(&mods_up[uc++], VK_SHIFT, 1);
                if (uc > 0) SendInput((UINT)uc, mods_up, sizeof(INPUT));
                Sleep(legacy_term ? 18 : 12);
                continue;
            }
        }
        INPUT in[2];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD;
        in[0].ki.wScan = (WORD)ch;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[0].ki.dwExtraInfo = SKYBLOOD_TAG;
        in[1].type = INPUT_KEYBOARD;
        in[1].ki.wScan = (WORD)ch;
        in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        in[1].ki.dwExtraInfo = SKYBLOOD_TAG;
        if (SendInput(2, in, sizeof(INPUT)) != 2) {
            rc = -3;
            break;
        }
        /* Measured Notepad floor to prevent dropped/repeated chars. */
        Sleep(15);
    }
    free(wbuf);
    return rc;
}

static WORD token_to_vk(const char *tok) {
    if (!tok || !tok[0]) return 0;
    if (strcmp(tok, "ctrl") == 0 || strcmp(tok, "control") == 0) return VK_CONTROL;
    if (strcmp(tok, "alt") == 0 || strcmp(tok, "option") == 0) return VK_MENU;
    if (strcmp(tok, "shift") == 0) return VK_SHIFT;
    if (strcmp(tok, "win") == 0 || strcmp(tok, "super") == 0 || strcmp(tok, "cmd") == 0 || strcmp(tok, "meta") == 0) return VK_LWIN;
    if (strcmp(tok, "enter") == 0 || strcmp(tok, "return") == 0) return VK_RETURN;
    if (strcmp(tok, "tab") == 0) return VK_TAB;
    if (strcmp(tok, "esc") == 0 || strcmp(tok, "escape") == 0) return VK_ESCAPE;
    if (strcmp(tok, "space") == 0) return VK_SPACE;
    if (strcmp(tok, "backspace") == 0 || strcmp(tok, "bs") == 0) return VK_BACK;
    if (strcmp(tok, "delete") == 0 || strcmp(tok, "del") == 0) return VK_DELETE;
    if (strcmp(tok, "up") == 0) return VK_UP;
    if (strcmp(tok, "down") == 0) return VK_DOWN;
    if (strcmp(tok, "left") == 0) return VK_LEFT;
    if (strcmp(tok, "right") == 0) return VK_RIGHT;
    if (strcmp(tok, "home") == 0) return VK_HOME;
    if (strcmp(tok, "end") == 0) return VK_END;
    if (strcmp(tok, "pageup") == 0 || strcmp(tok, "pgup") == 0) return VK_PRIOR;
    if (strcmp(tok, "pagedown") == 0 || strcmp(tok, "pgdn") == 0) return VK_NEXT;
    if (strcmp(tok, "plus") == 0 || strcmp(tok, "equal") == 0 || strcmp(tok, "equals") == 0 || strcmp(tok, "=") == 0) return VK_OEM_PLUS;
    if (strcmp(tok, "minus") == 0 || strcmp(tok, "-") == 0) return VK_OEM_MINUS;
    if (strcmp(tok, "add") == 0 || strcmp(tok, "numplus") == 0) return VK_ADD;
    if (strcmp(tok, "sub") == 0 || strcmp(tok, "subtract") == 0 || strcmp(tok, "numminus") == 0) return VK_SUBTRACT;
    if (strcmp(tok, "star") == 0 || strcmp(tok, "multiply") == 0 || strcmp(tok, "*") == 0) return VK_MULTIPLY;
    if (strcmp(tok, "slash") == 0 || strcmp(tok, "/") == 0) return VK_OEM_2;
    if (strcmp(tok, "backslash") == 0 || strcmp(tok, "\\") == 0) return VK_OEM_5;
    if (strcmp(tok, "period") == 0 || strcmp(tok, "dot") == 0 || strcmp(tok, ".") == 0) return VK_OEM_PERIOD;
    if (strcmp(tok, "comma") == 0 || strcmp(tok, ",") == 0) return VK_OEM_COMMA;
    if (strcmp(tok, "semicolon") == 0 || strcmp(tok, ";") == 0) return VK_OEM_1;
    if (strcmp(tok, "grave") == 0 || strcmp(tok, "backtick") == 0 || strcmp(tok, "`") == 0) return VK_OEM_3;
    if (strcmp(tok, "lbracket") == 0 || strcmp(tok, "[") == 0) return VK_OEM_4;
    if (strcmp(tok, "rbracket") == 0 || strcmp(tok, "]") == 0) return VK_OEM_6;
    if (strcmp(tok, "quote") == 0 || strcmp(tok, "'") == 0) return VK_OEM_7;
    if (strcmp(tok, "insert") == 0 || strcmp(tok, "ins") == 0) return VK_INSERT;
    if (strcmp(tok, "numenter") == 0 || strcmp(tok, "kpenter") == 0) return VK_RETURN;
    if (strcmp(tok, "pause") == 0) return VK_PAUSE;
    if (strcmp(tok, "break") == 0 || strcmp(tok, "cancel") == 0) return VK_CANCEL;
    if (strcmp(tok, "clear") == 0 || strcmp(tok, "clr") == 0) return VK_CLEAR;
    if (strcmp(tok, "scrolllock") == 0 || strcmp(tok, "scrlk") == 0) return VK_SCROLL;
    if (strcmp(tok, "numlock") == 0) return VK_NUMLOCK;
    if (strcmp(tok, "capslock") == 0) return VK_CAPITAL;
    if (strcmp(tok, "printscreen") == 0 || strcmp(tok, "prtsc") == 0 || strcmp(tok, "sysreq") == 0) return VK_SNAPSHOT;
    if (strcmp(tok, "apps") == 0 || strcmp(tok, "context") == 0) return VK_APPS;
    if (strcmp(tok, "mute") == 0 || strcmp(tok, "volumemute") == 0) return VK_VOLUME_MUTE;
    if (strcmp(tok, "volumeup") == 0 || strcmp(tok, "volup") == 0) return VK_VOLUME_UP;
    if (strcmp(tok, "volumedown") == 0 || strcmp(tok, "voldown") == 0) return VK_VOLUME_DOWN;
    if (strcmp(tok, "playpause") == 0 || strcmp(tok, "play") == 0) return VK_MEDIA_PLAY_PAUSE;
    if (strcmp(tok, "nexttrack") == 0) return VK_MEDIA_NEXT_TRACK;
    if (strcmp(tok, "prevtrack") == 0) return VK_MEDIA_PREV_TRACK;
    if (tok[0] == 'f' && tok[1] >= '1' && tok[1] <= '9') {
        int n = atoi(tok + 1);
        if (n >= 1 && n <= 24) return (WORD)(VK_F1 + (n - 1));
    }
    if (tok[1] == '\0') {
        unsigned char c = (unsigned char)tok[0];
        if (c >= 'a' && c <= 'z') return (WORD)('A' + (c - 'a'));
        if (c >= '0' && c <= '9') return (WORD)c;
    }
    return 0;
}

int32_t sb_win_press_combo(const uint8_t *combo_ptr, uint64_t combo_len) {
    if (sb_win_ghost_active()) return sb_ghost_key(combo_ptr, combo_len);
    if (!combo_ptr || combo_len == 0 || combo_len >= 128) return -1;
    ensure_target_focused();
    char buf[128];
    for (uint64_t i = 0; i < combo_len; i++) {
        buf[i] = (char)tolower(combo_ptr[i]);
    }
    buf[combo_len] = '\0';

    WORD vks[8];
    int exts[8];
    int count = 0;
    char *p = buf;
    while (*p && count < 8) {
        while (*p == ' ' || *p == '+') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != '+') p++;
        char saved = *p;
        *p = '\0';
        /* Trim trailing spaces */
        size_t tlen = strlen(start);
        while (tlen > 0 && start[tlen - 1] == ' ') start[--tlen] = '\0';
        WORD vk = token_to_vk(start);
        if (vk == 0) return -2;
        exts[count] = (strcmp(start, "numenter") == 0 || strcmp(start, "kpenter") == 0) ? 1 : 0;
        vks[count++] = vk;
        if (saved == '\0') break;
        p++;
    }
    if (count == 0) return -1;

    INPUT downs[8], ups[8];
    for (int i = 0; i < count; i++) {
        init_vk_input(&downs[i], vks[i], 0);
        if (exts[i]) downs[i].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    int un = 0;
    for (int i = count - 1; i >= 0; i--) {
        init_vk_input(&ups[un], vks[i], 1);
        if (exts[i]) ups[un].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        un++;
    }
    /* Send downs, brief hold for polled legacy/COBOL/DOS/3270 loops, then ups. */
    UINT sent_d = SendInput((UINT)count, downs, sizeof(INPUT));
    Sleep(18);
    UINT sent_u = SendInput((UINT)un, ups, sizeof(INPUT));
    UINT sent = sent_d + sent_u;
    int n = count + un;
    /* If SkyBlood itself deliberately sent VK_ESCAPE, clear the latched async bit
       so our own command does not trip the human-Esc emergency stop on the next step. */
    int has_ctrl = 0, has_shift = 0, has_ret = 0, has_clip = 0, has_n = 0;
    for (int i = 0; i < count; i++) {
        if (vks[i] == VK_ESCAPE) {
            Sleep(10);
            GetAsyncKeyState(VK_ESCAPE);
        }
        if (vks[i] == VK_CONTROL) has_ctrl = 1;
        if (vks[i] == VK_SHIFT) has_shift = 1;
        if (vks[i] == VK_RETURN) has_ret = 1;
        if (vks[i] == 'C' || vks[i] == 'X' || vks[i] == 'V') has_clip = 1;
        if (vks[i] == 'N') has_n = 1;
    }
    /* Give async Win32/UWP/Explorer queues time to process commits & clipboard ops before next step. */
    if (has_ctrl && has_shift && has_n) {
        Sleep(320);
    } else if (has_ret) {
        Sleep(150);
    } else if (has_ctrl && has_clip) {
        Sleep(130);
    } else {
        Sleep(45);
    }
    return (sent == (UINT)n) ? 0 : -3;
}

int32_t sb_win_capture_bmp(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge) {
    wchar_t wpath[512];
    if (utf8_to_wide_buf(path_ptr, (size_t)path_len, wpath, 512) <= 0) return -1;
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (sw <= 0 || sh <= 0) return -2;
    int dw = sw;
    int dh = sh;
    if (max_edge > 0 && (sw > max_edge || sh > max_edge)) {
        if (sw >= sh) {
            dw = max_edge;
            dh = (int)((int64_t)sh * max_edge / sw);
        } else {
            dh = max_edge;
            dw = (int)((int64_t)sw * max_edge / sh);
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
    }

    HDC screen = GetDC(NULL);
    if (!screen) return -3;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, dw, dh) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return -3;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, HALFTONE);
    BOOL ok = StretchBlt(mem, 0, 0, dw, dh, screen, 0, 0, sw, sh, SRCCOPY | CAPTUREBLT);

    int rc = -4;
    if (ok) {
        BITMAPINFOHEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = dw;
        bi.biHeight = dh;
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        DWORD stride = (DWORD)(((dw * 3) + 3) & ~3);
        DWORD img_size = stride * (DWORD)dh;
        uint8_t *pixels = (uint8_t *)malloc(img_size);
        if (pixels) {
            if (GetDIBits(mem, bmp, 0, (UINT)dh, pixels, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
                HANDLE hf = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hf != INVALID_HANDLE_VALUE) {
                    BITMAPFILEHEADER fh;
                    memset(&fh, 0, sizeof(fh));
                    fh.bfType = 0x4D42;
                    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
                    fh.bfSize = fh.bfOffBits + img_size;
                    DWORD wr = 0;
                    WriteFile(hf, &fh, sizeof(fh), &wr, NULL);
                    WriteFile(hf, &bi, sizeof(bi), &wr, NULL);
                    WriteFile(hf, pixels, img_size, &wr, NULL);
                    CloseHandle(hf);
                    rc = 0;
                }
            }
            free(pixels);
        }
    }

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return rc;
}

/* Lazy cached GDI+ active-window JPEG/PNG capture for On-Demand Vision (0 KB idle RAM until used;
   ~8-12 ms cached capture vs ~65 ms repeated LoadLibrary/Startup/Shutdown). */
typedef struct {
    UINT32 GdiplusVersion;
    void *DebugEventCallback;
    BOOL SuppressBackgroundThread;
    BOOL SuppressExternalCodecs;
} SbGdiplusStartupInput;

typedef struct {
    GUID Guid;
    ULONG NumberOfValues;
    ULONG Type;
    void *Value;
} SbEncoderParam;

typedef struct {
    UINT Count;
    SbEncoderParam Parameter[1];
} SbEncoderParams;

typedef int (WINAPI *GdiplusStartupFn)(ULONG_PTR *, const SbGdiplusStartupInput *, void *);
typedef int (WINAPI *GdipCreateBitmapFromHBITMAPFn)(HBITMAP, HPALETTE, void **);
typedef int (WINAPI *GdipSaveImageToFileFn)(void *, const wchar_t *, const CLSID *, const void *);
typedef int (WINAPI *GdipDisposeImageFn)(void *);

/* Windows GDI+ encoder CLSIDs: JPEG & PNG + EncoderQuality GUID */
static const CLSID kClsidJpegEncoder = {
    0x557CF401, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E }
};
static const CLSID kClsidPngEncoder = {
    0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E }
};
static const GUID kGuidEncoderQuality = {
    0x1D5BE4B5, 0xFA4A, 0x452D, { 0x9C, 0xDD, 0x5D, 0xB3, 0x51, 0x05, 0xE7, 0xEB }
};

static HMODULE g_gdip_mod = NULL;
static ULONG_PTR g_gdip_token = 0;
static GdipCreateBitmapFromHBITMAPFn g_gdip_from_hbmp = NULL;
static GdipSaveImageToFileFn g_gdip_save = NULL;
static GdipDisposeImageFn g_gdip_dispose = NULL;

static int ensure_gdip_loaded(void) {
    if (g_gdip_token && g_gdip_from_hbmp && g_gdip_save && g_gdip_dispose) return 1;
    if (!g_gdip_mod) g_gdip_mod = LoadLibraryW(L"gdiplus.dll");
    if (!g_gdip_mod) return 0;
    GdiplusStartupFn fn_start = (GdiplusStartupFn)(void *)GetProcAddress(g_gdip_mod, "GdiplusStartup");
    g_gdip_from_hbmp = (GdipCreateBitmapFromHBITMAPFn)(void *)GetProcAddress(g_gdip_mod, "GdipCreateBitmapFromHBITMAP");
    g_gdip_save = (GdipSaveImageToFileFn)(void *)GetProcAddress(g_gdip_mod, "GdipSaveImageToFile");
    g_gdip_dispose = (GdipDisposeImageFn)(void *)GetProcAddress(g_gdip_mod, "GdipDisposeImage");
    if (!fn_start || !g_gdip_from_hbmp || !g_gdip_save || !g_gdip_dispose) return 0;
    SbGdiplusStartupInput si;
    memset(&si, 0, sizeof(si));
    si.GdiplusVersion = 1;
    if (fn_start(&g_gdip_token, &si, NULL) != 0) {
        g_gdip_token = 0;
        return 0;
    }
    return 1;
}

static int32_t capture_screen_rect_impl(const wchar_t *wpath, int wlen, int sx, int sy, int sw, int sh, int32_t max_edge) {
    if (sw <= 0 || sh <= 0) return -2;

    int dw = sw, dh = sh;
    if (max_edge > 0 && (sw > max_edge || sh > max_edge)) {
        if (sw >= sh) {
            dw = max_edge;
            dh = (int)((int64_t)sh * max_edge / sw);
        } else {
            dh = max_edge;
            dw = (int)((int64_t)sw * max_edge / sh);
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
    }

    if (!ensure_gdip_loaded()) return -5;

    HDC screen = GetDC(NULL);
    if (!screen) return -3;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, dw, dh) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return -3;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, HALFTONE);
    BOOL ok = StretchBlt(mem, 0, 0, dw, dh, screen, sx, sy, sw, sh, SRCCOPY | CAPTUREBLT);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);

    int use_jpg = (wlen >= 4 && (_wcsicmp(wpath + wlen - 4, L".jpg") == 0)) ||
                  (wlen >= 5 && (_wcsicmp(wpath + wlen - 5, L".jpeg") == 0));

    int rc = -4;
    if (ok) {
        void *gimg = NULL;
        if (g_gdip_from_hbmp(bmp, NULL, &gimg) == 0 && gimg) {
            if (use_jpg) {
                ULONG qual = 74; /* Crisp edges & colors for canvas critique + small payload */
                SbEncoderParams ep;
                ep.Count = 1;
                ep.Parameter[0].Guid = kGuidEncoderQuality;
                ep.Parameter[0].NumberOfValues = 1;
                ep.Parameter[0].Type = 4; /* EncoderParameterValueTypeLong */
                ep.Parameter[0].Value = &qual;
                if (g_gdip_save(gimg, wpath, &kClsidJpegEncoder, &ep) == 0) rc = 0;
            } else {
                if (g_gdip_save(gimg, wpath, &kClsidPngEncoder, NULL) == 0) rc = 0;
            }
            g_gdip_dispose(gimg);
        }
    }
    DeleteObject(bmp);
    return rc;
}

/* Shared GDI+ HBITMAP -> JPG/PNG saver (used by Ghost Desktop Vision capture!). */
int32_t sb_win_save_hbmp_img(HBITMAP bmp, const wchar_t *wpath) {
    if (!bmp || !wpath || !wpath[0]) return -1;
    if (!ensure_gdip_loaded()) return -2;
    size_t wlen = wcslen(wpath);
    int use_jpg = (wlen >= 4 && (_wcsicmp(wpath + wlen - 4, L".jpg") == 0)) ||
                  (wlen >= 5 && (_wcsicmp(wpath + wlen - 5, L".jpeg") == 0));
    int rc = -4;
    void *gimg = NULL;
    if (g_gdip_from_hbmp(bmp, NULL, &gimg) == 0 && gimg) {
        if (use_jpg) {
            ULONG qual = 74;
            SbEncoderParams ep;
            ep.Count = 1;
            ep.Parameter[0].Guid = kGuidEncoderQuality;
            ep.Parameter[0].NumberOfValues = 1;
            ep.Parameter[0].Type = 4;
            ep.Parameter[0].Value = &qual;
            if (g_gdip_save(gimg, wpath, &kClsidJpegEncoder, &ep) == 0) rc = 0;
        } else {
            if (g_gdip_save(gimg, wpath, &kClsidPngEncoder, NULL) == 0) rc = 0;
        }
        g_gdip_dispose(gimg);
    }
    return rc;
}

int32_t sb_win_is_hung(void) {
    HWND hwnd = active_target_hwnd();
    if (!hwnd || is_skyblood_window(hwnd)) return 0;
    return IsHungAppWindow(hwnd) ? 1 : 0;
}

int32_t sb_win_target_uipi_blocked(void) {
    HWND hwnd = active_target_hwnd();
    if (!hwnd || is_skyblood_window(hwnd)) return 0;
    if (self_is_elevated()) return 0;
    return hwnd_is_elevated(hwnd) ? 1 : 0;
}

/* Smooth fine vertical drag for opaque custom-drawn DAW knobs, VST sliders, and faders. */
int32_t sb_win_knob_drag(int32_t cx, int32_t cy, int32_t delta_y) {
    ensure_target_focused();
    if (sb_win_esc_down()) return -99;
    if (!SetCursorPos(cx, cy)) return -1;
    sb_cursor_set_dragging(1);
    sb_cursor_pulse();
    timeBeginPeriod(1);
    Sleep(18);
    INPUT down;
    memset(&down, 0, sizeof(down));
    down.type = INPUT_MOUSE;
    down.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    down.mi.dwExtraInfo = SKYBLOOD_TAG;
    if (SendInput(1, &down, sizeof(INPUT)) != 1) { timeEndPeriod(1); sb_cursor_set_dragging(0); return -2; }
    int steps = abs(delta_y) / 2;
    if (steps < 4) steps = 4;
    if (steps > 90) steps = 90;
    int rc = 0;
    for (int i = 1; i <= steps; i++) {
        if (sb_win_esc_down()) { rc = -99; break; }
        int ny = cy + (int)((int64_t)delta_y * i / steps);
        SetCursorPos(cx, ny);
        Sleep(6);
    }
    INPUT up;
    memset(&up, 0, sizeof(up));
    up.type = INPUT_MOUSE;
    up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    up.mi.dwExtraInfo = SKYBLOOD_TAG;
    SendInput(1, &up, sizeof(INPUT));
    timeEndPeriod(1);
    sb_cursor_set_dragging(0);
    Sleep(15);
    return rc;
}

int32_t sb_win_capture_rect_png(const uint8_t *path_ptr, uint64_t path_len, int32_t cl, int32_t ct, int32_t cr, int32_t cb, int32_t max_edge) {
    if (sb_win_ghost_active()) return sb_ghost_capture_png(path_ptr, path_len, max_edge);
    wchar_t wpath[512];
    int wlen = utf8_to_wide_buf(path_ptr, (size_t)path_len, wpath, 512);
    if (wlen <= 0) return -1;
    /* Virtual desktop bounds support multi-monitor & negative-X secondary displays cleanly! */
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vr = vx + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vb = vy + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (cl < vx) cl = vx;
    if (ct < vy) ct = vy;
    if (cr > vr) cr = vr;
    if (cb > vb) cb = vb;
    if (cr - cl < 40 || cb - ct < 40) return -2;
    return capture_screen_rect_impl(wpath, wlen, cl, ct, cr - cl, cb - ct, max_edge);
}

int32_t sb_win_capture_window_png(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge) {
    if (sb_win_ghost_active()) return sb_ghost_capture_png(path_ptr, path_len, max_edge);
    wchar_t wpath[512];
    int wlen = utf8_to_wide_buf(path_ptr, (size_t)path_len, wpath, 512);
    if (wlen <= 0) return -1;

    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vr = vx + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vb = vy + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    int sx = 0, sy = 0;
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    HWND hwnd = active_target_hwnd();
    if (hwnd && !is_skyblood_window(hwnd)) {
        RECT wr = {0, 0, 0, 0};
        if (GetWindowRect(hwnd, &wr) && (wr.right - wr.left) >= 120 && (wr.bottom - wr.top) >= 80) {
            if (wr.left < vx) wr.left = vx;
            if (wr.top < vy) wr.top = vy;
            if (wr.right > vr) wr.right = vr;
            if (wr.bottom > vb) wr.bottom = vb;
            if ((wr.right - wr.left) >= 120 && (wr.bottom - wr.top) >= 80) {
                sx = wr.left; sy = wr.top;
                sw = wr.right - wr.left;
                sh = wr.bottom - wr.top;
            }
        }
    }
    return capture_screen_rect_impl(wpath, wlen, sx, sy, sw, sh, max_edge);
}

static int wcs_contains_ci(const wchar_t *haystack, const wchar_t *needle) {
    if (!haystack || !needle || !needle[0]) return 0;
    size_t nlen = wcslen(needle);
    size_t hlen = wcslen(haystack);
    if (nlen > hlen) return 0;
    for (size_t i = 0; i <= hlen - nlen; i++) {
        if (_wcsnicmp(haystack + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

/* Forward-declare cached snapshot elements so sb_win_click_label can click Swatches & cached items in 0.01 ms. */
typedef struct {
    int32_t cx;
    int32_t cy;
    wchar_t name[40];
} SnapElem;

static HWND g_snap_hwnd = NULL;
static SnapElem g_snap_elems[128];
static int g_snap_elem_count = 0;

static int same_process_hwnd(HWND a, HWND b) {
    if (!a || !b) return 0;
    DWORD pa = 0, pb = 0;
    GetWindowThreadProcessId(a, &pa);
    GetWindowThreadProcessId(b, &pb);
    return (pa != 0 && pa == pb);
}

int32_t sb_win_click_label(const uint8_t *label_ptr, uint64_t label_len) {
    if (sb_win_ghost_active()) return sb_ghost_click_label(label_ptr, label_len);
    wchar_t wlabel[256];
    if (utf8_to_wide_buf(label_ptr, (size_t)label_len, wlabel, 256) <= 0) return -1;
    HWND hwnd = active_target_hwnd();
    if (!hwnd) return -2;

    /* Fast path: exact match in latest snapshot cache (covers pixel-detected art Swatches too!). */
    if (g_snap_hwnd && (hwnd == g_snap_hwnd || same_process_hwnd(hwnd, g_snap_hwnd))) {
        for (int i = 0; i < g_snap_elem_count; i++) {
            if (g_snap_elems[i].name[0] && _wcsicmp(g_snap_elems[i].name, wlabel) == 0) {
                return sb_win_click(g_snap_elems[i].cx, g_snap_elems[i].cy, 0, 1);
            }
        }
    }

    HRESULT hr_init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_init = SUCCEEDED(hr_init);

    IUIAutomation *uia = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation, (void **)&uia);
    if (FAILED(hr) || !uia) {
        if (did_init) CoUninitialize();
        return -3;
    }

    int rc = -4;
    IUIAutomationElement *root = NULL;
    if (SUCCEEDED(IUIAutomation_ElementFromHandle(uia, hwnd, &root)) && root) {
        IUIAutomationCondition *cond = NULL;
        if (SUCCEEDED(IUIAutomation_CreateTrueCondition(uia, &cond)) && cond) {
            IUIAutomationElementArray *arr = NULL;
            if (SUCCEEDED(IUIAutomationElement_FindAll(root, TreeScope_Descendants, cond, &arr)) && arr) {
                int len = 0;
                IUIAutomationElementArray_get_Length(arr, &len);
                int max_scan = len < 650 ? len : 650;
                int found_x = 0, found_y = 0;
                int found_exact = 0, found_sub = 0;
                size_t best_sub_len = 9999;
                for (int i = 0; i < max_scan; i++) {
                    IUIAutomationElement *el = NULL;
                    if (FAILED(IUIAutomationElementArray_GetElement(arr, i, &el)) || !el) continue;
                    /* Skip offscreen elements so we never click hidden tabs/buttons. */
                    BOOL off = FALSE;
                    IUIAutomationElement_get_CurrentIsOffscreen(el, &off);
                    if (off) {
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    /* Privacy rule: never inspect or target password fields */
                    BOOL is_pw = FALSE;
                    IUIAutomationElement_get_CurrentIsPassword(el, &is_pw);
                    if (is_pw) {
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    BOOL enabled = TRUE;
                    IUIAutomationElement_get_CurrentIsEnabled(el, &enabled);
                    BSTR name = NULL;
                    if (SUCCEEDED(IUIAutomationElement_get_CurrentName(el, &name)) && name) {
                        int exact = (_wcsicmp(name, wlabel) == 0);
                        int sub = (!exact && enabled && wcs_contains_ci(name, wlabel));
                        size_t nlen = wcslen(name);
                        if ((exact && enabled) || (exact && !found_exact) || (sub && !found_exact && nlen < best_sub_len)) {
                            RECT r = {0, 0, 0, 0};
                            if (SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r))) {
                                if (r.right > r.left && r.bottom > r.top) {
                                    found_x = (r.left + r.right) / 2;
                                    found_y = (r.top + r.bottom) / 2;
                                    if (exact && enabled) {
                                        found_exact = 1;
                                    } else if (exact) {
                                        found_sub = 1;
                                    } else {
                                        found_sub = 1;
                                        best_sub_len = nlen;
                                    }
                                }
                            }
                        }
                        SysFreeString(name);
                    }
                    IUIAutomationElement_Release(el);
                    if (found_exact) break;
                }
                IUIAutomationElementArray_Release(arr);
                if (found_exact || found_sub) {
                    rc = sb_win_click(found_x, found_y, 0, 1);
                }
            }
            IUIAutomationCondition_Release(cond);
        }
        IUIAutomationElement_Release(root);
    }

    IUIAutomation_Release(uia);
    if (did_init) CoUninitialize();
    /* 0-token Windows.Media.Ocr fallback when UIA couldn't find the label (RDP / COBOL / canvas apps). */
    if (rc != 0 && label_ptr && label_len > 0 && label_len < 120) {
        char u8[128];
        memcpy(u8, label_ptr, (size_t)label_len);
        u8[label_len] = '\0';
        int32_t ox = 0, oy = 0;
        if (sb_ocr_find_label_in_hwnd(hwnd, u8, &ox, &oy)) {
            rc = sb_win_click(ox, oy, 0, 1);
        }
    }
    return rc;
}

/* ---------- Universal text-only UI Automation snapshot ---------- */

static void buf_append(uint8_t *buf, uint64_t cap, uint64_t *pos, const char *s, size_t len) {
    if (!buf || !pos || !s || len == 0 || *pos >= cap - 1) return;
    uint64_t avail = (cap - 1) - *pos;
    if (len > avail) len = (size_t)avail;
    memcpy(buf + *pos, s, len);
    *pos += (uint64_t)len;
    buf[*pos] = '\0';
}

static void buf_append_cstr(uint8_t *buf, uint64_t cap, uint64_t *pos, const char *s) {
    if (s) buf_append(buf, cap, pos, s, strlen(s));
}

static void buf_append_int(uint8_t *buf, uint64_t cap, uint64_t *pos, int32_t v) {
    char tmp[32];
    int n = 0;
    unsigned int uv;
    if (v < 0) {
        tmp[n++] = '-';
        uv = (unsigned int)(-(int64_t)v);
    } else {
        uv = (unsigned int)v;
    }
    char rev[32];
    int r = 0;
    if (uv == 0) {
        rev[r++] = '0';
    } else {
        while (uv > 0 && r < 30) {
            rev[r++] = (char)('0' + (uv % 10));
            uv /= 10;
        }
    }
    while (r > 0) tmp[n++] = rev[--r];
    buf_append(buf, cap, pos, tmp, (size_t)n);
}

static void buf_append_wide_sanitized(uint8_t *buf, uint64_t cap, uint64_t *pos, const wchar_t *ws, int max_chars) {
    if (!ws || max_chars <= 0) return;
    /* Truncate on UTF-16 code-point boundary first, then convert to valid UTF-8. */
    wchar_t clipped[128];
    int cmax = max_chars < 120 ? max_chars : 120;
    int wlen = 0;
    while (ws[wlen] != L'\0' && wlen < cmax) {
        wchar_t wc = ws[wlen];
        if (wc == L'\r' || wc == L'\n' || wc == L'\t' || wc == L'"') wc = L' ';
        clipped[wlen++] = wc;
    }
    /* Avoid splitting a UTF-16 surrogate pair. */
    if (wlen > 0 && clipped[wlen - 1] >= 0xD800 && clipped[wlen - 1] <= 0xDBFF) {
        wlen--;
    }
    if (wlen == 0) return;
    char utf8[512];
    int n = WideCharToMultiByte(CP_UTF8, 0, clipped, wlen, utf8, (int)sizeof(utf8), NULL, NULL);
    if (n <= 0) return;
    /* Only append if the entire valid UTF-8 sequence fits. */
    if (*pos + (uint64_t)n < cap - 1) {
        buf_append(buf, cap, pos, utf8, (size_t)n);
    }
}

static const char *uia_role_name(CONTROLTYPEID ct, int *out_interactive, int *out_container) {
    *out_interactive = 0;
    *out_container = 0;
    switch (ct) {
        case UIA_ButtonControlTypeId:       *out_interactive = 1; return "Btn";
        case UIA_SplitButtonControlTypeId:  *out_interactive = 1; return "SplitBtn";
        case UIA_EditControlTypeId:         *out_interactive = 1; return "Edit";
        case UIA_HyperlinkControlTypeId:    *out_interactive = 1; return "Link";
        case UIA_TabItemControlTypeId:      *out_interactive = 1; return "Tab";
        case UIA_MenuItemControlTypeId:     *out_interactive = 1; return "Menu";
        case UIA_CheckBoxControlTypeId:     *out_interactive = 1; return "Check";
        case UIA_RadioButtonControlTypeId:  *out_interactive = 1; return "Radio";
        case UIA_ComboBoxControlTypeId:     *out_interactive = 1; return "Combo";
        case UIA_ListItemControlTypeId:     *out_interactive = 1; return "Item";
        case UIA_DataItemControlTypeId:     *out_interactive = 1; return "DataItem";
        case UIA_TreeItemControlTypeId:     *out_interactive = 1; return "TreeItem";
        case UIA_SliderControlTypeId:       *out_interactive = 1; return "Slider";
        case UIA_CustomControlTypeId:       *out_interactive = 1; return "Custom";
        case UIA_DocumentControlTypeId:     *out_container = 1;   return "Doc";
        case UIA_PaneControlTypeId:         *out_container = 1;   return "Pane";
        case UIA_ListControlTypeId:         *out_container = 1;   return "List";
        case UIA_TextControlTypeId:                               return "Text";
        default:                                                  return NULL;
    }
}

static int is_window_chrome_control(CONTROLTYPEID ct, const wchar_t *name) {
    if (!name || !name[0]) return 0;
    if (ct == UIA_MenuItemControlTypeId && (_wcsicmp(name, L"System") == 0 || _wcsicmp(name, L"Syst\x00E8me") == 0)) return 1;
    if (ct == UIA_ButtonControlTypeId) {
        if (_wcsicmp(name, L"Minimize") == 0 || _wcsicmp(name, L"Maximize") == 0 ||
            _wcsicmp(name, L"Restore") == 0 || _wcsicmp(name, L"Close") == 0 ||
            _wcsnicmp(name, L"Minimize ", 9) == 0 || _wcsnicmp(name, L"Maximize ", 9) == 0 ||
            _wcsnicmp(name, L"Close ", 6) == 0 ||
            _wcsicmp(name, L"R\x00E9duire") == 0 || _wcsicmp(name, L"Agrandir") == 0 ||
            _wcsicmp(name, L"Restaurer") == 0 || _wcsicmp(name, L"Fermer") == 0 ||
            _wcsnicmp(name, L"R\x00E9duire ", 8) == 0 || _wcsnicmp(name, L"Agrandir ", 9) == 0 ||
            _wcsnicmp(name, L"Fermer ", 7) == 0) {
            return 1;
        }
    }
    return 0;
}

static int name_hints_secret(const wchar_t *name) {
    if (!name || !name[0]) return 0;
    return wcs_contains_ci(name, L"password")
        || wcs_contains_ci(name, L"passcode")
        || wcs_contains_ci(name, L"passphrase")
        || wcs_contains_ci(name, L"mot de passe")
        || wcs_contains_ci(name, L"secret")
        || wcs_contains_ci(name, L"token")
        || wcs_contains_ci(name, L"api key")
        || wcs_contains_ci(name, L"credit card")
        || wcs_contains_ci(name, L"carte bancaire")
        || wcs_contains_ci(name, L"cvv")
        || wcs_contains_ci(name, L"ssn")
        || wcs_contains_ci(name, L"pin")
        || wcs_contains_ci(name, L"seed")
        || wcs_contains_ci(name, L"otp")
        || wcs_contains_ci(name, L"auth code")
        || wcs_contains_ci(name, L"code de v\x00E9rification")
        || wcs_contains_ci(name, L"recovery");
}

static int color_close(uint8_t r1, uint8_t g1, uint8_t b1, uint8_t r2, uint8_t g2, uint8_t b2, int tol) {
    return abs((int)r1 - (int)r2) <= tol &&
           abs((int)g1 - (int)g2) <= tol &&
           abs((int)b1 - (int)b2) <= tol;
}

/* Fast local (~2ms) pixel-margin detector: finds an inner uniform content/canvas/page
   rect inside a larger workspace pane (e.g. Paint canvas, Word/PDF page on grey surround)
   without sending any screenshot to the model. */
static int detect_inner_content_rect(RECT pane, RECT *out_rect) {
    int pw = pane.right - pane.left;
    int ph = pane.bottom - pane.top;
    if (pw < 240 || ph < 180) return 0;

    int sw = 240;
    int sh = (int)((int64_t)ph * sw / pw);
    if (sh < 60) sh = 60;
    if (sh > 160) sh = 160;

    HDC screen = GetDC(NULL);
    if (!screen) return 0;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, sw, sh) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return 0;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, COLORONCOLOR);
    BOOL ok = StretchBlt(mem, 0, 0, sw, sh, screen, pane.left, pane.top, pw, ph, SRCCOPY | CAPTUREBLT);

    int found = 0;
    if (ok) {
        BITMAPINFOHEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = sw;
        bi.biHeight = -sh; /* top-down */
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        int stride = ((sw * 3) + 3) & ~3;
        uint8_t *px = (uint8_t *)malloc((size_t)stride * (size_t)sh);
        if (px && GetDIBits(mem, bmp, 0, (UINT)sh, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
            /* Compare candidate inner origin (top-left interior vs center) against outer right/bottom margins. */
            const uint8_t *p_right = px + (sh / 2) * stride + (sw - 4) * 3;
            const uint8_t *p_bot   = px + (sh - 4) * stride + (sw / 2) * 3;
            const uint8_t *p_tl    = px + 4 * stride + 4 * 3;
            const uint8_t *p_mid   = px + (sh / 2) * stride + (sw / 2) * 3;

            int bg_idx = -1;
            uint8_t bg_b = 0, bg_g = 0, bg_r = 0;
            uint8_t fg_b = 0, fg_g = 0, fg_r = 0;
            if (!color_close(p_tl[2], p_tl[1], p_tl[0], p_right[2], p_right[1], p_right[0], 18)) {
                bg_b = p_right[0]; bg_g = p_right[1]; bg_r = p_right[2];
                fg_b = p_tl[0];    fg_g = p_tl[1];    fg_r = p_tl[2];
                bg_idx = 0;
            } else if (!color_close(p_mid[2], p_mid[1], p_mid[0], p_right[2], p_right[1], p_right[0], 18) &&
                       color_close(p_tl[2], p_tl[1], p_tl[0], p_right[2], p_right[1], p_right[0], 18)) {
                bg_b = p_right[0]; bg_g = p_right[1]; bg_r = p_right[2];
                fg_b = p_mid[0];   fg_g = p_mid[1];   fg_r = p_mid[2];
                bg_idx = 1;
            } else if (!color_close(p_tl[2], p_tl[1], p_tl[0], p_bot[2], p_bot[1], p_bot[0], 18)) {
                bg_b = p_bot[0]; bg_g = p_bot[1]; bg_r = p_bot[2];
                fg_b = p_tl[0];  fg_g = p_tl[1];  fg_r = p_tl[2];
                bg_idx = 2;
            }

            if (bg_idx >= 0) {
                /* Start flood-bounded scan from the seed pixel (top-left or center). */
                int sx = (bg_idx == 1) ? (sw / 2) : 4;
                int sy = (bg_idx == 1) ? (sh / 2) : 4;
                int min_x = sx, max_x = sx, min_y = sy, max_y = sy;

                /* Expand right along sy while pixel is NOT the surround bg color. */
                while (max_x + 1 < sw) {
                    const uint8_t *p = px + sy * stride + (max_x + 1) * 3;
                    if (color_close(p[2], p[1], p[0], bg_r, bg_g, bg_b, 16)) break;
                    max_x++;
                }
                while (min_x - 1 >= 0) {
                    const uint8_t *p = px + sy * stride + (min_x - 1) * 3;
                    if (color_close(p[2], p[1], p[0], bg_r, bg_g, bg_b, 16)) break;
                    min_x--;
                }
                /* Expand down/up along midpoint x while pixel is NOT surround bg color. */
                int mx = (min_x + max_x) / 2;
                while (max_y + 1 < sh) {
                    const uint8_t *p = px + (max_y + 1) * stride + mx * 3;
                    if (color_close(p[2], p[1], p[0], bg_r, bg_g, bg_b, 16)) break;
                    max_y++;
                }
                while (min_y - 1 >= 0) {
                    const uint8_t *p = px + (min_y - 1) * stride + mx * 3;
                    if (color_close(p[2], p[1], p[0], bg_r, bg_g, bg_b, 16)) break;
                    min_y--;
                }

                /* Validate: inner rect should be meaningful (10%..95% of pane) and match fg seed cleanly. */
                int rw = max_x - min_x + 1;
                int rh = max_y - min_y + 1;
                double area_frac = ((double)rw * (double)rh) / ((double)sw * (double)sh);
                (void)fg_r; (void)fg_g; (void)fg_b;
                if (rw >= 24 && rh >= 24 && area_frac >= 0.08 && area_frac <= 0.96) {
                    out_rect->left   = pane.left + (int)((int64_t)min_x * pw / sw);
                    out_rect->top    = pane.top  + (int)((int64_t)min_y * ph / sh);
                    out_rect->right  = pane.left + (int)((int64_t)(max_x + 1) * pw / sw);
                    out_rect->bottom = pane.top  + (int)((int64_t)(max_y + 1) * ph / sh);
                    found = 1;
                }
            }
        }
        if (px) free(px);
    }

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return found;
}

uint64_t sb_win_window_visual_hash(void) {
    if (sb_win_ghost_active()) return sb_ghost_visual_hash();
    HWND hwnd = active_target_hwnd();
    if (!hwnd || is_skyblood_window(hwnd)) return 0;
    RECT wr = {0, 0, 0, 0};
    if (!GetWindowRect(hwnd, &wr)) return 0;
    int pw = wr.right - wr.left;
    int ph = wr.bottom - wr.top;
    if (pw < 32 || ph < 32) return 0;

    int sw = 96;
    int sh = 64;
    HDC screen = GetDC(NULL);
    if (!screen) return 0;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, sw, sh) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return 0;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, COLORONCOLOR);
    BOOL ok = StretchBlt(mem, 0, 0, sw, sh, screen, wr.left, wr.top, pw, ph, SRCCOPY | CAPTUREBLT);

    uint64_t h = 14695981039346656037ULL;
    if (ok) {
        BITMAPINFOHEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = sw;
        bi.biHeight = -sh;
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        int stride = ((sw * 3) + 3) & ~3;
        uint8_t *px = (uint8_t *)malloc((size_t)stride * (size_t)sh);
        if (px && GetDIBits(mem, bmp, 0, (UINT)sh, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
            for (int y = 0; y < sh; y++) {
                const uint8_t *row = px + y * stride;
                for (int x = 0; x < sw * 3; x++) {
                    /* Quantize slightly (>> 3) to ignore minor cursor/antialias flicker. */
                    uint8_t q = (uint8_t)(row[x] >> 3);
                    h ^= (uint64_t)q;
                    h *= 1099511628211ULL;
                }
            }
        }
        if (px) free(px);
    }

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return h;
}

/* Event-driven UI settle wait: polls foreground HWND + visual hash every 25ms until
   a transition finishes and stabilizes for 2 consecutive frames (~50ms), or max_ms elapses. */
int32_t sb_win_wait_settle(int32_t max_ms) {
    if (max_ms < 60) max_ms = 60;
    if (max_ms > 4000) max_ms = 4000;
    HWND start_fg = GetForegroundWindow();
    uint64_t prev_h = sb_win_window_visual_hash();
    int elapsed = 0;
    int saw_change = 0;
    int stable = 0;
    while (elapsed < max_ms) {
        if (sb_win_esc_down()) return -99;
        Sleep(25);
        elapsed += 25;
        HWND cur_fg = GetForegroundWindow();
        uint64_t cur_h = sb_win_window_visual_hash();
        if (cur_fg != start_fg || (cur_h != 0 && cur_h != prev_h)) {
            saw_change = 1;
            stable = 0;
            start_fg = cur_fg;
            prev_h = cur_h;
        } else {
            stable++;
            if (saw_change && stable >= 2) break;
            if (!saw_change && elapsed >= 150) break;
        }
    }
    return 0;
}

/* Non-stealing UIA Invoke / Toggle / Select attempt — clicks standard Win32/WinUI controls
   WITHOUT moving the cursor or stealing focus. Returns 1 if invoked, 0 to fall back to mouse click. */
static int try_uia_invoke_element(HWND hwnd, const wchar_t *name, int target_cx, int target_cy) {
    if (!hwnd || !name || !name[0]) return 0;
    HRESULT hr_i = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_init = SUCCEEDED(hr_i);
    int invoked = 0;
    IUIAutomation *uia = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation, (void **)&uia)) && uia) {
        IUIAutomationElement *root = NULL;
        if (SUCCEEDED(IUIAutomation_ElementFromHandle(uia, hwnd, &root)) && root) {
            VARIANT vname;
            VariantInit(&vname);
            vname.vt = VT_BSTR;
            vname.bstrVal = SysAllocString(name);
            IUIAutomationCondition *cond = NULL;
            if (vname.bstrVal && SUCCEEDED(IUIAutomation_CreatePropertyCondition(uia, UIA_NamePropertyId, vname, &cond)) && cond) {
                IUIAutomationElement *el = NULL;
                if (SUCCEEDED(IUIAutomationElement_FindFirst(root, TreeScope_Descendants, cond, &el)) && el) {
                    BOOL en = FALSE;
                    RECT r = {0, 0, 0, 0};
                    if (SUCCEEDED(IUIAutomationElement_get_CurrentIsEnabled(el, &en)) && en &&
                        SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r)) &&
                        r.right > r.left && r.bottom > r.top) {
                        int cx = (r.left + r.right) / 2;
                        int cy = (r.top + r.bottom) / 2;
                        if (abs(cx - target_cx) <= 28 && abs(cy - target_cy) <= 28) {
                            IUIAutomationInvokePattern *ip = NULL;
                            IUIAutomationTogglePattern *tp = NULL;
                            IUIAutomationSelectionItemPattern *sp = NULL;
                            if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, UIA_InvokePatternId, &IID_IUIAutomationInvokePattern, (void **)&ip)) && ip) {
                                if (SUCCEEDED(IUIAutomationInvokePattern_Invoke(ip))) invoked = 1;
                                IUIAutomationInvokePattern_Release(ip);
                            } else if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, UIA_TogglePatternId, &IID_IUIAutomationTogglePattern, (void **)&tp)) && tp) {
                                if (SUCCEEDED(IUIAutomationTogglePattern_Toggle(tp))) invoked = 1;
                                IUIAutomationTogglePattern_Release(tp);
                            } else if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, UIA_SelectionItemPatternId, &IID_IUIAutomationSelectionItemPattern, (void **)&sp)) && sp) {
                                if (SUCCEEDED(IUIAutomationSelectionItemPattern_Select(sp))) invoked = 1;
                                IUIAutomationSelectionItemPattern_Release(sp);
                            }
                        }
                    }
                    IUIAutomationElement_Release(el);
                }
                IUIAutomationCondition_Release(cond);
            }
            VariantClear(&vname);
            IUIAutomationElement_Release(root);
        }
        IUIAutomation_Release(uia);
    }
    if (did_init) CoUninitialize();
    return invoked;
}

int32_t sb_win_click_element(int32_t id, int32_t button, int32_t count) {
    if (sb_win_ghost_active()) return sb_ghost_click_element(id, button, count);
    if (id < 1 || id > g_snap_elem_count) return -1;
    /* Safety check: refuse stale element click if a different app took focus (allow same-PID ribbon popups). */
    HWND fg = GetForegroundWindow();
    if (g_snap_hwnd && fg && fg != g_snap_hwnd && !is_skyblood_window(fg) && !same_process_hwnd(fg, g_snap_hwnd)) {
        return -2;
    }
    /* Prefer focus-free, cursor-free UIA Invoke/Toggle/Select for native Win32/WinUI controls.
       Skip TreeScope_Descendants scan on giant Chromium/Gecko windows to avoid 50-150ms fallback lag. */
    if (button == 0 && count == 1 && g_snap_hwnd && g_snap_elems[id - 1].name[0]) {
        wchar_t tcls[64] = {0};
        GetClassNameW(g_snap_hwnd, tcls, 63);
        int is_browser = str_contains_ci(tcls, L"Chrome_WidgetWin") || str_contains_ci(tcls, L"MozillaWindowClass");
        if (!is_browser && try_uia_invoke_element(g_snap_hwnd, g_snap_elems[id - 1].name, g_snap_elems[id - 1].cx, g_snap_elems[id - 1].cy)) {
            return 0;
        }
    }
    if (g_snap_hwnd && is_skyblood_window(fg)) {
        force_foreground(g_snap_hwnd);
    }
    return sb_win_click(g_snap_elems[id - 1].cx, g_snap_elems[id - 1].cy, button, count);
}

int32_t sb_win_scroll_element(int32_t id, int32_t dx, int32_t dy) {
    if (sb_win_ghost_active()) return sb_ghost_scroll(dx, dy);
    if (id < 1 || id > g_snap_elem_count) return -1;
    HWND fg = GetForegroundWindow();
    if (g_snap_hwnd && fg && fg != g_snap_hwnd && !is_skyblood_window(fg) && !same_process_hwnd(fg, g_snap_hwnd)) {
        return -2;
    }
    if (g_snap_hwnd && is_skyblood_window(fg)) {
        force_foreground(g_snap_hwnd);
    }
    SetCursorPos(g_snap_elems[id - 1].cx, g_snap_elems[id - 1].cy);
    Sleep(25);
    return sb_win_scroll(dx, dy);
}

/* Nearest human-readable name for a solid RGB color swatch (used in art-app palettes). */
static const char *classify_swatch_rgb(uint8_t r, uint8_t g, uint8_t b) {
    static const struct { uint8_t r, g, b; const char *name; } pal[] = {
        {   0,   0,   0, "Black" },
        { 127, 127, 127, "DarkGray" },
        { 136,   0,  21, "DarkRed" },
        { 237,  28,  36, "Red" },
        { 255, 127,  39, "Orange" },
        { 255, 242,   0, "Yellow" },
        {  34, 177,  76, "Green" },
        {   0, 162, 232, "Turquoise" },
        {  63,  72, 204, "Indigo" },
        { 163,  73, 164, "Purple" },
        { 255, 255, 255, "White" },
        { 195, 195, 195, "LightGray" },
        { 185, 122,  87, "Brown" },
        { 255, 174, 201, "Pink" },
        { 255, 201,  14, "Gold" },
        { 239, 228, 176, "LightYellow" },
        { 181, 230,  29, "Lime" },
        { 153, 217, 234, "LightBlue" },
        { 112, 146, 190, "BlueGray" },
        { 200, 191, 231, "Lavender" },
    };
    int best_i = 0;
    int best_d = 1000000;
    for (int i = 0; i < (int)(sizeof(pal) / sizeof(pal[0])); i++) {
        int dr = (int)r - (int)pal[i].r;
        int dg = (int)g - (int)pal[i].g;
        int db = (int)b - (int)pal[i].b;
        int d = dr * dr + dg * dg + db * db;
        if (d < best_d) { best_d = d; best_i = i; }
    }
    return pal[best_i].name;
}

extern int32_t sb_ghost_click_swatch(uint8_t r, uint8_t g, uint8_t b);

int32_t sb_win_click_nearest_swatch(uint8_t r, uint8_t g, uint8_t b) {
    if (sb_win_ghost_active()) {
        return sb_ghost_click_swatch(r, g, b);
    }
    const char *cname = classify_swatch_rgb(r, g, b);
    return sb_win_click_label((const uint8_t *)cname, (uint64_t)strlen(cname));
}

static char g_live_palette_hex[320] = {0};
static int32_t g_live_swatches[32 * 5]; /* r, g, b, cx, cy */
static int g_live_swatch_count = 0;

int32_t sb_win_get_live_swatches(int32_t *out_rgb_xy5, int32_t max_count) {
    if (!out_rgb_xy5 || max_count <= 0) return 0;
    int n = (g_live_swatch_count < max_count) ? g_live_swatch_count : max_count;
    if (n > 0) memcpy(out_rgb_xy5, g_live_swatches, (size_t)n * 5 * sizeof(int32_t));
    return (int32_t)n;
}

uint64_t sb_win_live_palette_hex(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0 || !g_live_palette_hex[0]) return 0;
    size_t n = strlen(g_live_palette_hex);
    if (n > (size_t)cap) n = (size_t)cap;
    memcpy(buf, g_live_palette_hex, n);
    return (uint64_t)n;
}

/* Dynamically detect solid color swatches inside an art app's unnamed UIA palette group (<0.5 ms). */
static void emit_detected_color_swatches(RECT pr, uint8_t *buf, uint64_t cap, uint64_t *pos, int *emitted, int max_emit) {
    int pw = pr.right - pr.left;
    int ph = pr.bottom - pr.top;
    g_live_palette_hex[0] = '\0';
    g_live_swatch_count = 0;
    size_t pal_pos = 0;
    if (pw < 120 || pw > 480 || ph < 36 || ph > 180) return;

    HDC screen = GetDC(NULL);
    if (!screen) return;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, pw, ph) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    BOOL ok = BitBlt(mem, 0, 0, pw, ph, screen, pr.left, pr.top, SRCCOPY | CAPTUREBLT);
    if (ok) {
        BITMAPINFOHEADER bi;
        memset(&bi, 0, sizeof(bi));
        bi.biSize = sizeof(bi);
        bi.biWidth = pw;
        bi.biHeight = -ph;
        bi.biPlanes = 1;
        bi.biBitCount = 24;
        bi.biCompression = BI_RGB;
        int stride = ((pw * 3) + 3) & ~3;
        uint8_t *px = (uint8_t *)malloc((size_t)stride * (size_t)ph);
        if (px && GetDIBits(mem, bmp, 0, (UINT)ph, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
            int sw_cx[32], sw_cy[32];
            int sw_count = 0;
            int white_emitted = 0;
            for (int y = 5; y < ph - 5 && sw_count < 32; y += 3) {
                for (int x = 5; x < pw - 5 && sw_count < 32; x += 3) {
                    const uint8_t *p0 = px + y * stride + x * 3;
                    uint8_t b0 = p0[0], g0 = p0[1], r0 = p0[2];
                    int uniform = 1;
                    for (int dy = -3; dy <= 3 && uniform; dy += 3) {
                        for (int dx = -3; dx <= 3; dx += 3) {
                            const uint8_t *q = px + (y + dy) * stride + (x + dx) * 3;
                            if (!color_close(q[2], q[1], q[0], r0, g0, b0, 6)) { uniform = 0; break; }
                        }
                    }
                    if (!uniform) continue;

                    int min_x = x, max_x = x, min_y = y, max_y = y;
                    while (min_x > 0) {
                        const uint8_t *q = px + y * stride + (min_x - 1) * 3;
                        if (!color_close(q[2], q[1], q[0], r0, g0, b0, 8)) break;
                        min_x--;
                    }
                    while (max_x + 1 < pw) {
                        const uint8_t *q = px + y * stride + (max_x + 1) * 3;
                        if (!color_close(q[2], q[1], q[0], r0, g0, b0, 8)) break;
                        max_x++;
                    }
                    int mx = (min_x + max_x) / 2;
                    while (min_y > 0) {
                        const uint8_t *q = px + (min_y - 1) * stride + mx * 3;
                        if (!color_close(q[2], q[1], q[0], r0, g0, b0, 8)) break;
                        min_y--;
                    }
                    while (max_y + 1 < ph) {
                        const uint8_t *q = px + (max_y + 1) * stride + mx * 3;
                        if (!color_close(q[2], q[1], q[0], r0, g0, b0, 8)) break;
                        max_y++;
                    }
                    int bw = max_x - min_x + 1;
                    int bh = max_y - min_y + 1;
                    if (bw < 11 || bh < 11 || bw > 44 || bh > 44) continue;
                    if (abs(bw - bh) > 8) continue;

                    int cx = pr.left + mx;
                    int cy = pr.top + (min_y + max_y) / 2;
                    int dup = 0;
                    for (int k = 0; k < sw_count; k++) {
                        if (abs(sw_cx[k] - cx) <= 10 && abs(sw_cy[k] - cy) <= 10) { dup = 1; break; }
                    }
                    if (dup) continue;

                    const char *cname = classify_swatch_rgb(r0, g0, b0);
                    if (strcmp(cname, "White") == 0) {
                        if (white_emitted) continue;
                        white_emitted = 1;
                    }
                    if (g_live_swatch_count < 32) {
                        int si = g_live_swatch_count;
                        g_live_swatches[si * 5 + 0] = (int32_t)r0;
                        g_live_swatches[si * 5 + 1] = (int32_t)g0;
                        g_live_swatches[si * 5 + 2] = (int32_t)b0;
                        g_live_swatches[si * 5 + 3] = (int32_t)cx;
                        g_live_swatches[si * 5 + 4] = (int32_t)cy;
                        g_live_swatch_count++;
                    }
                    if (sw_count < 32) { sw_cx[sw_count] = cx; sw_cy[sw_count] = cy; sw_count++; }
                    if (pal_pos + 9 < sizeof(g_live_palette_hex)) {
                        static const char hx[] = "0123456789abcdef";
                        if (pal_pos > 0) g_live_palette_hex[pal_pos++] = ' ';
                        g_live_palette_hex[pal_pos++] = '#';
                        g_live_palette_hex[pal_pos++] = hx[(r0 >> 4) & 0xF];
                        g_live_palette_hex[pal_pos++] = hx[r0 & 0xF];
                        g_live_palette_hex[pal_pos++] = hx[(g0 >> 4) & 0xF];
                        g_live_palette_hex[pal_pos++] = hx[g0 & 0xF];
                        g_live_palette_hex[pal_pos++] = hx[(b0 >> 4) & 0xF];
                        g_live_palette_hex[pal_pos++] = hx[b0 & 0xF];
                        g_live_palette_hex[pal_pos] = '\0';
                    }

                    int elem_id = (*emitted) + 1;
                    if (*emitted < max_emit && *pos < cap - 90) {
                        if (g_snap_elem_count < 128) {
                            g_snap_elems[g_snap_elem_count].cx = cx;
                            g_snap_elems[g_snap_elem_count].cy = cy;
                            int ni = 0;
                            while (cname[ni] && ni < 39) { g_snap_elems[g_snap_elem_count].name[ni] = (wchar_t)(unsigned char)cname[ni]; ni++; }
                            g_snap_elems[g_snap_elem_count].name[ni] = L'\0';
                            g_snap_elem_count++;
                        }
                        buf_append_cstr(buf, cap, pos, "#");
                        buf_append_int(buf, cap, pos, elem_id);
                        buf_append_cstr(buf, cap, pos, "[Swatch]\"");
                        buf_append_cstr(buf, cap, pos, cname);
                        buf_append_cstr(buf, cap, pos, "\"(");
                        buf_append_int(buf, cap, pos, cx);
                        buf_append_cstr(buf, cap, pos, ",");
                        buf_append_int(buf, cap, pos, cy);
                        buf_append_cstr(buf, cap, pos, ")\n");
                        (*emitted)++;
                    }
                }
            }
        }
        if (px) free(px);
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
}

uint64_t sb_win_ui_snapshot(uint8_t *buf, uint64_t cap) {
    if (sb_win_ghost_active()) return sb_ghost_ui_snapshot(buf, cap);
    if (!buf || cap < 64) return 0;
    uint64_t pos = 0;
    buf[0] = '\0';

    HWND hwnd = active_target_hwnd();
    if (!hwnd) {
        buf_append_cstr(buf, cap, &pos, "Window: (none)\n");
        return pos;
    }
    /* Never waste prompt tokens dumping SkyBlood's own buttons. */
    if (is_skyblood_window(hwnd)) {
        buf_append_cstr(buf, cap, &pos, "Window: (SkyBlood GUI — open or focus a target app first)\n");
        return pos;
    }

    wchar_t title[256];
    int tlen = GetWindowTextW(hwnd, title, 256);
    RECT wr = {0, 0, 0, 0};
    GetWindowRect(hwnd, &wr);
    buf_append_cstr(buf, cap, &pos, "Window: \"");
    if (tlen > 0) buf_append_wide_sanitized(buf, cap, &pos, title, 80);
    buf_append_cstr(buf, cap, &pos, "\" rect=(");
    buf_append_int(buf, cap, &pos, wr.left);
    buf_append_cstr(buf, cap, &pos, ",");
    buf_append_int(buf, cap, &pos, wr.top);
    buf_append_cstr(buf, cap, &pos, ")-(");
    buf_append_int(buf, cap, &pos, wr.right);
    buf_append_cstr(buf, cap, &pos, ",");
    buf_append_int(buf, cap, &pos, wr.bottom);
    buf_append_cstr(buf, cap, &pos, ") size=");
    buf_append_int(buf, cap, &pos, wr.right - wr.left);
    buf_append_cstr(buf, cap, &pos, "x");
    buf_append_int(buf, cap, &pos, wr.bottom - wr.top);
    buf_append_cstr(buf, cap, &pos, "\n");
    const char *rt_tag = detect_window_runtime(hwnd);
    if (rt_tag) {
        buf_append_cstr(buf, cap, &pos, "Runtime: ");
        buf_append_cstr(buf, cap, &pos, rt_tag);
        buf_append_cstr(buf, cap, &pos, "\n");
    }
    if (!self_is_elevated() && hwnd_is_elevated(hwnd)) {
        buf_append_cstr(buf, cap, &pos, "InputGuard: ELEVATED (target runs as Admin; Windows UIPI blocks clicks/keys — ask-human to run SkyBlood as Admin)\n");
    }

    HRESULT hr_init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int did_init = SUCCEEDED(hr_init);

    IUIAutomation *uia = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation, (void **)&uia);
    if (FAILED(hr) || !uia) {
        if (did_init) CoUninitialize();
        return pos;
    }

    /* Focused element (skip password value/details) */
    IUIAutomationElement *focused = NULL;
    if (SUCCEEDED(IUIAutomation_GetFocusedElement(uia, &focused)) && focused) {
        BOOL is_pw = FALSE;
        IUIAutomationElement_get_CurrentIsPassword(focused, &is_pw);
        CONTROLTYPEID fct = 0;
        IUIAutomationElement_get_CurrentControlType(focused, &fct);
        int fi = 0, fc = 0;
        const char *frole = is_pw ? "Password" : uia_role_name(fct, &fi, &fc);
        if (frole) {
            RECT fr = {0, 0, 0, 0};
            IUIAutomationElement_get_CurrentBoundingRectangle(focused, &fr);
            buf_append_cstr(buf, cap, &pos, "Focused: [");
            buf_append_cstr(buf, cap, &pos, frole);
            buf_append_cstr(buf, cap, &pos, "]");
            if (!is_pw) {
                BSTR fn = NULL;
                if (SUCCEEDED(IUIAutomationElement_get_CurrentName(focused, &fn)) && fn) {
                    if (fn[0]) {
                        buf_append_cstr(buf, cap, &pos, " \"");
                        buf_append_wide_sanitized(buf, cap, &pos, fn, 48);
                        buf_append_cstr(buf, cap, &pos, "\"");
                    }
                    SysFreeString(fn);
                }
            }
            if (fr.right > fr.left && fr.bottom > fr.top) {
                buf_append_cstr(buf, cap, &pos, " @ (");
                buf_append_int(buf, cap, &pos, (fr.left + fr.right) / 2);
                buf_append_cstr(buf, cap, &pos, ",");
                buf_append_int(buf, cap, &pos, (fr.top + fr.bottom) / 2);
                buf_append_cstr(buf, cap, &pos, ")");
            }
            buf_append_cstr(buf, cap, &pos, "\n");
        }
        IUIAutomationElement_Release(focused);
    }

    IUIAutomationElement *root = NULL;
    if (SUCCEEDED(IUIAutomation_ElementFromHandle(uia, hwnd, &root)) && root) {
        IUIAutomationCondition *cond = NULL;
        if (SUCCEEDED(IUIAutomation_CreateTrueCondition(uia, &cond)) && cond) {
            IUIAutomationElementArray *arr = NULL;
            if (SUCCEEDED(IUIAutomationElement_FindAll(root, TreeScope_Descendants, cond, &arr)) && arr) {
                int len = 0;
                IUIAutomationElementArray_get_Length(arr, &len);
                int is_web_or_electron = (tlen > 0) && (
                    wcs_contains_ci(title, L"Chrome") || wcs_contains_ci(title, L"Edge") ||
                    wcs_contains_ci(title, L"Firefox") || wcs_contains_ci(title, L"Brave") ||
                    wcs_contains_ci(title, L"Opera") || wcs_contains_ci(title, L"Visual Studio Code") ||
                    wcs_contains_ci(title, L"Discord") || wcs_contains_ci(title, L"Spotify") ||
                    wcs_contains_ci(title, L"Slack") || wcs_contains_ci(title, L"Notion") ||
                    wcs_contains_ci(title, L"Obsidian") || wcs_contains_ci(title, L"Teams")
                );
                int max_scan = is_web_or_electron ? (len < 1400 ? len : 1400) : (len < 650 ? len : 650);

                /* Pass 1: emit up to 8 distinct large workspace/document/canvas/list regions FIRST,
                   so busy toolbars/ribbons never push main content bounds out of the snapshot. */
                RECT reg_rects[10];
                CONTROLTYPEID reg_ct[10];
                int reg_seen = 0;
                int has_doc_rect = 0;
                RECT doc_rect = {0, 0, 0, 0};
                int64_t best_doc_area = 0;
                buf_append_cstr(buf, cap, &pos, "Regions:\n");
                for (int i = 0; i < max_scan && reg_seen < 4 && pos < cap - 160; i++) {
                    IUIAutomationElement *el = NULL;
                    if (FAILED(IUIAutomationElementArray_GetElement(arr, i, &el)) || !el) continue;
                    BOOL off = FALSE;
                    IUIAutomationElement_get_CurrentIsOffscreen(el, &off);
                    if (off) { IUIAutomationElement_Release(el); continue; }
                    BOOL is_pw = FALSE;
                    IUIAutomationElement_get_CurrentIsPassword(el, &is_pw);
                    if (is_pw) { IUIAutomationElement_Release(el); continue; }

                    CONTROLTYPEID ct = 0;
                    IUIAutomationElement_get_CurrentControlType(el, &ct);
                    int is_interactive = 0, is_container = 0;
                    const char *role = uia_role_name(ct, &is_interactive, &is_container);
                    if (!role || !is_container) { IUIAutomationElement_Release(el); continue; }

                    RECT r = {0, 0, 0, 0};
                    if (FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r)) ||
                        r.right <= r.left || r.bottom <= r.top) {
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    int rw = r.right - r.left;
                    int rh = r.bottom - r.top;
                    if (rw < 180 || rh < 120) { IUIAutomationElement_Release(el); continue; }
                    if (ct == UIA_DocumentControlTypeId) {
                        int64_t da = (int64_t)rw * (int64_t)rh;
                        if (da > best_doc_area) {
                            best_doc_area = da;
                            doc_rect = r;
                            has_doc_rect = 1;
                            is_web_or_electron = 1;
                        }
                    }

                    int dup = 0;
                    for (int s = 0; s < reg_seen; s++) {
                        if (reg_ct[s] == ct &&
                            abs(reg_rects[s].left - r.left) <= 8 &&
                            abs(reg_rects[s].top - r.top) <= 8 &&
                            abs(reg_rects[s].right - r.right) <= 8 &&
                            abs(reg_rects[s].bottom - r.bottom) <= 8) {
                            dup = 1;
                            break;
                        }
                    }
                    if (dup) { IUIAutomationElement_Release(el); continue; }
                    reg_rects[reg_seen] = r;
                    reg_ct[reg_seen] = ct;
                    reg_seen++;

                    BSTR name = NULL;
                    IUIAutomationElement_get_CurrentName(el, &name);
                    buf_append_cstr(buf, cap, &pos, "  [");
                    buf_append_cstr(buf, cap, &pos, role);
                    buf_append_cstr(buf, cap, &pos, "]");
                    if (name && name[0]) {
                        buf_append_cstr(buf, cap, &pos, " \"");
                        buf_append_wide_sanitized(buf, cap, &pos, name, 42);
                        buf_append_cstr(buf, cap, &pos, "\"");
                    }
                    buf_append_cstr(buf, cap, &pos, " rect=(");
                    buf_append_int(buf, cap, &pos, r.left);
                    buf_append_cstr(buf, cap, &pos, ",");
                    buf_append_int(buf, cap, &pos, r.top);
                    buf_append_cstr(buf, cap, &pos, ")-(");
                    buf_append_int(buf, cap, &pos, r.right);
                    buf_append_cstr(buf, cap, &pos, ",");
                    buf_append_int(buf, cap, &pos, r.bottom);
                    buf_append_cstr(buf, cap, &pos, ") size=");
                    buf_append_int(buf, cap, &pos, rw);
                    buf_append_cstr(buf, cap, &pos, "x");
                    buf_append_int(buf, cap, &pos, rh);
                    buf_append_cstr(buf, cap, &pos, "\n");
                    if (name) SysFreeString(name);
                    IUIAutomationElement_Release(el);
                }
                if (reg_seen == 0) {
                    buf_append_cstr(buf, cap, &pos, "  (none)\n");
                } else {
                    /* Pick the lowest/largest workspace pane and detect any inner content/canvas/page rect locally. */
                    int best_i = -1;
                    int64_t best_area = 0;
                    for (int s = 0; s < reg_seen; s++) {
                        if (reg_rects[s].top >= wr.top + 80) {
                            int64_t area = (int64_t)(reg_rects[s].right - reg_rects[s].left) *
                                           (int64_t)(reg_rects[s].bottom - reg_rects[s].top);
                            if (area > best_area) {
                                best_area = area;
                                best_i = s;
                            }
                        }
                    }
                    g_last_content_valid = 0;
                    if (best_i >= 0) {
                        RECT inner = {0, 0, 0, 0};
                        if (detect_inner_content_rect(reg_rects[best_i], &inner)) {
                            g_last_content_rect = inner;
                            g_last_content_hwnd = hwnd;
                            g_last_content_valid = 1;
                            int iw = inner.right - inner.left;
                            int ih = inner.bottom - inner.top;
                            int icx = (inner.left + inner.right) / 2;
                            int icy = (inner.top + inner.bottom) / 2;
                            buf_append_cstr(buf, cap, &pos, "Content: rect=(");
                            buf_append_int(buf, cap, &pos, inner.left);
                            buf_append_cstr(buf, cap, &pos, ",");
                            buf_append_int(buf, cap, &pos, inner.top);
                            buf_append_cstr(buf, cap, &pos, ")-(");
                            buf_append_int(buf, cap, &pos, inner.right);
                            buf_append_cstr(buf, cap, &pos, ",");
                            buf_append_int(buf, cap, &pos, inner.bottom);
                            buf_append_cstr(buf, cap, &pos, ") size=");
                            buf_append_int(buf, cap, &pos, iw);
                            buf_append_cstr(buf, cap, &pos, "x");
                            buf_append_int(buf, cap, &pos, ih);
                            buf_append_cstr(buf, cap, &pos, " center=(");
                            buf_append_int(buf, cap, &pos, icx);
                            buf_append_cstr(buf, cap, &pos, ",");
                            buf_append_int(buf, cap, &pos, icy);
                            buf_append_cstr(buf, cap, &pos, ")\n");
                        }
                    }
                }

                /* Pass 2: interactive controls (up to 84), numbered #1..#N for exact click #N.
                   On Browser/Electron windows with a Document viewport, cap outer chrome at 22
                   so 62+ slots are always reserved for visible page/editor controls inside doc_rect! */
                if (!has_doc_rect && is_web_or_electron && reg_seen > 0) {
                    int64_t best_pa = 0;
                    for (int s = 0; s < reg_seen; s++) {
                        if (reg_rects[s].top >= wr.top + 60) {
                            int64_t pa = (int64_t)(reg_rects[s].right - reg_rects[s].left) *
                                         (int64_t)(reg_rects[s].bottom - reg_rects[s].top);
                            if (pa > best_pa) { best_pa = pa; doc_rect = reg_rects[s]; has_doc_rect = 1; }
                        }
                    }
                }
                g_snap_hwnd = hwnd;
                g_snap_elem_count = 0;
                int is_art_app = (tlen > 0) && (
                    wcs_contains_ci(title, L"Paint") || wcs_contains_ci(title, L"Krita") ||
                    wcs_contains_ci(title, L"Photoshop") || wcs_contains_ci(title, L"GIMP") ||
                    wcs_contains_ci(title, L"Inkscape") || wcs_contains_ci(title, L"Excalidraw") ||
                    wcs_contains_ci(title, L"Figma")
                );
                int emitted = 0;
                int has_text_input = 0;
                int chrome_emitted = 0;
                int text_emitted = 0;
                int max_emit = is_art_app ? 112 : 64;
                int has_palette_rect = 0;
                RECT palette_rect = {0, 0, 0, 0};
                int last_cx[104], last_cy[104];
                CONTROLTYPEID last_ct[104];
                int seen = 0;

                buf_append_cstr(buf, cap, &pos, "Controls:\n");
                for (int i = 0; i < max_scan && emitted < max_emit && pos < cap - 120; i++) {
                    IUIAutomationElement *el = NULL;
                    if (FAILED(IUIAutomationElementArray_GetElement(arr, i, &el)) || !el) continue;

                    BOOL off = FALSE;
                    IUIAutomationElement_get_CurrentIsOffscreen(el, &off);
                    if (off) { IUIAutomationElement_Release(el); continue; }

                    BOOL is_pw = FALSE;
                    IUIAutomationElement_get_CurrentIsPassword(el, &is_pw);
                    if (is_pw) {
                        /* Privacy: NEVER read password name or value, only emit an anonymous marker
                           so SkyBlood detects credential prompts and pauses cleanly for the user. */
                        RECT pr = {0, 0, 0, 0};
                        if (SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &pr)) &&
                            pr.right > pr.left && pr.bottom > pr.top) {
                            int pcx = (pr.left + pr.right) / 2;
                            int pcy = (pr.top + pr.bottom) / 2;
                            if (pcx >= wr.left && pcx <= wr.right && pcy >= wr.top && pcy <= wr.bottom) {
                                int elem_id = emitted + 1;
                                if (g_snap_elem_count < 128) {
                                    g_snap_elems[g_snap_elem_count].cx = pcx;
                                    g_snap_elems[g_snap_elem_count].cy = pcy;
                                    g_snap_elem_count++;
                                }
                                buf_append_cstr(buf, cap, &pos, "#");
                                buf_append_int(buf, cap, &pos, elem_id);
                                buf_append_cstr(buf, cap, &pos, "[Password]\"(protected)\"(");
                                buf_append_int(buf, cap, &pos, pcx);
                                buf_append_cstr(buf, cap, &pos, ",");
                                buf_append_int(buf, cap, &pos, pcy);
                                buf_append_cstr(buf, cap, &pos, ")\n");
                                emitted++;
                            }
                        }
                        IUIAutomationElement_Release(el);
                        continue;
                    }

                    CONTROLTYPEID ct = 0;
                    IUIAutomationElement_get_CurrentControlType(el, &ct);
                    if (is_art_app && !has_palette_rect && ct == UIA_GroupControlTypeId) {
                        RECT gr = {0, 0, 0, 0};
                        if (SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &gr))) {
                            int gw = gr.right - gr.left;
                            int gh = gr.bottom - gr.top;
                            if (gr.top >= wr.top && gr.top < wr.top + 220 && gw >= 140 && gw <= 440 && gh >= 36 && gh <= 150) {
                                BSTR gn = NULL;
                                IUIAutomationElement_get_CurrentName(el, &gn);
                                int unnamed = (!gn || gn[0] == L'\0');
                                if (gn) SysFreeString(gn);
                                if (unnamed) {
                                    palette_rect = gr;
                                    has_palette_rect = 1;
                                }
                            }
                        }
                    }
                    int is_interactive = 0, is_container = 0;
                    const char *role = uia_role_name(ct, &is_interactive, &is_container);
                    if (!role || is_container) { IUIAutomationElement_Release(el); continue; }

                    RECT r = {0, 0, 0, 0};
                    if (FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r)) ||
                        r.right <= r.left || r.bottom <= r.top) {
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    int cx = (r.left + r.right) / 2;
                    int cy = (r.top + r.bottom) / 2;

                    /* Skip elements completely outside the visible target window bounds */
                    if (cx < wr.left || cx > wr.right || cy < wr.top || cy > wr.bottom) {
                        IUIAutomationElement_Release(el);
                        continue;
                    }

                    /* Browser/Electron viewport prioritization: cap outer chrome (tabs/bookmarks/toolbar)
                       at 22 slots so webpage/editor controls inside doc_rect never get crowded out. */
                    int in_doc = has_doc_rect && (cx >= doc_rect.left && cx <= doc_rect.right &&
                                                  cy >= doc_rect.top  && cy <= doc_rect.bottom);
                    if (is_web_or_electron && has_doc_rect && !in_doc) {
                        if (chrome_emitted >= 16 && ct != UIA_EditControlTypeId) {
                            IUIAutomationElement_Release(el);
                            continue;
                        }
                    }

                    BSTR name = NULL;
                    IUIAutomationElement_get_CurrentName(el, &name);
                    int has_name = (name && name[0] != L'\0');
                    if (!has_name || is_window_chrome_control(ct, name)) {
                        if (name) SysFreeString(name);
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    if (!is_interactive) {
                        if (is_art_app || ct != UIA_TextControlTypeId || text_emitted >= 8 || wcslen(name) > 40) {
                            SysFreeString(name);
                            IUIAutomationElement_Release(el);
                            continue;
                        }
                        text_emitted++;
                    }
                    /* Art-app token pruning: skip disabled ribbon items and bottom status-bar zoom widgets
                       so #N IDs for tools/shapes/swatches stay compact and stable across multi-pass drawing. */
                    if (is_art_app) {
                        BOOL en_art = TRUE;
                        IUIAutomationElement_get_CurrentIsEnabled(el, &en_art);
                        if (!en_art || cy > wr.bottom - 52) {
                            SysFreeString(name);
                            IUIAutomationElement_Release(el);
                            continue;
                        }
                    }
                    /* Only emit compact named Custom controls (e.g. ribbon color swatches, icon tiles),
                       skipping huge custom layout containers. */
                    if (ct == UIA_CustomControlTypeId &&
                        ((r.right - r.left) > 120 || (r.bottom - r.top) > 120)) {
                        SysFreeString(name);
                        IUIAutomationElement_Release(el);
                        continue;
                    }

                    int dup = 0;
                    for (int s = 0; s < seen; s++) {
                        if (last_ct[s] == ct && abs(last_cx[s] - cx) <= 4 && abs(last_cy[s] - cy) <= 4) {
                            dup = 1;
                            break;
                        }
                    }
                    if (dup) {
                        SysFreeString(name);
                        IUIAutomationElement_Release(el);
                        continue;
                    }
                    if (seen < 104) {
                        last_ct[seen] = ct;
                        last_cx[seen] = cx;
                        last_cy[seen] = cy;
                        seen++;
                    }
                    if (is_web_or_electron && has_doc_rect && !in_doc) chrome_emitted++;

                    int elem_id = emitted + 1;
                    if (g_snap_elem_count < 128) {
                        g_snap_elems[g_snap_elem_count].cx = cx;
                        g_snap_elems[g_snap_elem_count].cy = cy;
                        wcsncpy_s(g_snap_elems[g_snap_elem_count].name, 40, name, _TRUNCATE);
                        g_snap_elem_count++;
                    }
                    const char *emit_role = role;
                    if (ct == UIA_ButtonControlTypeId && seen > 1 &&
                        last_ct[seen - 2] == UIA_SplitButtonControlTypeId &&
                        abs(last_cx[seen - 2] - cx) <= 8 && cy > last_cy[seen - 2] && (cy - last_cy[seen - 2]) <= 56) {
                        emit_role = "DropBtn";
                    }
                    buf_append_cstr(buf, cap, &pos, "#");
                    buf_append_int(buf, cap, &pos, elem_id);
                    buf_append_cstr(buf, cap, &pos, "[");
                    buf_append_cstr(buf, cap, &pos, emit_role);
                    buf_append_cstr(buf, cap, &pos, "]\"");
                    buf_append_wide_sanitized(buf, cap, &pos, name, 34);
                    buf_append_cstr(buf, cap, &pos, "\"(");
                    buf_append_int(buf, cap, &pos, cx);
                    buf_append_cstr(buf, cap, &pos, ",");
                    buf_append_int(buf, cap, &pos, cy);
                    buf_append_cstr(buf, cap, &pos, ")");

                    if ((ct == UIA_EditControlTypeId || ct == UIA_ComboBoxControlTypeId) && !name_hints_secret(name)) {
                        IUIAutomationValuePattern *vp = NULL;
                        if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(
                                el, UIA_ValuePatternId, &IID_IUIAutomationValuePattern, (void **)&vp)) && vp) {
                            BSTR val = NULL;
                            if (SUCCEEDED(IUIAutomationValuePattern_get_CurrentValue(vp, &val)) && val) {
                                if (val[0]) {
                                    buf_append_cstr(buf, cap, &pos, " val=\"");
                                    buf_append_wide_sanitized(buf, cap, &pos, val, 28);
                                    buf_append_cstr(buf, cap, &pos, "\"");
                                }
                                SysFreeString(val);
                            }
                            IUIAutomationValuePattern_Release(vp);
                        }
                    }

                    /* Emit compact live UI state tags: [disabled], [checked]/[unchecked], [selected], [expanded]/[collapsed]. */
                    BOOL is_en = TRUE;
                    if (SUCCEEDED(IUIAutomationElement_get_CurrentIsEnabled(el, &is_en)) && !is_en) {
                        buf_append_cstr(buf, cap, &pos, " [disabled]");
                    }
                    if (ct == UIA_CheckBoxControlTypeId) {
                        IUIAutomationTogglePattern *tp = NULL;
                        if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(
                                el, UIA_TogglePatternId, &IID_IUIAutomationTogglePattern, (void **)&tp)) && tp) {
                            enum ToggleState ts = ToggleState_Off;
                            if (SUCCEEDED(IUIAutomationTogglePattern_get_CurrentToggleState(tp, &ts))) {
                                if (ts == ToggleState_On) buf_append_cstr(buf, cap, &pos, " [checked]");
                                else if (ts == ToggleState_Off) buf_append_cstr(buf, cap, &pos, " [unchecked]");
                            }
                            IUIAutomationTogglePattern_Release(tp);
                        }
                    } else if (ct == UIA_RadioButtonControlTypeId || ct == UIA_TabItemControlTypeId) {
                        IUIAutomationSelectionItemPattern *sp = NULL;
                        if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(
                                el, UIA_SelectionItemPatternId, &IID_IUIAutomationSelectionItemPattern, (void **)&sp)) && sp) {
                            BOOL sel = FALSE;
                            if (SUCCEEDED(IUIAutomationSelectionItemPattern_get_CurrentIsSelected(sp, &sel)) && sel) {
                                buf_append_cstr(buf, cap, &pos, " [selected]");
                            }
                            IUIAutomationSelectionItemPattern_Release(sp);
                        }
                    } else if (ct == UIA_TreeItemControlTypeId) {
                        IUIAutomationExpandCollapsePattern *ep = NULL;
                        if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(
                                el, UIA_ExpandCollapsePatternId, &IID_IUIAutomationExpandCollapsePattern, (void **)&ep)) && ep) {
                            enum ExpandCollapseState es = ExpandCollapseState_LeafNode;
                            if (SUCCEEDED(IUIAutomationExpandCollapsePattern_get_CurrentExpandCollapseState(ep, &es))) {
                                if (es == ExpandCollapseState_Expanded) buf_append_cstr(buf, cap, &pos, " [expanded]");
                                else if (es == ExpandCollapseState_Collapsed) buf_append_cstr(buf, cap, &pos, " [collapsed]");
                            }
                            IUIAutomationExpandCollapsePattern_Release(ep);
                        }
                    }

                    if (ct == UIA_EditControlTypeId || ct == UIA_DocumentControlTypeId) has_text_input = 1;
                    buf_append_cstr(buf, cap, &pos, "\n");
                    emitted++;
                    SysFreeString(name);
                    IUIAutomationElement_Release(el);
                }
                if (is_art_app && has_palette_rect && emitted < max_emit) {
                    emit_detected_color_swatches(palette_rect, buf, cap, &pos, &emitted, max_emit);
                }
                if (emitted == 0) {
                    buf_append_cstr(buf, cap, &pos, "  (no exposed controls)\n");
                }
                int is_remote_rt = (rt_tag && strcmp(rt_tag, "remote-desktop") == 0);
                int is_console_rt = (rt_tag && strcmp(rt_tag, "console-host") == 0);
                int low_uia = (emitted <= 1 || is_remote_rt || is_console_rt || (emitted <= 3 && !has_text_input)) ? 1 : 0;
                InterlockedExchange(&g_low_uia_mode, low_uia);
                if (low_uia) {
                    /* Automatic 0-token offline Windows OCR fallback for opaque / RDP / COBOL / canvas windows! */
                    SbOcrItem ocr_items[36];
                    int n_ocr = sb_ocr_scan_rect(wr, ocr_items, 36);
                    for (int oi = 0; oi < n_ocr && emitted < max_emit && g_snap_elem_count < 128; oi++) {
                        int eid = g_snap_elem_count + 1;
                        g_snap_elems[g_snap_elem_count].cx = ocr_items[oi].cx;
                        g_snap_elems[g_snap_elem_count].cy = ocr_items[oi].cy;
                        MultiByteToWideChar(CP_UTF8, 0, ocr_items[oi].text, -1, g_snap_elems[g_snap_elem_count].name, 40);
                        g_snap_elems[g_snap_elem_count].name[39] = L'\0';
                        g_snap_elem_count++;
                        buf_append_cstr(buf, cap, &pos, "  #");
                        buf_append_int(buf, cap, &pos, eid);
                        buf_append_cstr(buf, cap, &pos, " [OCR] \"");
                        buf_append_cstr(buf, cap, &pos, ocr_items[oi].text);
                        buf_append_cstr(buf, cap, &pos, "\" @ (");
                        buf_append_int(buf, cap, &pos, ocr_items[oi].cx);
                        buf_append_cstr(buf, cap, &pos, ",");
                        buf_append_int(buf, cap, &pos, ocr_items[oi].cy);
                        buf_append_cstr(buf, cap, &pos, ")\n");
                        emitted++;
                    }
                    buf_append_cstr(buf, cap, &pos, "Note: Sparse/opaque UIA (legacy/terminal/remote-desktop/custom-canvas) — offline [OCR] anchors added above; use click #N, scan-code typing, F1-F24/Tab, or Vision if needed.\n");
                }
                IUIAutomationElementArray_Release(arr);
            }
            IUIAutomationCondition_Release(cond);
        }
        IUIAutomationElement_Release(root);
    }

    IUIAutomation_Release(uia);
    if (did_init) CoUninitialize();
    return pos;
}

/* First-run AI CLI setup prompt (native Windows MessageBox, never times out prematurely).
   Returns: 0 = Skip (offline demo mode), 1 = agy, 2 = codex, 3 = claude. */
int32_t sb_win_prompt_cli_setup(void) {
    int r1 = MessageBoxW(
        NULL,
        L"No AI CLI backend (agy, codex, or claude) was found on this PC.\n\n"
        L"SkyBlood still works offline in 'demo' mode, or it can open PowerShell\n"
        L"to run an official CLI installer for you.\n\n"
        L"  • Yes = Install Antigravity CLI (agy — Gemini, recommended)\n"
        L"  • No = Choose OpenAI Codex or Claude Code instead\n"
        L"  • Cancel = Skip (stay in offline demo mode)",
        L"SkyBlood — First-Run Setup",
        MB_YESNOCANCEL | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND
    );
    if (r1 == IDYES) return 1;
    if (r1 == IDCANCEL) return 0;

    int r2 = MessageBoxW(
        NULL,
        L"Choose an alternative AI CLI to install:\n\n"
        L"  • Yes = OpenAI Codex CLI (winget / npm)\n"
        L"  • No = Claude Code CLI (official PowerShell installer)\n"
        L"  • Cancel = Skip (stay in offline demo mode)",
        L"SkyBlood — Choose AI CLI",
        MB_YESNOCANCEL | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND
    );
    if (r2 == IDYES) return 2;
    if (r2 == IDNO) return 3;
    return 0;
}

/* Opens a visible PowerShell window running ONLY a hardcoded official CLI installer.
   kind: 1 = agy, 2 = codex, 3 = claude. Returns 0 on launch, -1 on invalid/failure. */
int32_t sb_win_run_cli_setup(int32_t kind) {
    const wchar_t *ps_script = NULL;
    if (kind == 1) {
        ps_script =
            L"Write-Host '=== Installing Antigravity CLI (agy) ===' -ForegroundColor Cyan; "
            L"irm https://antigravity.google/cli/install.ps1 | iex; "
            L"$p = Join-Path $env:LOCALAPPDATA 'agy\\bin\\agy.exe'; "
            L"if (Test-Path $p) { Write-Host ''; Write-Host 'Installed! Starting agy so you can sign in...' -ForegroundColor Green; & $p } "
            L"else { Write-Host 'After install completes, run: agy (then restart SkyBlood).' -ForegroundColor Yellow }";
    } else if (kind == 2) {
        ps_script =
            L"Write-Host '=== Installing OpenAI Codex CLI (codex) ===' -ForegroundColor Cyan; "
            L"irm https://chatgpt.com/codex/install.ps1 | iex; "
            L"Write-Host ''; Write-Host 'Starting codex once so you can sign in & initialize cache (close when done)...' -ForegroundColor Green; "
            L"if (Get-Command codex -ErrorAction SilentlyContinue) { codex }";
    } else if (kind == 3) {
        ps_script =
            L"Write-Host '=== Installing Claude Code CLI (claude) ===' -ForegroundColor Cyan; "
            L"irm https://claude.ai/install.ps1 | iex; "
            L"$p = Join-Path $env:USERPROFILE '.local\\bin\\claude.exe'; "
            L"if (Test-Path $p) { Write-Host ''; Write-Host 'Installed! Starting claude so you can sign in...' -ForegroundColor Green; & $p } "
            L"else { Write-Host 'After install completes, run: claude (then restart SkyBlood).' -ForegroundColor Yellow }";
    } else {
        return -1;
    }

    wchar_t cmdline[1280];
    swprintf_s(cmdline, 1280, L"powershell.exe -NoProfile -NoExit -ExecutionPolicy Bypass -Command \"%s\"", ps_script);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
        return -1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

/* Quote one argv entry for the Windows CRT and CommandLineToArgvW. */
static BOOL append_cli_arg(wchar_t *line, size_t capacity, size_t *used, const wchar_t *arg) {
    if (*used && *used + 1 < capacity) line[(*used)++] = L' ';
    if (*used + 2 >= capacity) return FALSE;
    line[(*used)++] = L'"';
    while (*arg) {
        size_t slashes = 0;
        while (*arg == L'\\') { slashes++; arg++; }
        size_t count = (*arg == L'"' || !*arg) ? slashes * 2 : slashes;
        if (*arg == L'"') count++;
        if (*used + count + 3 >= capacity) return FALSE;
        while (count--) line[(*used)++] = L'\\';
        if (*arg) line[(*used)++] = *arg++;
    }
    line[(*used)++] = L'"';
    line[*used] = L'\0';
    return TRUE;
}

static HANDLE open_cli_stream(const wchar_t *dir, const wchar_t *name, BOOL input) {
    wchar_t path[MAX_PATH];
    if (swprintf_s(path, MAX_PATH, L"%ls\\%ls", dir, name) < 0) return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES attrs = { sizeof(attrs), NULL, TRUE };
    return CreateFileW(path, input ? GENERIC_READ : GENERIC_WRITE, 0, &attrs,
                       input ? OPEN_EXISTING : CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* A per-call directory contains prompt.txt, events.jsonl, and stderr.txt.
   Launch without a shell, inherit only those files, and contain the entire child tree. */
int32_t sb_win_run_cli(const uint8_t *exe_ptr, uint64_t exe_len,
                       const uint8_t *args_ptr, uint64_t args_len,
                       const uint8_t *dir_ptr, uint64_t dir_len, int32_t timeout_ms) {
    wchar_t exe[MAX_PATH], dir[MAX_PATH], work[MAX_PATH];
    if (!args_ptr || !args_len || args_len >= 32767 ||
        exe_len >= MAX_PATH * 4 || dir_len >= MAX_PATH * 4 ||
        utf8_to_wide_buf(exe_ptr, (size_t)exe_len, exe, MAX_PATH) <= 0 ||
        utf8_to_wide_buf(dir_ptr, (size_t)dir_len, dir, MAX_PATH) <= 0 ||
        swprintf_s(work, MAX_PATH, L"%ls\\work", dir) < 0) return -1;

    wchar_t line[32767], arg[32767];
    size_t used = 0;
    if (!append_cli_arg(line, _countof(line), &used, exe)) return -1;
    size_t pos = 0;
    while (pos < args_len) {
        const uint8_t *end = memchr(args_ptr + pos, 0, (size_t)args_len - pos);
        if (!end) return -1;
        size_t len = (size_t)(end - (args_ptr + pos));
        if (len && utf8_to_wide_buf(args_ptr + pos, len, arg, _countof(arg)) <= 0) return -1;
        if (!len) arg[0] = L'\0';
        if (!append_cli_arg(line, _countof(line), &used, arg)) return -1;
        pos += len + 1;
    }

    if (sb_win_esc_down() || sb_win_soft_stop()) return -99;
    HANDLE streams[] = {
        open_cli_stream(dir, L"prompt.txt", TRUE),
        open_cli_stream(dir, L"events.jsonl", FALSE),
        open_cli_stream(dir, L"stderr.txt", FALSE),
    };
    HANDLE job = NULL;
    LPPROC_THREAD_ATTRIBUTE_LIST list = NULL;
    BOOL list_ready = FALSE;
    PROCESS_INFORMATION child = {0};
    int32_t result = -2;
    for (size_t i = 0; i < _countof(streams); i++) {
        if (streams[i] == INVALID_HANDLE_VALUE) goto done;
    }

    result = -3;
    job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) goto done;

    SIZE_T list_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &list_size);
    list = malloc(list_size);
    if (!list || !InitializeProcThreadAttributeList(list, 1, 0, &list_size)) goto done;
    list_ready = TRUE;
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   streams, sizeof(streams), NULL, NULL)) goto done;

    STARTUPINFOEXW startup = {0};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = streams[0];
    startup.StartupInfo.hStdOutput = streams[1];
    startup.StartupInfo.hStdError = streams[2];
    startup.lpAttributeList = list;
    if (!CreateProcessW(exe, line, NULL, NULL, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                        NULL, work, &startup.StartupInfo, &child)) {
        result = -1000 - (int32_t)GetLastError();
        goto done;
    }
    if (!AssignProcessToJobObject(job, child.hProcess) || ResumeThread(child.hThread) == (DWORD)-1) {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, INFINITE);
        goto done;
    }

    ULONGLONG started = GetTickCount64();
    DWORD limit = timeout_ms > 0 ? (DWORD)timeout_ms : 60000;
    result = -4;
    for (;;) {
        DWORD wait = WaitForSingleObject(child.hProcess, limit < 50 ? limit : 50);
        if (wait == WAIT_OBJECT_0) {
            DWORD code;
            if (GetExitCodeProcess(child.hProcess, &code)) result = (int32_t)code;
            break;
        }
        if (wait != WAIT_TIMEOUT) break;
        if (sb_win_esc_down() || sb_win_soft_stop()) { result = -99; break; }
        if (GetTickCount64() - started >= limit) { result = -98; break; }
    }

done:
    if (list_ready) DeleteProcThreadAttributeList(list);
    free(list);
    if (job) CloseHandle(job);
    if (child.hProcess) {
        WaitForSingleObject(child.hProcess, INFINITE);
        CloseHandle(child.hProcess);
    }
    if (child.hThread) CloseHandle(child.hThread);
    for (size_t i = 0; i < _countof(streams); i++) {
        if (streams[i] != INVALID_HANDLE_VALUE) CloseHandle(streams[i]);
    }
    return result;
}
