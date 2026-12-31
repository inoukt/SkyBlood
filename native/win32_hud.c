#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#ifndef LLMHF_INJECTED
#define LLMHF_INJECTED 0x00000001
#endif
#ifndef LLMHF_LOWER_IL_INJECTED
#define LLMHF_LOWER_IL_INJECTED 0x00000002
#endif
#ifndef LLKHF_INJECTED
#define LLKHF_INJECTED 0x00000010
#endif
#ifndef LLKHF_LOWER_IL_INJECTED
#define LLKHF_LOWER_IL_INJECTED 0x00000002
#endif

/* Posted to g_owner_hwnd from low-level hooks when user triggers Space / Q / K / 100px mouse stop */
#define WM_SB_HUD_CMD        (WM_APP + 22)
#define HUD_CMD_TOGGLE_PAUSE 1
#define HUD_CMD_SOFT_STOP    2
#define HUD_CMD_HARD_KILL    3
#define HUD_CMD_MOUSE_STOP   4
#define HUD_CMD_AUTO_PAUSE   5

#ifndef SKYBLOOD_TAG
#define SKYBLOOD_TAG ((ULONG_PTR)0x534B5942UL)
#endif

/* Shared atomic control state (owned here, read by win32_bridge.c / win32_gui.c / win32_svg.c) */
extern volatile LONG g_sb_stop_flag;
extern volatile LONG g_sb_pause_flag;
extern int32_t sb_win_ghost_active(void);

volatile LONG g_sb_soft_stop_flag    = 0;
volatile LONG g_sb_stop_reason       = 0; /* 0=none, 1=K kill, 2=Q soft-stop, 3=mouse, 4=Esc/Stop */
volatile LONG g_sb_auto_pause_reason = 0; /* 0=manual, 1=user click, 2=user key, 3=switched window */
volatile LONG g_sb_persistent        = 0; /* 0=off, 1=on */
volatile LONG g_sb_persist_pass      = 0; /* 1-based pass counter while persistent loop runs */

#define HUD_W 680
#define HUD_H 64

static HWND     g_owner_hwnd   = NULL;
static HWND     g_input_hwnd   = NULL;
static HHOOK    g_kb_hook      = NULL;
static HHOOK    g_mouse_hook   = NULL;
static volatile LONG g_hooks_armed = 0;
static int      g_swallow_vk   = 0;

/* Transparent HUD overlay window */
static HWND     g_hud_hwnd     = NULL;
static HDC      g_hud_dc       = NULL;
static HBITMAP  g_hud_bmp      = NULL;
static HGDIOBJ  g_hud_old_bmp  = NULL;
static uint32_t *g_hud_bits    = NULL;
static HDC      g_txt_dc       = NULL;
static HBITMAP  g_txt_bmp      = NULL;
static HGDIOBJ  g_txt_old_bmp  = NULL;
static uint32_t *g_txt_bits    = NULL;
static HFONT    g_hud_font_b   = NULL;
static HFONT    g_hud_font_r   = NULL;
static int      g_hud_cls_reg  = 0;
static int      g_hud_visible  = 0;
static int      g_hud_active   = 0;
static DWORD    g_hud_start_ms = 0;
static DWORD    g_hud_toast_until = 0;
static wchar_t  g_hud_toast_msg[128] = L"";
static wchar_t  g_hud_info_line[220] = L"";
static int      g_hud_toast_kind = 0; /* 1=amber, 2=rose */

void sb_hud_set_info(const wchar_t *info) {
    if (!info) { g_hud_info_line[0] = L'\0'; return; }
    wcsncpy_s(g_hud_info_line, 220, info, _TRUNCATE);
}

void sb_hud_set_owner(HWND owner, HWND input_edit) {
    g_owner_hwnd = owner;
    g_input_hwnd = input_edit;
}

void sb_hud_reset_turn_flags(void) {
    InterlockedExchange(&g_sb_soft_stop_flag, 0);
    InterlockedExchange(&g_sb_stop_reason, 0);
    InterlockedExchange(&g_sb_auto_pause_reason, 0);
}

int32_t sb_hud_is_armed(void) {
    return (InterlockedCompareExchange(&g_hooks_armed, 0, 0) != 0) ? 1 : 0;
}

void sb_hud_trigger_auto_pause(int32_t reason) {
    if (InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0) return;
    if (InterlockedCompareExchange(&g_sb_pause_flag, 1, 0) == 0) {
        InterlockedExchange(&g_sb_auto_pause_reason, (LONG)reason);
        if (g_owner_hwnd) {
            PostMessageW(g_owner_hwnd, WM_SB_HUD_CMD, HUD_CMD_AUTO_PAUSE, (LPARAM)reason);
        }
    }
}

int32_t sb_win_soft_stop(void) {
    return (InterlockedCompareExchange(&g_sb_soft_stop_flag, 0, 0) != 0) ? 1 : 0;
}

int32_t sb_win_stop_reason(void) {
    return (int32_t)InterlockedCompareExchange(&g_sb_stop_reason, 0, 0);
}

int32_t sb_gui_get_persistent(void) {
    return (InterlockedCompareExchange(&g_sb_persistent, 0, 0) != 0) ? 1 : 0;
}

void sb_gui_set_persistent(int32_t on) {
    InterlockedExchange(&g_sb_persistent, on ? 1 : 0);
}

void sb_gui_set_persist_pass(int32_t pass) {
    InterlockedExchange(&g_sb_persist_pass, pass);
}

static int user_typing_in_skyblood(void) {
    if (!g_owner_hwnd || !g_input_hwnd) return 0;
    if (GetForegroundWindow() != g_owner_hwnd) return 0;
    GUITHREADINFO gti;
    memset(&gti, 0, sizeof(gti));
    gti.cbSize = sizeof(gti);
    DWORD tid = GetWindowThreadProcessId(g_owner_hwnd, NULL);
    if (GetGUIThreadInfo(tid, &gti) && gti.hwndFocus == g_input_hwnd) return 1;
    return 0;
}

static int is_modifier_or_ignore_vk(int vk) {
    return (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
            vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
            vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
            vk == VK_LWIN || vk == VK_RWIN || vk == VK_ESCAPE ||
            vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL);
}

static int point_in_owner_window(POINT pt) {
    if (!g_owner_hwnd || !IsWindowVisible(g_owner_hwnd)) return 0;
    RECT rc;
    if (GetWindowRect(g_owner_hwnd, &rc)) {
        return (pt.x >= rc.left && pt.x <= rc.right && pt.y >= rc.top && pt.y <= rc.bottom);
    }
    return 0;
}

static LRESULT CALLBACK sb_ll_mouse_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && InterlockedCompareExchange(&g_hooks_armed, 0, 0) != 0 && !sb_win_ghost_active()) {
        /* Strictly IGNORE mouse moves/hover — only yield on intentional left/right click! */
        if (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN) {
            const MSLLHOOKSTRUCT *ms = (const MSLLHOOKSTRUCT *)lp;
            if (ms && !(ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED)) &&
                ms->dwExtraInfo != SKYBLOOD_TAG &&
                !point_in_owner_window(ms->pt)) {
                sb_hud_trigger_auto_pause(1);
            }
        }
    }
    return CallNextHookEx(g_mouse_hook, code, wp, lp);
}

static LRESULT CALLBACK sb_ll_kb_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && InterlockedCompareExchange(&g_hooks_armed, 0, 0) != 0 && !sb_win_ghost_active()) {
        const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lp;
        /* Ignore SkyBlood's own injected SendInput keystrokes completely! */
        if (kb && !(kb->flags & (LLKHF_INJECTED | LLKHF_LOWER_IL_INJECTED))) {
            int vk = (int)kb->vkCode;
            if ((wp == WM_KEYUP || wp == WM_SYSKEYUP) && vk == g_swallow_vk) {
                g_swallow_vk = 0;
                return 1;
            }
            if ((wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) && !user_typing_in_skyblood()) {
                int mod_down = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) ||
                               ((GetAsyncKeyState(VK_MENU)    & 0x8000) != 0) ||
                               ((GetAsyncKeyState(VK_LWIN)    & 0x8000) != 0) ||
                               ((GetAsyncKeyState(VK_RWIN)    & 0x8000) != 0);
                if (!mod_down) {
                    if (vk == VK_SPACE) {
                        g_swallow_vk = vk;
                        if (g_owner_hwnd) {
                            PostMessageW(g_owner_hwnd, WM_SB_HUD_CMD, HUD_CMD_TOGGLE_PAUSE, 0);
                        } else {
                            LONG cur = InterlockedCompareExchange(&g_sb_pause_flag, 0, 0);
                            InterlockedExchange(&g_sb_pause_flag, cur ? 0 : 1);
                            if (cur) InterlockedExchange(&g_sb_auto_pause_reason, 0);
                        }
                        return 1;
                    }
                    if (vk == 'Q') {
                        g_swallow_vk = vk;
                        InterlockedExchange(&g_sb_soft_stop_flag, 1);
                        InterlockedCompareExchange(&g_sb_stop_reason, 2, 0);
                        if (g_owner_hwnd) PostMessageW(g_owner_hwnd, WM_SB_HUD_CMD, HUD_CMD_SOFT_STOP, 0);
                        return 1;
                    }
                    if (vk == 'K') {
                        g_swallow_vk = vk;
                        InterlockedExchange(&g_sb_stop_flag, 1);
                        InterlockedExchange(&g_sb_stop_reason, 1);
                        if (g_owner_hwnd) PostMessageW(g_owner_hwnd, WM_SB_HUD_CMD, HUD_CMD_HARD_KILL, 0);
                        return 1;
                    }
                }
                /* Any other intentional key press yields immediately (never swallowed!),
                   except in Ghost Desktop mode where user is free to type on their main desktop! */
                if (!is_modifier_or_ignore_vk(vk) && !sb_win_ghost_active()) {
                    sb_hud_trigger_auto_pause(2);
                }
            }
        }
    }
    return CallNextHookEx(g_kb_hook, code, wp, lp);
}

static void install_hooks(void) {
    HINSTANCE hi = GetModuleHandleW(NULL);
    if (!g_kb_hook) g_kb_hook = SetWindowsHookExW(WH_KEYBOARD_LL, sb_ll_kb_proc, hi, 0);
    if (!g_mouse_hook) g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, sb_ll_mouse_proc, hi, 0);
    g_swallow_vk = 0;
    InterlockedExchange(&g_hooks_armed, 1);
}

static void uninstall_hooks(void) {
    InterlockedExchange(&g_hooks_armed, 0);
    g_swallow_vk = 0;
    if (g_kb_hook) { UnhookWindowsHookEx(g_kb_hook); g_kb_hook = NULL; }
    if (g_mouse_hook) { UnhookWindowsHookEx(g_mouse_hook); g_mouse_hook = NULL; }
}

static LRESULT CALLBACK hud_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int ensure_hud_window(void) {
    if (g_hud_hwnd && IsWindow(g_hud_hwnd) && g_hud_bits && g_txt_bits) return 1;

    HINSTANCE hinst = GetModuleHandleW(NULL);
    if (!g_hud_cls_reg) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = hud_wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = L"SkyBloodHudOverlay";
        RegisterClassExW(&wc);
        g_hud_cls_reg = 1;
    }

    g_hud_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"SkyBloodHudOverlay",
        L"",
        WS_POPUP,
        0, 0, HUD_W, HUD_H,
        NULL, NULL, hinst, NULL
    );
    if (!g_hud_hwnd) return 0;

    /* Invisible to screen capture / Vision / Paint swatch scans! */
    SetWindowDisplayAffinity(g_hud_hwnd, WDA_EXCLUDEFROMCAPTURE);

    HDC screen = GetDC(NULL);
    g_hud_dc = CreateCompatibleDC(screen);
    g_txt_dc = CreateCompatibleDC(screen);
    if (screen) ReleaseDC(NULL, screen);
    if (!g_hud_dc || !g_txt_dc) return 0;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = HUD_W;
    bi.bmiHeader.biHeight = -HUD_H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *b1 = NULL, *b2 = NULL;
    g_hud_bmp = CreateDIBSection(g_hud_dc, &bi, DIB_RGB_COLORS, &b1, NULL, 0);
    g_txt_bmp = CreateDIBSection(g_txt_dc, &bi, DIB_RGB_COLORS, &b2, NULL, 0);
    if (!g_hud_bmp || !b1 || !g_txt_bmp || !b2) return 0;

    g_hud_old_bmp = SelectObject(g_hud_dc, g_hud_bmp);
    g_txt_old_bmp = SelectObject(g_txt_dc, g_txt_bmp);
    g_hud_bits = (uint32_t *)b1;
    g_txt_bits = (uint32_t *)b2;

    if (!g_hud_font_b) {
        g_hud_font_b = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    }
    if (!g_hud_font_r) {
        g_hud_font_r = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    }
    return 1;
}

/* Blend an anti-aliased white-on-black GDI text mask onto the premultiplied glass DIB with color (cr,cg,cb). */
static void blit_text_tinted(const wchar_t *text, HFONT font, RECT rc, UINT fmt, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t alpha) {
    if (!g_txt_dc || !g_txt_bits || !g_hud_bits || !text || !text[0]) return;
    int x0 = rc.left < 0 ? 0 : rc.left;
    int y0 = rc.top < 0 ? 0 : rc.top;
    int x1 = rc.right > HUD_W ? HUD_W : rc.right;
    int y1 = rc.bottom > HUD_H ? HUD_H : rc.bottom;
    if (x1 <= x0 || y1 <= y0) return;

    for (int y = y0; y < y1; y++) {
        memset(g_txt_bits + y * HUD_W + x0, 0, (size_t)(x1 - x0) * sizeof(uint32_t));
    }
    HGDIOBJ oldf = SelectObject(g_txt_dc, font);
    SetBkMode(g_txt_dc, TRANSPARENT);
    SetTextColor(g_txt_dc, RGB(255, 255, 255));
    DrawTextW(g_txt_dc, text, -1, &rc, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(g_txt_dc, oldf);

    for (int y = y0; y < y1; y++) {
        uint32_t *src = g_txt_bits + y * HUD_W;
        uint32_t *dst = g_hud_bits + y * HUD_W;
        for (int x = x0; x < x1; x++) {
            uint32_t m = src[x] & 0xFF; /* grayscale mask from ANTIALIASED_QUALITY */
            if (m == 0) continue;
            uint32_t sa = (m * (uint32_t)alpha) / 255;
            if (sa == 0) continue;
            uint32_t sr = ((uint32_t)cr * sa) / 255;
            uint32_t sg = ((uint32_t)cg * sa) / 255;
            uint32_t sb = ((uint32_t)cb * sa) / 255;

            uint32_t d = dst[x];
            uint32_t da = (d >> 24) & 0xFF;
            uint32_t dr = (d >> 16) & 0xFF;
            uint32_t dg = (d >> 8)  & 0xFF;
            uint32_t db = d & 0xFF;
            uint32_t inv = 255 - sa;

            uint32_t oa = sa + (da * inv) / 255;
            uint32_t or_ = sr + (dr * inv) / 255;
            uint32_t og = sg + (dg * inv) / 255;
            uint32_t ob = sb + (db * inv) / 255;
            if (oa > 255) oa = 255;
            if (or_ > oa) or_ = oa;
            if (og > oa) og = oa;
            if (ob > oa) ob = oa;
            dst[x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
        }
    }
}

static void render_hud_frame(void) {
    if (!g_hud_bits) return;
    DWORD now = GetTickCount();
    int paused    = (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0);
    int soft_stop = (InterlockedCompareExchange(&g_sb_soft_stop_flag, 0, 0) != 0);
    int persist   = (InterlockedCompareExchange(&g_sb_persistent, 0, 0) != 0);
    int pass_no   = (int)InterlockedCompareExchange(&g_sb_persist_pass, 0, 0);
    int in_toast  = (!g_hud_active && g_hud_toast_until != 0 && (int)(g_hud_toast_until - now) > 0);

    /* Accent color by live state */
    uint8_t br = 56, bg_c = 189, bb = 248;   /* Cyan active default */
    uint8_t dr = 56, dg = 189, db = 248;
    if (in_toast) {
        if (g_hud_toast_kind == 2) { br = 244; bg_c = 63; bb = 94; dr = 244; dg = 63; db = 94; }
        else                       { br = 251; bg_c = 191; bb = 36; dr = 251; dg = 191; db = 36; }
    } else if (soft_stop) {
        br = 251; bg_c = 146; bb = 60; dr = 251; dg = 146; db = 60; /* Orange stopping */
    } else if (paused) {
        br = 251; bg_c = 191; bb = 36; dr = 251; dg = 191; db = 36; /* Amber paused */
    } else if (persist) {
        br = 52; bg_c = 211; bb = 153; dr = 52; dg = 211; db = 153; /* Emerald persistent */
    }

    float fade = 1.0f;
    if (in_toast) {
        int rem = (int)(g_hud_toast_until - now);
        if (rem < 500) fade = (float)rem / 500.0f;
        if (fade < 0.0f) fade = 0.0f;
    }

    /* Rounded translucent dark-glass pill SDF (radius = 18px) */
    const float rad = 18.0f;
    const float hw = (float)HUD_W * 0.5f - 1.5f;
    const float hh = (float)HUD_H * 0.5f - 1.5f;
    const float cx = (float)HUD_W * 0.5f - 0.5f;
    const float cy = (float)HUD_H * 0.5f - 0.5f;
    const float dot_x = 22.0f;
    const float dot_y = (float)HUD_H * 0.5f - 0.5f;
    float pulse = 0.72f + 0.28f * sinf((float)now * 0.006f);
    if (paused || in_toast) pulse = 1.0f;

    float bar_x0 = 20.0f;
    float bar_w = (float)(HUD_W - 40);
    float bar_fill = 0.0f;

    for (int y = 0; y < HUD_H; y++) {
        uint32_t *row = g_hud_bits + y * HUD_W;
        float py = (float)y - cy;
        float qy = fabsf(py) - (hh - rad);
        for (int x = 0; x < HUD_W; x++) {
            float px = (float)x - cx;
            float qx = fabsf(px) - (hw - rad);
            float ox = qx > 0.0f ? qx : 0.0f;
            float oy = qy > 0.0f ? qy : 0.0f;
            float inside_d = (qx > qy ? qx : qy);
            if (inside_d > 0.0f) inside_d = 0.0f;
            float sdf = sqrtf(ox * ox + oy * oy) + inside_d - rad;

            if (sdf > 1.2f) {
                row[x] = 0;
                continue;
            }
            float cov = (sdf < -0.5f) ? 1.0f : (1.0f - (sdf + 0.5f) / 1.7f);
            if (cov < 0.0f) cov = 0.0f;
            if (cov > 1.0f) cov = 1.0f;

            /* Glass fill: dark obsidian translucent (alpha ~ 0.76) */
            float a = 0.76f * cov * fade;
            float rr = 12.0f, gg = 16.0f, bb_ = 26.0f;

            /* Crisp 1.3px tinted border rim */
            if (sdf > -1.6f && sdf <= 0.6f) {
                float rim = 1.0f - fabsf(sdf + 0.5f) / 1.2f;
                if (rim < 0.0f) rim = 0.0f;
                float mix_b = rim * 0.72f;
                rr  = rr  * (1.0f - mix_b) + (float)br   * mix_b;
                gg  = gg  * (1.0f - mix_b) + (float)bg_c * mix_b;
                bb_ = bb_ * (1.0f - mix_b) + (float)bb   * mix_b;
                a = (0.76f + 0.16f * rim) * cov * fade;
            }

            /* Glowing status dot on left */
            float ddx = (float)x - dot_x;
            float ddy = (float)y - dot_y;
            float dd = sqrtf(ddx * ddx + ddy * ddy);
            if (dd < 9.5f) {
                if (dd < 4.5f) {
                    float dc = (dd < 3.4f) ? 1.0f : (4.5f - dd) / 1.1f;
                    rr  = rr  * (1.0f - dc) + (float)dr * dc;
                    gg  = gg  * (1.0f - dc) + (float)dg * dc;
                    bb_ = bb_ * (1.0f - dc) + (float)db * dc;
                    a = (a + (0.96f * fade - a) * dc);
                } else {
                    float glow = (1.0f - (dd - 4.5f) / 5.0f) * 0.35f * pulse;
                    rr  = rr  + ((float)dr - rr)  * glow;
                    gg  = gg  + ((float)dg - gg)  * glow;
                    bb_ = bb_ + ((float)db - bb_) * glow;
                }
            }

            /* Bottom mouse-takeover progress bar when user starts nudging mouse */
            if (bar_fill > 0.0f && y >= HUD_H - 5 && y <= HUD_H - 3 &&
                (float)x >= bar_x0 && (float)x <= bar_x0 + bar_w * bar_fill) {
                rr = 251.0f; gg = 191.0f; bb_ = 36.0f;
                a = 0.92f * fade;
            }

            uint32_t ua = (uint32_t)(a * 255.0f + 0.5f);
            if (ua > 255) ua = 255;
            uint32_t ur = (uint32_t)(rr * a + 0.5f);
            uint32_t ug = (uint32_t)(gg * a + 0.5f);
            uint32_t ub = (uint32_t)(bb_ * a + 0.5f);
            if (ur > ua) ur = ua;
            if (ug > ua) ug = ua;
            if (ub > ua) ub = ua;
            row[x] = (ua << 24) | (ur << 16) | (ug << 8) | ub;
        }
    }

    uint8_t ta = (uint8_t)(245.0f * fade);
    if (in_toast) {
        RECT r_msg = { 36, 0, HUD_W - 18, HUD_H };
        blit_text_tinted(g_hud_toast_msg, g_hud_font_b, r_msg, DT_LEFT, 248, 250, 252, ta);
    } else {
        DWORD sec = (g_hud_start_ms > 0) ? ((now - g_hud_start_ms) / 1000) : 0;
        wchar_t left_txt[96];
        if (soft_stop) {
            swprintf_s(left_txt, 96, L"STOPPING AFTER MOVE...");
        } else if (paused) {
            LONG ar = InterlockedCompareExchange(&g_sb_auto_pause_reason, 0, 0);
            if (ar == 1) swprintf_s(left_txt, 96, L"PAUSED (CLICK)  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
            else if (ar == 2) swprintf_s(left_txt, 96, L"PAUSED (KEY)  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
            else if (ar == 3) swprintf_s(left_txt, 96, L"PAUSED (WINDOW)  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
            else swprintf_s(left_txt, 96, L"PAUSED  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
        } else if (persist) {
            if (pass_no > 0)
                swprintf_s(left_txt, 96, L"\x221E PERSIST #%d  %u:%02u", pass_no, (unsigned)(sec / 60), (unsigned)(sec % 60));
            else
                swprintf_s(left_txt, 96, L"\x221E PERSISTENT  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
        } else {
            swprintf_s(left_txt, 96, L"SKYBLOOD  %u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
        }
        RECT r_left = { 34, 6, 232, 34 };
        blit_text_tinted(left_txt, g_hud_font_b, r_left, DT_LEFT, dr, dg, db, ta);

        wchar_t right_txt[160];
        swprintf_s(right_txt, 160, L"[Space] %ls  \x00B7  [Q] Stop move  \x00B7  [K] Kill  \x00B7  [Esc] Stop",
            paused ? L"Resume" : L"Pause");
        RECT r_right = { 234, 6, HUD_W - 14, 34 };
        blit_text_tinted(right_txt, g_hud_font_r, r_right, DT_RIGHT, 210, 222, 238, ta);

        if (g_hud_info_line[0]) {
            RECT r_sub = { 34, 32, HUD_W - 16, HUD_H - 6 };
            blit_text_tinted(g_hud_info_line, g_hud_font_r, r_sub, DT_LEFT, 168, 212, 250, ta);
        }
    }
}

static void push_hud_window(void) {
    if (!g_hud_hwnd || !g_hud_dc) return;
    int sw = GetSystemMetrics(SM_CXSCREEN);
    POINT dst = { (sw - HUD_W) / 2, 14 };
    SIZE  sz  = { HUD_W, HUD_H };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(g_hud_hwnd, NULL, &dst, &sz, g_hud_dc, &src, 0, &bf, ULW_ALPHA);
    if (!g_hud_visible) {
        ShowWindow(g_hud_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(g_hud_hwnd, HWND_TOPMOST, dst.x, dst.y, HUD_W, HUD_H,
            SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
        g_hud_visible = 1;
    }
}

static void hide_hud(void) {
    if (g_hud_hwnd && g_hud_visible) {
        ShowWindow(g_hud_hwnd, SW_HIDE);
        g_hud_visible = 0;
    }
}

void sb_hud_show_toast(const wchar_t *msg, int kind) {
    if (!msg || !msg[0]) return;
    wcsncpy_s(g_hud_toast_msg, 128, msg, _TRUNCATE);
    g_hud_toast_kind = kind;
    g_hud_toast_until = GetTickCount() + 2400;
    if (ensure_hud_window()) {
        render_hud_frame();
        push_hud_window();
    }
}

void sb_hud_set_active(int active) {
    if (active) {
        g_hud_active = 1;
        g_hud_toast_until = 0;
        g_hud_start_ms = GetTickCount();
        install_hooks();
        if (ensure_hud_window()) {
            render_hud_frame();
            push_hud_window();
        }
    } else {
        g_hud_active = 0;
        uninstall_hooks();
        DWORD now = GetTickCount();
        if (g_hud_toast_until == 0 || (int)(g_hud_toast_until - now) <= 0) {
            hide_hud();
        } else if (ensure_hud_window()) {
            render_hud_frame();
            push_hud_window();
        }
    }
}

int sb_hud_tick(void) {
    DWORD now = GetTickCount();
    if (g_hud_active) {
        if (ensure_hud_window()) {
            render_hud_frame();
            push_hud_window();
        }
        return 1;
    }
    if (g_hud_toast_until != 0 && (int)(g_hud_toast_until - now) > 0) {
        if (ensure_hud_window()) {
            render_hud_frame();
            push_hud_window();
        }
        return 1;
    }
    g_hud_toast_until = 0;
    hide_hud();
    return 0;
}

void sb_hud_destroy(void) {
    uninstall_hooks();
    hide_hud();
    if (g_hud_dc) {
        if (g_hud_old_bmp) SelectObject(g_hud_dc, g_hud_old_bmp);
        DeleteDC(g_hud_dc);
        g_hud_dc = NULL;
    }
    if (g_txt_dc) {
        if (g_txt_old_bmp) SelectObject(g_txt_dc, g_txt_old_bmp);
        DeleteDC(g_txt_dc);
        g_txt_dc = NULL;
    }
    if (g_hud_bmp) { DeleteObject(g_hud_bmp); g_hud_bmp = NULL; }
    if (g_txt_bmp) { DeleteObject(g_txt_bmp); g_txt_bmp = NULL; }
    g_hud_bits = NULL;
    g_txt_bits = NULL;
    if (g_hud_font_b) { DeleteObject(g_hud_font_b); g_hud_font_b = NULL; }
    if (g_hud_font_r) { DeleteObject(g_hud_font_r); g_hud_font_r = NULL; }
    if (g_hud_hwnd) { DestroyWindow(g_hud_hwnd); g_hud_hwnd = NULL; }
}

/* Lightweight background UI/hook pump so CLI live runs (`skyblood ask --mode live --native`)
   always show the transparent HUD + pulsing cursor ring and arm K / Q / Esc stop. */
extern void sb_cursor_set_active(int active, int gold_mode);
extern int  sb_cursor_tick(int paused, int gold_mode);
extern void sb_hud_reset_turn_flags(void);

static HANDLE g_cli_guard_thread = NULL;
static volatile LONG g_cli_guard_run = 0;

static DWORD WINAPI cli_guard_proc(LPVOID unused) {
    (void)unused;
    sb_hud_set_active(1);
    sb_cursor_set_active(1, 0);
    DWORD last_hud = 0;
    MSG msg;
    while (InterlockedCompareExchange(&g_cli_guard_run, 0, 0) != 0) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        int paused = (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0);
        sb_cursor_tick(paused, 0);
        DWORD now = GetTickCount();
        if (now - last_hud >= 60) {
            sb_hud_tick();
            last_hud = now;
        }
        Sleep(16);
    }
    sb_cursor_set_active(0, 0);
    sb_hud_set_active(0);
    sb_hud_destroy();
    return 0;
}

void sb_cli_guard_start(void) {
    if (g_owner_hwnd) return; /* GUI already runs HUD + cursor ring + hooks */
    if (g_cli_guard_thread) return;
    sb_hud_reset_turn_flags();
    InterlockedExchange(&g_cli_guard_run, 1);
    g_cli_guard_thread = CreateThread(NULL, 0, cli_guard_proc, NULL, 0, NULL);
}

void sb_cli_guard_stop(void) {
    if (!g_cli_guard_thread) return;
    InterlockedExchange(&g_cli_guard_run, 0);
    WaitForSingleObject(g_cli_guard_thread, 2000);
    CloseHandle(g_cli_guard_thread);
    g_cli_guard_thread = NULL;
}
