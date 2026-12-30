#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <sapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wctype.h>

/* Bridge hooks from win32_bridge.c / win32_gui.c */
extern volatile LONG g_sb_stop_flag;
extern volatile LONG g_sb_pause_flag;
extern int  sb_gui_is_busy(void);
extern int  sb_gui_is_paused(void);
extern void sb_gui_answer_remote_confirm(int allow);

/* Messages posted back to SkyBloodMainWindow (must match win32_gui.c) */
#define WM_SB_VOICE_SPEAKING    (WM_APP + 11)
#define WM_SB_VOICE_PARTIAL     (WM_APP + 12)
#define WM_SB_VOICE_FINAL       (WM_APP + 13)
#define WM_SB_VOICE_ERR         (WM_APP + 14)
#define WM_SB_VOICE_URGENT_STOP (WM_APP + 16)
#define WM_SB_VOICE_WAIT        (WM_APP + 18)

/* Urgent stop layer tags sent in wParam of WM_SB_VOICE_URGENT_STOP */
#define URGENT_LAYER_FAST_GRAMMAR 1
#define URGENT_LAYER_RAISED_VOICE 2
#define URGENT_LAYER_ACOUSTIC     3

/* Grammar & Rule IDs for dual-grammar SAPI architecture */
#define GRAM_ID_DICTATION   1
#define GRAM_ID_URGENT      2
#define RULE_ID_URGENT_STOP 100 /* Explicit hard-stop phrases */
#define RULE_ID_URGENT_EXCL 101 /* Short exclamations (NO!/HEY!/WHOA! — raised voice only) */
#define RULE_ID_URGENT_WAIT 102 /* Smart Wait/Pause for quick redirection */

static HANDLE g_voice_thread = NULL;
static HANDLE g_voice_stop_evt = NULL;
static volatile LONG g_voice_running = 0;
static volatile LONG g_voice_level = 0;      /* Live SAPI mic RMS level 0..100 */
static volatile LONG g_voice_urgent_lvl = 0; /* 1 when vocal energy spikes above normal speech */
static volatile LONG64 g_last_tts_ms = 0;    /* Echo guard timestamp */

int sb_voice_get_level(void) {
    return (int)InterlockedCompareExchange(&g_voice_level, 0, 0);
}

int sb_voice_is_urgent_level(void) {
    return (int)InterlockedCompareExchange(&g_voice_urgent_lvl, 0, 0);
}

static wchar_t *dup_wstr(const wchar_t *s) {
    if (!s) return NULL;
    size_t n = wcslen(s) + 1;
    wchar_t *p = (wchar_t *)malloc(n * sizeof(wchar_t));
    if (p) memcpy(p, s, n * sizeof(wchar_t));
    return p;
}

static void post_voice_str(HWND hwnd, UINT msg, WPARAM wp, const wchar_t *s) {
    if (!hwnd || !s || !s[0]) return;
    wchar_t *cp = dup_wstr(s);
    if (cp && !PostMessageW(hwnd, msg, wp, (LPARAM)cp)) {
        free(cp);
    }
}

static int is_word_ch(wchar_t c) {
    return iswalnum(c) || c == L'\'';
}

/* Case-insensitive whole-word / phrase matcher so "stopwatch" or "awaiting" never false-triggers. */
static int has_whole_phrase_ci(const wchar_t *hay, const wchar_t *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t hlen = wcslen(hay);
    size_t nlen = wcslen(needle);
    if (nlen > hlen) return 0;
    for (size_t i = 0; i <= hlen - nlen; i++) {
        if (_wcsnicmp(hay + i, needle, nlen) == 0) {
            int left_ok  = (i == 0) || !is_word_ch(hay[i - 1]);
            int right_ok = (i + nlen == hlen) || !is_word_ch(hay[i + nlen]);
            if (left_ok && right_ok) return 1;
        }
    }
    return 0;
}

/* Returns 1 if phrase is a Smart Wait/Pause cue ("wait", "hold on", "pause", "attends") while busy. */
static int match_wait_text(const wchar_t *text, int is_busy) {
    if (!is_busy || !text || !text[0]) return 0;
    static const wchar_t *kWaitCues[] = {
        L"wait", L"hold on", L"hold it", L"pause", L"attends"
    };
    for (size_t i = 0; i < sizeof(kWaitCues) / sizeof(kWaitCues[0]); i++) {
        if (has_whole_phrase_ci(text, kWaitCues[i])) return 1;
    }
    return 0;
}

/* Returns urgent hard-stop layer ID (1 or 2) if text matches a hard stop, or 0 if not. */
static int match_urgent_text(const wchar_t *text, int is_busy, int urgent_tone) {
    if (!text || !text[0]) return 0;

    if (has_whole_phrase_ci(text, L"emergency stop") ||
        has_whole_phrase_ci(text, L"stop now") ||
        has_whole_phrase_ci(text, L"abort")) {
        return urgent_tone ? URGENT_LAYER_RAISED_VOICE : URGENT_LAYER_FAST_GRAMMAR;
    }

    if (!is_busy) {
        size_t len = wcslen(text);
        if (len <= 12 && has_whole_phrase_ci(text, L"stop")) {
            return urgent_tone ? URGENT_LAYER_RAISED_VOICE : URGENT_LAYER_FAST_GRAMMAR;
        }
        return 0;
    }

    static const wchar_t *kBusyUrgent[] = {
        L"stop", L"halt", L"freeze", L"cancel",
        L"emergency", L"don't", L"dont",
        L"stop it", L"arr\x00EAte", L"arrete", L"stoppe"
    };
    for (size_t i = 0; i < sizeof(kBusyUrgent) / sizeof(kBusyUrgent[0]); i++) {
        if (has_whole_phrase_ci(text, kBusyUrgent[i])) {
            return urgent_tone ? URGENT_LAYER_RAISED_VOICE : URGENT_LAYER_FAST_GRAMMAR;
        }
    }

    if (urgent_tone) {
        static const wchar_t *kLoudExclamations[] = {
            L"no", L"hey", L"whoa", L"woah",
            L"back", L"oh no", L"non", L"eh", L"yo"
        };
        for (size_t i = 0; i < sizeof(kLoudExclamations) / sizeof(kLoudExclamations[0]); i++) {
            if (has_whole_phrase_ci(text, kLoudExclamations[i])) {
                return URGENT_LAYER_RAISED_VOICE;
            }
        }
    }
    return 0;
}

/* Layer 1: Build a tiny 3-rule SAPI CFG command grammar (~60-120 ms fast-track matching
   while SkyBlood is actively running — pauses 100k-word dictation during runs!). */
static ISpRecoGrammar *build_urgent_grammar(ISpRecoContext *ctx) {
    ISpRecoGrammar *g = NULL;
    if (FAILED(ISpRecoContext_CreateGrammar(ctx, GRAM_ID_URGENT, &g)) || !g) return NULL;

    SPSTATEHANDLE h_stop = NULL;
    if (SUCCEEDED(ISpRecoGrammar_GetRule(g, L"UrgentStop", RULE_ID_URGENT_STOP,
                                         SPRAF_TopLevel | SPRAF_Active, TRUE, &h_stop)) && h_stop) {
        static const wchar_t *kStopPhrases[] = {
            L"stop", L"freeze", L"abort", L"halt", L"cancel",
            L"emergency stop", L"stop now", L"stop it", L"don't"
        };
        for (size_t i = 0; i < sizeof(kStopPhrases) / sizeof(kStopPhrases[0]); i++) {
            ISpRecoGrammar_AddWordTransition(g, h_stop, NULL, kStopPhrases[i], L" ", SPWT_LEXICAL, 1.0f, NULL);
        }
    }

    SPSTATEHANDLE h_wait = NULL;
    if (SUCCEEDED(ISpRecoGrammar_GetRule(g, L"UrgentWait", RULE_ID_URGENT_WAIT,
                                         SPRAF_TopLevel | SPRAF_Active, TRUE, &h_wait)) && h_wait) {
        static const wchar_t *kWaitPhrases[] = {
            L"wait", L"hold on", L"hold it", L"pause"
        };
        for (size_t i = 0; i < sizeof(kWaitPhrases) / sizeof(kWaitPhrases[0]); i++) {
            ISpRecoGrammar_AddWordTransition(g, h_wait, NULL, kWaitPhrases[i], L" ", SPWT_LEXICAL, 1.0f, NULL);
        }
    }

    SPSTATEHANDLE h_excl = NULL;
    if (SUCCEEDED(ISpRecoGrammar_GetRule(g, L"UrgentExclaim", RULE_ID_URGENT_EXCL,
                                         SPRAF_TopLevel | SPRAF_Active, TRUE, &h_excl)) && h_excl) {
        static const wchar_t *kExclPhrases[] = {
            L"no", L"hey", L"whoa", L"back", L"oh no"
        };
        for (size_t i = 0; i < sizeof(kExclPhrases) / sizeof(kExclPhrases[0]); i++) {
            ISpRecoGrammar_AddWordTransition(g, h_excl, NULL, kExclPhrases[i], L" ", SPWT_LEXICAL, 1.0f, NULL);
        }
    }

    if (FAILED(ISpRecoGrammar_Commit(g, 0))) {
        ISpRecoGrammar_Release(g);
        return NULL;
    }
    /* Start inactive — activates automatically the instant sb_gui_is_busy() becomes 1. */
    ISpRecoGrammar_SetRuleState(g, NULL, NULL, SPRS_INACTIVE);
    return g;
}

static void trigger_urgent_voice_stop(HWND hwnd, const wchar_t *heard, int layer) {
    /* Sub-1ms atomic halt directly from the audio thread — never waits on UI queue. */
    InterlockedExchange(&g_sb_stop_flag, 1);
    sb_gui_answer_remote_confirm(0);
    post_voice_str(hwnd, WM_SB_VOICE_URGENT_STOP, (WPARAM)layer,
                   (heard && heard[0]) ? heard : L"STOP");
}

static void trigger_voice_wait(HWND hwnd, const wchar_t *heard) {
    /* Sub-1ms atomic pause -> flips SAPI back to Dictation for quick redirection! */
    InterlockedExchange(&g_sb_pause_flag, 1);
    post_voice_str(hwnd, WM_SB_VOICE_WAIT, 0, (heard && heard[0]) ? heard : L"WAIT");
}

static DWORD WINAPI voice_thread_main(LPVOID param) {
    HWND hwnd = (HWND)param;
    HRESULT hr_com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr_com)) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Voice init failed (COM)");
        InterlockedExchange(&g_voice_running, 0);
        return 1;
    }

    ISpRecognizer *rec = NULL;
    ISpRecoContext *ctx = NULL;
    ISpRecoGrammar *gram_dict = NULL;
    ISpRecoGrammar *gram_urgent = NULL;
    int dict_active = 0;
    int urgent_active = 0;

    HRESULT hr = CoCreateInstance(&CLSID_SpInprocRecognizer, NULL, CLSCTX_ALL, &IID_ISpRecognizer, (void **)&rec);
    if (FAILED(hr) || !rec) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Windows Speech Recognizer unavailable");
        goto cleanup;
    }

    /* Snappier end-of-utterance response for urgent single words like "Stop!" / "Wait!" */
    ISpRecognizer_SetPropertyNum(rec, SPPROP_RESPONSE_SPEED, 140);
    ISpRecognizer_SetPropertyNum(rec, SPPROP_COMPLEX_RESPONSE_SPEED, 420);

    /* Bind default Windows microphone */
    int input_ok = 0;
    ISpObjectTokenCategory *cat = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_SpObjectTokenCategory, NULL, CLSCTX_ALL, &IID_ISpObjectTokenCategory, (void **)&cat)) && cat) {
        if (SUCCEEDED(ISpObjectTokenCategory_SetId(cat, L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\AudioInput", FALSE))) {
            LPWSTR def_id = NULL;
            if (SUCCEEDED(ISpObjectTokenCategory_GetDefaultTokenId(cat, &def_id)) && def_id) {
                ISpObjectToken *tok = NULL;
                if (SUCCEEDED(CoCreateInstance(&CLSID_SpObjectToken, NULL, CLSCTX_ALL, &IID_ISpObjectToken, (void **)&tok)) && tok) {
                    if (SUCCEEDED(ISpObjectToken_SetId(tok, NULL, def_id, FALSE))) {
                        if (SUCCEEDED(ISpRecognizer_SetInput(rec, (IUnknown *)tok, TRUE))) {
                            input_ok = 1;
                        }
                    }
                    ISpObjectToken_Release(tok);
                }
                CoTaskMemFree(def_id);
            }
        }
        ISpObjectTokenCategory_Release(cat);
    }
    if (!input_ok) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"No default microphone input available");
        goto cleanup;
    }

    hr = ISpRecognizer_CreateRecoContext(rec, &ctx);
    if (FAILED(hr) || !ctx) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Could not create speech context");
        goto cleanup;
    }

    ULONGLONG interest = SPFEI(SPEI_SOUND_START)      | SPFEI(SPEI_SOUND_END) |
                         SPFEI(SPEI_PHRASE_START)     | SPFEI(SPEI_HYPOTHESIS) |
                         SPFEI(SPEI_RECOGNITION)      | SPFEI(SPEI_FALSE_RECOGNITION) |
                         SPFEI(SPEI_SR_AUDIO_LEVEL)   | SPFEI(SPEI_INTERFERENCE);
    ISpRecoContext_SetInterest(ctx, interest, interest);
    ISpRecoContext_SetNotifyWin32Event(ctx);

    /* Grammar #1: Free-form dictation (used while idle) */
    hr = ISpRecoContext_CreateGrammar(ctx, GRAM_ID_DICTATION, &gram_dict);
    if (FAILED(hr) || !gram_dict) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Could not create dictation grammar");
        goto cleanup;
    }
    hr = ISpRecoGrammar_LoadDictation(gram_dict, NULL, SPLO_STATIC);
    if (FAILED(hr)) {
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Speech dictation pack missing");
        goto cleanup;
    }

    /* Grammar #2 (Layer 1): Fast-track 18-phrase urgent command grammar (used while busy) */
    gram_urgent = build_urgent_grammar(ctx);

    /* Activate initial grammar based on whether SkyBlood is currently busy */
    int cur_busy = sb_gui_is_busy();
    if (cur_busy && gram_urgent) {
        if (SUCCEEDED(ISpRecoGrammar_SetRuleState(gram_urgent, NULL, NULL, SPRS_ACTIVE))) {
            urgent_active = 1;
        }
    } else {
        hr = ISpRecoGrammar_SetDictationState(gram_dict, SPRS_ACTIVE);
        if (FAILED(hr)) {
            post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Could not activate microphone listening");
            goto cleanup;
        }
        dict_active = 1;
    }

    HANDLE h_sapi = ISpRecoContext_GetNotifyEventHandle(ctx);
    HANDLE waits[2] = { g_voice_stop_evt, h_sapi };

    /* Layer 2 (Adaptive vocal intensity) & Layer 3 (Sustained shout / double-burst acoustic reflex) */
    float speech_ema = 34.0f;
    int utt_peak = 0;
    int utt_too_loud = 0;
    int utt_already_stopped = 0;
    int in_sound = 0;
    ULONGLONG loud_since_ms = 0;   /* Continuous high-energy start time (rejects <300ms bangs/coughs) */
    ULONGLONG last_burst_ms = 0;   /* Previous loud burst timestamp (for urgent double-burst "hey! hey!") */
    int burst_armed_dip = 0;       /* Saw energy dip between burst #1 and burst #2 */

    while (InterlockedCompareExchange(&g_voice_running, 0, 0) != 0) {
        /* Switch dynamically between Idle/Paused Dictation (100k words) and Busy Fast-Track (18 urgent phrases). */
        int now_want_urgent = sb_gui_is_busy() && !sb_gui_is_paused();
        if (gram_urgent && now_want_urgent != cur_busy) {
            cur_busy = now_want_urgent;
            if (cur_busy) {
                if (dict_active) {
                    ISpRecoGrammar_SetDictationState(gram_dict, SPRS_INACTIVE);
                    dict_active = 0;
                }
                if (!urgent_active) {
                    if (SUCCEEDED(ISpRecoGrammar_SetRuleState(gram_urgent, NULL, NULL, SPRS_ACTIVE))) {
                        urgent_active = 1;
                    }
                }
                /* Reset acoustic reflex state at start of each busy run */
                utt_already_stopped = 0;
                loud_since_ms = 0;
                last_burst_ms = 0;
                burst_armed_dip = 0;
            } else {
                if (urgent_active) {
                    ISpRecoGrammar_SetRuleState(gram_urgent, NULL, NULL, SPRS_INACTIVE);
                    urgent_active = 0;
                }
                if (!dict_active) {
                    if (SUCCEEDED(ISpRecoGrammar_SetDictationState(gram_dict, SPRS_ACTIVE))) {
                        dict_active = 1;
                    }
                }
            }
        }

        /* Tighter 60ms poll when busy or armed so grammar switch & reflexes stay razor-sharp */
        DWORD wait_ms = cur_busy ? 60 : 120;
        DWORD w = WaitForMultipleObjects(h_sapi ? 2 : 1, waits, FALSE, wait_ms);
        if (w == WAIT_OBJECT_0) break;
        if (w != WAIT_OBJECT_0 + 1) continue;

        SPEVENT ev;
        memset(&ev, 0, sizeof(ev));
        ULONG fetched = 0;
        while (ISpRecoContext_GetEvents(ctx, 1, &ev, &fetched) == S_OK && fetched == 1) {
            ULONGLONG now_ms = GetTickCount64();
            int is_busy = sb_gui_is_busy();
            int echo_guard = ((now_ms - (ULONGLONG)InterlockedCompareExchange64(&g_last_tts_ms, 0, 0)) < 1800ULL);

            if (ev.eEventId == SPEI_SR_AUDIO_LEVEL) {
                int lvl = (int)ev.wParam;
                if (lvl < 0) lvl = 0;
                if (lvl > 100) lvl = 100;
                InterlockedExchange(&g_voice_level, lvl);
                if (in_sound && lvl > utt_peak) utt_peak = lvl;
                int spike = (lvl >= 60) || (lvl >= 38 && (float)lvl >= speech_ema * 1.55f);
                InterlockedExchange(&g_voice_urgent_lvl, (in_sound && (spike || utt_too_loud)) ? 1 : 0);

                /* Layer 3: Acoustic Sustained-Shout / Double-Burst Emergency Reflex (wordless fallback).
                   Only fires while actively automating (not already paused), outside TTS echo window. */
                if (is_busy && !sb_gui_is_paused() && in_sound && !utt_already_stopped && !echo_guard) {
                    int very_loud = utt_too_loud || (lvl >= 78) || (lvl >= 68 && (float)lvl >= speech_ema * 2.15f);
                    if (very_loud) {
                        if (loud_since_ms == 0) loud_since_ms = now_ms;
                        if (now_ms - loud_since_ms >= 300ULL) {
                            utt_already_stopped = 1;
                            trigger_urgent_voice_stop(hwnd, L"sustained loud voice", URGENT_LAYER_ACOUSTIC);
                        } else if (burst_armed_dip && last_burst_ms > 0 && (now_ms - last_burst_ms) <= 900ULL) {
                            utt_already_stopped = 1;
                            trigger_urgent_voice_stop(hwnd, L"urgent double-burst", URGENT_LAYER_ACOUSTIC);
                        }
                    } else {
                        if (loud_since_ms > 0 && (now_ms - loud_since_ms) >= 60ULL) {
                            last_burst_ms = now_ms;
                            burst_armed_dip = 0;
                        }
                        if (last_burst_ms > 0 && lvl < 48 && (now_ms - last_burst_ms) >= 100ULL) {
                            burst_armed_dip = 1;
                        }
                        loud_since_ms = 0;
                    }
                }
            } else if (ev.eEventId == SPEI_INTERFERENCE) {
                if ((SPINTERFERENCE)ev.lParam == SPINTERFERENCE_TOOLOUD) {
                    utt_too_loud = 1;
                    InterlockedExchange(&g_voice_urgent_lvl, 1);
                    if (is_busy && in_sound && loud_since_ms == 0 && !echo_guard) {
                        loud_since_ms = now_ms;
                    }
                }
            } else if (ev.eEventId == SPEI_SOUND_START) {
                in_sound = 1;
                utt_peak = (int)InterlockedCompareExchange(&g_voice_level, 0, 0);
                utt_too_loud = 0;
                utt_already_stopped = 0;
                loud_since_ms = 0;
                PostMessageW(hwnd, WM_SB_VOICE_SPEAKING, 1, 0);
            } else if (ev.eEventId == SPEI_PHRASE_START) {
                in_sound = 1;
            } else if (ev.eEventId == SPEI_SOUND_END) {
                in_sound = 0;
                loud_since_ms = 0;
                InterlockedExchange(&g_voice_level, 0);
                InterlockedExchange(&g_voice_urgent_lvl, 0);
                PostMessageW(hwnd, WM_SB_VOICE_SPEAKING, 0, 0);
            } else if (ev.eEventId == SPEI_HYPOTHESIS ||
                       ev.eEventId == SPEI_RECOGNITION ||
                       ev.eEventId == SPEI_FALSE_RECOGNITION) {
                ISpRecoResult *res = (ISpRecoResult *)ev.lParam;
                if (res) {
                    int urgent_tone = utt_too_loud || utt_peak >= 62 ||
                                      (utt_peak >= 38 && (float)utt_peak >= speech_ema * 1.55f);

                    float conf = 1.0f;
                    ULONGLONG gram_id = 0;
                    ULONG rule_id = 0;
                    SPPHRASE *phr = NULL;
                    if (SUCCEEDED(ISpRecoResult_GetPhrase(res, &phr)) && phr) {
                        conf = phr->Rule.SREngineConfidence;
                        gram_id = phr->ullGrammarID;
                        rule_id = phr->Rule.ulId;
                        CoTaskMemFree(phr);
                    }

                    LPWSTR text = NULL;
                    if (SUCCEEDED(ISpRecoResult_GetText(res, (ULONG)SP_GETWHOLEPHRASE, (ULONG)SP_GETWHOLEPHRASE, TRUE, &text, NULL)) && text) {
                        int is_paused = sb_gui_is_paused();
                        int hit_wait = 0;
                        int hit_layer = 0;

                        /* Layer 1: Fast-Track Urgent Command Grammar hit while busy (and not already paused) */
                        if (gram_id == GRAM_ID_URGENT && is_busy && !is_paused) {
                            if (rule_id == RULE_ID_URGENT_WAIT) {
                                if (ev.eEventId == SPEI_HYPOTHESIS || conf < 0.0f || conf >= 0.25f) {
                                    hit_wait = 1;
                                }
                            } else if (rule_id == RULE_ID_URGENT_STOP) {
                                if (ev.eEventId == SPEI_HYPOTHESIS || conf < 0.0f || conf >= 0.25f) {
                                    hit_layer = urgent_tone ? URGENT_LAYER_RAISED_VOICE : URGENT_LAYER_FAST_GRAMMAR;
                                }
                            } else if (rule_id == RULE_ID_URGENT_EXCL) {
                                if (urgent_tone && (ev.eEventId == SPEI_HYPOTHESIS || conf < 0.0f || conf >= 0.25f)) {
                                    hit_layer = URGENT_LAYER_RAISED_VOICE;
                                }
                            }
                        }

                        /* Layer 2: Text & intonation fallback (covers dictation partials, idle stop, French, clipped yells) */
                        if (!hit_wait && hit_layer == 0 && !is_paused) {
                            if (match_wait_text(text, is_busy)) {
                                hit_wait = 1;
                            } else {
                                hit_layer = match_urgent_text(text, is_busy, urgent_tone);
                            }
                        } else if (is_paused && (ev.eEventId == SPEI_HYPOTHESIS || ev.eEventId == SPEI_RECOGNITION)) {
                            /* While paused, explicit hard stop still cancels immediately; everything else flows to Dictation final for redirect/resume! */
                            if (has_whole_phrase_ci(text, L"emergency stop") || has_whole_phrase_ci(text, L"abort")) {
                                hit_layer = URGENT_LAYER_FAST_GRAMMAR;
                            }
                        }

                        if (hit_wait) {
                            if (!utt_already_stopped && !echo_guard) {
                                utt_already_stopped = 1;
                                trigger_voice_wait(hwnd, text);
                            }
                        } else if (hit_layer != 0) {
                            if (!utt_already_stopped && !echo_guard) {
                                utt_already_stopped = 1;
                                trigger_urgent_voice_stop(hwnd, text, hit_layer);
                            }
                        } else if (gram_id != GRAM_ID_URGENT && ev.eEventId == SPEI_HYPOTHESIS) {
                            if (!utt_already_stopped) {
                                post_voice_str(hwnd, WM_SB_VOICE_PARTIAL, (WPARAM)(urgent_tone ? 1 : 0), text);
                            }
                        } else if (gram_id != GRAM_ID_URGENT && ev.eEventId == SPEI_RECOGNITION && !utt_already_stopped) {
                            float min_conf = urgent_tone ? 0.28f : 0.38f;
                            int accept = (conf < 0.0f || conf >= min_conf) && wcslen(text) >= 3;
                            if (accept) {
                                if (!urgent_tone && utt_peak >= 12 && utt_peak <= 75) {
                                    speech_ema = speech_ema * 0.85f + (float)utt_peak * 0.15f;
                                    if (speech_ema < 18.0f) speech_ema = 18.0f;
                                    if (speech_ema > 62.0f) speech_ema = 62.0f;
                                }
                                post_voice_str(hwnd, WM_SB_VOICE_FINAL, (WPARAM)(urgent_tone ? 1 : 0), text);
                            }
                        }
                        CoTaskMemFree(text);
                    }
                    ISpRecoResult_Release(res);
                }
            } else if (ev.elParamType == SPET_LPARAM_IS_OBJECT && ev.lParam) {
                IUnknown_Release((IUnknown *)ev.lParam);
            }
            memset(&ev, 0, sizeof(ev));
        }
    }

cleanup:
    InterlockedExchange(&g_voice_level, 0);
    InterlockedExchange(&g_voice_urgent_lvl, 0);
    if (gram_urgent) {
        if (urgent_active) ISpRecoGrammar_SetRuleState(gram_urgent, NULL, NULL, SPRS_INACTIVE);
        ISpRecoGrammar_Release(gram_urgent);
    }
    if (gram_dict) {
        if (dict_active) ISpRecoGrammar_SetDictationState(gram_dict, SPRS_INACTIVE);
        ISpRecoGrammar_Release(gram_dict);
    }
    if (ctx) ISpRecoContext_Release(ctx);
    if (rec) ISpRecognizer_Release(rec);
    CoUninitialize();
    InterlockedExchange(&g_voice_running, 0);
    return 0;
}

int sb_voice_start(HWND hwnd) {
    if (InterlockedCompareExchange(&g_voice_running, 0, 0) != 0) return 0;
    if (g_voice_thread) {
        WaitForSingleObject(g_voice_thread, 1500);
        CloseHandle(g_voice_thread);
        g_voice_thread = NULL;
    }
    if (!g_voice_stop_evt) {
        g_voice_stop_evt = CreateEventW(NULL, TRUE, FALSE, NULL);
    } else {
        ResetEvent(g_voice_stop_evt);
    }
    InterlockedExchange(&g_voice_level, 0);
    InterlockedExchange(&g_voice_urgent_lvl, 0);
    InterlockedExchange(&g_voice_running, 1);
    g_voice_thread = CreateThread(NULL, 0, voice_thread_main, (LPVOID)hwnd, 0, NULL);
    if (!g_voice_thread) {
        InterlockedExchange(&g_voice_running, 0);
        return -1;
    }
    return 0;
}

void sb_voice_stop(void) {
    InterlockedExchange(&g_voice_running, 0);
    InterlockedExchange(&g_voice_level, 0);
    InterlockedExchange(&g_voice_urgent_lvl, 0);
    if (g_voice_stop_evt) SetEvent(g_voice_stop_evt);
    if (g_voice_thread) {
        WaitForSingleObject(g_voice_thread, 2500);
        CloseHandle(g_voice_thread);
        g_voice_thread = NULL;
    }
    if (g_voice_stop_evt) {
        CloseHandle(g_voice_stop_evt);
        g_voice_stop_evt = NULL;
    }
}

/* Lightweight lazy async TTS (zero RAM unless user selects TTS: Brief or TTS: Think).
   Prefers Windows 10/11 OneCore natural voices (Linda/Zira/Mark for EN, Caroline/Nathalie for FR)
   with automatic clean fallback to legacy SAPI voices. */
static ISpVoice *g_tts_voice = NULL;
static int g_tts_com_init = 0;
static int g_tts_lang_cur = 0; /* 1=EN, 2=FR */

static int try_bind_voice_token(ISpVoice *v, const wchar_t *token_id) {
    ISpObjectToken *tok = NULL;
    if (FAILED(CoCreateInstance(&CLSID_SpObjectToken, NULL, CLSCTX_ALL, &IID_ISpObjectToken, (void **)&tok)) || !tok) {
        return 0;
    }
    int ok = 0;
    if (SUCCEEDED(ISpObjectToken_SetId(tok, NULL, token_id, FALSE))) {
        if (SUCCEEDED(ISpVoice_SetVoice(v, tok))) {
            ok = 1;
        }
    }
    ISpObjectToken_Release(tok);
    return ok;
}

static int text_looks_french(const wchar_t *s) {
    if (!s) return 0;
    for (const wchar_t *p = s; *p; p++) {
        wchar_t c = *p;
        if (c == 0x00E9 || c == 0x00E8 || c == 0x00EA || c == 0x00E0 ||
            c == 0x00E7 || c == 0x00F4 || c == 0x00FB || c == 0x00EE ||
            c == 0x00C9 || c == 0x00C8 || c == 0x00C0) {
            return 1;
        }
    }
    return 0;
}

static void select_natural_voice(ISpVoice *v, int want_fr) {
    int target_lang = want_fr ? 2 : 1;
    if (g_tts_lang_cur == target_lang) return;
    if (want_fr) {
        static const wchar_t *kFr[] = {
            L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_frCA_CarolineM",
            L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_frCA_NathalieM",
            L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_frFR_HortenseM",
        };
        for (size_t i = 0; i < sizeof(kFr) / sizeof(kFr[0]); i++) {
            if (try_bind_voice_token(v, kFr[i])) { g_tts_lang_cur = 2; return; }
        }
    }
    static const wchar_t *kEn[] = {
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_enCA_LindaM",
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_enUS_ZiraM",
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_enUS_MarkM",
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens\\TTS_MS_EN-US_ZIRA_11.0",
    };
    for (size_t i = 0; i < sizeof(kEn) / sizeof(kEn[0]); i++) {
        if (try_bind_voice_token(v, kEn[i])) { g_tts_lang_cur = 1; return; }
    }
    g_tts_lang_cur = 1;
}

void sb_voice_speak_async(const wchar_t *text) {
    if (!text || !text[0]) return;
    if (!g_tts_voice) {
        HRESULT hr_c = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hr_c)) g_tts_com_init = 1;
        if (SUCCEEDED(CoCreateInstance(&CLSID_SpVoice, NULL, CLSCTX_ALL, &IID_ISpVoice, (void **)&g_tts_voice)) && g_tts_voice) {
            ISpVoice_SetRate(g_tts_voice, 1);    /* Brisk, natural conversational pace */
            ISpVoice_SetVolume(g_tts_voice, 88); /* Warm, non-jarring volume */
        }
    }
    if (g_tts_voice) {
        /* Clean UI glyphs & punctuation so speech sounds natural */
        wchar_t clean[320];
        size_t o = 0;
        for (const wchar_t *p = text; *p && o + 2 < 320; p++) {
            wchar_t c = *p;
            if (c == 0x2713 || c == 0x25A0 || c == 0x23F8 || c == 0x2726 || c == L'[' || c == L']') continue;
            if (c == 0x2014 || c == 0x2013) { clean[o++] = L','; clean[o++] = L' '; continue; }
            clean[o++] = c;
        }
        clean[o] = L'\0';
        const wchar_t *s = clean;
        while (*s == L' ' || *s == L'!' || *s == L',') s++;
        if (*s) {
            select_natural_voice(g_tts_voice, text_looks_french(s));
            InterlockedExchange64(&g_last_tts_ms, (LONG64)GetTickCount64());
            ISpVoice_Speak(g_tts_voice, s, SPF_ASYNC | SPF_PURGEBEFORESPEAK, NULL);
        }
    }
}

void sb_voice_speak_stop(void) {
    if (g_tts_voice) {
        ISpVoice_Speak(g_tts_voice, L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, NULL);
    }
}

void sb_voice_tts_cleanup(void) {
    if (g_tts_voice) {
        ISpVoice_Speak(g_tts_voice, L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, NULL);
        ISpVoice_Release(g_tts_voice);
        g_tts_voice = NULL;
    }
    g_tts_lang_cur = 0;
    if (g_tts_com_init) {
        CoUninitialize();
        g_tts_com_init = 0;
    }
}

/* ============================================================================
   Smart PC Mic (WinMM waveIn 16kHz PCM WAV + Local whisper.cpp OR Gemini Audio)
   - Uses WAVE_MAPPER (modern Windows default mic, no legacy SAPI mismatch).
   - Streams live RMS level to g_voice_level (0..100).
   - Auto-stops after ~1.1s of silence once speech is heard (or on manual stop).
   - Priority: 1) Local whisper-cli (0 tokens, offline EN/FR, all backends)
               2) Gemini Audio via agy read_file (0 MB install, EN/FR)
   ============================================================================ */

static HANDLE g_smart_thread = NULL;
static volatile LONG g_smart_running = 0;
static volatile LONG g_smart_stop_req = 0;
static int g_smart_mode = 0; /* 0=Auto (Whisper->Gemini), 1=Force Whisper, 2=Force Gemini Audio */
static HWND g_smart_hwnd = NULL;

static int voice_file_exists_w(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static void voice_exe_dir_w(wchar_t *out, size_t cap) {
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

static int find_whisper_paths(wchar_t *cli_out, size_t cli_cap, wchar_t *mod_out, size_t mod_cap) {
    wchar_t dir[MAX_PATH] = {0};
    voice_exe_dir_w(dir, MAX_PATH);
    static const wchar_t *kBins[] = { L"whisper\\whisper-cli.exe", L"whisper\\main.exe" };
    static const wchar_t *kMods[] = {
        L"whisper\\ggml-base-q5_1.bin",
        L"whisper\\ggml-base.bin",
        L"whisper\\ggml-tiny-q5_1.bin",
        L"whisper\\ggml-tiny.bin",
        L"whisper\\ggml-small-q5_1.bin"
    };
    int got_bin = 0, got_mod = 0;
    for (int i = 0; i < 2; i++) {
        wchar_t p[MAX_PATH];
        swprintf_s(p, MAX_PATH, L"%s\\%s", dir, kBins[i]);
        if (voice_file_exists_w(p)) {
            if (cli_out && cli_cap) wcsncpy_s(cli_out, cli_cap, p, _TRUNCATE);
            got_bin = 1;
            break;
        }
    }
    for (int i = 0; i < 5; i++) {
        wchar_t p[MAX_PATH];
        swprintf_s(p, MAX_PATH, L"%s\\%s", dir, kMods[i]);
        if (voice_file_exists_w(p)) {
            if (mod_out && mod_cap) wcsncpy_s(mod_out, mod_cap, p, _TRUNCATE);
            got_mod = 1;
            break;
        }
    }
    return (got_bin && got_mod) ? 1 : 0;
}

int sb_voice_has_whisper(void) {
    return find_whisper_paths(NULL, 0, NULL, 0);
}

static int write_pcm16_wav(const wchar_t *path, const int16_t *samples, size_t n_samples, uint32_t rate) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    uint32_t data_bytes = (uint32_t)(n_samples * 2);
    uint32_t riff_size = 36u + data_bytes;
    uint16_t fmt = 1, ch = 1, align = 2, bits = 16;
    uint32_t fmt_sz = 16, byte_rate = rate * 2;
    uint8_t hdr[44];
    memcpy(hdr + 0, "RIFF", 4);
    memcpy(hdr + 4, &riff_size, 4);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    memcpy(hdr + 16, &fmt_sz, 4);
    memcpy(hdr + 20, &fmt, 2);
    memcpy(hdr + 22, &ch, 2);
    memcpy(hdr + 24, &rate, 4);
    memcpy(hdr + 28, &byte_rate, 4);
    memcpy(hdr + 32, &align, 2);
    memcpy(hdr + 34, &bits, 2);
    memcpy(hdr + 36, "data", 4);
    memcpy(hdr + 40, &data_bytes, 4);
    DWORD bw = 0;
    BOOL ok = WriteFile(f, hdr, 44, &bw, NULL);
    if (ok && data_bytes > 0) ok = WriteFile(f, samples, data_bytes, &bw, NULL);
    CloseHandle(f);
    return ok ? 0 : -2;
}

static int run_whisper_cli(const wchar_t *cli, const wchar_t *mod, const wchar_t *wav, wchar_t *out_w, size_t out_cap) {
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.bInheritHandle = TRUE; sa.lpSecurityDescriptor = NULL;
    HANDLE rp = NULL, wp = NULL;
    if (!CreatePipe(&rp, &wp, &sa, 0)) return -1;
    SetHandleInformation(rp, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wp;
    si.hStdError  = NULL;

    wchar_t cmd[1536];
    swprintf_s(cmd, 1536, L"\"%s\" -m \"%s\" -f \"%s\" -l auto -nt --no-prints", cli, mod, wav);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wp);
    if (!ok) {
        CloseHandle(rp);
        return -2;
    }

    char buf[2048] = {0};
    DWORD total = 0;
    while (total + 1 < sizeof(buf)) {
        DWORD nr = 0;
        if (!ReadFile(rp, buf + total, (DWORD)(sizeof(buf) - 1 - total), &nr, NULL) || nr == 0) break;
        total += nr;
    }
    WaitForSingleObject(pi.hProcess, 15000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rp);

    /* Collapse newlines & trim whitespace */
    for (DWORD i = 0; i < total; i++) {
        if (buf[i] == '\r' || buf[i] == '\n') buf[i] = ' ';
    }
    char *s = buf;
    while (*s == ' ' || *s == '\t') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = '\0';
    if (len == 0 || strstr(s, "[BLANK_AUDIO]") != NULL || strstr(s, "(silence)") != NULL) return -3;

    int wn = MultiByteToWideChar(CP_UTF8, 0, s, -1, out_w, (int)out_cap);
    return (wn > 1) ? 0 : -4;
}

static DWORD WINAPI smart_voice_thread(LPVOID unused) {
    (void)unused;
    HWND hwnd = g_smart_hwnd;
    const uint32_t kRate = 16000;
    const size_t kChunkSamples = 1600; /* 100 ms */
    const size_t kMaxSamples = kRate * 12; /* 12s max clip */

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = kRate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = kRate * 2;

    HANDLE h_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    HWAVEIN hwi = NULL;
    MMRESULT mr = waveInOpen(&hwi, WAVE_MAPPER, &wfx, (DWORD_PTR)h_evt, 0, CALLBACK_EVENT);
    if (mr != MMSYSERR_NOERROR || !hwi) {
        if (h_evt) CloseHandle(h_evt);
        post_voice_str(hwnd, WM_SB_VOICE_ERR, 0, L"Could not open default Windows microphone (waveIn)");
        InterlockedExchange(&g_smart_running, 0);
        return 1;
    }

    int16_t *pcm = (int16_t *)malloc(kMaxSamples * sizeof(int16_t));
    int16_t *b0  = (int16_t *)malloc(kChunkSamples * sizeof(int16_t));
    int16_t *b1  = (int16_t *)malloc(kChunkSamples * sizeof(int16_t));
    if (!pcm || !b0 || !b1) {
        free(pcm); free(b0); free(b1);
        waveInClose(hwi);
        if (h_evt) CloseHandle(h_evt);
        InterlockedExchange(&g_smart_running, 0);
        return 1;
    }

    WAVEHDR hdrs[2];
    memset(hdrs, 0, sizeof(hdrs));
    hdrs[0].lpData = (LPSTR)b0; hdrs[0].dwBufferLength = (DWORD)(kChunkSamples * 2);
    hdrs[1].lpData = (LPSTR)b1; hdrs[1].dwBufferLength = (DWORD)(kChunkSamples * 2);
    waveInPrepareHeader(hwi, &hdrs[0], sizeof(WAVEHDR));
    waveInPrepareHeader(hwi, &hdrs[1], sizeof(WAVEHDR));
    waveInAddBuffer(hwi, &hdrs[0], sizeof(WAVEHDR));
    waveInAddBuffer(hwi, &hdrs[1], sizeof(WAVEHDR));
    waveInStart(hwi);

    size_t recorded = 0;
    int heard_speech = 0;
    int silent_chunks = 0;
    int idle_chunks = 0;

    while (InterlockedCompareExchange(&g_smart_stop_req, 0, 0) == 0 && recorded + kChunkSamples <= kMaxSamples) {
        WaitForSingleObject(h_evt, 150);
        int any = 0;
        for (int i = 0; i < 2; i++) {
            if (hdrs[i].dwFlags & WHDR_DONE) {
                any = 1;
                size_t ns = hdrs[i].dwBytesRecorded / 2;
                const int16_t *src = (const int16_t *)hdrs[i].lpData;
                double sum_sq = 0.0;
                for (size_t k = 0; k < ns; k++) {
                    double v = (double)src[k];
                    sum_sq += v * v;
                }
                int lvl = 0;
                if (ns > 0) {
                    double rms = sqrt(sum_sq / (double)ns);
                    lvl = (int)(rms / 160.0);
                    if (lvl > 100) lvl = 100;
                }
                InterlockedExchange(&g_voice_level, lvl);

                if (recorded + ns <= kMaxSamples) {
                    memcpy(pcm + recorded, src, ns * 2);
                    recorded += ns;
                }

                if (lvl >= 6) {
                    if (!heard_speech) {
                        heard_speech = 1;
                        if (hwnd) PostMessageW(hwnd, WM_SB_VOICE_SPEAKING, 1, 0);
                    }
                    silent_chunks = 0;
                } else if (heard_speech) {
                    silent_chunks++;
                } else {
                    idle_chunks++;
                }

                hdrs[i].dwFlags &= ~WHDR_DONE;
                if (InterlockedCompareExchange(&g_smart_stop_req, 0, 0) == 0) {
                    waveInAddBuffer(hwi, &hdrs[i], sizeof(WAVEHDR));
                }
            }
        }
        if (heard_speech && silent_chunks >= 11) break; /* ~1.1s silence after speaking */
        if (!heard_speech && idle_chunks >= 80) break;  /* 8s with no speech */
        if (!any && InterlockedCompareExchange(&g_smart_stop_req, 0, 0) != 0) break;
    }

    waveInStop(hwi);
    waveInReset(hwi);
    waveInUnprepareHeader(hwi, &hdrs[0], sizeof(WAVEHDR));
    waveInUnprepareHeader(hwi, &hdrs[1], sizeof(WAVEHDR));
    waveInClose(hwi);
    if (h_evt) CloseHandle(h_evt);
    free(b0);
    free(b1);
    InterlockedExchange(&g_voice_level, 0);
    if (hwnd) PostMessageW(hwnd, WM_SB_VOICE_SPEAKING, 0, 0);

    if (recorded >= 3200 && heard_speech) {
        wchar_t dir[MAX_PATH] = {0}, wav_p[MAX_PATH] = {0};
        voice_exe_dir_w(dir, MAX_PATH);
        swprintf_s(wav_p, MAX_PATH, L"%s\\.sb_voice.wav", dir);
        if (write_pcm16_wav(wav_p, pcm, recorded, kRate) == 0) {
            wchar_t cli[MAX_PATH] = {0}, mod[MAX_PATH] = {0};
            int use_wh = (g_smart_mode != 2) && find_whisper_paths(cli, MAX_PATH, mod, MAX_PATH);
            if (use_wh) {
                post_voice_str(hwnd, WM_SB_VOICE_PARTIAL, 0, L"Transcribing locally (Whisper EN/FR)...");
                wchar_t txt[1024] = {0};
                if (run_whisper_cli(cli, mod, wav_p, txt, 1024) == 0 && txt[0]) {
                    post_voice_str(hwnd, WM_SB_VOICE_FINAL, 0, txt);
                } else {
                    post_voice_str(hwnd, WM_SB_VOICE_PARTIAL, 0, L"(No clear speech detected)");
                }
                DeleteFileW(wav_p);
            } else if (g_smart_mode == 2 || g_smart_mode == 0) {
                wchar_t cmd_w[MAX_PATH + 32];
                swprintf_s(cmd_w, MAX_PATH + 32, L"[VOICE_AUDIO] \"%s\"", wav_p);
                post_voice_str(hwnd, WM_SB_VOICE_FINAL, 0, cmd_w);
            }
        }
    } else if (hwnd) {
        post_voice_str(hwnd, WM_SB_VOICE_PARTIAL, 0, L"(No speech heard — tap Mic and speak)");
    }

    free(pcm);
    InterlockedExchange(&g_smart_running, 0);
    return 0;
}

int sb_voice_smart_start(HWND hwnd, int mode) {
    if (InterlockedCompareExchange(&g_smart_running, 0, 0) != 0) return 0;
    g_smart_hwnd = hwnd;
    g_smart_mode = mode;
    InterlockedExchange(&g_smart_stop_req, 0);
    InterlockedExchange(&g_smart_running, 1);
    g_smart_thread = CreateThread(NULL, 0, smart_voice_thread, NULL, 0, NULL);
    if (!g_smart_thread) {
        InterlockedExchange(&g_smart_running, 0);
        return -1;
    }
    return 0;
}

void sb_voice_smart_stop(void) {
    InterlockedExchange(&g_smart_stop_req, 1);
    if (g_smart_thread) {
        WaitForSingleObject(g_smart_thread, 2500);
        CloseHandle(g_smart_thread);
        g_smart_thread = NULL;
    }
    InterlockedExchange(&g_smart_running, 0);
}
