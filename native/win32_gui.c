#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <richedit.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <propsys.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE_OLD
#define DWMWA_USE_IMMERSIVE_DARK_MODE_OLD 19
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

#define ID_BACKEND       101
#define ID_MODE          102
#define ID_NATIVE        103
#define ID_LOG           104
#define ID_INPUT         105
#define ID_SEND          106
#define ID_DOCTOR        107
#define ID_DEMO          108
#define ID_CAPTURE       109
#define ID_CLEAR         110
#define ID_INSPECT       112
#define ID_HINTS         113
#define ID_STOP          114
#define ID_PIN           115
#define ID_MINI          116
#define ID_MINI_CLOSE    117
#define ID_VOICE_TOGGLE  118
#define ID_VOICE_TRIGGER 119
#define ID_VOICE_TTS     120
#define ID_PHONE         121
#define ID_VISION        122
#define ID_QR_COPY       123
#define ID_QR_CLOSE      124
#define ID_PERSIST       125
#define ID_NOLOGIN       126
#define ID_MODEL         127
#define ID_TOOLS         128
#define ID_LOCK          129
#define ID_RECORD        130
#define ID_GHOST         131
#define ID_UPDATE        132
#define ID_VOICE_ENGINE  133

#define MENU_BACKEND_BASE 2000
#define MENU_MODE_BASE    2100
#define MENU_NATIVE_BASE  2200
#define MENU_VTRIG_BASE   2300
#define MENU_VTTS_BASE    2400
#define MENU_VISION_BASE  2500
#define MENU_MODEL_BASE   2700
#define MENU_TOOLS_BASE   2800
#define MENU_VENG_BASE    2900
#define MENU_CODEX_BASE   3000
#define MENU_CODEX_AUTO   3250
#define MENU_TRAY_SHOW    2600
#define MENU_TRAY_MINI    2601
#define MENU_TRAY_MIC     2602
#define MENU_TRAY_PHONE   2603
#define MENU_TRAY_STOP    2604
#define MENU_TRAY_QUIT    2605
#define MENU_TRAY_TTS     2606
#define HOTKEY_SUMMON     1
#define HOTKEY_ESTOP      2
#define HOTKEY_VOICE      3
#define TIMER_VOICE       1
#define TIMER_DONE        2
#define TIMER_CURSOR      3
#define TIMER_HUD         4
#define TIMER_PREPARE     5

extern void sb_cursor_set_active(int active, int gold_mode);
extern int  sb_cursor_tick(int paused, int gold_mode);
extern void sb_cursor_set_state(int state);
extern void sb_cursor_destroy(void);
extern int32_t sb_win_set_lock(int32_t lock_on);
extern int32_t sb_win_is_locked(void);
extern uint64_t sb_win_locked_title(uint8_t *buf, uint64_t cap);
extern int32_t sb_win_record_start(void);
extern int32_t sb_win_record_is_active(void);
extern int32_t sb_win_record_step_count(void);
extern uint64_t sb_win_record_stop(uint8_t *buf, uint64_t cap);
extern void sb_ocr_shutdown(void);
extern int32_t sb_win_ghost_set(int32_t enable);
extern int32_t sb_win_ghost_active(void);
extern void    sb_ghost_set_status(const wchar_t *text, int state);
extern void    sb_ghost_set_context(const wchar_t *model, const wchar_t *prompt);
extern void sb_ghost_shutdown(void);
extern void sb_hud_set_owner(HWND owner, HWND input_edit);
extern void sb_hud_set_active(int active);
extern void sb_hud_set_info(const wchar_t *info);
extern int  sb_hud_tick(void);
extern void sb_hud_show_toast(const wchar_t *msg, int kind);
extern void sb_hud_destroy(void);
extern volatile LONG g_sb_soft_stop_flag;
extern volatile LONG g_sb_stop_reason;
extern volatile LONG g_sb_persistent;
extern void sb_win_speculative_open(const wchar_t *app_name);

static int g_voice_spec_opened = 0;

#define EVT_QUIT    0
#define EVT_SEND    1
#define EVT_DOCTOR  2
#define EVT_DEMO    3
#define EVT_CAPTURE 4
#define EVT_CLEAR   5
#define EVT_CHANGED 6
#define EVT_INSPECT     7
#define EVT_HINTS       8
#define EVT_OCR         9
#define EVT_RECORD_DONE 10
#define EVT_PREPARE     11

#define WM_SB_APPEND_LOG  (WM_APP + 1)
#define WM_SB_CLEAR_LOG   (WM_APP + 2)
#define WM_SB_SET_STATUS  (WM_APP + 3)
#define WM_SB_SET_CTLS    (WM_APP + 4)
#define WM_SB_CONFIRM     (WM_APP + 5)
#define WM_SB_SET_BUSY    (WM_APP + 6)
#define WM_SB_CLOSE       (WM_APP + 7)
#define WM_SB_TOGGLE_MINI    (WM_APP + 8)
#define WM_SB_TOGGLE_VOICE   (WM_APP + 9)
#define WM_SB_DONE           (WM_APP + 10)
#define WM_SB_VOICE_SPEAKING (WM_APP + 11)
#define WM_SB_VOICE_PARTIAL  (WM_APP + 12)
#define WM_SB_VOICE_FINAL    (WM_APP + 13)
#define WM_SB_VOICE_ERR         (WM_APP + 14)
#define WM_SB_TOGGLE_PHONE      (WM_APP + 15)
#define WM_SB_VOICE_URGENT_STOP (WM_APP + 16)
#define WM_SB_TRAY              (WM_APP + 17)
#define WM_SB_VOICE_WAIT        (WM_APP + 18)
#define WM_SB_SET_UI_PREFS      (WM_APP + 19)
#define WM_SB_REASONING         (WM_APP + 20)
#define WM_SB_SPEAK             (WM_APP + 21)
#define WM_SB_HUD_CMD           (WM_APP + 22)
#define HUD_CMD_TOGGLE_PAUSE    1
#define HUD_CMD_SOFT_STOP       2
#define HUD_CMD_HARD_KILL       3
#define HUD_CMD_MOUSE_STOP      4
#define HUD_CMD_AUTO_PAUSE      5
extern volatile LONG g_sb_auto_pause_reason;

extern int  sb_qr_encode(const char *text, uint8_t out_modules[41 * 41]);
extern void sb_sound_play(int kind);
#define SB_SND_DONE    1
#define SB_SND_WAIT    2
#define SB_SND_STOP    3
#define SB_SND_ERROR   4
#define SB_SND_MIC_ON  5
#define SB_SND_MIC_OFF 6
extern int  sb_voice_start(HWND hwnd);
extern void sb_voice_stop(void);
extern int  sb_voice_has_whisper(void);
extern int  sb_voice_smart_start(HWND hwnd, int prefer_gemini);
extern void sb_voice_smart_stop(void);
extern int  sb_voice_get_level(void);
extern int  sb_voice_is_urgent_level(void);
extern void sb_voice_speak_async(const wchar_t *text);
extern void sb_voice_speak_stop(void);
extern void sb_voice_tts_cleanup(void);
extern int  sb_remote_start(uint16_t port, char *out_url, size_t out_cap);
extern void sb_remote_stop(void);
extern int  sb_remote_is_running(void);
extern void sb_gui_answer_remote_confirm(int allow);
void sb_gui_append_log(const uint8_t *ptr, uint64_t len);

/* Theme palette (Obsidian Glass + Sky-Blue + Rose/Violet Voice Accent) */
#define COL_BG          RGB(11, 15, 22)
#define COL_HEADER      RGB(15, 21, 31)
#define COL_CARD        RGB(17, 23, 34)
#define COL_VOICE_CARD  RGB(19, 23, 38)
#define COL_COMPOSER    RGB(20, 27, 40)
#define COL_MINI_BG     RGB(16, 20, 32)
#define COL_MINI_INPUT  RGB(24, 30, 48)
#define COL_BORDER      RGB(36, 48, 68)
#define COL_BORDER_SOFT RGB(26, 35, 50)
#define COL_ACCENT      RGB(59, 130, 246)
#define COL_ACCENT_HOV  RGB(79, 148, 255)
#define COL_ACCENT_DOWN RGB(37, 99, 235)
#define COL_CRIMSON     RGB(220, 38, 38)
#define COL_CRIMSON_HOV RGB(239, 68, 68)
#define COL_ROSE        RGB(244, 114, 182)
#define COL_ROSE_DEEP   RGB(131, 24, 67)
#define COL_EMERALD     RGB(52, 211, 153)
#define COL_AMBER       RGB(251, 191, 36)
#define COL_CYAN        RGB(56, 189, 248)
#define COL_VIOLET      RGB(167, 139, 250)
#define COL_VIOLET_DEEP RGB(49, 34, 88)
#define COL_TEXT_HI     RGB(241, 245, 249)
#define COL_TEXT_BODY   RGB(214, 224, 238)
#define COL_TEXT_MUTED  RGB(130, 148, 174)
#define COL_BTN_BG      RGB(24, 32, 46)
#define COL_BTN_HOV     RGB(34, 46, 66)
#define COL_BTN_DOWN    RGB(42, 56, 80)

/* Shared atomic stop & pause flags read by win32_bridge.c / win32_voice.c */
volatile LONG g_sb_stop_flag = 0;
volatile LONG g_sb_pause_flag = 0;

static HANDLE g_pause_evt = NULL;
static volatile LONG g_pause_action = 0; /* 0=paused, 1=resume, 2=redirect, 3=cancel */
static char g_redirect_input[4096] = {0};
static uint64_t g_redirect_len = 0;

static HWND g_hwnd = NULL;
static HWND g_qr_hwnd = NULL;
static uint8_t g_qr_mods[41 * 41];
static int g_qr_sz = 0;
static char g_qr_url[160] = {0};
static NOTIFYICONDATAW g_nid;
static int g_tray_added = 0;
static int g_allow_quit = 0;
static HWND g_vision = NULL;
static HWND g_persist = NULL;
static HWND g_nologin = NULL;
static volatile LONG g_prefer_no_login = 1;
static volatile LONG g_vision_mode = 0; /* 0=Off, 1=Auto, 2=On */
static HWND g_backend = NULL;
static HWND g_model = NULL;
static HWND g_mode = NULL;
static HWND g_native = NULL;
static HWND g_log = NULL;
static HWND g_input = NULL;
static HWND g_send = NULL;
static HWND g_stop = NULL;
static HWND g_tools = NULL;
static HWND g_update = NULL;
static HWND g_clear = NULL;
static RECT g_rc_toolbar = {0, 0, 0, 0};
static HWND g_pin = NULL;
static HWND g_mini = NULL;
static HWND g_mini_close = NULL;
static HWND g_voice_toggle = NULL;
static HWND g_voice_engine = NULL;
static HWND g_voice_trigger = NULL;
static HWND g_voice_tts = NULL;
static HWND g_phone = NULL;
static int  g_phone_on = 0;
static HWND g_lock = NULL;
static HWND g_record = NULL;
static HWND g_ghost = NULL;

/* Remote companion state (protected by g_cs) */
static volatile LONG g_last_turn_remote = 0;
static char g_rem_log_tail[1536] = {0};
static size_t g_rem_log_len = 0;
static char g_rem_confirm_text[320] = {0};
static volatile LONG g_rem_confirm_ans = 0;
static HANDLE g_rem_confirm_evt = NULL;

static volatile LONG g_pinned = 0;
static int g_auto_minimized = 0;
static int g_auto_mini = 0;
static int g_mini_mode = 0;
static int g_voice_on = 0;
static int g_voice_smart = 0;       /* 1 when using WinMM waveIn (Local Whisper / Gemini Audio) */
static int g_voice_ptt_guard = 0;   /* Push-to-Talk stays armed as Urgent Stop Guard while turn runs */
static int g_voice_trigger_idx = 0; /* 0=Push-to-Talk, 1=Wake Word, 2=Continuous */
static int g_voice_engine_idx = 0;  /* 0=Auto, 1=Whisper EN/FR, 2=Gemini Audio, 3=Windows SAPI */
static int g_voice_tts_idx = 0;     /* 0=Off, 1=Brief, 2=Full */
static int g_voice_tick = 0;
static int g_voice_speaking = 0;
static wchar_t g_voice_live_text[256] = L"";
static int g_done_state = 0; /* 0=none, 1=done OK, 2=stopped, 3=error/fail */
static wchar_t g_done_msg[256] = L"";
static volatile LONG g_reasoning_active = 0;
static wchar_t g_reasoning_msg[256] = L"";
static int g_mini_tall = 0;
static int g_use_richedit = 0;
static int g_input_focused = 0;
static HWND g_hover_btn = NULL;
static RECT g_saved_full_rect = {0};

static HICON g_icon_hdr = NULL;
static HFONT g_font_brand = NULL;
static HFONT g_font_ui = NULL;
static HFONT g_font_bold = NULL;
static HFONT g_font_small = NULL;
static HFONT g_font_input = NULL;
static HFONT g_font_mono = NULL;
static HBRUSH g_bg_brush = NULL;
static HBRUSH g_header_brush = NULL;
static HBRUSH g_card_brush = NULL;
static HBRUSH g_voice_brush = NULL;
static HBRUSH g_composer_brush = NULL;
static HBRUSH g_mini_bg_brush = NULL;
static HBRUSH g_mini_input_brush = NULL;
static WNDPROC g_old_input_proc = NULL;
static WNDPROC g_old_btn_proc = NULL;

static RECT g_rc_log_card = {0};
static RECT g_rc_voice_card = {0};
static RECT g_rc_composer = {0};
static RECT g_rc_footer = {0};
static wchar_t g_status_text[512] = L"Ready";
static wchar_t g_live_model_tag[96] = L"";
static wchar_t g_live_prompt[140] = L"";

static HANDLE g_ui_thread = NULL;
static HANDLE g_ui_ready = NULL;
static HANDLE g_evt_signal = NULL;
static CRITICAL_SECTION g_cs;
static int g_cs_init = 0;

static int32_t g_evt_queue[64];
static int g_evt_head = 0;
static int g_evt_tail = 0;
static volatile LONG g_closed = 0;
static volatile LONG g_busy = 0;
static volatile LONG g_cur_backend = 0;
static volatile LONG g_cur_model = 0;
static int g_cur_model_by_backend[5] = {0, 0, 0, 0, 0};
static volatile LONG g_cur_mode = 0;
static volatile LONG g_cur_native = 0;
static char g_custom_model[128] = {0};
static int g_has_tok_badge = 0;
static wchar_t g_tok_badge[64] = L"";
static char g_submitted_input[4096];
static uint64_t g_submitted_len = 0;

typedef struct {
    const wchar_t *label;
    const wchar_t *short_label;
    const char *id;
} ModelItem;

/* Antigravity CLI (`auto` / `agy`): Gemini family first (default Auto = Hydrogen Low), Claude opt-in at bottom */
static const ModelItem kAgyModels[] = {
    { L"Auto (H-Low)",           L"Auto",  "" },
    { L"Hydrogen Low",           L"H-Low", "gemini-4-hydrogen-low" },
    { L"Hydrogen Med",           L"H-Med", "gemini-4-hydrogen-medium" },
    { L"Hydrogen High",          L"H-Hi",  "gemini-4-hydrogen-high" },
    { L"Helium Low",             L"He-Lo", "gemini-helium-low" },
    { L"Helium Med",             L"He-Md", "gemini-helium-medium" },
    { L"Helium High",            L"He-Hi", "gemini-helium-high" },
    { L"Carbon Low",             L"C-Low", "gemini-4-carbon-low" },
    { L"Carbon Med",             L"C-Med", "gemini-4-carbon-medium" },
    { L"Carbon High",            L"C-Hi",  "gemini-4-carbon-high" },
    { L"Neon Low",               L"N-Low", "gemini-4-neon-low" },
    { L"Neon Med",               L"N-Med", "gemini-4-neon-medium" },
    { L"Neon High",              L"N-Hi",  "gemini-4-neon-high" },
    { L"Orchestrator",           L"Orch",  "gemini-pro-orchestrator" },
    { L"Claude Sonnet 5.5 (Low)", L"CS-Lo", "claude-sonnet-5-5-low" },
    { L"Claude Sonnet 5.5 (Med)", L"CS-Md", "claude-sonnet-5-5-medium" },
    { L"Claude Sonnet 5.5 (Hi)",  L"CS-Hi", "claude-sonnet-5-5-high" },
    { L"Claude Opus 5.5 (Low)",   L"CO-Lo", "claude-opus-5-5-low" },
    { L"Claude Opus 5.5 (Med)",   L"CO-Md", "claude-opus-5-5-medium" },
    { L"Claude Opus 5.5 (Hi)",    L"CO-Hi", "claude-opus-5-5-high" },
};

/* OpenAI Codex CLI (`codex`): CLI default + GPT-6 / GPT-5.6 slugs with :effort and optional :fast */
static const ModelItem kCodexModels[] = {
    { L"Auto (CLI default)",        L"Auto",      "" },
    { L"GPT-6 Luna (Low)",          L"6Lun-Lo",   "gpt-6-luna:low" },
    { L"GPT-6 Luna (Low · Fast)",   L"6Lun-LoF",  "gpt-6-luna:low:fast" },
    { L"GPT-6 Luna (Med)",          L"6Lun-Med",  "gpt-6-luna:medium" },
    { L"GPT-6 Luna (Med · Fast)",   L"6Lun-MdF",  "gpt-6-luna:medium:fast" },
    { L"GPT-6 Luna (High)",         L"6Lun-Hi",   "gpt-6-luna:high" },
    { L"GPT-6 Luna (High · Fast)",  L"6Lun-HiF",  "gpt-6-luna:high:fast" },
    { L"GPT-6 Astra (Low)",         L"6Ast-Lo",   "gpt-6-astra:low" },
    { L"GPT-6 Astra (Low · Fast)",  L"6Ast-LoF",  "gpt-6-astra:low:fast" },
    { L"GPT-6 Astra (Med)",         L"6Ast-Med",  "gpt-6-astra:medium" },
    { L"GPT-6 Astra (Med · Fast)",  L"6Ast-MdF",  "gpt-6-astra:medium:fast" },
    { L"GPT-6 Astra (High · Fast)", L"6Ast-HiF",  "gpt-6-astra:high:fast" },
    { L"GPT-6.3 Astra (Low)",       L"6.3A-Lo",   "gpt-6.3-astra:low" },
    { L"GPT-6.3 Astra (Low · Fast)",L"6.3A-LoF",  "gpt-6.3-astra:low:fast" },
    { L"GPT-6.3 Astra (Med)",       L"6.3A-Med",  "gpt-6.3-astra:medium" },
    { L"GPT-6.3 Astra (Med · Fast)",L"6.3A-MdF",  "gpt-6.3-astra:medium:fast" },
    { L"GPT-6.3 Astra (High)",      L"6.3A-Hi",   "gpt-6.3-astra:high" },
    { L"GPT-6.3 Astra (High·Fast)", L"6.3A-HiF",  "gpt-6.3-astra:high:fast" },
    { L"GPT-6 Sol (Low · Fast)",    L"6Sol-LoF",  "gpt-6-sol:low:fast" },
    { L"GPT-6 Sol (Med · Fast)",    L"6Sol-MdF",  "gpt-6-sol:medium:fast" },
    { L"GPT-6 Sol (High · Fast)",   L"6Sol-HiF",  "gpt-6-sol:high:fast" },
    { L"GPT-5.6 Luna (Low · Fast)", L"5.6L-LoF",  "gpt-5.6-luna:low:fast" },
};

/* Claude Code CLI (`claude`): official CLI aliases */
static const ModelItem kClaudeModels[] = {
    { L"Auto (CLI default)", L"Auto",   "" },
    { L"Sonnet (latest)",    L"Sonnet", "sonnet" },
    { L"Opus (latest)",      L"Opus",   "opus" },
    { L"Haiku (latest)",     L"Haiku",  "haiku" },
};

/* Offline demo planner */
static const ModelItem kDemoModels[] = {
    { L"Scripted (offline)", L"Demo", "" },
};

static void get_models_for_backend(int b, const ModelItem **out_list, int *out_count) {
    if (b == 2) {
        *out_list = kCodexModels;
        *out_count = (int)(sizeof(kCodexModels) / sizeof(kCodexModels[0]));
    } else if (b == 3) {
        *out_list = kClaudeModels;
        *out_count = (int)(sizeof(kClaudeModels) / sizeof(kClaudeModels[0]));
    } else if (b == 4) {
        *out_list = kDemoModels;
        *out_count = (int)(sizeof(kDemoModels) / sizeof(kDemoModels[0]));
    } else {
        /* 0=auto (->agy default), 1=agy */
        *out_list = kAgyModels;
        *out_count = (int)(sizeof(kAgyModels) / sizeof(kAgyModels[0]));
    }
}

static const wchar_t *kBackends[5]      = { L"auto", L"agy", L"codex", L"claude", L"demo" };

static void get_friendly_model_name(wchar_t *out, size_t cap) {
    if (!out || cap < 8) return;
    int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
    const ModelItem *ml = NULL; int mc = 0;
    get_models_for_backend(b, &ml, &mc);
    int mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
    if (b == 2 && g_custom_model[0]) {
        wchar_t wcm[96] = {0};
        MultiByteToWideChar(CP_UTF8, 0, g_custom_model, -1, wcm, 95);
        wchar_t pretty[96] = {0}; size_t pi = 0;
        int cap_next = 1;
        for (size_t i = 0; wcm[i] && pi + 1 < 95; i++) {
            wchar_t c = wcm[i];
            if (c == L'-' || c == L':' || c == L'_') {
                if (pi > 0 && pretty[pi - 1] != L' ') pretty[pi++] = L' ';
                cap_next = 1;
            } else {
                if (cap_next && c >= L'a' && c <= L'z') c = (wchar_t)(c - 32);
                pretty[pi++] = c;
                cap_next = 0;
            }
        }
        pretty[pi] = L'\0';
        if (_wcsnicmp(pretty, L"Gpt ", 4) == 0) { pretty[0] = L'G'; pretty[1] = L'P'; pretty[2] = L'T'; pretty[3] = L'-'; }
        wcsncpy_s(out, cap, pretty, _TRUNCATE);
        return;
    }
    if (ml && mi >= 0 && mi < mc) {
        const wchar_t *best = (ml[mi].label && ml[mi].label[0]) ? ml[mi].label : ml[mi].short_label;
        if (best && best[0]) {
            wcsncpy_s(out, cap, best, _TRUNCATE);
            return;
        }
    }
    wcsncpy_s(out, cap, kBackends[b % 5], _TRUNCATE);
}

static void update_ghost_title(const wchar_t *verb, int state) {
    if (!sb_win_ghost_active()) return;
    wchar_t mdl[80];
    get_friendly_model_name(mdl, 80);
    sb_ghost_set_context(mdl, g_live_prompt);
    wchar_t buf[256];
    if (state == 0) {
        swprintf_s(buf, 256, L"%.64s -IDLE-", mdl);
    } else if (verb && verb[0] && g_live_prompt[0]) {
        swprintf_s(buf, 256, L"%.48s, %.48s: %.120s", mdl, verb, g_live_prompt);
    } else if (verb && verb[0]) {
        swprintf_s(buf, 256, L"%.48s, %.160s", mdl, verb);
    } else {
        swprintf_s(buf, 256, L"%.64s -IDLE-", mdl);
    }
    sb_ghost_set_status(buf, state);
}
static const wchar_t *kModes[3]         = { L"dry-run", L"confirm", L"live" };
static const wchar_t *kTargets[2]       = { L"Simulated", L"Native Win32" };
static const wchar_t *kVoiceTriggers[3] = { L"Push-to-Talk", L"Wake Word", L"Continuous" };
static const wchar_t *kVoiceTts[3]      = { L"TTS: Off", L"TTS: Brief", L"TTS: Think" };
static const wchar_t *kVisionModes[3]   = { L"Vision: Off", L"Vision: Auto", L"Vision: On" };

/* Input history (Up / Down arrows in prompt box) */
#define HIST_MAX 32
static wchar_t *g_hist[HIST_MAX];
static int g_hist_count = 0;
static int g_hist_pos = 0;

static int32_t g_init_w = 1040;
static int32_t g_init_h = 720;
static int32_t g_open_ok = 0;

static void push_event(int32_t ev) {
    EnterCriticalSection(&g_cs);
    int next = (g_evt_tail + 1) % 64;
    if (next != g_evt_head) {
        g_evt_queue[g_evt_tail] = ev;
        g_evt_tail = next;
    }
    SetEvent(g_evt_signal);
    LeaveCriticalSection(&g_cs);
}

static int pop_event(int32_t *out_ev) {
    EnterCriticalSection(&g_cs);
    int has = 0;
    if (g_evt_head != g_evt_tail) {
        *out_ev = g_evt_queue[g_evt_head];
        g_evt_head = (g_evt_head + 1) % 64;
        has = 1;
    }
    if (g_evt_head == g_evt_tail) {
        ResetEvent(g_evt_signal);
    }
    LeaveCriticalSection(&g_cs);
    return has;
}

static void hist_push(const wchar_t *line) {
    if (!line || !line[0]) return;
    if (g_hist_count > 0 && wcscmp(g_hist[g_hist_count - 1], line) == 0) {
        g_hist_pos = g_hist_count;
        return;
    }
    if (g_hist_count == HIST_MAX) {
        free(g_hist[0]);
        memmove(&g_hist[0], &g_hist[1], (HIST_MAX - 1) * sizeof(wchar_t *));
        g_hist_count--;
    }
    size_t n = wcslen(line) + 1;
    wchar_t *cp = (wchar_t *)malloc(n * sizeof(wchar_t));
    if (cp) {
        memcpy(cp, line, n * sizeof(wchar_t));
        g_hist[g_hist_count++] = cp;
    }
    g_hist_pos = g_hist_count;
}

int sb_gui_is_paused(void) {
    return InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0 ? 1 : 0;
}

void sb_gui_resume_pause(void) {
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) == 0) return;
    InterlockedExchange(&g_sb_auto_pause_reason, 0);
    InterlockedExchange(&g_pause_action, 1);
    InterlockedExchange(&g_sb_pause_flag, 0);
    if (g_pause_evt) SetEvent(g_pause_evt);
    if (g_hwnd) {
        EnterCriticalSection(&g_cs);
        wcscpy_s(g_status_text, 512, L"Resuming paused plan...");
        LeaveCriticalSection(&g_cs);
        if (g_send) InvalidateRect(g_send, NULL, FALSE);
        InvalidateRect(g_hwnd, NULL, FALSE);
    }
}

int sb_gui_redirect_pause(const char *utf8, size_t len) {
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) == 0 || !utf8 || len == 0) return -1;
    EnterCriticalSection(&g_cs);
    size_t n = len < sizeof(g_redirect_input) - 1 ? len : sizeof(g_redirect_input) - 1;
    memcpy(g_redirect_input, utf8, n);
    g_redirect_input[n] = '\0';
    g_redirect_len = (uint64_t)n;
    LeaveCriticalSection(&g_cs);
    InterlockedExchange(&g_pause_action, 2);
    InterlockedExchange(&g_sb_pause_flag, 0);
    if (g_pause_evt) SetEvent(g_pause_evt);
    if (g_hwnd) {
        if (g_send) InvalidateRect(g_send, NULL, FALSE);
        InvalidateRect(g_hwnd, NULL, FALSE);
    }
    return 0;
}

static void cancel_pause_wait(void) {
    InterlockedExchange(&g_pause_action, 3);
    InterlockedExchange(&g_sb_pause_flag, 0);
    if (g_pause_evt) SetEvent(g_pause_evt);
}

static void capture_and_submit_input(void) {
    if (!g_input) return;
    int len = GetWindowTextLengthW(g_input);
    /* While paused ("WAIT!"), pressing Enter/Resume with text redirects; empty box resumes! */
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
        if (len <= 0) {
            sb_gui_resume_pause();
            return;
        }
        wchar_t *wbuf = (wchar_t *)malloc((size_t)(len + 1) * sizeof(wchar_t));
        if (!wbuf) return;
        GetWindowTextW(g_input, wbuf, len + 1);
        hist_push(wbuf);
        SetWindowTextW(g_input, L"");
        char u8[4096];
        int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, len, u8, (int)sizeof(u8) - 1, NULL, NULL);
        free(wbuf);
        if (n > 0) {
            u8[n] = '\0';
            if (_stricmp(u8, "resume") == 0 || _stricmp(u8, "continue") == 0) {
                sb_gui_resume_pause();
            } else {
                sb_gui_redirect_pause(u8, (size_t)n);
            }
        }
        return;
    }
    if (InterlockedCompareExchange(&g_busy, 0, 0) != 0) return;
    if (len <= 0) return;
    wchar_t *wbuf = (wchar_t *)malloc((size_t)(len + 1) * sizeof(wchar_t));
    if (!wbuf) return;
    GetWindowTextW(g_input, wbuf, len + 1);
    hist_push(wbuf);
    SetWindowTextW(g_input, L"");

    EnterCriticalSection(&g_cs);
    int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, len, g_submitted_input, (int)sizeof(g_submitted_input) - 1, NULL, NULL);
    g_submitted_len = (n > 0) ? (uint64_t)n : 0;
    g_submitted_input[g_submitted_len] = '\0';
    LeaveCriticalSection(&g_cs);

    free(wbuf);
    if (g_submitted_len > 0) {
        InterlockedExchange(&g_last_turn_remote, 0);
        InterlockedExchange(&g_sb_stop_flag, 0);
        push_event(EVT_SEND);
    }
}

static void update_mini_alpha(void) {
    if (!g_hwnd || !g_mini_mode) return;
    BYTE alpha = (g_input_focused || g_voice_on || g_done_state != 0) ? 240 : 216;
    SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA);
}

static void apply_mini_corners(HWND hwnd, int mw, int mh) {
    /* Hardware-antialiased rounded corners via Windows 11 DWM (no jagged GDI region clipping!) */
    int pref = 2; /* DWMWCP_ROUND */
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref)))) {
        SetWindowRgn(hwnd, NULL, TRUE);
    } else {
        HRGN rgn = CreateRoundRectRgn(0, 0, mw + 1, mh + 1, 24, 24);
        SetWindowRgn(hwnd, rgn, TRUE);
    }
}

static void resize_mini_capsule(int want_tall) {
    if (!g_hwnd || !g_mini_mode) return;
    int t = want_tall ? 1 : 0;
    if (g_mini_tall == t) return;
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    int mw = wr.right - wr.left;
    if (mw < 420) mw = 620;
    int old_h = wr.bottom - wr.top;
    int new_h = t ? 94 : 68;
    int ny = wr.top + (old_h - new_h);
    if (ny < 8) ny = 8;
    g_mini_tall = t;
    SetWindowPos(g_hwnd, HWND_TOPMOST, wr.left, ny, mw, new_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    apply_mini_corners(g_hwnd, mw, new_h);
}

static void copy_text_to_clipboard(HWND hwnd, const char *utf8) {
    if (!utf8 || !utf8[0]) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (wlen <= 0) return;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(wchar_t));
    if (!hmem) return;
    wchar_t *dst = (wchar_t *)GlobalLock(hmem);
    if (!dst) { GlobalFree(hmem); return; }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, dst, wlen);
    GlobalUnlock(hmem);
    if (OpenClipboard(hwnd)) {
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, hmem)) GlobalFree(hmem);
        CloseClipboard();
    } else {
        GlobalFree(hmem);
    }
}

static const wchar_t *kVoiceEngines[4] = {
    L"Auto  (Whisper -> Gemini -> SAPI)",
    L"Whisper EN/FR  (Offline, 0 tok)",
    L"Gemini Audio  (Direct EN/FR via agy)",
    L"Windows SAPI  (Classic + STOP guard)"
};

static int resolve_active_voice_engine(void) {
    /* Returns 1=Whisper, 2=Gemini Audio, 3=SAPI */
    int has_wh = sb_voice_has_whisper();
    int is_agy = (g_cur_backend == 0);
    if (g_voice_engine_idx == 1) return has_wh ? 1 : (is_agy ? 2 : 3);
    if (g_voice_engine_idx == 2) return is_agy ? 2 : (has_wh ? 1 : 3);
    if (g_voice_engine_idx == 3) return 3;
    if (has_wh) return 1;
    if (is_agy) return 2;
    return 3;
}

static void layout_controls(int cw, int ch) {
    if (!g_hwnd || cw <= 0 || ch <= 0) return;

    if (g_mini_mode) {
        /* Clean floating capsule (760 x 68 idle, 760 x 94 with live/done strip) */
        int top_row_h = 68;
        int bh = 34;
        int by = (top_row_h - bh) / 2;
        int gap = 7;

        int close_w = 28;
        int exp_w = 32;
        int stop_w = 54;
        int run_w = 62;
        int mic_w = 50;
        int pers_w = 34;
        int mdl_w = 72;
        int rx = cw - 14;

        rx -= close_w; MoveWindow(g_mini_close,   rx, by, close_w, bh, TRUE); rx -= gap;
        rx -= exp_w;   MoveWindow(g_mini,         rx, by, exp_w,   bh, TRUE); rx -= gap;
        rx -= stop_w;  MoveWindow(g_stop,         rx, by, stop_w,  bh, TRUE); rx -= gap;
        rx -= run_w;   MoveWindow(g_send,         rx, by, run_w,   bh, TRUE); rx -= gap;
        rx -= mic_w;   MoveWindow(g_voice_toggle, rx, by, mic_w,   bh, TRUE); rx -= gap;
        rx -= pers_w;  MoveWindow(g_persist,      rx, by, pers_w,  bh, TRUE); rx -= gap;
        rx -= mdl_w;   MoveWindow(g_model,        rx, by, mdl_w,   bh, TRUE); rx -= gap + 2;
        ShowWindow(g_send, SW_SHOW);
        ShowWindow(g_stop, SW_SHOW);
        ShowWindow(g_persist, SW_SHOW);
        ShowWindow(g_model, SW_SHOW);

        /* Rounded inner input pill in the top row of the capsule */
        int comp_l = g_voice_on ? 86 : 54;
        int comp_r = rx;
        if (comp_r < comp_l + 120) comp_r = comp_l + 120;
        g_rc_composer.left = comp_l;
        g_rc_composer.top = (top_row_h - 38) / 2;
        g_rc_composer.right = comp_r;
        g_rc_composer.bottom = g_rc_composer.top + 38;

        int inp_h = 22;
        int inp_y = g_rc_composer.top + (38 - inp_h) / 2;
        MoveWindow(g_input, g_rc_composer.left + 14, inp_y, (g_rc_composer.right - g_rc_composer.left) - 24, inp_h, TRUE);

        InvalidateRect(g_hwnd, NULL, FALSE);
        return;
    }

    int pad = 18;
    int hdr_h = 58;
    int pill_h = 30;
    int pill_y = (hdr_h - pill_h) / 2 + 1;
    int gap = 8;

    /* Right-aligned core selector pills + Pin/Mini in the header bar */
    int mini_w = 54;
    int pin_w = 54;
    int tgt_w = 92;
    int mod_w = 86;
    int mdl_w = 136;
    int bck_w = 78;
    int rx = cw - pad;
    rx -= mini_w; MoveWindow(g_mini,    rx, pill_y, mini_w, pill_h, TRUE); rx -= gap;
    rx -= pin_w;  MoveWindow(g_pin,     rx, pill_y, pin_w,  pill_h, TRUE); rx -= gap + 8;
    rx -= tgt_w;  MoveWindow(g_native,  rx, pill_y, tgt_w,  pill_h, TRUE); rx -= gap;
    rx -= mod_w;  MoveWindow(g_mode,    rx, pill_y, mod_w,  pill_h, TRUE); rx -= gap;
    rx -= mdl_w;  MoveWindow(g_model,   rx, pill_y, mdl_w,  pill_h, TRUE); rx -= gap;
    rx -= bck_w;  MoveWindow(g_backend, rx, pill_y, bck_w,  pill_h, TRUE);

    /* Clean, spacious control bar: active toggles on left, Tools menu + Clear on right */
    int bar_y = hdr_h + 12;
    int bar_h = 42;
    g_rc_toolbar.left = pad;
    g_rc_toolbar.top = bar_y;
    g_rc_toolbar.right = cw - pad;
    g_rc_toolbar.bottom = bar_y + bar_h;

    int tb_h = 28;
    int tb_y = bar_y + (bar_h - tb_h) / 2;
    int tgap = 6;
    int tx = g_rc_toolbar.left + 10;
    MoveWindow(g_vision,  tx, tb_y, 98,  tb_h, TRUE); tx += 98  + tgap;
    MoveWindow(g_persist, tx, tb_y, 102, tb_h, TRUE); tx += 102 + tgap;
    MoveWindow(g_nologin, tx, tb_y, 100, tb_h, TRUE); tx += 100 + tgap;
    MoveWindow(g_phone,   tx, tb_y, 64,  tb_h, TRUE); tx += 64  + tgap;
    MoveWindow(g_lock,    tx, tb_y, 92,  tb_h, TRUE); tx += 92  + tgap;
    MoveWindow(g_ghost,   tx, tb_y, 88,  tb_h, TRUE);

    int tr = g_rc_toolbar.right - 10;
    tr -= 58; MoveWindow(g_clear,  tr, tb_y, 58, tb_h, TRUE); tr -= tgap;
    tr -= 84; MoveWindow(g_update, tr, tb_y, 84, tb_h, TRUE); tr -= tgap;
    tr -= 82; MoveWindow(g_tools,  tr, tb_y, 82, tb_h, TRUE); tr -= tgap;
    tr -= 82; MoveWindow(g_record, tr, tb_y, 82, tb_h, TRUE);

    /* Footer strip */
    int footer_h = 30;
    g_rc_footer.left = 0;
    g_rc_footer.top = ch - footer_h;
    g_rc_footer.right = cw;
    g_rc_footer.bottom = ch;

    /* Composer row */
    int comp_h = 46;
    int comp_y = g_rc_footer.top - comp_h - 10;
    int stop_w = 82;
    int send_w = 98;
    int right_w = send_w + gap + stop_w + gap;
    int comp_w = cw - pad * 2 - right_w;
    if (comp_w < 160) comp_w = 160;

    g_rc_composer.left = pad;
    g_rc_composer.top = comp_y;
    g_rc_composer.right = pad + comp_w;
    g_rc_composer.bottom = comp_y + comp_h;

    int inp_h = 22;
    int inp_y = comp_y + (comp_h - inp_h) / 2;
    MoveWindow(g_input, g_rc_composer.left + 32, inp_y, comp_w - 44, inp_h, TRUE);
    MoveWindow(g_send,  g_rc_composer.right + gap, comp_y, send_w, comp_h, TRUE);
    MoveWindow(g_stop,  g_rc_composer.right + gap + send_w + gap, comp_y, stop_w, comp_h, TRUE);

    /* Slim Voice Mode strip right above composer */
    int voice_h = 40;
    int voice_y = comp_y - voice_h - 10;
    g_rc_voice_card.left = pad;
    g_rc_voice_card.top = voice_y;
    g_rc_voice_card.right = cw - pad;
    g_rc_voice_card.bottom = voice_y + voice_h;

    int vbh = 26;
    int vby = voice_y + (voice_h - vbh) / 2;
    int vtts_w = 96;
    int vtrg_w = 122;
    int vmic_w = 112;
    int vrx = g_rc_voice_card.right - 10;
    MoveWindow(g_voice_engine, g_rc_voice_card.left + 142, vby + 1, 122, vbh - 2, TRUE);
    vrx -= vtts_w; MoveWindow(g_voice_tts,     vrx, vby, vtts_w, vbh, TRUE); vrx -= gap;
    vrx -= vtrg_w; MoveWindow(g_voice_trigger, vrx, vby, vtrg_w, vbh, TRUE); vrx -= gap;
    vrx -= vmic_w; MoveWindow(g_voice_toggle,  vrx, vby, vmic_w, vbh, TRUE);

    /* Framed RichEdit console card */
    int log_y = bar_y + bar_h + 12;
    int log_bottom = voice_y - 10;
    if (log_bottom < log_y + 80) log_bottom = log_y + 80;
    g_rc_log_card.left = pad;
    g_rc_log_card.top = log_y;
    g_rc_log_card.right = cw - pad;
    g_rc_log_card.bottom = log_bottom;

    MoveWindow(g_log,
        g_rc_log_card.left + 10,
        g_rc_log_card.top + 8,
        (g_rc_log_card.right - g_rc_log_card.left) - 20,
        (g_rc_log_card.bottom - g_rc_log_card.top) - 16,
        TRUE);

    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void set_voice_preview(int enable) {
    if (!g_hwnd) return;
    int want = enable ? 1 : 0;
    if (want == g_voice_on) return;
    if (want) {
        int eng = resolve_active_voice_engine();
        if (eng == 1 || eng == 2) {
            if (sb_voice_smart_start(g_hwnd, eng) != 0) {
                wcscpy_s(g_status_text, 512, L"Could not start Windows microphone (waveIn)");
                InvalidateRect(g_hwnd, NULL, FALSE);
                return;
            }
            g_voice_smart = 1;
            g_voice_on = 1;
            g_voice_ptt_guard = 0;
            g_voice_speaking = 0;
            g_voice_live_text[0] = L'\0';
            g_voice_tick = 1;
            SetTimer(g_hwnd, TIMER_VOICE, 90, NULL);
            wcscpy_s(g_status_text, 512, (eng == 1)
                ? L"Mic listening (Local Whisper EN/FR, 0 tok) — speak, auto-stops on pause"
                : L"Mic listening (Gemini Audio EN/FR) — speak, auto-stops on pause");
        } else {
            if (sb_voice_start(g_hwnd) != 0) {
                wcscpy_s(g_status_text, 512, L"Could not start Windows microphone listener");
                InvalidateRect(g_hwnd, NULL, FALSE);
                return;
            }
            g_voice_smart = 0;
            g_voice_on = 1;
            g_voice_ptt_guard = 0;
            g_voice_speaking = 0;
            g_voice_live_text[0] = L'\0';
            g_voice_tick = 1;
            SetTimer(g_hwnd, TIMER_VOICE, 90, NULL);
            wcscpy_s(g_status_text, 512, L"Mic listening (Windows SAPI) — Tip: Tools -> Install Local Whisper (57 MB EN/FR)");
        }
    } else {
        g_voice_on = 0;
        g_voice_ptt_guard = 0;
        g_voice_speaking = 0;
        g_voice_live_text[0] = L'\0';
        KillTimer(g_hwnd, TIMER_VOICE);
        if (g_voice_smart) {
            g_voice_smart = 0;
            sb_voice_smart_stop();
        } else {
            sb_voice_stop();
        }
        wcscpy_s(g_status_text, 512, L"Mic off");
    }
    if (g_mini_mode) {
        BOOL is_busy = (InterlockedCompareExchange(&g_busy, 0, 0) != 0);
        resize_mini_capsule((g_voice_on || is_busy || g_done_state != 0) ? 1 : 0);
        RECT cr;
        GetClientRect(g_hwnd, &cr);
        layout_controls(cr.right - cr.left, cr.bottom - cr.top);
        update_mini_alpha();
    } else {
        InvalidateRect(g_hwnd, &g_rc_voice_card, FALSE);
        InvalidateRect(g_hwnd, &g_rc_footer, FALSE);
    }
    if (g_voice_toggle) InvalidateRect(g_voice_toggle, NULL, FALSE);
}

static const wchar_t *wcs_find_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!hay || !needle || !needle[0]) return NULL;
    size_t nlen = wcslen(needle);
    size_t hlen = wcslen(hay);
    if (nlen > hlen) return NULL;
    for (size_t i = 0; i <= hlen - nlen; i++) {
        if (_wcsnicmp(hay + i, needle, nlen) == 0) return hay + i;
    }
    return NULL;
}

static void maybe_speculative_voice_preopen(const wchar_t *partial) {
    if (g_voice_spec_opened || !partial || !partial[0]) return;
    if (g_cur_native == 0 || g_cur_mode == 0 || InterlockedCompareExchange(&g_busy, 0, 0) != 0) return;
    wchar_t low[256];
    size_t n = wcslen(partial);
    if (n >= 255) n = 255;
    for (size_t i = 0; i < n; i++) {
        wchar_t c = partial[i];
        low[i] = (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    }
    low[n] = L'\0';
    const wchar_t *p = low;
    /* Strip optional wake prefix */
    if (wcsncmp(p, L"skyblood ", 9) == 0) p += 9;
    else if (wcsncmp(p, L"hey skyblood ", 13) == 0) p += 13;
    while (*p == L' ') p++;
    /* Trigger only on compound speech ("open <safe-app> ...") while user is still speaking! */
    const wchar_t *after = NULL;
    if (wcsncmp(p, L"open ", 5) == 0) after = p + 5;
    else if (wcsncmp(p, L"ouvre ", 6) == 0) after = p + 6;
    if (!after) return;
    static const struct { const wchar_t *kw; const wchar_t *app; } safe_apps[] = {
        { L"paint ", L"paint" },
        { L"calculator ", L"calculator" },
        { L"calculatrice ", L"calculator" },
        { L"notepad ", L"notepad" },
        { L"settings ", L"settings" },
        { L"explorer ", L"explorer" },
        { L"wordpad ", L"wordpad" },
    };
    for (int i = 0; i < (int)(sizeof(safe_apps) / sizeof(safe_apps[0])); i++) {
        size_t klen = wcslen(safe_apps[i].kw);
        if (wcsncmp(after, safe_apps[i].kw, klen) == 0 && after[klen] != L'\0') {
            g_voice_spec_opened = 1;
            sb_win_speculative_open(safe_apps[i].app);
            break;
        }
    }
}

static void handle_voice_final_phrase(HWND hwnd, const wchar_t *raw) {
    if (!raw || !raw[0]) return;
    /* Trim leading/trailing whitespace */
    while (*raw == L' ' || *raw == L'\t') raw++;
    if (!*raw) return;

    /* Voice Emergency Stop always works immediately */
    if (wcs_find_ci(raw, L"emergency stop") || _wcsicmp(raw, L"abort") == 0 || _wcsicmp(raw, L"stop now") == 0) {
        PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ID_STOP, BN_CLICKED), 0);
        return;
    }

    /* While PAUSED ("WAIT!" or Human Handoff), voice immediately resumes OR redirects! */
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
        if (_wcsicmp(raw, L"resume") == 0 || _wcsicmp(raw, L"continue") == 0 ||
            _wcsicmp(raw, L"done") == 0 || _wcsicmp(raw, L"ready") == 0 ||
            _wcsicmp(raw, L"go ahead") == 0 || _wcsicmp(raw, L"keep going") == 0 ||
            _wcsicmp(raw, L"never mind") == 0 || _wcsicmp(raw, L"nevermind") == 0) {
            sb_gui_resume_pause();
            return;
        }
        if (_wcsicmp(raw, L"stop") == 0 || _wcsicmp(raw, L"cancel") == 0) {
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ID_STOP, BN_CLICKED), 0);
            return;
        }
        char u8[4096];
        int n = WideCharToMultiByte(CP_UTF8, 0, raw, -1, u8, (int)sizeof(u8) - 1, NULL, NULL);
        if (n > 1) {
            sb_gui_redirect_pause(u8, (size_t)(n - 1));
        }
        return;
    }

    /* In Push-to-Talk Stop-Guard mode during an active run, ignore non-urgent chatter
       (urgent STOP/WAIT/loud NO! already halted instantaneously inside win32_voice.c). */
    if (g_voice_ptt_guard) return;

    const wchar_t *cmd = raw;
    if (g_voice_trigger_idx == 0) {
        if (_wcsicmp(cmd, L"cancel") == 0 || _wcsicmp(cmd, L"never mind") == 0) {
            set_voice_preview(0);
            wcscpy_s(g_status_text, 512, L"Voice cancelled");
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        }
    } else if (g_voice_trigger_idx == 1) {
        /* Wake Word: require "skyblood" or "sky blood" */
        const wchar_t *w = wcs_find_ci(cmd, L"skyblood");
        size_t wlen = 8;
        if (!w) {
            w = wcs_find_ci(cmd, L"sky blood");
            wlen = 9;
        }
        if (!w) {
            swprintf_s(g_voice_live_text, 256, L"Ignored (no wake word): %.80s", cmd);
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        }
        cmd = w + wlen;
        while (*cmd == L' ' || *cmd == L',' || *cmd == L':') cmd++;
        if (!*cmd) return;
    }

    if (InterlockedCompareExchange(&g_busy, 0, 0) != 0) return;
    if (g_input) {
        if (g_voice_smart) {
            char v_u8[512] = {0}, v_log[640] = {0};
            WideCharToMultiByte(CP_UTF8, 0, cmd, -1, v_u8, (int)sizeof(v_u8) - 1, NULL, NULL);
            if (wcsncmp(cmd, L"[VOICE_AUDIO] ", 14) == 0) {
                snprintf(v_log, sizeof(v_log), "  [MIC · Gemini Audio] Sending spoken clip to Gemini for EN/FR decode...\n");
            } else {
                snprintf(v_log, sizeof(v_log), "  [MIC · Whisper] Decoded: \"%s\"\n", v_u8);
            }
            sb_gui_append_log((const uint8_t *)v_log, (uint64_t)strlen(v_log));
            /* Smart waveIn capture finished this utterance — disarm mic cleanly */
            set_voice_preview(0);
        } else {
            char v_u8[512] = {0}, v_log[640] = {0};
            WideCharToMultiByte(CP_UTF8, 0, cmd, -1, v_u8, (int)sizeof(v_u8) - 1, NULL, NULL);
            snprintf(v_log, sizeof(v_log), "  [MIC · SAPI] Decoded: \"%s\"\n", v_u8);
            sb_gui_append_log((const uint8_t *)v_log, (uint64_t)strlen(v_log));
            if (g_voice_trigger_idx == 0) {
                /* Keep Push-to-Talk mic armed as an Urgent Stop Guard while this command runs,
                   then auto-disarm when WM_SB_DONE arrives! */
                g_voice_ptt_guard = 1;
                wcscpy_s(g_voice_live_text, 256, L"Stop-Guard armed — say STOP or WAIT anytime");
            }
        }
        SetWindowTextW(g_input, cmd);
        capture_and_submit_input();
    }
}

static void apply_mini_mode(int enable) {
    if (!g_hwnd || g_mini_mode == enable) return;
    g_mini_mode = enable ? 1 : 0;

    HWND full_only[] = {
        g_backend, g_mode, g_native, g_pin,
        g_tools, g_update, g_clear, g_record, g_phone, g_lock, g_ghost, g_vision, g_nologin,
        g_log, g_voice_engine, g_voice_trigger, g_voice_tts
    };

    if (g_mini_mode) {
        GetWindowRect(g_hwnd, &g_saved_full_rect);
        for (int i = 0; i < (int)(sizeof(full_only) / sizeof(full_only[0])); i++) {
            if (full_only[i]) ShowWindow(full_only[i], SW_HIDE);
        }
        if (g_mini_close) ShowWindow(g_mini_close, SW_SHOW);

        /* Frameless popup + layered translucency */
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, (LONG_PTR)(WS_POPUP | WS_CLIPCHILDREN | WS_VISIBLE));
        LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED | WS_EX_TOPMOST);

        int mw = 760;
        BOOL is_busy = (InterlockedCompareExchange(&g_busy, 0, 0) != 0);
        g_mini_tall = (is_busy || g_voice_on || g_done_state != 0) ? 1 : 0;
        int mh = g_mini_tall ? 94 : 68;
        RECT wa;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int mx = wa.left + ((wa.right - wa.left) - mw) / 2;
        int my = wa.bottom - mh - 28;

        SetWindowPos(g_hwnd, HWND_TOPMOST, mx, my, mw, mh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        apply_mini_corners(g_hwnd, mw, mh);
        update_mini_alpha();
        layout_controls(mw, mh);
        SetForegroundWindow(g_hwnd);
        if (g_input) {
            InvalidateRect(g_input, NULL, TRUE);
            SetFocus(g_input);
        }
    } else {
        SetWindowRgn(g_hwnd, NULL, TRUE);
        LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_LAYERED);
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, (LONG_PTR)(WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE));

        BOOL dark = TRUE;
        DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE_OLD, &dark, sizeof(dark));

        int fx = g_saved_full_rect.left;
        int fy = g_saved_full_rect.top;
        int fw = g_saved_full_rect.right - g_saved_full_rect.left;
        int fh = g_saved_full_rect.bottom - g_saved_full_rect.top;
        if (fw < 780 || fh < 480) {
            fw = g_init_w;
            fh = g_init_h;
            RECT wa;
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
            fx = wa.left + ((wa.right - wa.left) - fw) / 2;
            fy = wa.top + ((wa.bottom - wa.top) - fh) / 2;
        }
        HWND z = (InterlockedCompareExchange(&g_pinned, 0, 0) != 0) ? HWND_TOPMOST : HWND_NOTOPMOST;
        SetWindowPos(g_hwnd, z, fx, fy, fw, fh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

        if (g_mini_close) ShowWindow(g_mini_close, SW_HIDE);
        for (int i = 0; i < (int)(sizeof(full_only) / sizeof(full_only[0])); i++) {
            if (full_only[i]) ShowWindow(full_only[i], SW_SHOW);
        }
        if (g_send) ShowWindow(g_send, SW_SHOW);
        if (g_stop) ShowWindow(g_stop, SW_SHOW);

        RECT cr;
        GetClientRect(g_hwnd, &cr);
        layout_controls(cr.right - cr.left, cr.bottom - cr.top);
        if (g_input) {
            InvalidateRect(g_input, NULL, TRUE);
            SetFocus(g_input);
        }
    }
}

/* ---------- Pure-C QR Code Pairing Popup + System Tray ---------- */

static void close_qr_popup(void) {
    if (g_qr_hwnd && IsWindow(g_qr_hwnd)) {
        DestroyWindow(g_qr_hwnd);
    }
    g_qr_hwnd = NULL;
}

static LRESULT CALLBACK QrPopupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: {
            LRESULT ht = DefWindowProcW(hwnd, msg, wp, lp);
            return (ht == HTCLIENT) ? HTCAPTION : ht;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr;
            GetClientRect(hwnd, &cr);
            int cw = cr.right - cr.left, ch = cr.bottom - cr.top;

            HBRUSH bg = CreateSolidBrush(RGB(14, 19, 30));
            HPEN rim = CreatePen(PS_SOLID, 2, COL_CYAN);
            HGDIOBJ ob = SelectObject(hdc, bg);
            HGDIOBJ op = SelectObject(hdc, rim);
            RoundRect(hdc, 1, 1, cw - 1, ch - 1, 18, 18);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(bg);
            DeleteObject(rim);

            SetBkMode(hdc, TRANSPARENT);
            SelectObject(hdc, g_font_bold);
            SetTextColor(hdc, COL_TEXT_HI);
            RECT rt = { 16, 12, cw - 16, 34 };
            DrawTextW(hdc, L"Scan to Pair Phone Remote", -1, &rt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            /* White quiet-zone card + crisp dark QR modules */
            if (g_qr_sz > 0) {
                int cell = 216 / (g_qr_sz + 8);
                if (cell < 4) cell = 4;
                int box = (g_qr_sz + 8) * cell;
                int bx = (cw - box) / 2;
                int by = 42;
                RECT qr_card = { bx, by, bx + box, by + box };
                HBRUSH wbr = CreateSolidBrush(RGB(255, 255, 255));
                FillRect(hdc, &qr_card, wbr);
                DeleteObject(wbr);

                HBRUSH dbr = CreateSolidBrush(RGB(11, 15, 22));
                int ox = bx + 4 * cell;
                int oy = by + 4 * cell;
                for (int y = 0; y < g_qr_sz; y++) {
                    for (int x = 0; x < g_qr_sz; x++) {
                        if (g_qr_mods[y * g_qr_sz + x]) {
                            RECT mr = { ox + x * cell, oy + y * cell, ox + (x + 1) * cell, oy + (y + 1) * cell };
                            FillRect(hdc, &mr, dbr);
                        }
                    }
                }
                DeleteObject(dbr);
            }

            SelectObject(hdc, g_font_small);
            SetTextColor(hdc, COL_TEXT_MUTED);
            wchar_t wurl[180] = {0};
            MultiByteToWideChar(CP_UTF8, 0, g_qr_url, -1, wurl, 180);
            RECT ru = { 14, 266, cw - 14, 294 };
            DrawTextW(hdc, wurl, -1, &ru, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_COMMAND: {
            int cid = LOWORD(wp);
            if (cid == ID_QR_COPY) {
                copy_text_to_clipboard(hwnd, g_qr_url);
                SetWindowTextW(GetDlgItem(hwnd, ID_QR_COPY), L"Copied!");
            } else if (cid == ID_QR_CLOSE) {
                close_qr_popup();
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) close_qr_popup();
            return 0;
        case WM_DESTROY:
            g_qr_hwnd = NULL;
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static void show_qr_popup(HWND parent, const char *url) {
    close_qr_popup();
    if (!url || !url[0]) return;
    int sz = sb_qr_encode(url, g_qr_mods);
    if (sz <= 0) return;
    g_qr_sz = sz;
    strcpy_s(g_qr_url, sizeof(g_qr_url), url);

    HINSTANCE hinst = GetModuleHandleW(NULL);
    static int cls_reg = 0;
    if (!cls_reg) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = QrPopupProc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"SkyBloodQRWindow";
        RegisterClassExW(&wc);
        cls_reg = 1;
    }

    int pw = 280, ph = 344;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = wa.right - pw - 24;
    int py = wa.bottom - ph - 24;
    if (parent && IsWindowVisible(parent) && !IsIconic(parent)) {
        RECT pr;
        GetWindowRect(parent, &pr);
        int try_x = pr.right + 12;
        if (try_x + pw <= wa.right) { px = try_x; py = pr.top; }
        else { px = pr.left + ((pr.right - pr.left) - pw) / 2; py = pr.top + 56; }
        if (py + ph > wa.bottom) py = wa.bottom - ph - 16;
        if (py < wa.top) py = wa.top + 16;
    }

    g_qr_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"SkyBloodQRWindow", L"SkyBlood Phone QR",
        WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN,
        px, py, pw, ph, parent, NULL, hinst, NULL);
    if (!g_qr_hwnd) return;
    HRGN rgn = CreateRoundRectRgn(0, 0, pw + 1, ph + 1, 18, 18);
    SetWindowRgn(g_qr_hwnd, rgn, TRUE);

    HWND b_copy = CreateWindowExW(0, L"BUTTON", L"Copy URL", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  18, ph - 40, 114, 28, g_qr_hwnd, (HMENU)(INT_PTR)ID_QR_COPY, hinst, NULL);
    HWND b_close = CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   pw - 132, ph - 40, 114, 28, g_qr_hwnd, (HMENU)(INT_PTR)ID_QR_CLOSE, hinst, NULL);
    SendMessageW(b_copy, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    SendMessageW(b_close, WM_SETFONT, (WPARAM)g_font_ui, TRUE);
    SetWindowTheme(b_copy, L"DarkMode_Explorer", NULL);
    SetWindowTheme(b_close, L"DarkMode_Explorer", NULL);
}

static void tray_add(HWND hwnd) {
    if (g_tray_added || !hwnd) return;
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_SB_TRAY;
    g_nid.hIcon = g_icon_hdr ? g_icon_hdr : LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, 128, L"SkyBlood — Ctrl+Shift+Space Summon | Ctrl+Shift+X Stop");
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_tray_added = 1;
    }
}

static void tray_remove(void) {
    if (!g_tray_added) return;
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    g_tray_added = 0;
}

static void show_tray_menu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, MENU_TRAY_SHOW, IsWindowVisible(hwnd) ? L"Focus SkyBlood" : L"Open SkyBlood");
    AppendMenuW(m, MF_STRING | (g_mini_mode ? MF_CHECKED : 0), MENU_TRAY_MINI, L"Mini Capsule (Ctrl+M)");
    AppendMenuW(m, MF_STRING | (g_voice_on ? MF_CHECKED : 0), MENU_TRAY_MIC, L"Mic Voice Mode (Ctrl+Shift+V)");
    AppendMenuW(m, MF_STRING | (g_voice_tts_idx == 2 ? MF_CHECKED : 0), MENU_TRAY_TTS, L"Speak Thinking (TTS: Think)");
    AppendMenuW(m, MF_STRING | (g_phone_on ? MF_CHECKED : 0), MENU_TRAY_PHONE, L"Phone Remote + QR");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, MENU_TRAY_STOP, L"\x25A0 Emergency Stop (Ctrl+Shift+X)");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, MENU_TRAY_QUIT, L"Quit SkyBlood");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenuEx(m, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, pt.x, pt.y, hwnd, NULL);
    DestroyMenu(m);
}

static LRESULT CALLBACK ButtonHoverProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEMOVE) {
        if (g_hover_btn != hwnd) {
            HWND prev = g_hover_btn;
            g_hover_btn = hwnd;
            if (prev) InvalidateRect(prev, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (g_hover_btn == hwnd) {
            g_hover_btn = NULL;
            InvalidateRect(hwnd, NULL, FALSE);
        }
    }
    return CallWindowProcW(g_old_btn_proc, hwnd, msg, wp, lp);
}

static void attach_hover(HWND btn) {
    if (!btn) return;
    WNDPROC oldp = (WNDPROC)SetWindowLongPtrW(btn, GWLP_WNDPROC, (LONG_PTR)ButtonHoverProc);
    if (!g_old_btn_proc) g_old_btn_proc = oldp;
}

static LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SETFOCUS) {
        g_input_focused = 1;
        update_mini_alpha();
        if (g_hwnd) InvalidateRect(g_hwnd, &g_rc_composer, FALSE);
    } else if (msg == WM_KILLFOCUS) {
        g_input_focused = 0;
        update_mini_alpha();
        if (g_hwnd) InvalidateRect(g_hwnd, &g_rc_composer, FALSE);
    } else if (msg == WM_CHAR) {
        /* Swallow Enter/Esc/Ctrl+L/Ctrl+M/Ctrl+A chars so Win32 single-line EDIT NEVER plays the annoying Windows ding! */
        if (wp == L'\r' || wp == L'\n' || wp == 0x1B || wp == 0x0C || wp == 0x01) {
            return 0;
        }
        if (g_done_state != 0 && wp >= 32) {
            g_done_state = 0;
            g_done_msg[0] = L'\0';
            KillTimer(g_hwnd, TIMER_DONE);
            if (g_mini_mode && InterlockedCompareExchange(&g_busy, 0, 0) == 0) {
                resize_mini_capsule(0);
            }
            if (g_send) InvalidateRect(g_send, NULL, FALSE);
            if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
        }
    } else if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN && !(GetKeyState(VK_SHIFT) & 0x8000)) {
            capture_and_submit_input();
            return 0;
        }
        if (wp == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        if (wp == 'L' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            push_event(EVT_CLEAR);
            return 0;
        }
        if (wp == 'M' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            apply_mini_mode(!g_mini_mode);
            return 0;
        }
        if (wp == 'V' && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
            set_voice_preview(!g_voice_on);
            return 0;
        }
        if (wp == VK_UP && g_hist_count > 0) {
            if (g_hist_pos > 0) g_hist_pos--;
            SetWindowTextW(hwnd, g_hist[g_hist_pos]);
            int n = GetWindowTextLengthW(hwnd);
            SendMessageW(hwnd, EM_SETSEL, (WPARAM)n, (LPARAM)n);
            return 0;
        }
        if (wp == VK_DOWN && g_hist_count > 0) {
            if (g_hist_pos + 1 < g_hist_count) {
                g_hist_pos++;
                SetWindowTextW(hwnd, g_hist[g_hist_pos]);
            } else {
                g_hist_pos = g_hist_count;
                SetWindowTextW(hwnd, L"");
            }
            int n = GetWindowTextLengthW(hwnd);
            SendMessageW(hwnd, EM_SETSEL, (WPARAM)n, (LPARAM)n);
            return 0;
        }
    }
    return CallWindowProcW(g_old_input_proc, hwnd, msg, wp, lp);
}

static int utf8_to_wide_alloc(const uint8_t *src, uint64_t len, wchar_t **out_buf) {
    if (!out_buf) return -1;
    *out_buf = NULL;
    if (!src || len == 0) {
        *out_buf = (wchar_t *)calloc(1, sizeof(wchar_t));
        return 0;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, NULL, 0);
    if (n <= 0) {
        *out_buf = (wchar_t *)calloc(1, sizeof(wchar_t));
        return 0;
    }
    wchar_t *buf = (wchar_t *)malloc((size_t)(n + 1) * sizeof(wchar_t));
    if (!buf) return -1;
    MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, buf, n);
    buf[n] = L'\0';
    *out_buf = buf;
    return n;
}

static void pick_line_style(const wchar_t *line, size_t len, COLORREF *out_col, int *out_bold) {
    *out_col = COL_TEXT_BODY;
    *out_bold = 0;
    if (len == 0) return;

    wchar_t tmp[256];
    size_t clen = len < 255 ? len : 255;
    memcpy(tmp, line, clen * sizeof(wchar_t));
    tmp[clen] = L'\0';

    if (wcsstr(tmp, L"[HIGH-REASONING]") || wcsstr(tmp, L"[HUMAN-HANDOFF]") || wcsstr(tmp, L"\x2726") || wcsstr(tmp, L"\x23F8")) {
        *out_col = COL_AMBER;
        *out_bold = 1;
        return;
    }
    if (wcsncmp(tmp, L"> ", 2) == 0) {
        *out_col = RGB(96, 165, 250);
        *out_bold = 1;
        return;
    }
    if (wcsstr(tmp, L"[FAIL]") || wcsstr(tmp, L"[BLOCKED]") || wcsstr(tmp, L"[DENY]") || wcsncmp(tmp, L"Error:", 6) == 0) {
        *out_col = RGB(248, 113, 113);
        return;
    }
    if (wcsstr(tmp, L"[CONFIRM]") || wcsstr(tmp, L"[SKIPPED]") || wcsstr(tmp, L"[STOP-ESC]")) {
        *out_col = COL_AMBER;
        return;
    }
    if (wcsstr(tmp, L"[OK]") || tmp[0] == 0x2713) {
        *out_col = RGB(74, 222, 128);
        if (tmp[0] == 0x2713) *out_bold = 1;
        return;
    }
    if (wcsstr(tmp, L"[DRY-RUN]")) {
        *out_col = COL_CYAN;
        return;
    }
    if (wcsstr(tmp, L"[READY")) {
        *out_col = COL_EMERALD;
        return;
    }
    if (tmp[0] == L'[' && (wcsncmp(tmp, L"[agy", 4) == 0 || wcsncmp(tmp, L"[codex", 6) == 0 ||
                           wcsncmp(tmp, L"[claude", 7) == 0 || wcsncmp(tmp, L"[demo", 5) == 0 ||
                           wcsncmp(tmp, L"[instant", 8) == 0)) {
        *out_col = COL_VIOLET;
        *out_bold = 1;
        return;
    }
    if (wcsncmp(tmp, L"  note:", 7) == 0 || wcsncmp(tmp, L"  *", 3) == 0 ||
        wcsncmp(tmp, L"Tips:", 5) == 0 || wcsncmp(tmp, L"Log:", 4) == 0) {
        *out_col = COL_TEXT_MUTED;
        return;
    }
    if (wcsncmp(tmp, L"SkyBlood ", 9) == 0 || wcsncmp(tmp, L"Planner ", 8) == 0) {
        *out_col = COL_TEXT_HI;
        *out_bold = 1;
        return;
    }
}

#define SB_VERSION_BASE  "v0.6.1"
#define SB_VERSION_BASEW L"v0.6.1"

static volatile LONG g_updating = 0;

static void get_exe_dir_w(wchar_t *out, size_t cap) {
    wchar_t ep[MAX_PATH] = {0};
    DWORD el = GetModuleFileNameW(NULL, ep, MAX_PATH);
    if (el > 0 && el < MAX_PATH) {
        wchar_t *sl = wcsrchr(ep, L'\\');
        if (sl) *sl = L'\0';
        wcsncpy_s(out, cap, ep, _TRUNCATE);
    } else {
        wcsncpy_s(out, cap, L".", _TRUNCATE);
    }
}

static void get_local_sha_a(char *out, size_t cap) {
    out[0] = '\0';
    wchar_t dir[MAX_PATH] = {0}, vp[MAX_PATH] = {0};
    get_exe_dir_w(dir, MAX_PATH);
    swprintf_s(vp, MAX_PATH, L"%s\\.skyblood-version", dir);
    HANDLE f = CreateFileW(vp, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[64] = {0};
    DWORD nr = 0;
    if (ReadFile(f, buf, (DWORD)(sizeof(buf) - 1), &nr, NULL) && nr > 0) {
        while (nr > 0 && (buf[nr - 1] == '\r' || buf[nr - 1] == '\n' || buf[nr - 1] == ' ' || buf[nr - 1] == '\t'))
            buf[--nr] = '\0';
        strncpy_s(out, cap, buf, _TRUNCATE);
    }
    CloseHandle(f);
}

static void get_version_badge_w(wchar_t *out, size_t cap) {
    char sha[32] = {0};
    get_local_sha_a(sha, sizeof(sha));
    if (sha[0]) {
        wchar_t wsha[32] = {0};
        MultiByteToWideChar(CP_UTF8, 0, sha, -1, wsha, 32);
        swprintf_s(out, cap, L"%s \x00B7 %s", SB_VERSION_BASEW, wsha);
    } else {
        wcsncpy_s(out, cap, SB_VERSION_BASEW, _TRUNCATE);
    }
}

static void gui_log_str(const char *s) {
    if (s && s[0]) sb_gui_append_log((const uint8_t *)s, (uint64_t)strlen(s));
}

static DWORD WINAPI github_update_thread(LPVOID unused) {
    (void)unused;
    wchar_t exe_path[MAX_PATH] = {0}, exe_dir[MAX_PATH] = {0};
    DWORD el = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (el == 0 || el >= MAX_PATH) {
        gui_log_str("\n[Update] Failed to locate SkyBlood executable path.\n");
        InterlockedExchange(&g_updating, 0);
        return 1;
    }
    wcscpy_s(exe_dir, MAX_PATH, exe_path);
    wchar_t *sl = wcsrchr(exe_dir, L'\\');
    if (sl) *sl = L'\0';

    gui_log_str("\n[Update] Checking GitHub (inoukt/SkyBlood) for the latest build...\n");

    wchar_t ps_path[MAX_PATH] = {0};
    swprintf_s(ps_path, MAX_PATH, L"%s\\.sb_update_check.ps1", exe_dir);
    HANDLE hf = CreateFileW(ps_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        gui_log_str("[Update] Could not create temporary update script.\n");
        InterlockedExchange(&g_updating, 0);
        return 1;
    }
    static const char kCheckPs[] =
        "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12\r\n"
        "$ErrorActionPreference = 'Stop'\r\n"
        "$h = @{ 'User-Agent' = 'SkyBlood-Updater' }\r\n"
        "try {\r\n"
        "  $c = Invoke-RestMethod -Uri 'https://api.github.com/repos/inoukt/SkyBlood/commits/main' -Headers $h -TimeoutSec 15\r\n"
        "  $sha = $c.sha.Substring(0, 7)\r\n"
        "  $date = $c.commit.committer.date\r\n"
        "  $msg = ($c.commit.message -split \"`n\")[0]\r\n"
        "  Write-Output \"OK|$sha|$date|$msg\"\r\n"
        "} catch {\r\n"
        "  Write-Output \"ERR|$($_.Exception.Message)\"\r\n"
        "  exit 1\r\n"
        "}\r\n";
    DWORD bw = 0;
    WriteFile(hf, kCheckPs, (DWORD)(sizeof(kCheckPs) - 1), &bw, NULL);
    CloseHandle(hf);

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.bInheritHandle = TRUE; sa.lpSecurityDescriptor = NULL;
    HANDLE rpipe = NULL, wpipe = NULL;
    CreatePipe(&rpipe, &wpipe, &sa, 0);
    SetHandleInformation(rpipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wpipe;
    si.hStdError  = wpipe;
    wchar_t cmd[1024];
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\"", ps_path);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, exe_dir, &si, &pi);
    CloseHandle(wpipe);

    char out_buf[1024] = {0};
    DWORD total = 0;
    if (ok) {
        while (total + 1 < sizeof(out_buf)) {
            DWORD nr = 0;
            if (!ReadFile(rpipe, out_buf + total, (DWORD)(sizeof(out_buf) - 1 - total), &nr, NULL) || nr == 0) break;
            total += nr;
        }
        WaitForSingleObject(pi.hProcess, 20000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rpipe);
    DeleteFileW(ps_path);
    while (total > 0 && (out_buf[total - 1] == '\r' || out_buf[total - 1] == '\n' || out_buf[total - 1] == ' '))
        out_buf[--total] = '\0';

    if (!ok || strncmp(out_buf, "OK|", 3) != 0) {
        gui_log_str("[Update] Check failed: ");
        gui_log_str(out_buf[0] ? out_buf : "Could not reach GitHub");
        gui_log_str("\n");
        InterlockedExchange(&g_updating, 0);
        if (g_update) InvalidateRect(g_update, NULL, FALSE);
        return 1;
    }

    char *p_sha = out_buf + 3;
    char *p_date = strchr(p_sha, '|');
    char *p_msg = p_date ? strchr(p_date + 1, '|') : NULL;
    if (p_date) *p_date++ = '\0';
    if (p_msg)  *p_msg++  = '\0';
    char saved_sha[32] = {0};
    strncpy_s(saved_sha, sizeof(saved_sha), p_sha, _TRUNCATE);

    char cur_sha[32] = {0};
    get_local_sha_a(cur_sha, sizeof(cur_sha));
    int up_to_date = (cur_sha[0] && _stricmp(cur_sha, p_sha) == 0);

    char log_info[768];
    snprintf(log_info, sizeof(log_info), "[Update] Installed: %s%s%s | Latest on GitHub: %s (%s)\n         %s\n",
             SB_VERSION_BASE, cur_sha[0] ? " · " : "", cur_sha,
             p_sha, p_date ? p_date : "", p_msg ? p_msg : "");
    gui_log_str(log_info);

    wchar_t wsha[32] = {0}, wcur[32] = {0}, wdate[64] = {0}, wmsg[256] = {0}, prompt[900];
    MultiByteToWideChar(CP_UTF8, 0, p_sha, -1, wsha, 32);
    if (cur_sha[0]) MultiByteToWideChar(CP_UTF8, 0, cur_sha, -1, wcur, 32);
    if (p_date) MultiByteToWideChar(CP_UTF8, 0, p_date, -1, wdate, 64);
    if (p_msg)  MultiByteToWideChar(CP_UTF8, 0, p_msg,  -1, wmsg,  256);
    swprintf_s(prompt, 900,
        L"%s\n\n"
        L"Current: %s%s%s\n"
        L"Latest on GitHub: %s\n"
        L"Date: %s\n"
        L"Summary: %s\n\n"
        L"Your app-hints.json, skyblood-prefs.json, and .ghost-browser profile will be kept.\n"
        L"SkyBlood will download the new build, verify it, and restart automatically.",
        up_to_date ? L"You appear to be on the latest commit. Reinstall anyway?" : L"Update SkyBlood from GitHub?",
        SB_VERSION_BASEW, cur_sha[0] ? L" \x00B7 " : L"", wcur,
        wsha, wdate, wmsg);
    if (MessageBoxW(g_hwnd, prompt, L"SkyBlood — Update from GitHub", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) {
        gui_log_str("[Update] Cancelled.\n");
        InterlockedExchange(&g_updating, 0);
        if (g_update) InvalidateRect(g_update, NULL, FALSE);
        return 0;
    }

    gui_log_str("[Update] Downloading skyblood.exe, seed-hints.json, and README.md...\n");
    swprintf_s(ps_path, MAX_PATH, L"%s\\.sb_update_dl.ps1", exe_dir);
    hf = CreateFileW(ps_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        gui_log_str("[Update] Could not create download script.\n");
        InterlockedExchange(&g_updating, 0);
        return 1;
    }
    static const char kDlPs[] =
        "param([string]$Dir, [string]$Sha)\r\n"
        "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12\r\n"
        "$ErrorActionPreference = 'Stop'\r\n"
        "$base = if ($Sha) { \"https://raw.githubusercontent.com/inoukt/SkyBlood/$Sha\" } else { 'https://raw.githubusercontent.com/inoukt/SkyBlood/main' }\r\n"
        "$exeNew = Join-Path $Dir 'skyblood.exe.new'\r\n"
        "Invoke-WebRequest -Uri \"$base/skyblood.exe\" -OutFile $exeNew -UseBasicParsing -TimeoutSec 60\r\n"
        "$fi = Get-Item $exeNew\r\n"
        "if ($fi.Length -lt 500000) { Remove-Item $exeNew -Force; throw 'Downloaded exe is too small' }\r\n"
        "$fs = [IO.File]::OpenRead($exeNew)\r\n"
        "$b0 = $fs.ReadByte(); $b1 = $fs.ReadByte(); $fs.Close()\r\n"
        "if ($b0 -ne 0x4D -or $b1 -ne 0x5A) { Remove-Item $exeNew -Force; throw 'Invalid PE header' }\r\n"
        "try { Invoke-WebRequest -Uri \"$base/seed-hints.json\" -OutFile (Join-Path $Dir 'seed-hints.json.new') -UseBasicParsing -TimeoutSec 20 } catch {}\r\n"
        "try { Invoke-WebRequest -Uri \"$base/README.md\" -OutFile (Join-Path $Dir 'README.md.new') -UseBasicParsing -TimeoutSec 20 } catch {}\r\n"
        "Write-Output 'DL_OK'\r\n";
    WriteFile(hf, kDlPs, (DWORD)(sizeof(kDlPs) - 1), &bw, NULL);
    CloseHandle(hf);

    rpipe = NULL; wpipe = NULL;
    CreatePipe(&rpipe, &wpipe, &sa, 0);
    SetHandleInformation(rpipe, HANDLE_FLAG_INHERIT, 0);
    memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wpipe;
    si.hStdError  = wpipe;
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\" -Dir \"%s\" -Sha \"%s\"", ps_path, exe_dir, wsha);
    ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, exe_dir, &si, &pi);
    CloseHandle(wpipe);

    memset(out_buf, 0, sizeof(out_buf));
    total = 0;
    if (ok) {
        while (total + 1 < sizeof(out_buf)) {
            DWORD nr = 0;
            if (!ReadFile(rpipe, out_buf + total, (DWORD)(sizeof(out_buf) - 1 - total), &nr, NULL) || nr == 0) break;
            total += nr;
        }
        WaitForSingleObject(pi.hProcess, 70000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rpipe);
    DeleteFileW(ps_path);

    if (!ok || strstr(out_buf, "DL_OK") == NULL) {
        char log[1200];
        snprintf(log, sizeof(log), "[Update] Download/verify failed: %s\n", out_buf[0] ? out_buf : "Unknown error");
        gui_log_str(log);
        InterlockedExchange(&g_updating, 0);
        return 1;
    }

    gui_log_str("[Update] Verified PE header & size. Installing update and restarting...\n");
    {
        wchar_t vn_path[MAX_PATH];
        swprintf_s(vn_path, MAX_PATH, L"%s\\.skyblood-version.new", exe_dir);
        HANDLE vh = CreateFileW(vn_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (vh != INVALID_HANDLE_VALUE) {
            WriteFile(vh, saved_sha, (DWORD)strlen(saved_sha), &bw, NULL);
            CloseHandle(vh);
        }
    }
    DWORD my_pid = GetCurrentProcessId();
    wchar_t apply_path[MAX_PATH];
    swprintf_s(apply_path, MAX_PATH, L"%s\\.sb_apply_update.ps1", exe_dir);
    HANDLE bh = CreateFileW(apply_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (bh == INVALID_HANDLE_VALUE) {
        gui_log_str("[Update] Could not create apply script.\n");
        InterlockedExchange(&g_updating, 0);
        if (g_update) InvalidateRect(g_update, NULL, FALSE);
        return 1;
    }
    static const char kApplyPs[] =
        "param([int]$TargetPid, [string]$Dir)\r\n"
        "$log = Join-Path $Dir '.sb_update.log'\r\n"
        "try {\r\n"
        "  try { Wait-Process -Id $TargetPid -Timeout 20 -ErrorAction SilentlyContinue } catch {}\r\n"
        "  Start-Sleep -Milliseconds 400\r\n"
        "  $exe = Join-Path $Dir 'skyblood.exe'\r\n"
        "  $new = Join-Path $Dir 'skyblood.exe.new'\r\n"
        "  $bak = Join-Path $Dir 'skyblood.exe.bak'\r\n"
        "  if (Test-Path $new) {\r\n"
        "    for ($i = 0; $i -lt 15; $i++) {\r\n"
        "      try {\r\n"
        "        if (Test-Path $bak) { Remove-Item $bak -Force -ErrorAction SilentlyContinue }\r\n"
        "        if (Test-Path $exe) { Move-Item $exe $bak -Force }\r\n"
        "        Move-Item $new $exe -Force\r\n"
        "        break\r\n"
        "      } catch { Start-Sleep -Milliseconds 300 }\r\n"
        "    }\r\n"
        "  }\r\n"
        "  foreach ($f in @('seed-hints.json','README.md','.skyblood-version')) {\r\n"
        "    $fn = Join-Path $Dir ($f + '.new')\r\n"
        "    if (Test-Path $fn) { Move-Item $fn (Join-Path $Dir $f) -Force -ErrorAction SilentlyContinue }\r\n"
        "  }\r\n"
        "  if (Test-Path $exe) {\r\n"
        "    try {\r\n"
        "      Start-Process -FilePath $exe -ArgumentList 'gui' -WorkingDirectory $Dir\r\n"
        "    } catch {\r\n"
        "      $_.Exception.Message | Set-Content -Path $log -Force\r\n"
        "      Start-Process -FilePath 'explorer.exe' -ArgumentList $exe\r\n"
        "    }\r\n"
        "  }\r\n"
        "  if (Test-Path $log) { Remove-Item $log -Force -ErrorAction SilentlyContinue }\r\n"
        "} catch {\r\n"
        "  $_.Exception.Message | Set-Content -Path $log -Force\r\n"
        "} finally {\r\n"
        "  Remove-Item -Path $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue\r\n"
        "}\r\n";
    WriteFile(bh, kApplyPs, (DWORD)(sizeof(kApplyPs) - 1), &bw, NULL);
    CloseHandle(bh);

    STARTUPINFOW bsi; PROCESS_INFORMATION bpi;
    memset(&bsi, 0, sizeof(bsi)); memset(&bpi, 0, sizeof(bpi));
    bsi.cb = sizeof(bsi);
    wchar_t bcmd[1024];
    swprintf_s(bcmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%s\" -TargetPid %lu -Dir \"%s\"",
               apply_path, (unsigned long)my_pid, exe_dir);
    if (CreateProcessW(NULL, bcmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, NULL, exe_dir, &bsi, &bpi)) {
        CloseHandle(bpi.hProcess);
        CloseHandle(bpi.hThread);
        Sleep(250);
        if (g_hwnd) PostMessageW(g_hwnd, WM_COMMAND, MAKEWPARAM(MENU_TRAY_QUIT, 0), 0);
        return 0;
    } else {
        gui_log_str("[Update] Could not launch updater swap script.\n");
        DeleteFileW(apply_path);
        InterlockedExchange(&g_updating, 0);
        if (g_update) InvalidateRect(g_update, NULL, FALSE);
        return 1;
    }
}

static void start_github_update(void) {
    if (InterlockedCompareExchange(&g_updating, 1, 0) != 0) {
        gui_log_str("\n[Update] Already checking/updating from GitHub...\n");
        return;
    }
    if (g_update) InvalidateRect(g_update, NULL, FALSE);
    HANDLE th = CreateThread(NULL, 0, github_update_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    else {
        InterlockedExchange(&g_updating, 0);
        if (g_update) InvalidateRect(g_update, NULL, FALSE);
    }
}

static volatile LONG g_whisper_installing = 0;

static DWORD WINAPI whisper_install_thread(LPVOID unused) {
    (void)unused;
    wchar_t exe_dir[MAX_PATH] = {0};
    get_exe_dir_w(exe_dir, MAX_PATH);
    if (sb_voice_has_whisper()) {
        gui_log_str("\n[Whisper] Local Whisper (EN/FR offline voice) is already installed in whisper\\.\n");
        InterlockedExchange(&g_whisper_installing, 0);
        return 0;
    }
    if (MessageBoxW(g_hwnd,
            L"Install Local Whisper (whisper.cpp + ggml-base-q5_1.bin)?\n\n"
            L"Download size: ~66 MB total (9 MB engine + 57 MB bilingual EN/FR model).\n"
            L"Works 100% offline at 0 tokens across ALL backends (agy, codex, claude, demo).",
            L"SkyBlood — Install Local Whisper", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) {
        InterlockedExchange(&g_whisper_installing, 0);
        return 0;
    }
    gui_log_str("\n[Whisper] Downloading whisper-bin-x64.zip (~9 MB) + ggml-base-q5_1.bin (~57 MB)...\n");
    wchar_t ps_p[MAX_PATH];
    swprintf_s(ps_p, MAX_PATH, L"%s\\.sb_install_whisper.ps1", exe_dir);
    HANDLE hf = CreateFileW(ps_p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        gui_log_str("[Whisper] Could not create installer script.\n");
        InterlockedExchange(&g_whisper_installing, 0);
        return 1;
    }
    static const char kWhPs[] =
        "param([string]$Dir)\r\n"
        "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12\r\n"
        "$ErrorActionPreference = 'Stop'\r\n"
        "$wdir = Join-Path $Dir 'whisper'\r\n"
        "New-Item -ItemType Directory -Path $wdir -Force | Out-Null\r\n"
        "$zip = Join-Path $wdir 'whisper-bin-x64.zip'\r\n"
        "Invoke-WebRequest -Uri 'https://github.com/ggml-org/whisper.cpp/releases/download/b5907/whisper-bin-x64.zip' -OutFile $zip -UseBasicParsing -TimeoutSec 120\r\n"
        "Expand-Archive -Path $zip -DestinationPath $wdir -Force\r\n"
        "Remove-Item $zip -Force -ErrorAction SilentlyContinue\r\n"
        "$cli = Get-ChildItem $wdir -Recurse -Filter 'whisper-cli.exe' | Select-Object -First 1\r\n"
        "if ($cli -and $cli.DirectoryName -ne $wdir) {\r\n"
        "  Get-ChildItem $cli.DirectoryName -File | Copy-Item -Destination $wdir -Force\r\n"
        "}\r\n"
        "$mod = Join-Path $wdir 'ggml-base-q5_1.bin'\r\n"
        "Invoke-WebRequest -Uri 'https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base-q5_1.bin' -OutFile $mod -UseBasicParsing -TimeoutSec 240\r\n"
        "Write-Output 'WHISPER_OK'\r\n";
    DWORD bw = 0;
    WriteFile(hf, kWhPs, (DWORD)(sizeof(kWhPs) - 1), &bw, NULL);
    CloseHandle(hf);

    SECURITY_ATTRIBUTES sa; sa.nLength = sizeof(sa); sa.bInheritHandle = TRUE; sa.lpSecurityDescriptor = NULL;
    HANDLE rp = NULL, wp = NULL;
    CreatePipe(&rp, &wp, &sa, 0);
    SetHandleInformation(rp, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wp; si.hStdError = wp;
    wchar_t cmd[1024];
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\" -Dir \"%s\"", ps_p, exe_dir);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, exe_dir, &si, &pi);
    CloseHandle(wp);
    char out[1024] = {0}; DWORD tot = 0;
    if (ok) {
        while (tot + 1 < sizeof(out)) {
            DWORD nr = 0;
            if (!ReadFile(rp, out + tot, (DWORD)(sizeof(out) - 1 - tot), &nr, NULL) || nr == 0) break;
            tot += nr;
        }
        WaitForSingleObject(pi.hProcess, 300000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    CloseHandle(rp);
    DeleteFileW(ps_p);

    if (ok && strstr(out, "WHISPER_OK") != NULL && sb_voice_has_whisper()) {
        gui_log_str("[Whisper] Installed! PC Mic now uses Local Whisper (0-token offline EN/FR) across all backends.\n");
        if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
    } else {
        gui_log_str("[Whisper] Install failed: ");
        gui_log_str(out[0] ? out : "network/download error");
        gui_log_str("\n");
    }
    InterlockedExchange(&g_whisper_installing, 0);
    return 0;
}

static void start_whisper_install(void) {
    if (InterlockedCompareExchange(&g_whisper_installing, 1, 0) != 0) {
        gui_log_str("\n[Whisper] Already installing Local Whisper...\n");
        return;
    }
    HANDLE th = CreateThread(NULL, 0, whisper_install_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
    else InterlockedExchange(&g_whisper_installing, 0);
}

static void append_colored_log(const wchar_t *wtext) {
    if (!wtext || !g_log) return;
    if (!g_use_richedit) {
        int end = GetWindowTextLengthW(g_log);
        SendMessageW(g_log, EM_SETSEL, (WPARAM)end, (LPARAM)end);
        SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)wtext);
        SendMessageW(g_log, EM_SCROLLCARET, 0, 0);
        return;
    }

    if (g_log && g_use_richedit) {
        /* Cap log buffer at ~48 KB so all-day sessions stay lightweight in RAM. */
        int cur_len = GetWindowTextLengthW(g_log);
        if (cur_len > 48000) {
            CHARRANGE del_cr = { 0, cur_len / 2 };
            SendMessageW(g_log, EM_EXSETSEL, 0, (LPARAM)&del_cr);
            SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
        }
    }

    const wchar_t *p = wtext;
    while (*p) {
        const wchar_t *nl = wcschr(p, L'\n');
        size_t seglen = nl ? (size_t)(nl - p + 1) : wcslen(p);
        COLORREF col = COL_TEXT_BODY;
        int bold = 0;
        pick_line_style(p, seglen, &col, &bold);

        wchar_t *seg = (wchar_t *)malloc((seglen + 1) * sizeof(wchar_t));
        if (seg) {
            memcpy(seg, p, seglen * sizeof(wchar_t));
            seg[seglen] = L'\0';

            CHARRANGE cr;
            cr.cpMin = -1;
            cr.cpMax = -1;
            SendMessageW(g_log, EM_EXSETSEL, 0, (LPARAM)&cr);

            CHARFORMAT2W cf;
            memset(&cf, 0, sizeof(cf));
            cf.cbSize = sizeof(cf);
            cf.dwMask = CFM_COLOR | CFM_BOLD;
            cf.crTextColor = col;
            cf.dwEffects = bold ? CFE_BOLD : 0;
            SendMessageW(g_log, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
            SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)seg);
            free(seg);
        }
        p += seglen;
    }
    SendMessageW(g_log, WM_VSCROLL, SB_BOTTOM, 0);
}

typedef struct {
    char    slug[64];
    wchar_t display[64];
} CodexDynModel;

static CodexDynModel g_codex_dyn[28];
static int g_codex_dyn_cnt = 0;

static void add_codex_dyn_unique(const char *slug, const char *disp) {
    if (!slug || !slug[0] || g_codex_dyn_cnt >= 28) return;
    for (int i = 0; i < g_codex_dyn_cnt; i++) {
        if (_stricmp(g_codex_dyn[i].slug, slug) == 0) return;
    }
    strncpy_s(g_codex_dyn[g_codex_dyn_cnt].slug, 64, slug, _TRUNCATE);
    const char *src = (disp && disp[0]) ? disp : slug;
    MultiByteToWideChar(CP_UTF8, 0, src, -1, g_codex_dyn[g_codex_dyn_cnt].display, 64);
    g_codex_dyn_cnt++;
}

static void refresh_codex_dyn_models(void) {
    g_codex_dyn_cnt = 0;
    /* 1. Dynamically scan %USERPROFILE%\.codex\models_cache.json for ALL visible models on this PC */
    wchar_t home[MAX_PATH] = {0}, mp[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH) > 0) {
        swprintf_s(mp, MAX_PATH, L"%s\\.codex\\models_cache.json", home);
        HANDLE f = CreateFileW(mp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD fsz = GetFileSize(f, NULL);
            if (fsz > 10 && fsz < 2 * 1024 * 1024) {
                char *buf = (char *)malloc(fsz + 1);
                if (buf) {
                    DWORD nr = 0;
                    if (ReadFile(f, buf, fsz, &nr, NULL) && nr > 0) {
                        buf[nr] = '\0';
                        const char *p = buf;
                        while ((p = strstr(p, "\"slug\"")) != NULL && g_codex_dyn_cnt < 24) {
                            const char *q = strchr(p + 6, '"');
                            if (!q) break;
                            q++;
                            const char *qe = strchr(q, '"');
                            if (!qe) break;
                            char slug[64] = {0};
                            size_t sl = (size_t)(qe - q);
                            if (sl > 0 && sl < 63) {
                                memcpy(slug, q, sl);
                                slug[sl] = '\0';
                            }
                            const char *nxt = strstr(qe, "\"slug\"");
                            const char *lim = nxt ? nxt : (buf + nr);
                            int hidden = 0;
                            const char *vis = strstr(qe, "\"visibility\"");
                            if (vis && vis < lim) {
                                const char *vq = strchr(vis + 12, '"');
                                if (vq && vq < lim && _strnicmp(vq + 1, "hide", 4) == 0) hidden = 1;
                            }
                            char disp[64] = {0};
                            const char *dn = strstr(qe, "\"display_name\"");
                            if (dn && dn < lim) {
                                const char *dq = strchr(dn + 14, '"');
                                if (dq && dq < lim) {
                                    dq++;
                                    const char *de = strchr(dq, '"');
                                    if (de && de < lim) {
                                        size_t dl = (size_t)(de - dq);
                                        if (dl > 0 && dl < 63) { memcpy(disp, dq, dl); disp[dl] = '\0'; }
                                    }
                                }
                            }
                            if (!hidden && slug[0]) add_codex_dyn_unique(slug, disp);
                            p = qe + 1;
                        }
                    }
                    free(buf);
                }
            }
            CloseHandle(f);
        }
    }
    /* 2. Ensure all known Codex models are always included even if models_cache.json is missing */
    add_codex_dyn_unique("gpt-6.3-astra", "GPT-6.3 Astra");
    add_codex_dyn_unique("gpt-6.2-astra", "GPT-6.2 Astra");
    add_codex_dyn_unique("gpt-6.2-sol",   "GPT-6.2 Sol");
    add_codex_dyn_unique("gpt-6.1-terra", "GPT-6.1 Terra");
    add_codex_dyn_unique("gpt-6.1-sol",   "GPT-6.1 Sol");
    add_codex_dyn_unique("gpt-6-astra",   "GPT-6 Astra");
    add_codex_dyn_unique("gpt-6-sol",     "GPT-6 Sol");
    add_codex_dyn_unique("gpt-6-luna",    "GPT-6 Luna");
    add_codex_dyn_unique("gpt-5.6-luna",  "GPT-5.6 Luna");
}

static void show_codex_model_menu(HWND btn) {
    refresh_codex_dyn_models();
    HMENU root = CreatePopupMenu();
    if (!root) return;
    int is_auto = (g_custom_model[0] == '\0' && InterlockedCompareExchange(&g_cur_model, 0, 0) == 0);
    AppendMenuW(root, MF_STRING | (is_auto ? MF_CHECKED : 0), MENU_CODEX_AUTO, L"Auto (gpt-6-luna Low \x00B7 Fast)");
    AppendMenuW(root, MF_SEPARATOR, 0, NULL);

    static const wchar_t *kEffLabels[6] = {
        L"Low", L"Low \x00B7 Fast", L"Medium", L"Medium \x00B7 Fast", L"High", L"High \x00B7 Fast"
    };
    static const char *kEffSuf[6] = {
        ":low", ":low:fast", ":medium", ":medium:fast", ":high", ":high:fast"
    };
    for (int i = 0; i < g_codex_dyn_cnt; i++) {
        HMENU sub = CreatePopupMenu();
        if (!sub) continue;
        for (int e = 0; e < 6; e++) {
            char full[96];
            snprintf(full, sizeof(full), "%s%s", g_codex_dyn[i].slug, kEffSuf[e]);
            UINT fl = MF_STRING;
            if (g_custom_model[0] && _stricmp(g_custom_model, full) == 0) fl |= MF_CHECKED;
            AppendMenuW(sub, fl, (UINT_PTR)(MENU_CODEX_BASE + i * 6 + e), kEffLabels[e]);
        }
        AppendMenuW(root, MF_POPUP, (UINT_PTR)sub, g_codex_dyn[i].display);
    }

    RECT br;
    GetWindowRect(btn, &br);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenuEx(root, TPM_LEFTALIGN | TPM_TOPALIGN, br.left, br.bottom + 4, g_hwnd, NULL);
    DestroyMenu(root);
}

static void show_selector_menu(HWND btn, const wchar_t **items, int count, int cur_idx, int base_id) {
    if (!g_hwnd || !btn) return;
    HMENU hmenu = CreatePopupMenu();
    if (!hmenu) return;
    for (int i = 0; i < count; i++) {
        UINT flags = MF_STRING | ((i == cur_idx) ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(hmenu, flags, (UINT_PTR)(base_id + i), items[i]);
    }
    RECT br;
    GetWindowRect(btn, &br);
    TrackPopupMenuEx(hmenu, TPM_LEFTALIGN | TPM_TOPALIGN, br.left, br.bottom + 4, g_hwnd, NULL);
    DestroyMenu(hmenu);
}

static void draw_filled_circle(HDC hdc, int cx, int cy, int r, COLORREF col) {
    HBRUSH br = CreateSolidBrush(col);
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

/* Crisp vector 4-point reasoning spark icon (no missing Unicode glyph risk) */
static void draw_reasoning_spark(HDC hdc, int cx, int cy, int r, COLORREF col) {
    int inner = r / 3;
    if (inner < 2) inner = 2;
    POINT pts[8] = {
        { cx,         cy - r     },
        { cx + inner, cy - inner },
        { cx + r,     cy         },
        { cx + inner, cy + inner },
        { cx,         cy + r     },
        { cx - inner, cy + inner },
        { cx - r,     cy         },
        { cx - inner, cy - inner }
    };
    HBRUSH br = CreateSolidBrush(col);
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    Polygon(hdc, pts, 8);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void draw_voice_wave(HDC hdc, int x, int cy, int bars, int active) {
    static const int idle_h[7] = { 6, 10, 14, 10, 14, 10, 6 };
    static const int shape[7]  = { 65, 90, 100, 82, 100, 88, 62 };
    static const COLORREF active_cols[7] = {
        RGB(56, 189, 248), RGB(96, 165, 250), RGB(139, 92, 246),
        RGB(192, 132, 252), RGB(244, 114, 182), RGB(167, 139, 250), RGB(96, 165, 250)
    };
    static const COLORREF urgent_cols[7] = {
        RGB(251, 191, 36), RGB(249, 115, 22), RGB(239, 68, 68),
        RGB(248, 113, 113), RGB(239, 68, 68), RGB(249, 115, 22), RGB(251, 191, 36)
    };
    int lvl = active ? sb_voice_get_level() : 0;
    int urg = active ? sb_voice_is_urgent_level() : 0;
    for (int i = 0; i < bars; i++) {
        int h = idle_h[i % 7];
        if (active) {
            int ripple = ((g_voice_tick + i * 3) % 5) - 2; /* -2..+2 subtle motion */
            if (lvl > 4) {
                /* Scale bar height live with real mic RMS energy 0..100 */
                int amp = 6 + (lvl * 20 * shape[i % 7]) / 10000 + ripple;
                if (amp < 6) amp = 6;
                if (amp > 26) amp = 26;
                h = amp;
            } else {
                h = g_voice_speaking ? (10 + ((g_voice_tick + i * 2) % 9)) : (6 + ((g_voice_tick + i) % 5));
            }
        }
        COLORREF c = active ? (urg ? urgent_cols[i % 7] : active_cols[i % 7]) : RGB(62, 76, 104);
        HBRUSH br = CreateSolidBrush(c);
        HPEN pen = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ ob = SelectObject(hdc, br);
        HGDIOBJ op = SelectObject(hdc, pen);
        int bx = x + i * 5;
        RoundRect(hdc, bx, cy - h / 2, bx + 3, cy + h / 2, 2, 2);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br);
        DeleteObject(pen);
    }
}

static void paint_mini_capsule(HDC hdc, int cw, int ch) {
    RECT full = { 0, 0, cw, ch };
    FillRect(hdc, &full, g_mini_bg_brush);

    BOOL is_busy = (InterlockedCompareExchange(&g_busy, 0, 0) != 0);
    BOOL is_reason = (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0);
    COLORREF rim_col = RGB(68, 92, 130);
    if (is_reason) rim_col = COL_AMBER;
    else if (g_done_state == 1) rim_col = COL_EMERALD;
    else if (g_done_state == 2) rim_col = COL_AMBER;
    else if (g_done_state == 3) rim_col = COL_CRIMSON_HOV;
    else if (g_voice_on) rim_col = COL_ROSE;
    else if (is_busy || g_input_focused) rim_col = COL_ACCENT;

    HBRUSH br_bg = CreateSolidBrush(COL_MINI_BG);
    HPEN pen_rim = CreatePen(PS_SOLID, 1, rim_col);
    HGDIOBJ ob = SelectObject(hdc, br_bg);
    HGDIOBJ op = SelectObject(hdc, pen_rim);
    RoundRect(hdc, 0, 0, cw, ch, 16, 16);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_bg);
    DeleteObject(pen_rim);

    int top_row_h = 68;
    /* Cute brand icon + live status dot */
    if (g_icon_hdr) {
        DrawIconEx(hdc, 18, (top_row_h - 26) / 2, g_icon_hdr, 26, 26, 0, NULL, DI_NORMAL);
    }
    COLORREF dot_col = COL_EMERALD;
    if (g_done_state == 1) dot_col = COL_EMERALD;
    else if (g_done_state == 2) dot_col = COL_AMBER;
    else if (g_done_state == 3) dot_col = COL_CRIMSON_HOV;
    else if (g_voice_on) dot_col = COL_ROSE;
    else if (is_busy) dot_col = COL_ACCENT_HOV;
    draw_filled_circle(hdc, 43, (top_row_h / 2) + 9, 4, dot_col);

    /* Tiny animated waveform next to icon when Voice preview is ON */
    if (g_voice_on) {
        draw_voice_wave(hdc, 54, top_row_h / 2, 5, 1);
    }

    /* Inner rounded prompt pill */
    HBRUSH br_inp = CreateSolidBrush(COL_MINI_INPUT);
    HPEN pen_inp = CreatePen(PS_SOLID, 1, g_input_focused ? RGB(96, 165, 250) : RGB(44, 58, 84));
    ob = SelectObject(hdc, br_inp);
    op = SelectObject(hdc, pen_inp);
    RoundRect(hdc, g_rc_composer.left, g_rc_composer.top, g_rc_composer.right, g_rc_composer.bottom, 18, 18);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_inp);
    DeleteObject(pen_inp);

    /* Expanded bottom status/done/voice/reasoning strip */
    if (ch >= 88 && (is_busy || is_reason || g_voice_on || g_done_state != 0)) {
        HPEN dpen = CreatePen(PS_SOLID, 1, RGB(30, 40, 62));
        op = SelectObject(hdc, dpen);
        MoveToEx(hdc, 24, 64, NULL);
        LineTo(hdc, cw - 24, 64);
        SelectObject(hdc, op);
        DeleteObject(dpen);

        int sy = 78;
        COLORREF scol = is_reason ? COL_AMBER
                      : (is_busy ? COL_ACCENT_HOV
                      : (g_done_state == 1 ? COL_EMERALD
                      : (g_done_state == 2 ? COL_AMBER
                      : (g_done_state == 3 ? RGB(248, 113, 113) : COL_ROSE))));
        if (is_reason) draw_reasoning_spark(hdc, 28, sy, 6, COL_AMBER);
        else draw_filled_circle(hdc, 28, sy, 3, scol);

        SetBkMode(hdc, TRANSPARENT);
        SelectObject(hdc, (is_reason || g_done_state || g_voice_speaking) ? g_font_bold : g_font_small);
        SetTextColor(hdc, scol);
        int right_limit = cw - 24;
        if (g_has_tok_badge && g_tok_badge[0]) {
            RECT r_tb = { cw - 196, 68, cw - 18, ch - 5 };
            HBRUSH br_tb = CreateSolidBrush(RGB(22, 32, 52));
            HPEN pen_tb = CreatePen(PS_SOLID, 1, RGB(52, 76, 118));
            HGDIOBJ ob2 = SelectObject(hdc, br_tb);
            HGDIOBJ op2 = SelectObject(hdc, pen_tb);
            RoundRect(hdc, r_tb.left, r_tb.top, r_tb.right, r_tb.bottom, 10, 10);
            SelectObject(hdc, ob2);
            SelectObject(hdc, op2);
            DeleteObject(br_tb);
            DeleteObject(pen_tb);
            SelectObject(hdc, g_font_small);
            SetTextColor(hdc, RGB(147, 197, 253));
            DrawTextW(hdc, g_tok_badge, -1, &r_tb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            right_limit = r_tb.left - 8;
            SelectObject(hdc, (is_reason || g_done_state || g_voice_speaking) ? g_font_bold : g_font_small);
            SetTextColor(hdc, scol);
        }
        RECT rs = { 40, 68, right_limit, ch - 4 };
        wchar_t busy_buf[560];
        const wchar_t *msg = g_status_text;
        if (is_reason) {
            msg = g_reasoning_msg[0] ? g_reasoning_msg : L"High Reasoning active — analyzing fallback...";
        } else if (g_done_state) {
            msg = g_done_msg;
        } else if (g_voice_on && !is_busy) {
            msg = g_voice_live_text[0] ? g_voice_live_text : L"Listening... speak a command";
        } else if (is_busy) {
            if (g_live_model_tag[0]) {
                swprintf_s(busy_buf, 560, L"[%s]  %s", g_live_model_tag, g_status_text);
            } else {
                const ModelItem *ml = NULL; int mc = 0;
                get_models_for_backend(g_cur_backend, &ml, &mc);
                int mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
                const wchar_t *mn = (ml && mi >= 0 && mi < mc) ? ml[mi].short_label : L"Auto";
                swprintf_s(busy_buf, 560, L"[%s/%s]  %s", kBackends[g_cur_backend % 5], mn, g_status_text);
            }
            msg = busy_buf;
        }
        DrawTextW(hdc, msg, -1, &rs, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void paint_window_chrome(HWND hwnd, HDC hdc, int cw, int ch) {
    (void)hwnd;
    if (g_mini_mode) {
        paint_mini_capsule(hdc, cw, ch);
        return;
    }

    RECT full = { 0, 0, cw, ch };
    FillRect(hdc, &full, g_bg_brush);

    /* Header surface */
    RECT hdr = { 0, 0, cw, 58 };
    FillRect(hdc, &hdr, g_header_brush);

    /* Subtle 2px top accent bar (sky-blue -> crimson blade) */
    int split_x = (cw * 7) / 10;
    RECT top_l = { 0, 0, split_x, 2 };
    RECT top_r = { split_x, 0, cw, 2 };
    HBRUSH br_sky = CreateSolidBrush(COL_ACCENT);
    HBRUSH br_crm = CreateSolidBrush(COL_CRIMSON);
    FillRect(hdc, &top_l, br_sky);
    FillRect(hdc, &top_r, br_crm);
    DeleteObject(br_sky);
    DeleteObject(br_crm);

    /* Header bottom 1px divider */
    HPEN div_pen = CreatePen(PS_SOLID, 1, COL_BORDER_SOFT);
    HGDIOBJ old_pen = SelectObject(hdc, div_pen);
    MoveToEx(hdc, 0, 58, NULL);
    LineTo(hdc, cw, 58);
    SelectObject(hdc, old_pen);
    DeleteObject(div_pen);

    /* Brand icon + title + version pill */
    if (g_icon_hdr) {
        DrawIconEx(hdc, 16, 15, g_icon_hdr, 28, 28, 0, NULL, DI_NORMAL);
    }
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, COL_TEXT_HI);
    SelectObject(hdc, g_font_brand);
    RECT r_title = { 52, 13, 180, 44 };
    DrawTextW(hdc, L"SkyBlood", -1, &r_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Version pill badge (shows version + installed commit SHA) */
    wchar_t ver_lbl[64] = {0};
    get_version_badge_w(ver_lbl, 64);
    int ver_w = (wcsstr(ver_lbl, L"\x00B7") != NULL) ? 112 : 58;
    RECT r_ver = { 142, 18, 142 + ver_w, 40 };
    HBRUSH br_ver = CreateSolidBrush(RGB(22, 33, 52));
    HPEN pen_ver = CreatePen(PS_SOLID, 1, RGB(46, 72, 112));
    HGDIOBJ ob = SelectObject(hdc, br_ver);
    HGDIOBJ op = SelectObject(hdc, pen_ver);
    RoundRect(hdc, r_ver.left, r_ver.top, r_ver.right, r_ver.bottom, 10, 10);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_ver);
    DeleteObject(pen_ver);
    SelectObject(hdc, g_font_small);
    SetTextColor(hdc, RGB(96, 165, 250));
    DrawTextW(hdc, ver_lbl, -1, &r_ver, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Live "High Reasoning" spark badge OR "Done / Stopped / Failed" completion pill right beside version */
    int badge_x = r_ver.right + 10;
    BOOL is_reason_hdr = (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0);
    if (is_reason_hdr) {
        RECT r_hr = { badge_x, 16, badge_x + 148, 42 };
        HBRUSH br_hr = CreateSolidBrush(RGB(68, 40, 8));
        HPEN pen_hr = CreatePen(PS_SOLID, 1, COL_AMBER);
        ob = SelectObject(hdc, br_hr);
        op = SelectObject(hdc, pen_hr);
        RoundRect(hdc, r_hr.left, r_hr.top, r_hr.right, r_hr.bottom, 13, 13);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br_hr);
        DeleteObject(pen_hr);
        draw_reasoning_spark(hdc, r_hr.left + 14, (r_hr.top + r_hr.bottom) / 2, 6, COL_AMBER);
        SelectObject(hdc, g_font_bold);
        SetTextColor(hdc, RGB(254, 243, 199));
        RECT r_hrt = { r_hr.left + 24, r_hr.top, r_hr.right - 6, r_hr.bottom };
        DrawTextW(hdc, L"High Reasoning", -1, &r_hrt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (g_done_state != 0) {
        COLORREF dbg = (g_done_state == 1) ? RGB(16, 66, 42) : ((g_done_state == 2) ? RGB(74, 52, 12) : RGB(84, 22, 28));
        COLORREF dbd = (g_done_state == 1) ? COL_EMERALD : ((g_done_state == 2) ? COL_AMBER : RGB(248, 113, 113));
        COLORREF dfg = (g_done_state == 1) ? RGB(209, 250, 229) : ((g_done_state == 2) ? RGB(254, 243, 199) : RGB(254, 226, 226));
        RECT r_done = { badge_x, 17, badge_x + 86, 41 };
        HBRUSH br_d = CreateSolidBrush(dbg);
        HPEN pen_d = CreatePen(PS_SOLID, 1, dbd);
        ob = SelectObject(hdc, br_d);
        op = SelectObject(hdc, pen_d);
        RoundRect(hdc, r_done.left, r_done.top, r_done.right, r_done.bottom, 12, 12);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br_d);
        DeleteObject(pen_d);
        SelectObject(hdc, g_font_bold);
        SetTextColor(hdc, dfg);
        const wchar_t *dlbl = (g_done_state == 1) ? L"\x2713 Done" : ((g_done_state == 2) ? L"\x25A0 Stopped" : L"! Failed");
        DrawTextW(hdc, dlbl, -1, &r_done, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Subtle rounded control bar container (no overlapping text!) */
    HBRUSH br_tb = CreateSolidBrush(RGB(14, 20, 32));
    HPEN pen_tb = CreatePen(PS_SOLID, 1, COL_BORDER_SOFT);
    ob = SelectObject(hdc, br_tb);
    op = SelectObject(hdc, pen_tb);
    RoundRect(hdc, g_rc_toolbar.left, g_rc_toolbar.top, g_rc_toolbar.right, g_rc_toolbar.bottom, 10, 10);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_tb);
    DeleteObject(pen_tb);

    /* Framed console card */
    HBRUSH br_card = CreateSolidBrush(COL_CARD);
    HPEN pen_card = CreatePen(PS_SOLID, 1, COL_BORDER);
    ob = SelectObject(hdc, br_card);
    op = SelectObject(hdc, pen_card);
    RoundRect(hdc, g_rc_log_card.left, g_rc_log_card.top, g_rc_log_card.right, g_rc_log_card.bottom, 10, 10);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_card);
    DeleteObject(pen_card);

    /* Voice Mode section card */
    HBRUSH br_v = CreateSolidBrush(g_voice_on ? RGB(28, 22, 46) : COL_VOICE_CARD);
    HPEN pen_v = CreatePen(PS_SOLID, 1, g_voice_on ? COL_ROSE : RGB(46, 52, 82));
    ob = SelectObject(hdc, br_v);
    op = SelectObject(hdc, pen_v);
    RoundRect(hdc, g_rc_voice_card.left, g_rc_voice_card.top, g_rc_voice_card.right, g_rc_voice_card.bottom, 10, 10);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_v);
    DeleteObject(pen_v);

    int vcy = (g_rc_voice_card.top + g_rc_voice_card.bottom) / 2;
    draw_voice_wave(hdc, g_rc_voice_card.left + 14, vcy, 7, g_voice_on);

    RECT r_vtitle = { g_rc_voice_card.left + 58, g_rc_voice_card.top, g_rc_voice_card.left + 150, g_rc_voice_card.bottom };
    SelectObject(hdc, g_font_bold);
    SetTextColor(hdc, g_voice_on ? RGB(251, 207, 232) : COL_TEXT_HI);
    DrawTextW(hdc, L"Voice Mode", -1, &r_vtitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Subtitle beside clickable Voice Engine selector */
    int eng_cur = resolve_active_voice_engine();
    if (cw >= 860) {
        RECT r_vsub = { g_rc_voice_card.left + 276, g_rc_voice_card.top, g_rc_voice_card.right - 365, g_rc_voice_card.bottom };
        SetTextColor(hdc, sb_voice_is_urgent_level() ? COL_AMBER : (g_voice_speaking ? RGB(244, 180, 214) : COL_TEXT_MUTED));
        const wchar_t *vsub = (eng_cur == 1)
            ? L"Offline Local Whisper (0 tok)  \x00B7  auto-stops on pause"
            : ((eng_cur == 2)
                ? L"Direct Gemini EN/FR voice  \x00B7  Tools -> Install Whisper (0 tok)"
                : L"Windows SAPI + STOP/WAIT barge-in  \x00B7  click pill to switch");
        if (g_voice_on) {
            vsub = g_voice_live_text[0] ? g_voice_live_text
                : (g_voice_smart ? L"Speak now (EN/FR)  \x00B7  auto-stops after 1s pause"
                                 : L"Speak now  \x00B7  yell \"STOP!\" or \"WAIT!\" anytime to halt");
        }
        DrawTextW(hdc, vsub, -1, &r_vsub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    /* Rounded composer card with focus ring */
    HBRUSH br_comp = CreateSolidBrush(COL_COMPOSER);
    HPEN pen_comp = CreatePen(PS_SOLID, g_input_focused ? 2 : 1, g_input_focused ? COL_ACCENT : COL_BORDER);
    ob = SelectObject(hdc, br_comp);
    op = SelectObject(hdc, pen_comp);
    RoundRect(hdc, g_rc_composer.left, g_rc_composer.top, g_rc_composer.right, g_rc_composer.bottom, 10, 10);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br_comp);
    DeleteObject(pen_comp);

    /* Prompt chevron inside composer */
    RECT r_chev = { g_rc_composer.left + 12, g_rc_composer.top - 3, g_rc_composer.left + 28, g_rc_composer.bottom - 3 };
    SelectObject(hdc, g_font_brand);
    SetTextColor(hdc, g_input_focused ? COL_ACCENT_HOV : COL_TEXT_MUTED);
    DrawTextW(hdc, L"\x203A", -1, &r_chev, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Footer bar */
    HPEN fpen = CreatePen(PS_SOLID, 1, COL_BORDER_SOFT);
    op = SelectObject(hdc, fpen);
    MoveToEx(hdc, 0, g_rc_footer.top, NULL);
    LineTo(hdc, cw, g_rc_footer.top);
    SelectObject(hdc, op);
    DeleteObject(fpen);

    BOOL is_busy = (InterlockedCompareExchange(&g_busy, 0, 0) != 0);
    BOOL is_stop = (InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0);
    BOOL is_reason_ft = (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0);
    COLORREF dot_col = is_stop ? COL_CRIMSON : (is_reason_ft ? COL_AMBER : (is_busy ? COL_ACCENT_HOV : (g_voice_on ? COL_ROSE : COL_EMERALD)));
    int fcy = (g_rc_footer.top + g_rc_footer.bottom) / 2;
    if (is_reason_ft) draw_reasoning_spark(hdc, 22, fcy, 6, COL_AMBER);
    else draw_filled_circle(hdc, 22, fcy, 4, dot_col);

    RECT r_st = { 36, g_rc_footer.top, cw - 330, g_rc_footer.bottom };
    SelectObject(hdc, (is_reason_ft || g_done_state) ? g_font_bold : g_font_small);
    if (is_reason_ft) SetTextColor(hdc, COL_AMBER);
    else if (g_done_state == 1) SetTextColor(hdc, COL_EMERALD);
    else if (g_done_state == 2) SetTextColor(hdc, COL_AMBER);
    else if (g_done_state == 3) SetTextColor(hdc, RGB(248, 113, 113));
    else SetTextColor(hdc, COL_TEXT_MUTED);
    const wchar_t *ft_msg = is_reason_ft ? (g_reasoning_msg[0] ? g_reasoning_msg : L"High Reasoning active...") : (g_done_state ? g_done_msg : g_status_text);
    DrawTextW(hdc, ft_msg, -1, &r_st, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    RECT r_keys = { cw - 324, g_rc_footer.top, cw - 18, g_rc_footer.bottom };
    SetTextColor(hdc, RGB(94, 110, 136));
    DrawTextW(hdc, L"Space Pause  \x00B7  Q Stop  \x00B7  K Kill  \x00B7  Ctrl+L Clear", -1, &r_keys, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static LRESULT CALLBACK SkyBloodWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_GETMINMAXINFO: {
            if (!g_mini_mode) {
                MINMAXINFO *mmi = (MINMAXINFO *)lp;
                mmi->ptMinTrackSize.x = 840;
                mmi->ptMinTrackSize.y = 560;
            }
            return 0;
        }
        case WM_NCHITTEST: {
            if (g_mini_mode) {
                LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
                if (hit == HTCLIENT) return HTCAPTION;
                return hit;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_TIMER: {
            if (wp == TIMER_PREPARE) {
                KillTimer(hwnd, TIMER_PREPARE);
                if (!g_busy && GetWindowTextLengthW(g_input) > 0) push_event(EVT_PREPARE);
                return 0;
            }
            if (wp == TIMER_VOICE && g_voice_on) {
                g_voice_tick++;
                if (g_mini_mode) {
                    RECT wr = { 50, 14, 84, 58 };
                    InvalidateRect(hwnd, &wr, FALSE);
                } else {
                    RECT wr = { g_rc_voice_card.left + 10, g_rc_voice_card.top + 6, g_rc_voice_card.left + 56, g_rc_voice_card.bottom - 6 };
                    InvalidateRect(hwnd, &wr, FALSE);
                }
            } else if (wp == TIMER_DONE) {
                KillTimer(hwnd, TIMER_DONE);
                g_done_state = 0;
                g_done_msg[0] = L'\0';
                if (g_mini_mode && InterlockedCompareExchange(&g_busy, 0, 0) == 0) {
                    resize_mini_capsule(0);
                    update_mini_alpha();
                }
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (wp == TIMER_CURSOR) {
                int paused = (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0);
                int gold = (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0);
                if (!sb_cursor_tick(paused, gold) && InterlockedCompareExchange(&g_busy, 0, 0) == 0) {
                    KillTimer(hwnd, TIMER_CURSOR);
                }
            } else if (wp == TIMER_HUD) {
                if (InterlockedCompareExchange(&g_busy, 0, 0) != 0) {
                    const wchar_t *detail = g_status_text;
                    if (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0 && g_reasoning_msg[0]) {
                        detail = g_reasoning_msg;
                    } else if (g_voice_live_text[0]) {
                        detail = g_voice_live_text;
                    }
                    wchar_t hinfo[220];
                    if (g_live_model_tag[0]) {
                        swprintf_s(hinfo, 220, L"[%s]  %.140s", g_live_model_tag, detail);
                    } else {
                        const ModelItem *ml = NULL; int mc = 0;
                        get_models_for_backend(g_cur_backend, &ml, &mc);
                        int mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
                        const wchar_t *mn = (ml && mi >= 0 && mi < mc) ? ml[mi].short_label : L"Auto";
                        swprintf_s(hinfo, 220, L"[%s/%s]  %.160s", kBackends[g_cur_backend % 5], mn, detail);
                    }
                    sb_hud_set_info(hinfo);
                }
                if (!sb_hud_tick()) {
                    KillTimer(hwnd, TIMER_HUD);
                }
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr;
            GetClientRect(hwnd, &cr);
            int cw = cr.right - cr.left;
            int ch = cr.bottom - cr.top;
            if (cw > 0 && ch > 0) {
                HDC mem = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, cw, ch);
                HGDIOBJ obmp = SelectObject(mem, bmp);
                paint_window_chrome(hwnd, mem, cw, ch);
                BitBlt(hdc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
                SelectObject(mem, obmp);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lp;
            if (dis->CtlType == ODT_BUTTON) {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                BOOL pressed = (dis->itemState & ODS_SELECTED) != 0;
                BOOL hovered = (g_hover_btn == dis->hwndItem);
                BOOL is_busy = (InterlockedCompareExchange(&g_busy, 0, 0) != 0);
                int cid = (int)dis->CtlID;
                BOOL is_hdr = (!g_mini_mode && (cid == ID_BACKEND || cid == ID_MODE || cid == ID_NATIVE || cid == ID_PIN || cid == ID_MINI));
                BOOL is_voice_row = (!g_mini_mode && (cid == ID_VOICE_TOGGLE || cid == ID_VOICE_ENGINE || cid == ID_VOICE_TRIGGER || cid == ID_VOICE_TTS));
                BOOL is_primary = (cid == ID_SEND);
                BOOL is_stop = (cid == ID_STOP);
                BOOL is_pin_on = (cid == ID_PIN && InterlockedCompareExchange(&g_pinned, 0, 0) != 0);

                COLORREF bg, border, fg;
                COLORREF dot_col = 0;
                int has_dot = 0;
                wchar_t label[64];
                label[0] = L'\0';

                if (is_primary) {
                    BOOL is_paused = (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0);
                    if (is_paused) {
                        bg = hovered ? RGB(217, 119, 6) : RGB(180, 83, 9);
                        border = COL_AMBER;
                        fg = RGB(255, 251, 235);
                        wcscpy_s(label, 64, L"Resume");
                    } else if (!is_busy && g_done_state == 1) {
                        bg = hovered ? RGB(22, 163, 74) : RGB(21, 128, 61);
                        border = COL_EMERALD;
                        fg = RGB(240, 253, 244);
                        wcscpy_s(label, 64, L"\x2713 Done");
                    } else {
                        bg = is_busy ? RGB(30, 58, 110) : (pressed ? COL_ACCENT_DOWN : (hovered ? COL_ACCENT_HOV : COL_ACCENT));
                        border = is_busy ? RGB(59, 90, 150) : (hovered ? RGB(147, 197, 253) : RGB(96, 165, 250));
                        fg = is_busy ? RGB(180, 198, 224) : RGB(255, 255, 255);
                        wcscpy_s(label, 64, is_busy ? L"..." : L"Run");
                        if (!g_mini_mode && is_busy) wcscpy_s(label, 64, L"Working...");
                    }
                } else if (cid == ID_VISION) {
                    int vm = (int)InterlockedCompareExchange(&g_vision_mode, 0, 0);
                    if (vm < 0 || vm > 2) vm = 0;
                    bg = (vm > 0) ? (hovered ? RGB(48, 36, 86) : RGB(34, 26, 62)) : (pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40)));
                    border = (vm == 2) ? COL_VIOLET : ((vm == 1) ? COL_CYAN : (hovered ? RGB(74, 96, 132) : COL_BORDER_SOFT));
                    fg = (vm > 0) ? RGB(233, 213, 255) : (hovered ? COL_TEXT_HI : COL_TEXT_BODY);
                    has_dot = (vm > 0);
                    dot_col = (vm == 2) ? COL_VIOLET : COL_CYAN;
                    swprintf_s(label, 64, L"%s \x25BE", kVisionModes[vm]);
                } else if (cid == ID_PERSIST) {
                    int p_on = (InterlockedCompareExchange(&g_sb_persistent, 0, 0) != 0);
                    bg = p_on ? (hovered ? RGB(20, 78, 66) : RGB(16, 60, 52))
                              : (pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40)));
                    border = p_on ? COL_EMERALD : (hovered ? RGB(74, 96, 132) : COL_BORDER_SOFT);
                    fg = p_on ? RGB(209, 250, 229) : (hovered ? COL_TEXT_HI : COL_TEXT_BODY);
                    has_dot = p_on;
                    dot_col = COL_EMERALD;
                    wcscpy_s(label, 64, g_mini_mode ? L"\x221E" : (p_on ? L"\x221E Persist: ON" : L"\x221E Persist: Off"));
                } else if (cid == ID_TOOLS) {
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : COL_BTN_BG);
                    border = hovered ? RGB(74, 96, 132) : COL_BORDER;
                    fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                    wcscpy_s(label, 64, L"Tools \x25BE");
                } else if (cid == ID_UPDATE) {
                    int upd = (InterlockedCompareExchange(&g_updating, 0, 0) != 0);
                    bg = upd ? RGB(26, 48, 86) : (pressed ? RGB(18, 52, 86) : (hovered ? RGB(24, 68, 112) : RGB(18, 46, 78)));
                    border = upd ? RGB(56, 189, 248) : (hovered ? RGB(56, 189, 248) : RGB(42, 112, 168));
                    fg = upd ? RGB(186, 230, 253) : (hovered ? RGB(240, 249, 255) : RGB(125, 211, 252));
                    wcscpy_s(label, 64, upd ? L"Updating..." : L"\x21BB Update");
                } else if (cid == ID_NOLOGIN) {
                    int nl_on = (InterlockedCompareExchange(&g_prefer_no_login, 0, 0) != 0);
                    bg = nl_on ? (hovered ? RGB(20, 78, 66) : RGB(16, 60, 52))
                               : (pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40)));
                    border = nl_on ? COL_EMERALD : (hovered ? RGB(74, 96, 132) : COL_BORDER_SOFT);
                    fg = nl_on ? RGB(209, 250, 229) : (hovered ? COL_TEXT_HI : COL_TEXT_BODY);
                    has_dot = nl_on;
                    dot_col = COL_EMERALD;
                    wcscpy_s(label, 64, nl_on ? L"No-Login: ON" : L"No-Login: Off");
                } else if (is_stop) {
                    bg = is_busy ? (pressed ? RGB(185, 28, 28) : (hovered ? COL_CRIMSON_HOV : COL_CRIMSON))
                                 : (pressed ? RGB(110, 26, 36) : (hovered ? RGB(74, 26, 34) : RGB(42, 22, 28)));
                    border = is_busy ? RGB(252, 165, 165) : (hovered ? RGB(248, 113, 113) : RGB(145, 48, 60));
                    fg = is_busy ? RGB(255, 248, 248) : (hovered ? RGB(254, 215, 215) : RGB(244, 168, 178));
                    wcscpy_s(label, 64, is_busy ? L"STOP!" : L"Stop");
                } else if (cid == ID_MINI) {
                    bg = pressed ? RGB(56, 40, 96) : (hovered ? RGB(46, 36, 82) : RGB(30, 26, 56));
                    border = hovered ? COL_VIOLET : RGB(84, 68, 140);
                    fg = RGB(221, 214, 254);
                    wcscpy_s(label, 64, g_mini_mode ? L"\x2922" : L"Mini");
                } else if (cid == ID_MINI_CLOSE) {
                    bg = hovered ? RGB(120, 32, 48) : RGB(26, 30, 46);
                    border = hovered ? RGB(248, 113, 113) : RGB(52, 64, 92);
                    fg = hovered ? RGB(255, 235, 238) : COL_TEXT_MUTED;
                    wcscpy_s(label, 64, L"\x00D7");
                } else if (cid == ID_VOICE_TOGGLE) {
                    if (g_voice_on) {
                        bg = hovered ? RGB(157, 23, 77) : COL_ROSE_DEEP;
                        border = COL_ROSE;
                        fg = RGB(253, 242, 248);
                        has_dot = 1;
                        dot_col = COL_ROSE;
                        wcscpy_s(label, 64, g_mini_mode ? L"On" : L"Listening");
                    } else {
                        bg = pressed ? COL_BTN_DOWN : (hovered ? RGB(44, 38, 74) : RGB(28, 32, 52));
                        border = hovered ? COL_VIOLET : RGB(68, 72, 114);
                        fg = hovered ? COL_TEXT_HI : RGB(216, 206, 246);
                        has_dot = 1;
                        dot_col = COL_VIOLET;
                        wcscpy_s(label, 64, g_mini_mode ? L"Mic" : L"Mic Off");
                    }
                } else if (cid == ID_VOICE_ENGINE) {
                    int eng = resolve_active_voice_engine();
                    bg = (eng == 1) ? (hovered ? RGB(18, 72, 56) : RGB(14, 54, 42))
                       : ((eng == 2) ? (hovered ? RGB(22, 58, 98) : RGB(18, 44, 76))
                                     : (hovered ? RGB(52, 40, 88) : COL_VIOLET_DEEP));
                    border = (eng == 1) ? COL_EMERALD : ((eng == 2) ? RGB(56, 189, 248) : RGB(109, 86, 178));
                    fg = (eng == 1) ? RGB(110, 231, 183) : ((eng == 2) ? RGB(125, 211, 252) : COL_VIOLET);
                    const wchar_t *enm = (eng == 1) ? L"Whisper EN/FR" : ((eng == 2) ? L"Gemini Audio" : L"Windows SAPI");
                    wsprintfW(label, L"%s \x25BE", enm);
                } else if (cid == ID_VOICE_TRIGGER) {
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(26, 31, 50));
                    border = hovered ? RGB(92, 104, 146) : RGB(48, 56, 86);
                    fg = COL_TEXT_BODY;
                    wsprintfW(label, L"%s \x25BE", kVoiceTriggers[g_voice_trigger_idx % 3]);
                } else if (cid == ID_VOICE_TTS) {
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(26, 31, 50));
                    border = hovered ? RGB(92, 104, 146) : RGB(48, 56, 86);
                    fg = (g_voice_tts_idx > 0) ? RGB(196, 181, 253) : COL_TEXT_MUTED;
                    wsprintfW(label, L"%s \x25BE", kVoiceTts[g_voice_tts_idx % 3]);
                } else if (cid == ID_BACKEND) {
                    int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
                    if (b < 0 || b > 4) b = 0;
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : COL_BTN_BG);
                    border = hovered ? RGB(74, 96, 132) : COL_BORDER;
                    fg = COL_TEXT_HI;
                    wsprintfW(label, L"%s \x25BE", kBackends[b]);
                } else if (cid == ID_MODEL) {
                    int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
                    if (b < 0 || b > 4) b = 0;
                    const ModelItem *mlist = NULL;
                    int mcnt = 0;
                    get_models_for_backend(b, &mlist, &mcnt);
                    int mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
                    if (mi < 0 || mi >= mcnt) mi = 0;
                    int has_custom = (b == 2 && g_custom_model[0] != '\0');
                    int is_sel = (mi > 0 || has_custom);
                    bg = (b == 4) ? RGB(22, 26, 36)
                       : (is_sel ? (pressed ? RGB(34, 48, 84) : (hovered ? RGB(32, 46, 78) : RGB(24, 34, 58)))
                                 : (pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : (g_mini_mode ? RGB(26, 32, 50) : COL_BTN_BG))));
                    border = (b == 4) ? COL_BORDER_SOFT
                           : (is_sel ? COL_CYAN : (hovered ? RGB(74, 96, 132) : (g_mini_mode ? RGB(52, 66, 98) : COL_BORDER)));
                    fg = (b == 4) ? COL_TEXT_MUTED : (is_sel ? RGB(224, 242, 254) : COL_TEXT_HI);
                    has_dot = (is_sel && b != 4 && !g_mini_mode);
                    dot_col = (b == 3) ? COL_AMBER : ((b == 2) ? COL_EMERALD : COL_CYAN);
                    if (has_custom) {
                        wchar_t wcm[64] = {0};
                        MultiByteToWideChar(CP_UTF8, 0, g_custom_model, -1, wcm, 64);
                        swprintf_s(label, 64, L"%.22s \x25BE", wcm);
                    } else {
                        swprintf_s(label, 64, L"%s \x25BE", g_mini_mode ? mlist[mi].short_label : mlist[mi].label);
                    }
                } else if (cid == ID_MODE) {
                    int m = (int)InterlockedCompareExchange(&g_cur_mode, 0, 0);
                    if (m < 0 || m > 2) m = 0;
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : COL_BTN_BG);
                    border = hovered ? RGB(74, 96, 132) : COL_BORDER;
                    fg = COL_TEXT_HI;
                    has_dot = 1;
                    dot_col = (m == 2) ? COL_EMERALD : ((m == 1) ? COL_AMBER : COL_CYAN);
                    wsprintfW(label, L"%s \x25BE", kModes[m]);
                } else if (cid == ID_NATIVE) {
                    int n = (int)InterlockedCompareExchange(&g_cur_native, 0, 0);
                    if (n < 0 || n > 1) n = 0;
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : COL_BTN_BG);
                    border = hovered ? RGB(74, 96, 132) : COL_BORDER;
                    fg = COL_TEXT_HI;
                    has_dot = 1;
                    dot_col = n ? COL_ACCENT_HOV : COL_TEXT_MUTED;
                    wsprintfW(label, L"%s \x25BE", n ? L"Native" : L"Sim");
                } else if (cid == ID_GHOST) {
                    int gh = sb_win_ghost_active();
                    if (gh) {
                        bg = hovered ? RGB(26, 62, 114) : RGB(18, 46, 92);
                        border = COL_CYAN;
                        fg = RGB(224, 242, 254);
                        has_dot = 1;
                        dot_col = COL_CYAN;
                        wcscpy_s(label, 64, L"Ghost: ON");
                    } else {
                        bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40));
                        border = hovered ? COL_CYAN : COL_BORDER_SOFT;
                        fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                        wcscpy_s(label, 64, L"Ghost");
                    }
                } else if (cid == ID_RECORD) {
                    int rec_on = sb_win_record_is_active();
                    if (rec_on) {
                        int n = sb_win_record_step_count();
                        bg = hovered ? COL_CRIMSON_HOV : COL_CRIMSON;
                        border = RGB(252, 165, 165);
                        fg = RGB(255, 248, 248);
                        has_dot = 1;
                        dot_col = RGB(255, 255, 255);
                        swprintf_s(label, 64, L"Rec (%d)", n);
                    } else {
                        bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40));
                        border = hovered ? RGB(248, 113, 113) : COL_BORDER_SOFT;
                        fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                        wcscpy_s(label, 64, L"\x25CF Record");
                    }
                } else if (cid == ID_LOCK) {
                    int lk = sb_win_is_locked();
                    if (lk) {
                        bg = hovered ? RGB(108, 66, 12) : RGB(84, 50, 10);
                        border = COL_AMBER;
                        fg = RGB(254, 243, 199);
                        has_dot = 1;
                        dot_col = COL_AMBER;
                        uint8_t tb[64];
                        uint64_t tn = sb_win_locked_title(tb, sizeof(tb) - 1);
                        if (tn > 0) {
                            tb[tn] = '\0';
                            wchar_t wt[64] = {0};
                            MultiByteToWideChar(CP_UTF8, 0, (const char *)tb, -1, wt, 64);
                            swprintf_s(label, 64, L"Lock: %.9s", wt);
                        } else {
                            wcscpy_s(label, 64, L"Locked");
                        }
                    } else {
                        bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40));
                        border = hovered ? RGB(74, 96, 132) : COL_BORDER_SOFT;
                        fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                        wcscpy_s(label, 64, L"Lock Target");
                    }
                } else if (cid == ID_PHONE) {
                    if (g_phone_on) {
                        bg = hovered ? RGB(14, 92, 118) : RGB(12, 74, 96);
                        border = COL_CYAN;
                        fg = RGB(224, 242, 254);
                        has_dot = 1;
                        dot_col = COL_CYAN;
                        wcscpy_s(label, 64, g_mini_mode ? L"Ph" : L"Phone");
                    } else {
                        bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : (g_mini_mode ? RGB(26, 32, 50) : RGB(20, 27, 40)));
                        border = hovered ? RGB(74, 96, 132) : (g_mini_mode ? RGB(52, 66, 98) : COL_BORDER_SOFT);
                        fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                        wcscpy_s(label, 64, L"Phone");
                    }
                } else if (is_pin_on) {
                    bg = hovered ? RGB(26, 102, 56) : RGB(20, 83, 45);
                    border = COL_EMERALD;
                    fg = RGB(220, 252, 231);
                    wcscpy_s(label, 64, L"Pinned");
                } else {
                    bg = pressed ? COL_BTN_DOWN : (hovered ? COL_BTN_HOV : RGB(20, 27, 40));
                    border = hovered ? RGB(74, 96, 132) : COL_BORDER_SOFT;
                    fg = hovered ? COL_TEXT_HI : COL_TEXT_BODY;
                    GetWindowTextW(dis->hwndItem, label, 64);
                }

                HBRUSH parent_br = g_bg_brush;
                int free_parent_br = 0;
                if (g_mini_mode) parent_br = g_mini_bg_brush;
                else if (is_hdr) parent_br = g_header_brush;
                else if (is_voice_row) {
                    if (g_voice_on) {
                        parent_br = CreateSolidBrush(RGB(28, 22, 46));
                        free_parent_br = 1;
                    } else {
                        parent_br = g_voice_brush;
                    }
                }
                FillRect(hdc, &rc, parent_br);
                if (free_parent_br) DeleteObject(parent_br);

                HBRUSH br = CreateSolidBrush(bg);
                HPEN pen = CreatePen(PS_SOLID, 1, border);
                HGDIOBJ old_br = SelectObject(hdc, br);
                HGDIOBJ old_pen = SelectObject(hdc, pen);
                int rad = g_mini_mode ? 16 : ((is_primary || is_stop) ? 10 : 8);
                RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
                SelectObject(hdc, old_br);
                SelectObject(hdc, old_pen);
                DeleteObject(br);
                DeleteObject(pen);

                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, fg);
                SelectObject(hdc, (is_primary || is_stop || is_pin_on || cid == ID_MINI || (cid == ID_VOICE_TOGGLE && g_voice_on)) ? g_font_bold : g_font_ui);

                if (has_dot) {
                    int cy = (rc.top + rc.bottom) / 2;
                    draw_filled_circle(hdc, rc.left + 11, cy, 3, dot_col);
                    RECT tr = rc;
                    tr.left += 15;
                    DrawTextW(hdc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else {
                    DrawTextW(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
                return TRUE;
            }
            return FALSE;
        }
        case WM_SIZE:
            layout_controls(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wp;
            HWND ctl = (HWND)lp;
            if (ctl == g_input) {
                SetTextColor(hdc, COL_TEXT_HI);
                SetBkColor(hdc, g_mini_mode ? COL_MINI_INPUT : COL_COMPOSER);
                return (LRESULT)(g_mini_mode ? g_mini_input_brush : g_composer_brush);
            }
            if (ctl == g_log) {
                SetTextColor(hdc, COL_TEXT_BODY);
                SetBkColor(hdc, COL_CARD);
                return (LRESULT)g_card_brush;
            }
            SetTextColor(hdc, COL_TEXT_MUTED);
            SetBkColor(hdc, COL_BG);
            return (LRESULT)g_bg_brush;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_HOTKEY: {
            if (wp == HOTKEY_SUMMON) {
                if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOW);
                if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
                if (g_input) SetFocus(g_input);
            } else if (wp == HOTKEY_VOICE) {
                if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOW);
                set_voice_preview(!g_voice_on);
                sb_sound_play(g_voice_on ? SB_SND_MIC_ON : SB_SND_MIC_OFF);
            } else if (wp == HOTKEY_ESTOP) {
                InterlockedExchange(&g_sb_stop_flag, 1);
                cancel_pause_wait();
                sb_gui_answer_remote_confirm(0);
                EnterCriticalSection(&g_cs);
                g_done_state = 2;
                wcscpy_s(g_done_msg, 256, L"\x25A0 Emergency Stop triggered (Ctrl+Shift+X)");
                wcscpy_s(g_status_text, 512, L"Emergency Stop triggered — halting active actions...");
                LeaveCriticalSection(&g_cs);
                SetTimer(hwnd, TIMER_DONE, 5500, NULL);
                if (g_mini_mode) {
                    resize_mini_capsule(1);
                    update_mini_alpha();
                } else if (IsIconic(hwnd)) {
                    g_auto_minimized = 0;
                    ShowWindow(hwnd, SW_RESTORE);
                }
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                sb_voice_speak_stop();
                sb_sound_play(SB_SND_STOP);
            }
            return 0;
        }
        case WM_SB_TOGGLE_MINI:
            apply_mini_mode(wp ? 1 : !g_mini_mode);
            return 0;
        case WM_SB_TOGGLE_VOICE:
            set_voice_preview(wp ? 1 : !g_voice_on);
            return 0;
        case WM_SB_TOGGLE_PHONE:
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ID_PHONE, BN_CLICKED), 0);
            return 0;
        case WM_SB_TRAY: {
            UINT ev = (UINT)lp;
            if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) {
                if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
                    ShowWindow(hwnd, SW_RESTORE);
                    ShowWindow(hwnd, SW_SHOW);
                    SetForegroundWindow(hwnd);
                    if (g_input) SetFocus(g_input);
                } else {
                    SetForegroundWindow(hwnd);
                    if (g_input) SetFocus(g_input);
                }
            } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                show_tray_menu(hwnd);
            }
            return 0;
        }
        case WM_SB_SET_UI_PREFS: {
            int bits = (int)wp;
            int want_mini = bits & 1;
            int want_pin = (bits >> 1) & 1;
            int want_vtrig = (bits >> 2) & 3;
            int want_vtts = (bits >> 4) & 3;
            int want_vis = (bits >> 6) & 3;
            int want_pers = (bits >> 8) & 1;
            int want_nl = (bits >> 9) & 1;
            if (want_vtrig <= 2) g_voice_trigger_idx = want_vtrig;
            if (want_vtts <= 2) g_voice_tts_idx = want_vtts;
            if (want_vis <= 2) InterlockedExchange(&g_vision_mode, want_vis);
            InterlockedExchange(&g_sb_persistent, want_pers);
            InterlockedExchange(&g_prefer_no_login, want_nl);
            InterlockedExchange(&g_pinned, want_pin);
            if (!want_mini && want_pin) {
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            }
            if (want_mini && !g_mini_mode) apply_mini_mode(1);
            if (g_pin) InvalidateRect(g_pin, NULL, FALSE);
            if (g_voice_trigger) InvalidateRect(g_voice_trigger, NULL, FALSE);
            if (g_voice_tts) InvalidateRect(g_voice_tts, NULL, FALSE);
            if (g_vision) InvalidateRect(g_vision, NULL, FALSE);
            if (g_persist) InvalidateRect(g_persist, NULL, FALSE);
            if (g_nologin) InvalidateRect(g_nologin, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        case WM_SB_HUD_CMD: {
            int hcmd = (int)wp;
            if (hcmd == HUD_CMD_TOGGLE_PAUSE) {
                /* Ignore queued/stray Space presses when idle or already stopped! */
                if (InterlockedCompareExchange(&g_busy, 0, 0) == 0 ||
                    InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0) {
                    return 0;
                }
                LONG was_paused = InterlockedCompareExchange(&g_sb_pause_flag, 0, 0);
                if (was_paused) {
                    sb_gui_resume_pause();
                    EnterCriticalSection(&g_cs);
                    g_done_state = 0;
                    g_done_msg[0] = L'\0';
                    wcscpy_s(g_status_text, 512, L"Resumed [Space]");
                    LeaveCriticalSection(&g_cs);
                    sb_sound_play(SB_SND_MIC_ON);
                } else {
                    InterlockedExchange(&g_sb_auto_pause_reason, 0);
                    InterlockedExchange(&g_sb_pause_flag, 1);
                    EnterCriticalSection(&g_cs);
                    g_done_state = 2;
                    wcscpy_s(g_done_msg, 256, L"\x23F8 Paused [Space to resume | Q stop move | K kill]");
                    wcscpy_s(g_status_text, 512, g_done_msg);
                    LeaveCriticalSection(&g_cs);
                    sb_sound_play(SB_SND_WAIT);
                }
                sb_hud_tick();
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (hcmd == HUD_CMD_AUTO_PAUSE) {
                int reason = (int)lp;
                const wchar_t *why = (reason == 1) ? L"you clicked"
                                   : ((reason == 2) ? L"you typed"
                                                    : L"you switched windows");
                EnterCriticalSection(&g_cs);
                g_done_state = 2;
                swprintf_s(g_done_msg, 256, L"\x23F8 Paused — %s ([Space] Resume)", why);
                wcscpy_s(g_status_text, 512, g_done_msg);
                LeaveCriticalSection(&g_cs);
                if (g_mini_mode) { resize_mini_capsule(1); update_mini_alpha(); }
                sb_hud_tick();
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                sb_sound_play(SB_SND_WAIT);
            } else if (hcmd == HUD_CMD_SOFT_STOP) {
                InterlockedExchange(&g_sb_soft_stop_flag, 1);
                if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
                    InterlockedExchange(&g_sb_stop_flag, 1);
                    cancel_pause_wait();
                }
                EnterCriticalSection(&g_cs);
                wcscpy_s(g_status_text, 512, L"Stopping after current macro move [Q]...");
                LeaveCriticalSection(&g_cs);
                sb_hud_show_toast(L"\x25A0 STOPPING AFTER CURRENT MOVE [Q]", 1);
                sb_hud_tick();
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (hcmd == HUD_CMD_HARD_KILL || hcmd == HUD_CMD_MOUSE_STOP) {
                InterlockedExchange(&g_sb_stop_flag, 1);
                cancel_pause_wait();
                sb_gui_answer_remote_confirm(0);
                const wchar_t *msg = (hcmd == HUD_CMD_MOUSE_STOP)
                    ? L"\x25A0 Stopped — manual mouse move (>100px)"
                    : L"\x25A0 Killed immediately [K]";
                EnterCriticalSection(&g_cs);
                g_done_state = 2;
                wcscpy_s(g_done_msg, 256, msg);
                wcscpy_s(g_status_text, 512, msg);
                LeaveCriticalSection(&g_cs);
                SetTimer(hwnd, TIMER_DONE, 5500, NULL);
                sb_hud_show_toast(msg, (hcmd == HUD_CMD_MOUSE_STOP) ? 1 : 2);
                SetTimer(hwnd, TIMER_HUD, 60, NULL);
                if (g_mini_mode) { resize_mini_capsule(1); update_mini_alpha(); }
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                sb_voice_speak_stop();
                sb_sound_play(SB_SND_STOP);
            }
            return 0;
        }
        case WM_SB_VOICE_WAIT: {
            wchar_t *wtext = (wchar_t *)lp;
            EnterCriticalSection(&g_cs);
            g_done_state = 2;
            if (wp == 1 && wtext && wtext[0]) {
                /* Human handoff pause (credentials / robot check): display exact instruction cleanly */
                swprintf_s(g_done_msg, 256, L"\x23F8 Human Needed: %.190s", wtext);
                swprintf_s(g_voice_live_text, 256, L"Paused for you — say \"resume\" or \"done\" when ready");
            } else if (wtext && wtext[0]) {
                swprintf_s(g_done_msg, 256, L"\x23F8 Paused (\"%.40s\") — speak/type redirection, or Resume", wtext);
                swprintf_s(g_voice_live_text, 256, L"Paused — say redirection or \"resume\"...");
            } else {
                wcscpy_s(g_done_msg, 256, L"\x23F8 Paused — speak/type redirection, or click Resume");
            }
            wcscpy_s(g_status_text, 512, g_done_msg);
            LeaveCriticalSection(&g_cs);
            if (wtext) free(wtext);
            if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, wp == 1 ? SW_SHOWNOACTIVATE : SW_SHOW);
            if (g_mini_mode) {
                resize_mini_capsule(1);
                update_mini_alpha();
            } else if (IsIconic(hwnd)) {
                g_auto_minimized = 0;
                ShowWindow(hwnd, wp == 1 ? SW_SHOWNOACTIVATE : SW_RESTORE);
            }
            if (g_send) InvalidateRect(g_send, NULL, FALSE);
            if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            sb_sound_play(SB_SND_WAIT);
            if (g_voice_tts_idx == 2) {
                sb_voice_speak_async((wp == 1 && g_done_msg[0]) ? g_done_msg : L"Paused. Tell me what to change, or say resume.");
            } else if (g_voice_tts_idx == 1) {
                sb_voice_speak_async(L"Paused");
            }
            return 0;
        }
        case WM_SB_SPEAK: {
            wchar_t *wtext = (wchar_t *)lp;
            if (wtext) {
                if (g_voice_tts_idx == 2 && wtext[0]) {
                    sb_voice_speak_async(wtext);
                }
                free(wtext);
            }
            return 0;
        }
        case WM_SB_DONE: {
            wchar_t *wtext = (wchar_t *)lp;
            EnterCriticalSection(&g_cs);
            g_done_state = (int)wp;
            if (wtext) {
                wcsncpy_s(g_done_msg, 256, wtext, _TRUNCATE);
                free(wtext);
            } else {
                wcscpy_s(g_done_msg, 256, L"\x2713 Done");
            }
            LeaveCriticalSection(&g_cs);
            SetTimer(hwnd, TIMER_DONE, 5500, NULL);
            /* Auto-disarm Push-to-Talk Stop-Guard once the voice-launched run finishes */
            if (g_voice_ptt_guard && g_voice_on) {
                g_voice_ptt_guard = 0;
                set_voice_preview(0);
            }
            if (g_mini_mode) {
                resize_mini_capsule(1);
                update_mini_alpha();
            }
            if (g_send) InvalidateRect(g_send, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            /* Synthesized crystal completion chime + optional SAPI TTS + gentle taskbar flash when unfocused */
            sb_sound_play((g_done_state == 1) ? SB_SND_DONE : ((g_done_state == 2) ? SB_SND_STOP : SB_SND_ERROR));
            if (g_done_state == 3) {
                sb_cursor_set_state(3);
                sb_cursor_set_active(0, 0);
                SetTimer(hwnd, TIMER_CURSOR, 16, NULL);
            }
            if (g_voice_tts_idx == 1) {
                sb_voice_speak_async((g_done_state == 1) ? L"Done" : ((g_done_state == 2) ? L"Stopped" : L"Failed"));
            } else if (g_voice_tts_idx == 2) {
                /* Speak ONLY the natural human summary (skip "✓ Done (2.1s) — " prefix) */
                const wchar_t *dash = wcsstr(g_done_msg, L"\x2014 ");
                sb_voice_speak_async(dash ? (dash + 2) : g_done_msg);
            }
            if (GetForegroundWindow() != hwnd) {
                FLASHWINFO fi;
                memset(&fi, 0, sizeof(fi));
                fi.cbSize = sizeof(fi);
                fi.hwnd = hwnd;
                fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
                fi.uCount = 2;
                FlashWindowEx(&fi);
            }
            return 0;
        }
        case WM_SB_VOICE_SPEAKING: {
            g_voice_speaking = wp ? 1 : 0;
            if (!wp) g_voice_spec_opened = 0;
            if (g_mini_mode) InvalidateRect(hwnd, NULL, FALSE);
            else InvalidateRect(hwnd, &g_rc_voice_card, FALSE);
            return 0;
        }
        case WM_SB_VOICE_PARTIAL: {
            wchar_t *wtext = (wchar_t *)lp;
            if (wtext) {
                maybe_speculative_voice_preopen(wtext);
                swprintf_s(g_voice_live_text, 256, wp ? L"[!] \"%.155s\"" : L"\"%.160s\"", wtext);
                free(wtext);
                if (g_mini_mode) InvalidateRect(hwnd, NULL, FALSE);
                else InvalidateRect(hwnd, &g_rc_voice_card, FALSE);
            }
            return 0;
        }
        case WM_SB_VOICE_URGENT_STOP: {
            wchar_t *wtext = (wchar_t *)lp;
            InterlockedExchange(&g_sb_stop_flag, 1);
            cancel_pause_wait();
            sb_gui_answer_remote_confirm(0);
            g_voice_speaking = 0;
            const wchar_t *tag = (wp == 3) ? L"Acoustic Reflex" : ((wp == 2) ? L"Raised Voice" : L"Fast-Track");
            EnterCriticalSection(&g_cs);
            g_done_state = 2;
            if (wtext && wtext[0]) {
                swprintf_s(g_done_msg, 256, L"\x25A0 Voice Stop [%s]: \"%.100s\"", tag, wtext);
                swprintf_s(g_voice_live_text, 256, L"Halted [%s]: \"%.110s\"", tag, wtext);
            } else {
                swprintf_s(g_done_msg, 256, L"\x25A0 Voice Stop [%s]", tag);
            }
            wcscpy_s(g_status_text, 512, g_done_msg);
            LeaveCriticalSection(&g_cs);
            if (wtext) free(wtext);
            SetTimer(hwnd, TIMER_DONE, 5500, NULL);
            if (g_mini_mode) {
                resize_mini_capsule(1);
                update_mini_alpha();
            } else if (IsIconic(hwnd)) {
                g_auto_minimized = 0;
                ShowWindow(hwnd, SW_RESTORE);
            }
            if (g_send) InvalidateRect(g_send, NULL, FALSE);
            if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            sb_sound_play(SB_SND_STOP);
            return 0;
        }
        case WM_SB_VOICE_FINAL: {
            wchar_t *wtext = (wchar_t *)lp;
            g_voice_spec_opened = 0;
            if (wtext) {
                g_voice_speaking = 0;
                swprintf_s(g_voice_live_text, 256, L"Heard: %.160s", wtext);
                handle_voice_final_phrase(hwnd, wtext);
                free(wtext);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_SB_VOICE_ERR: {
            wchar_t *wtext = (wchar_t *)lp;
            g_voice_on = 0;
            g_voice_speaking = 0;
            g_voice_live_text[0] = L'\0';
            KillTimer(hwnd, TIMER_VOICE);
            if (wtext) {
                wcsncpy_s(g_status_text, 512, wtext, _TRUNCATE);
                free(wtext);
            }
            if (g_mini_mode) resize_mini_capsule((InterlockedCompareExchange(&g_busy, 0, 0) != 0 || g_done_state != 0) ? 1 : 0);
            if (g_voice_toggle) InvalidateRect(g_voice_toggle, NULL, FALSE);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == ID_INPUT && code == EN_CHANGE && !g_busy) {
                SetTimer(hwnd, TIMER_PREPARE, 350, NULL);
            }
            if (id >= MENU_BACKEND_BASE && id < MENU_BACKEND_BASE + 5) {
                int old_b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
                int new_b = id - MENU_BACKEND_BASE;
                if (old_b >= 0 && old_b < 5) {
                    g_cur_model_by_backend[old_b] = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
                }
                InterlockedExchange(&g_cur_backend, new_b);
                const ModelItem *mlist = NULL;
                int mcnt = 0;
                get_models_for_backend(new_b, &mlist, &mcnt);
                int next_mi = (new_b >= 0 && new_b < 5) ? g_cur_model_by_backend[new_b] : 0;
                if (next_mi < 0 || next_mi >= mcnt) next_mi = 0;
                InterlockedExchange(&g_cur_model, next_mi);
                EnterCriticalSection(&g_cs);
                g_custom_model[0] = '\0';
                swprintf_s(g_status_text, 512, L"Provider: %s \x00B7 Model: %s", kBackends[new_b], mlist[next_mi].label);
                LeaveCriticalSection(&g_cs);
                if (g_backend) InvalidateRect(g_backend, NULL, FALSE);
                if (g_model) InvalidateRect(g_model, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id >= MENU_MODE_BASE && id < MENU_MODE_BASE + 3) {
                InterlockedExchange(&g_cur_mode, id - MENU_MODE_BASE);
                if (g_mode) InvalidateRect(g_mode, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id >= MENU_NATIVE_BASE && id < MENU_NATIVE_BASE + 2) {
                InterlockedExchange(&g_cur_native, id - MENU_NATIVE_BASE);
                if (g_native) InvalidateRect(g_native, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id >= MENU_VENG_BASE && id < MENU_VENG_BASE + 4) {
                int sel = id - MENU_VENG_BASE;
                if (sel == 1 && !sb_voice_has_whisper()) {
                    start_whisper_install();
                }
                g_voice_engine_idx = sel;
                if (g_voice_on) set_voice_preview(0);
                if (g_voice_engine) InvalidateRect(g_voice_engine, NULL, FALSE);
                InvalidateRect(hwnd, &g_rc_voice_card, FALSE);
                return 0;
            }
            if (id >= MENU_VTRIG_BASE && id < MENU_VTRIG_BASE + 3) {
                g_voice_trigger_idx = id - MENU_VTRIG_BASE;
                if (g_voice_trigger) InvalidateRect(g_voice_trigger, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id >= MENU_VTTS_BASE && id < MENU_VTTS_BASE + 3) {
                g_voice_tts_idx = id - MENU_VTTS_BASE;
                if (g_voice_tts) InvalidateRect(g_voice_tts, NULL, FALSE);
                push_event(EVT_CHANGED);
                if (g_voice_tts_idx == 2) sb_voice_speak_async(L"Voice narration on. I'll share my thinking when needed.");
                else if (g_voice_tts_idx == 1) sb_voice_speak_async(L"Brief voice cues on.");
                else sb_voice_speak_stop();
                return 0;
            }
            if (id >= MENU_VISION_BASE && id < MENU_VISION_BASE + 3) {
                InterlockedExchange(&g_vision_mode, id - MENU_VISION_BASE);
                if (g_vision) InvalidateRect(g_vision, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == MENU_CODEX_AUTO) {
                InterlockedExchange(&g_cur_model, 0);
                g_cur_model_by_backend[2] = 0;
                EnterCriticalSection(&g_cs);
                g_custom_model[0] = '\0';
                wcscpy_s(g_status_text, 512, L"Model switched to Auto (codex)");
                LeaveCriticalSection(&g_cs);
                if (g_model) InvalidateRect(g_model, NULL, FALSE);
                InvalidateRect(hwnd, &g_rc_footer, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id >= MENU_CODEX_BASE && id < MENU_CODEX_BASE + 168) {
                int rel = id - MENU_CODEX_BASE;
                int mi = rel / 6;
                int ei = rel % 6;
                static const char *kEffSuf2[6] = {
                    ":low", ":low:fast", ":medium", ":medium:fast", ":high", ":high:fast"
                };
                if (mi >= 0 && mi < g_codex_dyn_cnt) {
                    EnterCriticalSection(&g_cs);
                    snprintf(g_custom_model, sizeof(g_custom_model), "%s%s", g_codex_dyn[mi].slug, kEffSuf2[ei]);
                    wchar_t wm[96] = {0};
                    MultiByteToWideChar(CP_UTF8, 0, g_custom_model, -1, wm, 96);
                    swprintf_s(g_status_text, 512, L"Model switched to %s (codex)", wm);
                    LeaveCriticalSection(&g_cs);
                    if (g_model) InvalidateRect(g_model, NULL, FALSE);
                    InvalidateRect(hwnd, &g_rc_footer, FALSE);
                    push_event(EVT_CHANGED);
                }
                return 0;
            }
            if (id >= MENU_MODEL_BASE && id < MENU_MODEL_BASE + 32) {
                int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
                if (b < 0 || b > 4) b = 0;
                const ModelItem *mlist = NULL;
                int mcnt = 0;
                get_models_for_backend(b, &mlist, &mcnt);
                int mi = id - MENU_MODEL_BASE;
                if (mi >= 0 && mi < mcnt) {
                    InterlockedExchange(&g_cur_model, mi);
                    g_cur_model_by_backend[b] = mi;
                    EnterCriticalSection(&g_cs);
                    g_custom_model[0] = '\0';
                    swprintf_s(g_status_text, 512, L"Model switched to %s (%s)", mlist[mi].label, kBackends[b]);
                    LeaveCriticalSection(&g_cs);
                    if (g_model) InvalidateRect(g_model, NULL, FALSE);
                    InvalidateRect(hwnd, NULL, FALSE);
                    push_event(EVT_CHANGED);
                }
                return 0;
            }
            if (id >= MENU_TOOLS_BASE && id < MENU_TOOLS_BASE + 8) {
                int ti = id - MENU_TOOLS_BASE;
                if (ti == 0) push_event(EVT_DOCTOR);
                else if (ti == 1) push_event(EVT_INSPECT);
                else if (ti == 2) push_event(EVT_HINTS);
                else if (ti == 3) push_event(EVT_DEMO);
                else if (ti == 4) push_event(EVT_CAPTURE);
                else if (ti == 5) push_event(EVT_OCR);
                else if (ti == 6) start_github_update();
                else if (ti == 7) start_whisper_install();
                return 0;
            }
            if (id == MENU_TRAY_SHOW) {
                ShowWindow(hwnd, SW_RESTORE);
                ShowWindow(hwnd, SW_SHOW);
                SetForegroundWindow(hwnd);
                if (g_input) SetFocus(g_input);
                return 0;
            }
            if (id == MENU_TRAY_MINI) {
                ShowWindow(hwnd, SW_SHOW);
                apply_mini_mode(!g_mini_mode);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == MENU_TRAY_MIC) {
                set_voice_preview(!g_voice_on);
                return 0;
            }
            if (id == MENU_TRAY_TTS) {
                g_voice_tts_idx = (g_voice_tts_idx == 2) ? 0 : 2;
                if (g_voice_tts) InvalidateRect(g_voice_tts, NULL, FALSE);
                push_event(EVT_CHANGED);
                if (g_voice_tts_idx == 2) sb_voice_speak_async(L"Voice narration enabled.");
                else sb_voice_speak_stop();
                return 0;
            }
            if (id == MENU_TRAY_PHONE) {
                PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ID_PHONE, BN_CLICKED), 0);
                return 0;
            }
            if (id == MENU_TRAY_STOP) {
                PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ID_STOP, BN_CLICKED), 0);
                return 0;
            }
            if (id == MENU_TRAY_QUIT) {
                g_allow_quit = 1;
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (id == ID_VISION && code == BN_CLICKED) {
                show_selector_menu(g_vision, kVisionModes, 3, (int)InterlockedCompareExchange(&g_vision_mode, 0, 0), MENU_VISION_BASE);
                return 0;
            }
            if (id == ID_PERSIST && code == BN_CLICKED) {
                LONG next = (InterlockedCompareExchange(&g_sb_persistent, 0, 0) == 0) ? 1 : 0;
                InterlockedExchange(&g_sb_persistent, next);
                EnterCriticalSection(&g_cs);
                wcscpy_s(g_status_text, 512, next
                    ? L"\x221E Persistent Mode ON — keeps working until turned off (Space=Pause, Q=Stop move, K=Kill, Esc=Stop)"
                    : L"Persistent Mode OFF — single-goal mode");
                LeaveCriticalSection(&g_cs);
                if (g_persist) InvalidateRect(g_persist, NULL, FALSE);
                sb_hud_tick();
                InvalidateRect(hwnd, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == ID_NOLOGIN && code == BN_CLICKED) {
                LONG next = (InterlockedCompareExchange(&g_prefer_no_login, 0, 0) == 0) ? 1 : 0;
                InterlockedExchange(&g_prefer_no_login, next);
                EnterCriticalSection(&g_cs);
                wcscpy_s(g_status_text, 512, next
                    ? L"No-Login Favoritism ON — prefers free no-signup websites when picking a site"
                    : L"No-Login Favoritism OFF — allows any site (will pause for login if needed)");
                LeaveCriticalSection(&g_cs);
                if (g_nologin) InvalidateRect(g_nologin, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == ID_BACKEND && code == BN_CLICKED) {
                show_selector_menu(g_backend, kBackends, 5, (int)InterlockedCompareExchange(&g_cur_backend, 0, 0), MENU_BACKEND_BASE);
                return 0;
            }
            if (id == ID_MODEL && code == BN_CLICKED) {
                int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
                if (b < 0 || b > 4) b = 0;
                if (b == 2) {
                    show_codex_model_menu(g_model);
                    return 0;
                }
                const ModelItem *mlist = NULL;
                int mcnt = 0;
                get_models_for_backend(b, &mlist, &mcnt);
                const wchar_t *labels[32];
                if (mcnt > 32) mcnt = 32;
                for (int i = 0; i < mcnt; i++) labels[i] = mlist[i].label;
                int cur_mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
                if (cur_mi < 0 || cur_mi >= mcnt) cur_mi = 0;
                show_selector_menu(g_model, labels, mcnt, cur_mi, MENU_MODEL_BASE);
                return 0;
            }
            if (id == ID_MODE && code == BN_CLICKED) {
                show_selector_menu(g_mode, kModes, 3, (int)InterlockedCompareExchange(&g_cur_mode, 0, 0), MENU_MODE_BASE);
                return 0;
            }
            if (id == ID_NATIVE && code == BN_CLICKED) {
                show_selector_menu(g_native, kTargets, 2, (int)InterlockedCompareExchange(&g_cur_native, 0, 0), MENU_NATIVE_BASE);
                return 0;
            }
            if (id == ID_VOICE_ENGINE && code == BN_CLICKED) {
                show_selector_menu(g_voice_engine, kVoiceEngines, 4, g_voice_engine_idx, MENU_VENG_BASE);
                return 0;
            }
            if (id == ID_VOICE_TRIGGER && code == BN_CLICKED) {
                show_selector_menu(g_voice_trigger, kVoiceTriggers, 3, g_voice_trigger_idx, MENU_VTRIG_BASE);
                return 0;
            }
            if (id == ID_VOICE_TTS && code == BN_CLICKED) {
                show_selector_menu(g_voice_tts, kVoiceTts, 3, g_voice_tts_idx, MENU_VTTS_BASE);
                return 0;
            }
            if (id == ID_VOICE_TOGGLE && code == BN_CLICKED) {
                set_voice_preview(!g_voice_on);
                sb_sound_play(g_voice_on ? SB_SND_MIC_ON : SB_SND_MIC_OFF);
                return 0;
            }
            if (id == ID_GHOST && code == BN_CLICKED) {
                int was = sb_win_ghost_active();
                int rc = sb_win_ghost_set(was ? 0 : 1);
                EnterCriticalSection(&g_cs);
                if (rc > 0) {
                    wcscpy_s(g_status_text, 512, L"Ghost Desktop ON — parallel background Windows desktop + live Portal active (your mouse stays 100% free!)");
                    sb_sound_play(SB_SND_MIC_ON);
                } else if (was) {
                    wcscpy_s(g_status_text, 512, L"Ghost Desktop OFF — back to main desktop");
                    sb_sound_play(SB_SND_MIC_OFF);
                } else {
                    wcscpy_s(g_status_text, 512, L"Could not start Ghost Desktop (CreateDesktopW failed)");
                }
                LeaveCriticalSection(&g_cs);
                if (g_ghost) InvalidateRect(g_ghost, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == ID_RECORD && code == BN_CLICKED) {
                if (!sb_win_record_is_active()) {
                    if (sb_win_record_start() > 0) {
                        EnterCriticalSection(&g_cs);
                        wcscpy_s(g_status_text, 512, L"\x25CF Recording workflow (0 tok) — do your task once, then click Rec again to save recipe");
                        LeaveCriticalSection(&g_cs);
                        sb_hud_show_toast(L"\x25CF RECORDING — show me once, click Rec to save", 2);
                        SetTimer(hwnd, TIMER_HUD, 60, NULL);
                        sb_sound_play(SB_SND_MIC_ON);
                    }
                } else {
                    push_event(EVT_RECORD_DONE);
                    sb_sound_play(SB_SND_DONE);
                }
                if (g_record) InvalidateRect(g_record, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == ID_LOCK && code == BN_CLICKED) {
                int was = sb_win_is_locked();
                int now = sb_win_set_lock(was ? 0 : 1);
                EnterCriticalSection(&g_cs);
                if (now > 0) {
                    uint8_t tb[128];
                    uint64_t tn = sb_win_locked_title(tb, sizeof(tb) - 1);
                    tb[tn] = '\0';
                    wchar_t wt[128] = {0};
                    MultiByteToWideChar(CP_UTF8, 0, (const char *)tb, -1, wt, 128);
                    swprintf_s(g_status_text, 512, L"Window Lock ON — clamped to \"%.80s\" (blocks other apps/popups)", wt);
                } else if (was) {
                    wcscpy_s(g_status_text, 512, L"Window Lock OFF — free targeting");
                } else {
                    wcscpy_s(g_status_text, 512, L"Window Lock: focus or open a target window first");
                }
                LeaveCriticalSection(&g_cs);
                if (g_lock) InvalidateRect(g_lock, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == ID_PHONE && code == BN_CLICKED) {
                if (!g_phone_on) {
                    char url[160] = {0};
                    if (sb_remote_start(7878, url, sizeof(url)) == 0) {
                        g_phone_on = 1;
                        copy_text_to_clipboard(hwnd, url);
                        show_qr_popup(hwnd, url);
                        char msg[512];
                        int n = wsprintfA(msg,
                            "  [READY] Phone Remote ON (URL copied): %s\n"
                            "  note: Open that URL on your phone (same Wi-Fi) or run `tailscale serve 7878` for HTTPS 1-tap browser Mic.\n\n",
                            url);
                        if (n > 0) sb_gui_append_log((const uint8_t *)msg, (uint64_t)n);
                        wchar_t wurl[160] = {0};
                        MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 160);
                        g_done_state = 1;
                        wsprintfW(g_done_msg, L"Phone ON (copied): %.140s", wurl);
                        wcscpy_s(g_status_text, 512, g_done_msg);
                        SetTimer(hwnd, TIMER_DONE, 6000, NULL);
                        if (g_mini_mode) {
                            resize_mini_capsule(1);
                            update_mini_alpha();
                        }
                    } else {
                        wcscpy_s(g_status_text, 512, L"Could not start Phone Remote on port 7878");
                    }
                } else {
                    close_qr_popup();
                    sb_remote_stop();
                    g_phone_on = 0;
                    const char *off_msg = "  note: Phone Remote OFF (socket closed, pairing token wiped).\n\n";
                    sb_gui_append_log((const uint8_t *)off_msg, (uint64_t)strlen(off_msg));
                    g_done_state = 0;
                    g_done_msg[0] = L'\0';
                    wcscpy_s(g_status_text, 512, L"Phone Remote OFF");
                    if (g_mini_mode && InterlockedCompareExchange(&g_busy, 0, 0) == 0 && !g_voice_on) {
                        resize_mini_capsule(0);
                    }
                }
                if (g_phone) InvalidateRect(g_phone, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == ID_MINI && code == BN_CLICKED) {
                apply_mini_mode(!g_mini_mode);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == ID_MINI_CLOSE && code == BN_CLICKED) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (id == ID_STOP && code == BN_CLICKED) {
                InterlockedExchange(&g_sb_stop_flag, 1);
                cancel_pause_wait();
                sb_gui_answer_remote_confirm(0);
                EnterCriticalSection(&g_cs);
                g_done_state = 2;
                wcscpy_s(g_done_msg, 256, L"\x25A0 Emergency Stop triggered");
                wcscpy_s(g_status_text, 512, L"Emergency Stop triggered — halting active actions...");
                LeaveCriticalSection(&g_cs);
                SetTimer(hwnd, TIMER_DONE, 5500, NULL);
                if (g_mini_mode) {
                    resize_mini_capsule(1);
                    update_mini_alpha();
                }
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
                InvalidateRect(hwnd, NULL, FALSE);
                sb_voice_speak_stop();
                sb_sound_play(SB_SND_STOP);
                return 0;
            }
            if (id == ID_PIN && code == BN_CLICKED) {
                LONG next = (InterlockedCompareExchange(&g_pinned, 0, 0) == 0) ? 1 : 0;
                InterlockedExchange(&g_pinned, next);
                if (!g_mini_mode) {
                    SetWindowPos(hwnd, next ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                }
                if (g_pin) InvalidateRect(g_pin, NULL, FALSE);
                push_event(EVT_CHANGED);
                return 0;
            }
            if (id == ID_SEND && code == BN_CLICKED) capture_and_submit_input();
            else if (id == ID_TOOLS && code == BN_CLICKED) {
                static const wchar_t *kToolsMenu[] = {
                    L"Doctor  (Check CLIs & Environment)",
                    L"Inspect  (Live UI Automation Tree)",
                    L"Cached App Hints",
                    L"Run Offline Demo",
                    L"Capture Desktop Screenshot",
                    L"OCR Active Window  (0-Token Windows OCR)",
                    L"Update from GitHub  (Latest Build)",
                    L"Install Local Whisper  (57 MB Offline EN/FR Mic)"
                };
                show_selector_menu(g_tools, kToolsMenu, 8, -1, MENU_TOOLS_BASE);
            }
            else if (id == ID_UPDATE && code == BN_CLICKED) start_github_update();
            else if (id == ID_CLEAR && code == BN_CLICKED) push_event(EVT_CLEAR);
            return 0;
        }
        case WM_SB_APPEND_LOG: {
            wchar_t *wtext = (wchar_t *)lp;
            if (wtext) {
                append_colored_log(wtext);
                free(wtext);
            }
            return 0;
        }
        case WM_SB_CLEAR_LOG:
            if (g_log) SetWindowTextW(g_log, L"");
            return 0;
        case WM_SB_SET_STATUS: {
            wchar_t *wtext = (wchar_t *)lp;
            if (wtext) {
                EnterCriticalSection(&g_cs);
                wcsncpy_s(g_status_text, 512, wtext, _TRUNCATE);
                LeaveCriticalSection(&g_cs);
                if (sb_win_ghost_active()) {
                    if (InterlockedCompareExchange(&g_busy, 0, 0) == 0) update_ghost_title(NULL, 0);
                }
                free(wtext);
                if (g_mini_mode) InvalidateRect(hwnd, NULL, FALSE);
                else InvalidateRect(hwnd, &g_rc_footer, FALSE);
            }
            return 0;
        }
        case WM_SB_SET_CTLS: {
            int b = (int)(wp & 0xFF);
            int m = (int)((wp >> 8) & 0xFF);
            int n = (int)(lp ? 1 : 0);
            if (b < 0 || b > 4) b = 0;
            InterlockedExchange(&g_cur_backend, b);
            InterlockedExchange(&g_cur_mode, m);
            InterlockedExchange(&g_cur_native, n);
            InterlockedExchange(&g_cur_model, g_cur_model_by_backend[b]);
            if (g_backend) InvalidateRect(g_backend, NULL, FALSE);
            if (g_model)   InvalidateRect(g_model, NULL, FALSE);
            if (g_mode)    InvalidateRect(g_mode, NULL, FALSE);
            if (g_native)  InvalidateRect(g_native, NULL, FALSE);
            return 0;
        }
        case WM_SB_REASONING: {
            LONG active = (LONG)(wp ? 1 : 0);
            wchar_t *wtext = (wchar_t *)lp;
            InterlockedExchange(&g_reasoning_active, active);
            EnterCriticalSection(&g_cs);
            if (active && wtext && wtext[0]) {
                wcsncpy_s(g_reasoning_msg, 256, wtext, _TRUNCATE);
                wcsncpy_s(g_status_text, 512, wtext, _TRUNCATE);
                update_ghost_title(L"thinking", 4);
            } else if (!active) {
                g_reasoning_msg[0] = L'\0';
            }
            LeaveCriticalSection(&g_cs);
            if (wtext) free(wtext);
            if (g_mini_mode && active) {
                resize_mini_capsule(1);
                update_mini_alpha();
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        case WM_SB_SET_BUSY: {
            LONG now_busy = (LONG)(wp ? 1 : 0);
            InterlockedExchange(&g_busy, now_busy);
            if (!now_busy) {
                InterlockedExchange(&g_reasoning_active, 0);
                EnterCriticalSection(&g_cs);
                g_reasoning_msg[0] = L'\0';
                LeaveCriticalSection(&g_cs);
            }
            if (now_busy) {
                g_done_state = 0;
                g_done_msg[0] = L'\0';
                KillTimer(hwnd, TIMER_DONE);
                sb_hud_set_active(1);
                SetTimer(hwnd, TIMER_HUD, 60, NULL);
                if (g_cur_native != 0 && g_cur_mode != 0 && !sb_win_ghost_active()) {
                    int gold = (InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0);
                    sb_cursor_set_state(1); /* Start in calm Sky-Blue waiting state until acting/thinking */
                    sb_cursor_set_active(1, gold);
                    SetTimer(hwnd, TIMER_CURSOR, 16, NULL);
                }
            } else {
                g_live_model_tag[0] = L'\0';
                sb_cursor_set_active(0, 0);
                if (!sb_cursor_tick(0, 0)) KillTimer(hwnd, TIMER_CURSOR);
                sb_hud_set_active(0);
                if (sb_win_ghost_active()) {
                    if (g_done_state == 2) update_ghost_title(L"stopped", 3);
                    else update_ghost_title(NULL, 0);
                }
            }
            if (g_mini_mode) {
                resize_mini_capsule((now_busy || g_voice_on || g_done_state != 0) ? 1 : 0);
                if (!now_busy && g_auto_mini) {
                    g_auto_mini = 0;
                    apply_mini_mode(0);
                    SetForegroundWindow(hwnd);
                    if (g_input) SetFocus(g_input);
                } else {
                    if (g_send) InvalidateRect(g_send, NULL, FALSE);
                    if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            } else {
                if (now_busy) {
                    if (g_cur_native != 0 && g_cur_mode != 0 && !IsIconic(hwnd) && !sb_win_ghost_active()) {
                        g_auto_mini = 1;
                        apply_mini_mode(1);
                    }
                } else {
                    g_auto_mini = 0;
                    if (g_auto_minimized) {
                        g_auto_minimized = 0;
                        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                        SetForegroundWindow(hwnd);
                        if (g_input) SetFocus(g_input);
                    }
                }
                if (g_send) InvalidateRect(g_send, NULL, FALSE);
                if (g_stop) InvalidateRect(g_stop, NULL, FALSE);
                InvalidateRect(hwnd, &g_rc_footer, FALSE);
            }
            return 0;
        }
        case WM_SB_CONFIRM: {
            wchar_t *wtext = (wchar_t *)lp;
            int r = IDNO;
            if (wtext) {
                if (IsIconic(hwnd)) {
                    ShowWindow(hwnd, SW_RESTORE);
                    SetForegroundWindow(hwnd);
                }
                r = MessageBoxW(hwnd, wtext, L"SkyBlood Safety Gate", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                if (!g_mini_mode && g_auto_minimized && g_pinned == 0 && r == IDYES) {
                    ShowWindow(hwnd, SW_MINIMIZE);
                }
            }
            return (r == IDYES) ? 1 : 0;
        }
        case WM_SB_CLOSE:
            g_allow_quit = 1;
            DestroyWindow(hwnd);
            return 0;
        case WM_QUERYENDSESSION:
            g_allow_quit = 1;
            return TRUE;
        case WM_CLOSE:
            if (!g_allow_quit && g_tray_added) {
                /* Close-to-Tray keeps the warm agy worker alive (~14.7 MB idle); right-click tray -> Quit to exit. */
                close_qr_popup();
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            InterlockedExchange(&g_closed, 1);
            InterlockedExchange(&g_sb_stop_flag, 1);
            cancel_pause_wait();
            sb_gui_answer_remote_confirm(0);
            push_event(EVT_QUIT);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            tray_remove();
            close_qr_popup();
            sb_remote_stop();
            sb_voice_stop();
            sb_voice_tts_cleanup();
            sb_win_record_stop(NULL, 0);
            sb_ocr_shutdown();
            sb_ghost_shutdown();
            KillTimer(hwnd, TIMER_VOICE);
            KillTimer(hwnd, TIMER_DONE);
            KillTimer(hwnd, TIMER_CURSOR);
            KillTimer(hwnd, TIMER_HUD);
            KillTimer(hwnd, TIMER_PREPARE);
            sb_cursor_destroy();
            sb_hud_destroy();
            UnregisterHotKey(hwnd, HOTKEY_SUMMON);
            UnregisterHotKey(hwnd, HOTKEY_ESTOP);
            UnregisterHotKey(hwnd, HOTKEY_VOICE);
            g_hwnd = NULL;
            InterlockedExchange(&g_closed, 1);
            push_event(EVT_QUIT);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static const PROPERTYKEY SB_PKEY_AUMID          = { {0x9F4C2855, 0x9F79, 0x4B39, {0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 5 };
static const PROPERTYKEY SB_PKEY_RELAUNCH_CMD   = { {0x9F4C2855, 0x9F79, 0x4B39, {0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 2 };
static const PROPERTYKEY SB_PKEY_RELAUNCH_ICON  = { {0x9F4C2855, 0x9F79, 0x4B39, {0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 3 };
static const PROPERTYKEY SB_PKEY_RELAUNCH_NAME  = { {0x9F4C2855, 0x9F79, 0x4B39, {0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 4 };

static void set_prop_str(IPropertyStore *ps, REFPROPERTYKEY key, const wchar_t *val) {
    if (!ps || !val) return;
    PROPVARIANT pv;
    memset(&pv, 0, sizeof(pv));
    size_t n = (wcslen(val) + 1) * sizeof(wchar_t);
    wchar_t *mem = (wchar_t *)CoTaskMemAlloc(n);
    if (!mem) return;
    memcpy(mem, val, n);
    pv.vt = VT_LPWSTR;
    pv.pwszVal = mem;
    IPropertyStore_SetValue(ps, key, &pv);
    PropVariantClear(&pv);
}

static void configure_taskbar_identity(HWND hwnd) {
    SetCurrentProcessExplicitAppUserModelID(L"SkyBlood.Desktop.App");
    if (!hwnd) return;
    HRESULT hr_com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IPropertyStore *ps = NULL;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, &IID_IPropertyStore, (void **)&ps)) && ps) {
        wchar_t self_path[MAX_PATH];
        wchar_t dir[MAX_PATH] = L"i:\\skyblood";
        DWORD len = GetModuleFileNameW(NULL, self_path, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            wcsncpy_s(dir, MAX_PATH, self_path, _TRUNCATE);
            wchar_t *sl = wcsrchr(dir, L'\\');
            if (sl) *sl = L'\0';
        }
        wchar_t launcher[MAX_PATH + 32];
        wchar_t icon_res[MAX_PATH + 32];
        wsprintfW(launcher, L"%s\\SkyBloodApp.exe", dir);
        wsprintfW(icon_res, L"%s\\SkyBloodApp.exe,0", dir);

        set_prop_str(ps, &SB_PKEY_AUMID, L"SkyBlood.Desktop.App");
        set_prop_str(ps, &SB_PKEY_RELAUNCH_CMD, launcher);
        set_prop_str(ps, &SB_PKEY_RELAUNCH_NAME, L"SkyBlood");
        set_prop_str(ps, &SB_PKEY_RELAUNCH_ICON, icon_res);
        IPropertyStore_Release(ps);
    }
    if (SUCCEEDED(hr_com)) CoUninitialize();
}

static HWND make_btn(HWND parent, HINSTANCE hinst, const wchar_t *text, int id) {
    HWND b = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
        0, 0, 0, 0, parent, (HMENU)(INT_PTR)id, hinst, NULL);
    attach_hover(b);
    return b;
}

static DWORD WINAPI gui_thread_main(LPVOID param) {
    (void)param;
    HINSTANCE hinst = GetModuleHandleW(NULL);
    HMODULE h_riched = LoadLibraryW(L"msftedit.dll");
    g_use_richedit = (h_riched != NULL) ? 1 : 0;

    const wchar_t *cls_name = L"SkyBloodMainWindow";
    HICON h_icon_big = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
    HICON h_icon_sm  = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    g_icon_hdr       = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = SkyBloodWndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = cls_name;
    wc.hIcon = h_icon_big;
    wc.hIconSm = h_icon_sm;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    RegisterClassExW(&wc);

    g_bg_brush         = CreateSolidBrush(COL_BG);
    g_header_brush     = CreateSolidBrush(COL_HEADER);
    g_card_brush       = CreateSolidBrush(COL_CARD);
    g_voice_brush      = CreateSolidBrush(COL_VOICE_CARD);
    g_composer_brush   = CreateSolidBrush(COL_COMPOSER);
    g_mini_bg_brush    = CreateSolidBrush(COL_MINI_BG);
    g_mini_input_brush = CreateSolidBrush(COL_MINI_INPUT);

    g_font_brand = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_font_ui    = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_font_bold  = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_font_small = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_font_input = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_font_mono  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int wx = wa.left + ((wa.right - wa.left) - g_init_w) / 2;
    int wy = wa.top + ((wa.bottom - wa.top) - g_init_h) / 2;

    g_hwnd = CreateWindowExW(
        0, cls_name, L"SkyBlood",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE,
        wx, wy, g_init_w, g_init_h,
        NULL, NULL, hinst, NULL
    );
    if (!g_hwnd) {
        g_open_ok = 0;
        SetEvent(g_ui_ready);
        return 1;
    }

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE_OLD, &dark, sizeof(dark));
    int corner = 2;
    DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    configure_taskbar_identity(g_hwnd);

    g_backend       = make_btn(g_hwnd, hinst, L"auto", ID_BACKEND);
    g_model         = make_btn(g_hwnd, hinst, L"Auto (H-Low)", ID_MODEL);
    g_mode          = make_btn(g_hwnd, hinst, L"live", ID_MODE);
    g_native        = make_btn(g_hwnd, hinst, L"Native", ID_NATIVE);
    g_pin           = make_btn(g_hwnd, hinst, L"Pin", ID_PIN);
    g_mini          = make_btn(g_hwnd, hinst, L"Mini", ID_MINI);
    g_mini_close    = make_btn(g_hwnd, hinst, L"\x00D7", ID_MINI_CLOSE);
    ShowWindow(g_mini_close, SW_HIDE);

    g_tools         = make_btn(g_hwnd, hinst, L"Tools \x25BE", ID_TOOLS);
    g_update        = make_btn(g_hwnd, hinst, L"\x21BB Update", ID_UPDATE);
    g_record        = make_btn(g_hwnd, hinst, L"\x25CF Record", ID_RECORD);
    g_clear         = make_btn(g_hwnd, hinst, L"Clear", ID_CLEAR);
    g_phone         = make_btn(g_hwnd, hinst, L"Phone", ID_PHONE);
    g_lock          = make_btn(g_hwnd, hinst, L"Lock Target", ID_LOCK);
    g_ghost         = make_btn(g_hwnd, hinst, L"Ghost", ID_GHOST);
    g_vision        = make_btn(g_hwnd, hinst, L"Vision: Off", ID_VISION);
    g_persist       = make_btn(g_hwnd, hinst, L"\x221E Persist: Off", ID_PERSIST);
    g_nologin       = make_btn(g_hwnd, hinst, L"No-Login: ON", ID_NOLOGIN);

    g_voice_toggle  = make_btn(g_hwnd, hinst, L"Mic Off", ID_VOICE_TOGGLE);
    g_voice_engine  = make_btn(g_hwnd, hinst, L"Auto", ID_VOICE_ENGINE);
    g_voice_trigger = make_btn(g_hwnd, hinst, L"Push-to-Talk", ID_VOICE_TRIGGER);
    g_voice_tts     = make_btn(g_hwnd, hinst, L"TTS: Off", ID_VOICE_TTS);

    if (g_use_richedit) {
        g_log = CreateWindowExW(0, L"RICHEDIT50W", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            0, 0, 0, 0, g_hwnd, (HMENU)(INT_PTR)ID_LOG, hinst, NULL);
        SendMessageW(g_log, EM_SETBKGNDCOLOR, 0, (LPARAM)COL_CARD);
        CHARFORMAT2W cf;
        memset(&cf, 0, sizeof(cf));
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR;
        cf.yHeight = 195;
        cf.crTextColor = COL_TEXT_BODY;
        wcscpy_s(cf.szFaceName, LF_FACESIZE, L"Consolas");
        SendMessageW(g_log, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    } else {
        g_log = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            0, 0, 0, 0, g_hwnd, (HMENU)(INT_PTR)ID_LOG, hinst, NULL);
        SendMessageW(g_log, WM_SETFONT, (WPARAM)g_font_mono, TRUE);
    }

    g_input = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 0, 0, g_hwnd, (HMENU)(INT_PTR)ID_INPUT, hinst, NULL);
    g_old_input_proc = (WNDPROC)SetWindowLongPtrW(g_input, GWLP_WNDPROC, (LONG_PTR)InputSubclassProc);
    SendMessageW(g_input, WM_SETFONT, (WPARAM)g_font_input, TRUE);
    SendMessageW(g_input, EM_SETCUEBANNER, (WPARAM)TRUE, (LPARAM)L"Ask SkyBlood anything... (Enter to run)");

    g_send = make_btn(g_hwnd, hinst, L"Run", ID_SEND);
    g_stop = make_btn(g_hwnd, hinst, L"Stop", ID_STOP);
    sb_hud_set_owner(g_hwnd, g_input);

    SetWindowTheme(g_log, L"DarkMode_Explorer", NULL);
    SetWindowTheme(g_input, L"DarkMode_Explorer", NULL);

    RegisterHotKey(g_hwnd, HOTKEY_SUMMON, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_SPACE);
    RegisterHotKey(g_hwnd, HOTKEY_ESTOP,  MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'X');
    RegisterHotKey(g_hwnd, HOTKEY_VOICE,  MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'V');
    tray_add(g_hwnd);

    RECT rc;
    GetClientRect(g_hwnd, &rc);
    layout_controls(rc.right - rc.left, rc.bottom - rc.top);
    SetFocus(g_input);

    g_open_ok = 1;
    SetEvent(g_ui_ready);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_font_brand) { DeleteObject(g_font_brand); g_font_brand = NULL; }
    if (g_font_ui)    { DeleteObject(g_font_ui);    g_font_ui = NULL; }
    if (g_font_bold)  { DeleteObject(g_font_bold);  g_font_bold = NULL; }
    if (g_font_small) { DeleteObject(g_font_small); g_font_small = NULL; }
    if (g_font_input) { DeleteObject(g_font_input); g_font_input = NULL; }
    if (g_font_mono)  { DeleteObject(g_font_mono);  g_font_mono = NULL; }
    if (g_bg_brush)         { DeleteObject(g_bg_brush);         g_bg_brush = NULL; }
    if (g_header_brush)     { DeleteObject(g_header_brush);     g_header_brush = NULL; }
    if (g_card_brush)       { DeleteObject(g_card_brush);       g_card_brush = NULL; }
    if (g_voice_brush)      { DeleteObject(g_voice_brush);      g_voice_brush = NULL; }
    if (g_composer_brush)   { DeleteObject(g_composer_brush);   g_composer_brush = NULL; }
    if (g_mini_bg_brush)    { DeleteObject(g_mini_bg_brush);    g_mini_bg_brush = NULL; }
    if (g_mini_input_brush) { DeleteObject(g_mini_input_brush); g_mini_input_brush = NULL; }
    if (g_icon_hdr)         { DestroyIcon(g_icon_hdr);          g_icon_hdr = NULL; }
    if (h_riched) FreeLibrary(h_riched);
    for (int i = 0; i < g_hist_count; i++) {
        free(g_hist[i]);
        g_hist[i] = NULL;
    }
    g_hist_count = 0;
    return 0;
}

int32_t sb_gui_open(int32_t width, int32_t height) {
    if (g_ui_thread) return 0;
    if (!g_cs_init) {
        InitializeCriticalSection(&g_cs);
        g_cs_init = 1;
    }
    g_init_w = width > 0 ? width : 1040;
    g_init_h = height > 0 ? height : 720;
    g_open_ok = 0;
    g_evt_head = 0;
    g_evt_tail = 0;
    g_mini_mode = 0;
    g_voice_on = 0;
    InterlockedExchange(&g_closed, 0);
    InterlockedExchange(&g_busy, 0);
    InterlockedExchange(&g_sb_stop_flag, 0);

    g_ui_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_evt_signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_ui_thread = CreateThread(NULL, 0, gui_thread_main, NULL, 0, NULL);
    if (!g_ui_thread) return -1;

    WaitForSingleObject(g_ui_ready, 5000);
    return g_open_ok ? 0 : -2;
}

void sb_gui_set_controls(int32_t backend_idx, int32_t mode_idx, int32_t native_flag) {
    if (!g_hwnd) return;
    WPARAM wp = (WPARAM)((backend_idx & 0xFF) | ((mode_idx & 0xFF) << 8));
    PostMessageW(g_hwnd, WM_SB_SET_CTLS, wp, (LPARAM)(native_flag ? 1 : 0));
}

void sb_gui_set_busy(int32_t busy) {
    if (!g_hwnd) return;
    if (!busy) InterlockedExchange(&g_sb_stop_flag, 0);
    PostMessageW(g_hwnd, WM_SB_SET_BUSY, (WPARAM)(busy ? 1 : 0), 0);
}

int32_t sb_gui_get_backend(void) {
    return (int32_t)InterlockedCompareExchange(&g_cur_backend, 0, 0);
}

int32_t sb_gui_get_mode(void) {
    return (int32_t)InterlockedCompareExchange(&g_cur_mode, 0, 0);
}

int32_t sb_gui_get_native(void) {
    return (int32_t)InterlockedCompareExchange(&g_cur_native, 0, 0);
}

uint64_t sb_gui_get_model(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    const char *src = "";
    int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
    if (b < 0 || b > 4) b = 0;
    const ModelItem *mlist = NULL;
    int mcnt = 0;
    get_models_for_backend(b, &mlist, &mcnt);
    int mi = (int)InterlockedCompareExchange(&g_cur_model, 0, 0);
    if (g_cs_init) EnterCriticalSection(&g_cs);
    if (g_custom_model[0]) {
        src = g_custom_model;
    } else if (mi >= 0 && mi < mcnt) {
        src = mlist[mi].id;
    }
    size_t n = strlen(src);
    if (n > (size_t)cap) n = (size_t)cap;
    if (n > 0) memcpy(buf, src, n);
    if (g_cs_init) LeaveCriticalSection(&g_cs);
    return (uint64_t)n;
}

void sb_gui_set_model(const uint8_t *ptr, uint64_t len) {
    char tmp[128];
    size_t n = (ptr && len > 0) ? ((size_t)len < sizeof(tmp) - 1 ? (size_t)len : sizeof(tmp) - 1) : 0;
    if (n > 0) memcpy(tmp, ptr, n);
    tmp[n] = '\0';
    int b = (int)InterlockedCompareExchange(&g_cur_backend, 0, 0);
    if (b < 0 || b > 4) b = 0;
    int matched_any = 0;
    if (g_cs_init) EnterCriticalSection(&g_cs);
    if (tmp[0] == '\0') {
        g_custom_model[0] = '\0';
        g_cur_model_by_backend[b] = 0;
        InterlockedExchange(&g_cur_model, 0);
        matched_any = 1;
    } else {
        /* Search all provider tables so startup ordering with WM_SB_SET_CTLS never loses a saved model. */
        int order[4] = { b, 1, 2, 3 };
        for (int oi = 0; oi < 4 && !matched_any; oi++) {
            int bk = order[oi];
            const ModelItem *mlist = NULL;
            int mcnt = 0;
            get_models_for_backend(bk, &mlist, &mcnt);
            for (int i = 1; i < mcnt; i++) {
                if (_stricmp(tmp, mlist[i].id) == 0) {
                    g_custom_model[0] = '\0';
                    g_cur_model_by_backend[bk] = i;
                    if (bk == 1) g_cur_model_by_backend[0] = i; /* auto -> agy */
                    if (bk == b || (b == 0 && bk == 1)) InterlockedExchange(&g_cur_model, i);
                    matched_any = 1;
                    break;
                }
            }
        }
        if (!matched_any) {
            strncpy_s(g_custom_model, sizeof(g_custom_model), tmp, _TRUNCATE);
            g_cur_model_by_backend[b] = 0;
            InterlockedExchange(&g_cur_model, 0);
        }
    }
    if (g_cs_init) LeaveCriticalSection(&g_cs);
    if (g_model) InvalidateRect(g_model, NULL, FALSE);
}

static void fmt_tok_compact(int64_t n, wchar_t *out, size_t cap) {
    if (n <= 0) {
        wcscpy_s(out, cap, L"0");
    } else if (n < 1000) {
        swprintf_s(out, cap, L"%lld", (long long)n);
    } else if (n < 1000000) {
        swprintf_s(out, cap, L"%lld.%lldk", (long long)(n / 1000), (long long)((n % 1000) / 100));
    } else {
        swprintf_s(out, cap, L"%lld.%lldM", (long long)(n / 1000000), (long long)((n % 1000000) / 100000));
    }
}

void sb_gui_set_last_tokens(int64_t pass_tok, int64_t total_tok) {
    if (g_cs_init) EnterCriticalSection(&g_cs);
    g_has_tok_badge = 1;
    wchar_t b_last[24], b_tot[24];
    fmt_tok_compact(pass_tok, b_last, 24);
    fmt_tok_compact(total_tok, b_tot, 24);
    swprintf_s(g_tok_badge, 64, L"last %s \x00B7 tot %s", b_last, b_tot);
    if (g_cs_init) LeaveCriticalSection(&g_cs);
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

int32_t sb_gui_poll(void) {
    int32_t ev = EVT_QUIT;
    while (1) {
        if (pop_event(&ev)) return ev;
        if (InterlockedCompareExchange(&g_closed, 0, 0) != 0) return EVT_QUIT;
        WaitForSingleObject(g_evt_signal, 250);
    }
}

uint64_t sb_gui_take_input(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    EnterCriticalSection(&g_cs);
    uint64_t n = g_submitted_len;
    if (n > cap) n = cap;
    if (n > 0) memcpy(buf, g_submitted_input, (size_t)n);
    g_submitted_len = 0;
    g_submitted_input[0] = '\0';
    LeaveCriticalSection(&g_cs);
    return n;
}

void sb_gui_append_log(const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd || !ptr || len == 0) return;
    if (g_cs_init) {
        EnterCriticalSection(&g_cs);
        size_t add = (size_t)len;
        if (add >= sizeof(g_rem_log_tail) - 1) {
            size_t take = sizeof(g_rem_log_tail) - 1;
            const uint8_t *src = ptr + (len - take);
            /* Advance past any UTF-8 continuation bytes so tail stays valid UTF-8. */
            while (take > 0 && ((*src & 0xC0) == 0x80)) {
                src++;
                take--;
            }
            memcpy(g_rem_log_tail, src, take);
            g_rem_log_len = take;
        } else {
            if (g_rem_log_len + add >= sizeof(g_rem_log_tail) - 1) {
                size_t drop = (g_rem_log_len + add) - (sizeof(g_rem_log_tail) - 1) + 256;
                if (drop > g_rem_log_len) drop = g_rem_log_len;
                while (drop < g_rem_log_len && (((unsigned char)g_rem_log_tail[drop] & 0xC0) == 0x80)) {
                    drop++;
                }
                memmove(g_rem_log_tail, g_rem_log_tail + drop, g_rem_log_len - drop);
                g_rem_log_len -= drop;
            }
            memcpy(g_rem_log_tail + g_rem_log_len, ptr, add);
            g_rem_log_len += add;
        }
        g_rem_log_tail[g_rem_log_len] = '\0';
        LeaveCriticalSection(&g_cs);
    }
    uint8_t *crlf = (uint8_t *)malloc((size_t)(len * 2 + 1));
    if (!crlf) return;
    uint64_t j = 0;
    for (uint64_t i = 0; i < len; i++) {
        if (ptr[i] == '\n' && (i == 0 || ptr[i - 1] != '\r')) {
            crlf[j++] = '\r';
        }
        crlf[j++] = ptr[i];
    }
    wchar_t *wtext = NULL;
    if (utf8_to_wide_alloc(crlf, j, &wtext) >= 0 && wtext) {
        /* Track real live active model for Mini Capsule & Overlay HUD (flips instantly on [FALLBACK]!) */
        const wchar_t *fb = wcsstr(wtext, L"retrying via ");
        if (fb && wcsstr(wtext, L"[FALLBACK]") != NULL) {
            fb += 13;
            wchar_t tmp_m[96]; size_t ti = 0;
            while (*fb && *fb != L'\r' && *fb != L'\n' && ti + 12 < 96) {
                if (fb[0] == L'.' && fb[1] == L'.') break;
                tmp_m[ti++] = *fb++;
            }
            tmp_m[ti] = L'\0';
            if (ti > 0) {
                swprintf_s(g_live_model_tag, 96, L"%s (fallback)", tmp_m);
                if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
            }
        } else {
            const wchar_t *ml = wcsstr(wtext, L"[MODEL] ");
            if (ml) {
                ml += 8;
                wchar_t tmp_m[96]; size_t ti = 0;
                while (*ml && *ml != L'\r' && *ml != L'\n' && ti + 1 < 96) tmp_m[ti++] = *ml++;
                tmp_m[ti] = L'\0';
                if (ti > 0) {
                    wcsncpy_s(g_live_model_tag, 96, tmp_m, _TRUNCATE);
                    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
                }
            }
        }
        /* Capture active user prompt from "> <prompt>" log lines and update Ghost title bar cleanly */
        if (wtext[0] == L'>' && wtext[1] == L' ') {
            const wchar_t *pp = wtext + 2;
            size_t pi = 0;
            while (*pp && *pp != L'\r' && *pp != L'\n' && pi + 1 < 140) g_live_prompt[pi++] = *pp++;
            g_live_prompt[pi] = L'\0';
            update_ghost_title(L"planning", 1);
        } else if (sb_win_ghost_active()) {
            if (wcsstr(wtext, L"[TRIAGE: VISUAL-DRAW]") != NULL || wcsstr(wtext, L"draw-svg") != NULL) {
                update_ghost_title(L"drawing in Paint", 2);
            } else if (wcsstr(wtext, L"[HIGH-REASONING]") != NULL || wcsstr(wtext, L"[TRIAGE:") != NULL) {
                update_ghost_title(L"thinking", 4);
            } else if (wcsstr(wtext, L"[OK]") != NULL) {
                update_ghost_title(L"working", 2);
            } else if (wcsstr(wtext, L"[FAIL]") != NULL || wcsstr(wtext, L"ERROR:") != NULL || wcsstr(wtext, L"Failed") != NULL) {
                update_ghost_title(L"error", 3);
            } else if (wcsstr(wtext, L"\x2713 Done") != NULL) {
                update_ghost_title(NULL, 0);
            } else if (wcsstr(wtext, L"[MODEL]") != NULL || wcsstr(wtext, L"[OBS]") != NULL) {
                update_ghost_title(L"planning", 1);
            }
        }
        if (!PostMessageW(g_hwnd, WM_SB_APPEND_LOG, 0, (LPARAM)wtext)) {
            free(wtext);
        }
    }
    free(crlf);
}

void sb_gui_clear_log(void) {
    if (g_cs_init) {
        EnterCriticalSection(&g_cs);
        g_rem_log_len = 0;
        g_rem_log_tail[0] = '\0';
        LeaveCriticalSection(&g_cs);
    }
    if (g_hwnd) PostMessageW(g_hwnd, WM_SB_CLEAR_LOG, 0, 0);
}

void sb_gui_set_status(const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd) return;
    wchar_t *wtext = NULL;
    if (utf8_to_wide_alloc(ptr, len, &wtext) >= 0 && wtext) {
        if (!PostMessageW(g_hwnd, WM_SB_SET_STATUS, 0, (LPARAM)wtext)) {
            free(wtext);
        }
    }
}

void sb_gui_set_cursor_state(int32_t state) {
    sb_cursor_set_state((int)state);
}

void sb_gui_set_reasoning(int32_t active, const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd) return;
    wchar_t *wtext = NULL;
    if (ptr && len > 0) {
        utf8_to_wide_alloc(ptr, len, &wtext);
    }
    if (!PostMessageW(g_hwnd, WM_SB_REASONING, (WPARAM)(active ? 1 : 0), (LPARAM)wtext)) {
        if (wtext) free(wtext);
    }
}

int sb_gui_is_reasoning(void) {
    return InterlockedCompareExchange(&g_reasoning_active, 0, 0) != 0 ? 1 : 0;
}

void sb_gui_speak_thought(const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd || !ptr || len == 0 || g_voice_tts_idx != 2) return;
    wchar_t *wtext = NULL;
    if (utf8_to_wide_alloc(ptr, len, &wtext) >= 0 && wtext) {
        if (!PostMessageW(g_hwnd, WM_SB_SPEAK, 0, (LPARAM)wtext)) {
            free(wtext);
        }
    }
}

void sb_gui_notify_done(int32_t state, const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd) return;
    wchar_t *wtext = NULL;
    if (utf8_to_wide_alloc(ptr, len, &wtext) >= 0 && wtext) {
        if (!PostMessageW(g_hwnd, WM_SB_DONE, (WPARAM)state, (LPARAM)wtext)) {
            free(wtext);
        }
    }
}

int32_t sb_gui_confirm(const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd) return 0;
    /* If triggered from Phone Remote, route safety approval to the phone UI (auto-deny after 25s). */
    if (InterlockedCompareExchange(&g_last_turn_remote, 0, 0) != 0 && sb_remote_is_running()) {
        if (!g_rem_confirm_evt) g_rem_confirm_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (g_rem_confirm_evt) {
            ResetEvent(g_rem_confirm_evt);
            InterlockedExchange(&g_rem_confirm_ans, 0);
            EnterCriticalSection(&g_cs);
            size_t n = (size_t)len < sizeof(g_rem_confirm_text) - 1 ? (size_t)len : sizeof(g_rem_confirm_text) - 1;
            memcpy(g_rem_confirm_text, ptr, n);
            g_rem_confirm_text[n] = '\0';
            LeaveCriticalSection(&g_cs);

            DWORD w = WaitForSingleObject(g_rem_confirm_evt, 25000);
            EnterCriticalSection(&g_cs);
            g_rem_confirm_text[0] = '\0';
            LeaveCriticalSection(&g_cs);
            return (w == WAIT_OBJECT_0 && InterlockedCompareExchange(&g_rem_confirm_ans, 0, 0) != 0) ? 1 : 0;
        }
    }
    wchar_t *wtext = NULL;
    if (utf8_to_wide_alloc(ptr, len, &wtext) < 0 || !wtext) return 0;
    LRESULT r = SendMessageW(g_hwnd, WM_SB_CONFIRM, 0, (LPARAM)wtext);
    free(wtext);
    return (r != 0) ? 1 : 0;
}

typedef struct {
    const wchar_t *question;
    const wchar_t *opt_a;
    const wchar_t *opt_b;
    int            secs_left;
    DWORD          deadline_ms;
    int            result; /* 0=opt_a (default/timeout), 1=opt_b */
    int            done;
    HWND           lbl_timer;
    HWND           btn_a;
    HWND           btn_b;
    HFONT          font_q;
    HFONT          font_s;
    HBRUSH         bg_brush;
} ChoiceDlgState;

#define CHOICE_BTN_A 201
#define CHOICE_BTN_B 202
#define CHOICE_TIMER 203

static LRESULT CALLBACK choice_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ChoiceDlgState *st = (ChoiceDlgState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        case WM_ERASEBKGND: {
            if (st && st->bg_brush) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                FillRect((HDC)wp, &rc, st->bg_brush);
                return 1;
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            HWND ctl = (HWND)lp;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, (st && ctl == st->lbl_timer) ? RGB(148, 163, 184) : RGB(241, 245, 249));
            return (LRESULT)(st ? st->bg_brush : GetStockObject(NULL_BRUSH));
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wp);
            if (id == CHOICE_BTN_A || id == IDOK) {
                st->result = 0;
                st->done = 1;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == CHOICE_BTN_B) {
                st->result = 1;
                st->done = 1;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL) {
                st->result = 0;
                st->done = 1;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_TIMER: {
            if (st && wp == CHOICE_TIMER) {
                DWORD now = GetTickCount();
                int rem_ms = (int)(st->deadline_ms - now);
                if (rem_ms <= 0) {
                    st->result = 0; /* Auto-choose safe default on timeout */
                    st->done = 1;
                    DestroyWindow(hwnd);
                    return 0;
                }
                int secs = (rem_ms + 999) / 1000;
                if (secs != st->secs_left && st->lbl_timer) {
                    st->secs_left = secs;
                    wchar_t buf[96];
                    swprintf_s(buf, 96, L"Auto-choosing default in %ds  (Enter = Default, Esc = Default)", secs);
                    SetWindowTextW(st->lbl_timer, buf);
                }
            }
            return 0;
        }
        case WM_CLOSE: {
            if (st) { st->result = 0; st->done = 1; }
            DestroyWindow(hwnd);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* Native 10s timed choice dialog (works in both GUI and CLI live modes).
   Returns 0 for opt_a (default / timeout / Esc), 1 for opt_b. */
int32_t sb_gui_choice_timeout(
    const uint8_t *q_ptr, uint64_t q_len,
    const uint8_t *a_ptr, uint64_t a_len,
    const uint8_t *b_ptr, uint64_t b_len,
    int32_t seconds
) {
    if (seconds <= 0) seconds = 10;
    if (seconds > 60) seconds = 60;
    wchar_t *wq = NULL, *wa = NULL, *wb = NULL;
    utf8_to_wide_alloc(q_ptr, q_len, &wq);
    utf8_to_wide_alloc(a_ptr, a_len, &wa);
    utf8_to_wide_alloc(b_ptr, b_len, &wb);

    static int s_cls = 0;
    HINSTANCE hi = GetModuleHandleW(NULL);
    if (!s_cls) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = choice_dlg_proc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"SkyBloodChoiceDlg";
        RegisterClassExW(&wc);
        s_cls = 1;
    }

    ChoiceDlgState st;
    memset(&st, 0, sizeof(st));
    st.question = wq ? wq : L"Choose how to proceed:";
    st.opt_a = wa ? wa : L"Default";
    st.opt_b = wb ? wb : L"Alternative";
    st.secs_left = seconds;
    st.deadline_ms = GetTickCount() + (DWORD)seconds * 1000U;
    st.bg_brush = CreateSolidBrush(RGB(18, 24, 38));
    st.font_q = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    st.font_s = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

    int dw = 500, dh = 186;
    RECT wa_rc;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa_rc, 0);
    int dx = wa_rc.left + ((wa_rc.right - wa_rc.left) - dw) / 2;
    int dy = wa_rc.top + 88;

    HWND dlg = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"SkyBloodChoiceDlg", L"SkyBlood — Quick Choice",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        dx, dy, dw, dh, NULL, NULL, hi, &st);
    if (dlg) {
        HWND lbl_q = CreateWindowExW(0, L"STATIC", st.question, WS_CHILD | WS_VISIBLE,
            18, 16, dw - 48, 48, dlg, NULL, hi, NULL);
        wchar_t tbuf[96];
        swprintf_s(tbuf, 96, L"Auto-choosing default in %ds  (Enter = Default, Esc = Default)", seconds);
        st.lbl_timer = CreateWindowExW(0, L"STATIC", tbuf, WS_CHILD | WS_VISIBLE,
            18, 68, dw - 48, 22, dlg, NULL, hi, NULL);
        wchar_t la[160];
        swprintf_s(la, 160, L"%s (Default)", st.opt_a);
        st.btn_a = CreateWindowExW(0, L"BUTTON", la, WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            18, 100, 224, 38, dlg, (HMENU)(INT_PTR)CHOICE_BTN_A, hi, NULL);
        st.btn_b = CreateWindowExW(0, L"BUTTON", st.opt_b, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            252, 100, 218, 38, dlg, (HMENU)(INT_PTR)CHOICE_BTN_B, hi, NULL);

        if (st.font_q) SendMessageW(lbl_q, WM_SETFONT, (WPARAM)st.font_q, TRUE);
        if (st.font_s) {
            SendMessageW(st.lbl_timer, WM_SETFONT, (WPARAM)st.font_s, TRUE);
            SendMessageW(st.btn_a, WM_SETFONT, (WPARAM)st.font_s, TRUE);
            SendMessageW(st.btn_b, WM_SETFONT, (WPARAM)st.font_s, TRUE);
        }
        SetForegroundWindow(dlg);
        SetFocus(st.btn_a);
        SetTimer(dlg, CHOICE_TIMER, 200, NULL);

        MSG msg;
        while (!st.done && GetMessageW(&msg, NULL, 0, 0) > 0) {
            if (!IsDialogMessageW(dlg, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    if (st.font_q) DeleteObject(st.font_q);
    if (st.font_s) DeleteObject(st.font_s);
    if (st.bg_brush) DeleteObject(st.bg_brush);
    if (wq) free(wq);
    if (wa) free(wa);
    if (wb) free(wb);
    return (st.result == 1) ? 1 : 0;
}

int sb_gui_is_busy(void) {
    return InterlockedCompareExchange(&g_busy, 0, 0) != 0 ? 1 : 0;
}

int sb_gui_submit_remote(const char *utf8, size_t len) {
    if (!g_hwnd || !utf8 || len == 0) return -1;
    /* Reject whitespace-only prompts before queueing. */
    size_t start = 0;
    while (start < len && (utf8[start] == ' ' || utf8[start] == '\t' || utf8[start] == '\r' || utf8[start] == '\n')) {
        start++;
    }
    size_t end = len;
    while (end > start && (utf8[end - 1] == ' ' || utf8[end - 1] == '\t' || utf8[end - 1] == '\r' || utf8[end - 1] == '\n')) {
        end--;
    }
    size_t trimmed_len = end - start;
    if (trimmed_len == 0) return -1;

    /* If paused ("WAIT!"), a remote submission acts as a live Redirection (or Resume)! */
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
        if ((trimmed_len == 6 && _strnicmp(utf8 + start, "resume", 6) == 0) ||
            (trimmed_len == 8 && _strnicmp(utf8 + start, "continue", 8) == 0)) {
            sb_gui_resume_pause();
        } else {
            sb_gui_redirect_pause(utf8 + start, trimmed_len);
        }
        return 0;
    }

    EnterCriticalSection(&g_cs);
    if (InterlockedCompareExchange(&g_busy, 0, 0) != 0 || g_submitted_len > 0) {
        LeaveCriticalSection(&g_cs);
        return -2;
    }
    size_t n = trimmed_len < sizeof(g_submitted_input) - 1 ? trimmed_len : sizeof(g_submitted_input) - 1;
    memcpy(g_submitted_input, utf8 + start, n);
    g_submitted_input[n] = '\0';
    g_submitted_len = (uint64_t)n;
    LeaveCriticalSection(&g_cs);
    InterlockedExchange(&g_last_turn_remote, 1);
    InterlockedExchange(&g_sb_stop_flag, 0);
    push_event(EVT_SEND);
    return 0;
}

void sb_gui_trigger_remote_stop(void) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_COMMAND, MAKEWPARAM(ID_STOP, BN_CLICKED), 0);
}

int sb_gui_is_voice_on(void) {
    return g_voice_on ? 1 : 0;
}

void sb_gui_toggle_remote_mic(void) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_COMMAND, MAKEWPARAM(MENU_TRAY_MIC, 0), 0);
}

void sb_gui_get_voice_status(int *out_level, char *out_text, size_t cap) {
    if (out_level) *out_level = sb_voice_get_level();
    if (out_text && cap > 0) {
        out_text[0] = '\0';
        WideCharToMultiByte(CP_UTF8, 0, g_voice_live_text, -1, out_text, (int)cap, NULL, NULL);
    }
}

void sb_gui_answer_remote_confirm(int allow) {
    InterlockedExchange(&g_rem_confirm_ans, allow ? 1 : 0);
    if (g_rem_confirm_evt) SetEvent(g_rem_confirm_evt);
}

static void wide_to_utf8_safe(const wchar_t *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src || !src[0]) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)cap, NULL, NULL);
    if (n <= 0) dst[0] = '\0';
}

void sb_gui_snapshot_remote_state(
    int *out_busy,
    int *out_done_state,
    char *out_done_msg, size_t done_cap,
    char *out_status, size_t status_cap,
    char *out_log, size_t log_cap,
    char *out_confirm, size_t confirm_cap
) {
    if (out_busy) *out_busy = (int)InterlockedCompareExchange(&g_busy, 0, 0);
    if (g_cs_init) {
        EnterCriticalSection(&g_cs);
        if (out_done_state) *out_done_state = g_done_state;
        wide_to_utf8_safe(g_done_msg, out_done_msg, done_cap);
        wide_to_utf8_safe(g_status_text, out_status, status_cap);
        if (out_log && log_cap > 0) {
            size_t n = g_rem_log_len < log_cap - 1 ? g_rem_log_len : log_cap - 1;
            const char *src = g_rem_log_tail + (g_rem_log_len - n);
            while (n > 0 && (((unsigned char)*src & 0xC0) == 0x80)) {
                src++;
                n--;
            }
            memcpy(out_log, src, n);
            out_log[n] = '\0';
        }
        if (out_confirm && confirm_cap > 0) {
            strncpy_s(out_confirm, confirm_cap, g_rem_confirm_text, _TRUNCATE);
        }
        LeaveCriticalSection(&g_cs);
    }
}

void sb_gui_set_ui_prefs(int32_t mini, int32_t pinned, int32_t vtrig, int32_t vtts) {
    if (!g_hwnd) return;
    int32_t vis  = (vtts >> 8) & 3;
    int32_t pers = (vtts >> 10) & 1;
    int32_t nl   = (vtts >> 11) & 1;
    int32_t tts  = vtts & 3;
    int32_t bits = (mini ? 1 : 0) | ((pinned ? 1 : 0) << 1) | ((vtrig & 3) << 2) | ((tts & 3) << 4) | ((vis & 3) << 6) | (pers << 8) | (nl << 9);
    PostMessageW(g_hwnd, WM_SB_SET_UI_PREFS, (WPARAM)bits, 0);
}

int32_t sb_gui_get_ui_prefs(void) {
    int32_t mini = g_mini_mode ? 1 : 0;
    int32_t pin  = (InterlockedCompareExchange(&g_pinned, 0, 0) != 0) ? 1 : 0;
    int32_t vt   = g_voice_trigger_idx & 3;
    int32_t tts  = g_voice_tts_idx & 3;
    int32_t vis  = (int32_t)(InterlockedCompareExchange(&g_vision_mode, 0, 0) & 3);
    int32_t pers = (InterlockedCompareExchange(&g_sb_persistent, 0, 0) != 0) ? 1 : 0;
    int32_t nl   = (InterlockedCompareExchange(&g_prefer_no_login, 0, 0) != 0) ? 1 : 0;
    return mini | (pin << 1) | (vt << 2) | (tts << 4) | (vis << 6) | (pers << 8) | (nl << 9);
}

int32_t sb_gui_check_pause(void) {
    if (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) == 0) return 0;
    if (!g_pause_evt) g_pause_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_pause_evt) return 0;
    ResetEvent(g_pause_evt);
    InterlockedExchange(&g_pause_action, 0);
    while (InterlockedCompareExchange(&g_sb_pause_flag, 0, 0) != 0) {
        if (InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0 ||
            InterlockedCompareExchange(&g_closed, 0, 0) != 0) {
            InterlockedExchange(&g_sb_pause_flag, 0);
            return -1;
        }
        if (WaitForSingleObject(g_pause_evt, 100) == WAIT_OBJECT_0) break;
    }
    if (InterlockedCompareExchange(&g_sb_stop_flag, 0, 0) != 0) return -1;
    LONG act = InterlockedCompareExchange(&g_pause_action, 0, 0);
    if (act == 2) return 2;
    if (act == 3) return -1;
    return 1;
}

int32_t sb_gui_pause_for_human(const uint8_t *ptr, uint64_t len) {
    if (!g_hwnd) return 1;
    InterlockedExchange(&g_sb_pause_flag, 1);
    wchar_t *wtext = NULL;
    if (ptr && len > 0) {
        utf8_to_wide_alloc(ptr, len, &wtext);
    }
    if (!PostMessageW(g_hwnd, WM_SB_VOICE_WAIT, 1, (LPARAM)wtext)) {
        if (wtext) free(wtext);
    }
    return sb_gui_check_pause();
}

uint64_t sb_gui_take_redirect(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    EnterCriticalSection(&g_cs);
    uint64_t n = g_redirect_len;
    if (n > cap) n = cap;
    if (n > 0) memcpy(buf, g_redirect_input, (size_t)n);
    g_redirect_len = 0;
    g_redirect_input[0] = '\0';
    LeaveCriticalSection(&g_cs);
    return n;
}

void sb_gui_close(void) {
    cancel_pause_wait();
    sb_gui_answer_remote_confirm(0);
    if (g_hwnd) {
        PostMessageW(g_hwnd, WM_SB_CLOSE, 0, 0);
    }
    if (g_ui_thread) {
        WaitForSingleObject(g_ui_thread, 3000);
        CloseHandle(g_ui_thread);
        g_ui_thread = NULL;
    }
    if (g_ui_ready) { CloseHandle(g_ui_ready); g_ui_ready = NULL; }
    if (g_evt_signal) { CloseHandle(g_evt_signal); g_evt_signal = NULL; }
    if (g_rem_confirm_evt) { CloseHandle(g_rem_confirm_evt); g_rem_confirm_evt = NULL; }
    if (g_pause_evt) { CloseHandle(g_pause_evt); g_pause_evt = NULL; }
}
