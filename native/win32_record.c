#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern int sb_win_uia_name_at_point(POINT pt, char *out_u8, int cap);

/* Teach-by-Demonstration ("Show Me Once") Adaptive Workflow Recorder.
   - Runs low-level mouse + keyboard hooks on a dedicated background thread (0 ms input latency).
   - Never swallows user input; never records passwords/personal text (collapses typing to `<input>`).
   - Resolves clicked UI elements via IUIAutomation::ElementFromPoint off-hook so recipes use
     resilient semantic labels (`click "Export"`) instead of brittle pixel coordinates! */

#define REC_MAX_STEPS    32
#define WM_REC_CLICK     (WM_APP + 41)
#define WM_REC_KEY       (WM_APP + 42)
#define WM_REC_STOP      (WM_APP + 43)

#ifndef LLMHF_INJECTED
#define LLMHF_INJECTED 0x00000001
#endif
#ifndef LLKHF_INJECTED
#define LLKHF_INJECTED 0x00000010
#endif

static volatile LONG g_rec_active   = 0;
static volatile LONG g_rec_count    = 0;
static HANDLE        g_rec_thread   = NULL;
static DWORD         g_rec_tid      = 0;
static HHOOK         g_rec_mhook    = NULL;
static HHOOK         g_rec_khook    = NULL;

static CRITICAL_SECTION g_rec_cs;
static int g_rec_cs_init = 0;

static char g_rec_app_title[160] = {0};
static char g_rec_steps[REC_MAX_STEPS][96];
static int  g_rec_step_count = 0;
static int  g_rec_in_typing  = 0;

static void rec_cs_ensure(void) {
    if (!g_rec_cs_init) {
        InitializeCriticalSection(&g_rec_cs);
        g_rec_cs_init = 1;
    }
}

static int is_skyblood_cls_hwnd(HWND h) {
    if (!h) return 0;
    HWND root = GetAncestor(h, GA_ROOT);
    if (root) h = root;
    wchar_t cls[64];
    if (GetClassNameW(h, cls, 64) <= 0) return 0;
    return (wcsncmp(cls, L"SkyBlood", 8) == 0);
}

static void rec_push_step(const char *step) {
    if (!step || !step[0]) return;
    EnterCriticalSection(&g_rec_cs);
    if (g_rec_step_count < REC_MAX_STEPS) {
        /* Deduplicate consecutive identical `type <input>` steps */
        if (g_rec_step_count > 0 && strcmp(g_rec_steps[g_rec_step_count - 1], step) == 0 &&
            strcmp(step, "type <input>") == 0) {
            LeaveCriticalSection(&g_rec_cs);
            return;
        }
        strncpy(g_rec_steps[g_rec_step_count], step, 95);
        g_rec_steps[g_rec_step_count][95] = '\0';
        g_rec_step_count++;
        InterlockedExchange(&g_rec_count, (LONG)g_rec_step_count);
    }
    LeaveCriticalSection(&g_rec_cs);
}

static void rec_record_app_if_empty(HWND hwnd) {
    if (!hwnd) return;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (root) hwnd = root;
    if (is_skyblood_cls_hwnd(hwnd)) return;
    wchar_t wt[160];
    int n = GetWindowTextW(hwnd, wt, 160);
    if (n <= 0) return;
    char u8[160];
    int m = WideCharToMultiByte(CP_UTF8, 0, wt, n, u8, (int)sizeof(u8) - 1, NULL, NULL);
    if (m <= 0) return;
    u8[m] = '\0';
    EnterCriticalSection(&g_rec_cs);
    if (g_rec_app_title[0] == '\0') {
        strncpy(g_rec_app_title, u8, sizeof(g_rec_app_title) - 1);
        g_rec_app_title[sizeof(g_rec_app_title) - 1] = '\0';
    }
    LeaveCriticalSection(&g_rec_cs);
}

static LRESULT CALLBACK rec_mouse_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && InterlockedCompareExchange(&g_rec_active, 0, 0) != 0) {
        if (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN) {
            const MSLLHOOKSTRUCT *ms = (const MSLLHOOKSTRUCT *)lp;
            if (ms && !(ms->flags & LLMHF_INJECTED)) {
                int btn = (wp == WM_RBUTTONDOWN) ? 1 : 0;
                PostThreadMessageW(g_rec_tid, WM_REC_CLICK, (WPARAM)btn, MAKELPARAM(ms->pt.x, ms->pt.y));
            }
        }
    }
    return CallNextHookEx(g_rec_mhook, code, wp, lp);
}

static LRESULT CALLBACK rec_kb_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && InterlockedCompareExchange(&g_rec_active, 0, 0) != 0) {
        if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
            const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lp;
            if (kb && !(kb->flags & LLKHF_INJECTED)) {
                int mods = 0;
                if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= 1;
                if (GetAsyncKeyState(VK_MENU)    & 0x8000) mods |= 2;
                if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) mods |= 4;
                PostThreadMessageW(g_rec_tid, WM_REC_KEY, (WPARAM)kb->vkCode, (LPARAM)mods);
            }
        }
    }
    return CallNextHookEx(g_rec_khook, code, wp, lp);
}

static void handle_rec_click(int x, int y, int btn) {
    POINT pt = { x, y };
    HWND hw = WindowFromPoint(pt);
    if (!hw || is_skyblood_cls_hwnd(hw)) return;
    HWND root = GetAncestor(hw, GA_ROOT);
    if (root) hw = root;
    rec_record_app_if_empty(hw);
    g_rec_in_typing = 0;

    char label[72] = {0};
    if (sb_win_uia_name_at_point(pt, label, (int)sizeof(label))) {
        /* Strip quotes/newlines for clean recipe tokens */
        for (char *q = label; *q; q++) {
            if (*q == '"' || *q == '\r' || *q == '\n') *q = ' ';
        }
        if (strlen(label) > 44) label[44] = '\0';
    }

    char step[96];
    const char *verb = (btn == 1) ? "rclick" : "click";
    if (label[0]) {
        snprintf(step, sizeof(step), "%s \"%s\"", verb, label);
    } else {
        /* Fallback to window-relative percentage coordinates (layout-independent!) */
        RECT wr;
        if (GetWindowRect(hw, &wr) && wr.right > wr.left && wr.bottom > wr.top) {
            int px = (int)(((int64_t)(x - wr.left) * 100) / (wr.right - wr.left));
            int py = (int)(((int64_t)(y - wr.top) * 100) / (wr.bottom - wr.top));
            snprintf(step, sizeof(step), "%s_rel %d%%,%d%%", verb, px, py);
        } else {
            snprintf(step, sizeof(step), "%s (%d,%d)", verb, x, y);
        }
    }
    rec_push_step(step);
}

static void handle_rec_key(int vk, int mods) {
    HWND fg = GetForegroundWindow();
    if (!fg || is_skyblood_cls_hwnd(fg)) return;
    /* Ignore standalone modifier presses */
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
        vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
        vk == VK_LWIN || vk == VK_RWIN) {
        return;
    }
    rec_record_app_if_empty(fg);

    const char *kname = NULL;
    char single[8] = {0};
    if (vk == VK_RETURN) kname = "enter";
    else if (vk == VK_TAB) kname = "tab";
    else if (vk == VK_ESCAPE) kname = "esc";
    else if (vk == VK_DELETE) kname = "delete";
    else if (vk == VK_UP) kname = "up";
    else if (vk == VK_DOWN) kname = "down";
    else if (vk == VK_LEFT) kname = "left";
    else if (vk == VK_RIGHT) kname = "right";
    else if (vk == VK_HOME) kname = "home";
    else if (vk == VK_END) kname = "end";
    else if (vk == VK_PRIOR) kname = "pgup";
    else if (vk == VK_NEXT) kname = "pgdn";
    else if (vk >= VK_F1 && vk <= VK_F24) {
        snprintf(single, sizeof(single), "f%d", (vk - VK_F1) + 1);
        kname = single;
    } else if ((mods & 3) != 0 && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))) {
        single[0] = (char)((vk >= 'A' && vk <= 'Z') ? (vk + 32) : vk);
        single[1] = '\0';
        kname = single;
    }

    if (kname) {
        g_rec_in_typing = 0;
        char combo[64];
        snprintf(combo, sizeof(combo), "press %s%s%s%s",
            (mods & 1) ? "ctrl+" : "",
            (mods & 2) ? "alt+" : "",
            (mods & 4) ? "shift+" : "",
            kname);
        rec_push_step(combo);
        return;
    }

    /* Any regular printable typing key -> collapse into privacy-safe `type <input>`! */
    if ((mods & 3) == 0 && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || vk == VK_SPACE || vk == VK_OEM_PERIOD || vk == VK_OEM_MINUS)) {
        if (!g_rec_in_typing) {
            g_rec_in_typing = 1;
            rec_push_step("type <input>");
        }
    }
}

static DWORD WINAPI rec_thread_proc(LPVOID unused) {
    (void)unused;
    g_rec_tid = GetCurrentThreadId();

    HINSTANCE hi = GetModuleHandleW(NULL);
    g_rec_mhook = SetWindowsHookExW(WH_MOUSE_LL, rec_mouse_proc, hi, 0);
    g_rec_khook = SetWindowsHookExW(WH_KEYBOARD_LL, rec_kb_proc, hi, 0);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_REC_STOP) break;
        if (msg.message == WM_REC_CLICK) {
            int x = (int)(short)LOWORD(msg.lParam);
            int y = (int)(short)HIWORD(msg.lParam);
            handle_rec_click(x, y, (int)msg.wParam);
        } else if (msg.message == WM_REC_KEY) {
            handle_rec_key((int)msg.wParam, (int)msg.lParam);
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (g_rec_mhook) { UnhookWindowsHookEx(g_rec_mhook); g_rec_mhook = NULL; }
    if (g_rec_khook) { UnhookWindowsHookEx(g_rec_khook); g_rec_khook = NULL; }
    return 0;
}

int32_t sb_win_record_start(void) {
    rec_cs_ensure();
    if (InterlockedCompareExchange(&g_rec_active, 0, 0) != 0) return 0;

    EnterCriticalSection(&g_rec_cs);
    g_rec_app_title[0] = '\0';
    g_rec_step_count = 0;
    g_rec_in_typing = 0;
    LeaveCriticalSection(&g_rec_cs);
    InterlockedExchange(&g_rec_count, 0);
    InterlockedExchange(&g_rec_active, 1);

    g_rec_thread = CreateThread(NULL, 0, rec_thread_proc, NULL, 0, &g_rec_tid);
    if (!g_rec_thread) {
        InterlockedExchange(&g_rec_active, 0);
        return -1;
    }
    return 1;
}

int32_t sb_win_record_is_active(void) {
    return (InterlockedCompareExchange(&g_rec_active, 0, 0) != 0) ? 1 : 0;
}

int32_t sb_win_record_step_count(void) {
    return (int32_t)InterlockedCompareExchange(&g_rec_count, 0, 0);
}

/* Stops recording and formats `"<app_title>\nRecipe: step1 -> step2 -> ..."` into `buf`. */
uint64_t sb_win_record_stop(uint8_t *buf, uint64_t cap) {
    rec_cs_ensure();
    if (InterlockedExchange(&g_rec_active, 0) == 0 && !g_rec_thread) return 0;
    if (g_rec_thread) {
        if (g_rec_tid) PostThreadMessageW(g_rec_tid, WM_REC_STOP, 0, 0);
        WaitForSingleObject(g_rec_thread, 2000);
        CloseHandle(g_rec_thread);
        g_rec_thread = NULL;
        g_rec_tid = 0;
    }

    if (!buf || cap < 32) return 0;
    EnterCriticalSection(&g_rec_cs);
    uint64_t pos = 0;
    if (g_rec_step_count > 0) {
        const char *app = g_rec_app_title[0] ? g_rec_app_title : "Desktop";
        int h = snprintf((char *)buf, (size_t)cap, "%s\nRecipe: ", app);
        if (h > 0 && (uint64_t)h < cap) pos = (uint64_t)h;
        for (int i = 0; i < g_rec_step_count && pos + 110 < cap; i++) {
            int m = snprintf((char *)buf + pos, (size_t)(cap - pos), "%s%s",
                             (i > 0) ? " -> " : "", g_rec_steps[i]);
            if (m > 0) pos += (uint64_t)m;
        }
    }
    LeaveCriticalSection(&g_rec_cs);
    return pos;
}
