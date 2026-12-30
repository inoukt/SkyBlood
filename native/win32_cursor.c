#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <math.h>
#include <string.h>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

#define AURA_SIZE 84
#define AURA_HALF (AURA_SIZE / 2)
#define SB_PI     3.14159265358979323846f
#define SB_TAU    6.28318530717958647692f

/* Cursor aura visual states */
#define SB_CURSOR_ACTING   0 /* Emerald / Cyan — clicking, dragging, typing */
#define SB_CURSOR_WAITING  1 /* Sky-Blue / Indigo — waiting for model response */
#define SB_CURSOR_THINKING 2 /* Radiant Gold / Amber — deep thinking / reasoning / blueprint */
#define SB_CURSOR_ERROR    3 /* Crimson / Rose flash — step or backend error */

static HWND     g_aura_hwnd    = NULL;
static HDC      g_aura_dc      = NULL;
static HBITMAP  g_aura_bmp     = NULL;
static HGDIOBJ  g_aura_old_bmp = NULL;
static uint32_t *g_aura_bits   = NULL;
static int      g_aura_cls_reg = 0;
static int      g_aura_visible = 0;
static int      g_aura_active  = 0;
static int      g_aura_gold    = 0;
static float    g_aura_phase   = 0.0f;
static float    g_aura_alpha   = 0.0f;
static float    g_ripple_t     = 1.0f; /* 0.0 -> 1.0 expanding shockwave */
static DWORD    g_last_tick    = 0;
static DWORD    g_error_until  = 0;

static volatile LONG g_pulse_req    = 0;
static volatile LONG g_dragging     = 0;
static volatile LONG g_cursor_state = SB_CURSOR_ACTING;

void sb_cursor_set_state(int state) {
    if (state < 0 || state > 3) state = SB_CURSOR_ACTING;
    if (state == SB_CURSOR_ERROR) {
        g_error_until = GetTickCount() + 1600;
        InterlockedExchange(&g_pulse_req, 1);
    } else {
        InterlockedExchange(&g_cursor_state, (LONG)state);
    }
}

void sb_cursor_pulse(void) {
    InterlockedExchange(&g_cursor_state, SB_CURSOR_ACTING);
    InterlockedExchange(&g_pulse_req, 1);
}

void sb_cursor_set_dragging(int dragging) {
    if (dragging) InterlockedExchange(&g_cursor_state, SB_CURSOR_ACTING);
    InterlockedExchange(&g_dragging, dragging ? 1 : 0);
}

static LRESULT CALLBACK aura_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int ensure_aura_window(void) {
    if (g_aura_hwnd && IsWindow(g_aura_hwnd) && g_aura_bits) return 1;

    HINSTANCE hinst = GetModuleHandleW(NULL);
    if (!g_aura_cls_reg) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = aura_wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = L"SkyBloodCursorAura";
        RegisterClassExW(&wc);
        g_aura_cls_reg = 1;
    }

    g_aura_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"SkyBloodCursorAura",
        L"",
        WS_POPUP,
        0, 0, AURA_SIZE, AURA_SIZE,
        NULL, NULL, hinst, NULL
    );
    if (!g_aura_hwnd) return 0;

    /* Invisible to screen capture / GDI BitBlt so Vision crops & color swatches stay 100% clean! */
    SetWindowDisplayAffinity(g_aura_hwnd, WDA_EXCLUDEFROMCAPTURE);

    HDC screen = GetDC(NULL);
    g_aura_dc = CreateCompatibleDC(screen);
    if (screen) ReleaseDC(NULL, screen);
    if (!g_aura_dc) {
        DestroyWindow(g_aura_hwnd);
        g_aura_hwnd = NULL;
        return 0;
    }

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = AURA_SIZE;
    bi.bmiHeader.biHeight = -AURA_SIZE; /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    g_aura_bmp = CreateDIBSection(g_aura_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_aura_bmp || !bits) {
        DeleteDC(g_aura_dc);
        g_aura_dc = NULL;
        DestroyWindow(g_aura_hwnd);
        g_aura_hwnd = NULL;
        return 0;
    }
    g_aura_old_bmp = SelectObject(g_aura_dc, g_aura_bmp);
    g_aura_bits = (uint32_t *)bits;
    return 1;
}

static float clampf_01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static float smoothstep_f(float e0, float e1, float x) {
    float t = clampf_01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static void render_aura_frame(int state, int is_drag) {
    if (!g_aura_bits) return;

    /* Primary & secondary colors (RGB in 0..255) by live agent phase:
       - ERROR:    Crimson + Bright Rose flash
       - THINKING: Radiant Gold + Pale Amber (High Reasoning / Blueprint / Critique)
       - WAITING:  Electric Sky-Blue + Indigo (Waiting for LLM / Model network)
       - ACTING:   Vivid Emerald + Bright Cyan (Executing clicks / drags / strokes) */
    float pr, pg, pb; /* inner glow / click ripple */
    float sr, sg, sb; /* orbiting arcs */
    if (state == SB_CURSOR_ERROR) {
        pr = 239.0f; pg = 68.0f;  pb = 68.0f;  /* Vivid Crimson #EF4444 */
        sr = 253.0f; sg = 164.0f; sb = 175.0f; /* Bright Coral-Rose #FDA4AF */
    } else if (state == SB_CURSOR_THINKING) {
        pr = 251.0f; pg = 191.0f; pb = 36.0f;  /* Radiant Gold #FBBF24 */
        sr = 254.0f; sg = 240.0f; sb = 138.0f; /* Bright Amber-White #FEF08A */
    } else if (state == SB_CURSOR_WAITING) {
        pr = 56.0f;  pg = 189.0f; pb = 248.0f; /* Electric Sky-Blue #38BDF8 */
        sr = 129.0f; sg = 140.0f; sb = 248.0f; /* Luminous Indigo #818CF8 */
    } else {
        pr = 16.0f;  pg = 185.0f; pb = 129.0f; /* Vivid Emerald #10B981 */
        sr = 34.0f;  sg = 211.0f; sb = 238.0f; /* Bright Cyan #22D3EE */
    }

    float breath = 0.5f + 0.5f * sinf(g_aura_phase * ((state == SB_CURSOR_ERROR) ? 3.2f : 1.4f));
    float ring_r = is_drag ? (14.5f + 1.0f * breath)
                 : ((state == SB_CURSOR_WAITING) ? (19.0f + 1.8f * breath) : (17.5f + 1.4f * breath));
    float ring_w = (is_drag || state == SB_CURSOR_ERROR) ? 2.2f : 1.75f;
    float halo_sigma = (is_drag || state == SB_CURSOR_ERROR) ? 13.5f : 11.5f;
    float halo_peak = ((state == SB_CURSOR_ERROR) ? 0.42f : (is_drag ? 0.34f : 0.24f)) + 0.08f * breath;

    int has_ripple = (g_ripple_t < 0.999f);
    float rip_r = 10.0f + g_ripple_t * 27.0f;
    float rip_a = has_ripple ? (1.0f - g_ripple_t) * (1.0f - g_ripple_t) * 0.88f : 0.0f;
    float rip_w = 2.0f - 0.8f * g_ripple_t;

    float center = (float)AURA_HALF - 0.5f;

    for (int y = 0; y < AURA_SIZE; y++) {
        float dy = (float)y - center;
        uint32_t *row = g_aura_bits + y * AURA_SIZE;
        for (int x = 0; x < AURA_SIZE; x++) {
            float dx = (float)x - center;
            float dist2 = dx * dx + dy * dy;
            if (dist2 > (float)(AURA_HALF * AURA_HALF)) {
                row[x] = 0;
                continue;
            }
            float dist = sqrtf(dist2);

            /* 1. Soft radial ambient glow (kept clear right at tip so cursor stays crisp) */
            float tip_clear = smoothstep_f(3.0f, 11.0f, dist);
            float halo = expf(-dist2 / (2.0f * halo_sigma * halo_sigma)) * halo_peak * tip_clear;

            /* 2. Dual rotating luminous orbital arcs */
            float d_ring = fabsf(dist - ring_r);
            float arc_a = 0.0f;
            float arc_mix = 0.0f;
            if (d_ring < ring_w + 1.6f) {
                float radial = 1.0f - smoothstep_f(ring_w * 0.45f, ring_w + 1.4f, d_ring);
                float ang = atan2f(dy, dx) - g_aura_phase;
                /* Wrap into [0, PI) for 2 symmetric orbiting arcs */
                ang = fmodf(ang, SB_PI);
                if (ang < 0.0f) ang += SB_PI;
                /* Arc spans ~1.95 rad (~112 deg) with smooth glowing head & tapered tail */
                float head = smoothstep_f(0.15f, 1.85f, ang) * (1.0f - smoothstep_f(1.85f, 2.25f, ang));
                float base_ring = is_drag ? 0.42f : 0.16f;
                arc_a = radial * (base_ring + 0.78f * head);
                arc_mix = clampf_01(0.25f + 0.75f * head);
            }

            /* 3. Expanding click / stroke shockwave ripple */
            float rip = 0.0f;
            if (has_ripple) {
                float d_rip = fabsf(dist - rip_r);
                if (d_rip < rip_w + 1.6f) {
                    rip = (1.0f - smoothstep_f(rip_w * 0.35f, rip_w + 1.5f, d_rip)) * rip_a;
                }
            }

            /* Composite layers (additive-like luminous blend clamped to 1.0) */
            float a = halo + arc_a * (1.0f - halo * 0.35f) + rip * (1.0f - halo * 0.25f);
            a = clampf_01(a) * g_aura_alpha;
            if (a < 0.003f) {
                row[x] = 0;
                continue;
            }

            float w_p = halo + arc_a * (1.0f - arc_mix) + rip * 0.65f;
            float w_s = arc_a * arc_mix + rip * 0.35f;
            float w_tot = w_p + w_s;
            if (w_tot < 0.0001f) w_tot = 1.0f;
            float rr = (pr * w_p + sr * w_s) / w_tot;
            float gg = (pg * w_p + sg * w_s) / w_tot;
            float bb = (pb * w_p + sb * w_s) / w_tot;

            /* Subtle bright white-hot core on ripple peak & arc leading tip */
            float hot = clampf_01(rip * 0.55f + (arc_a > 0.72f ? (arc_a - 0.72f) * 1.4f : 0.0f));
            rr = rr + (255.0f - rr) * hot;
            gg = gg + (255.0f - gg) * hot;
            bb = bb + (255.0f - bb) * hot;

            /* Premultiplied BGRA for UpdateLayeredWindow (AC_SRC_ALPHA) */
            uint32_t ua = (uint32_t)(a * 255.0f + 0.5f);
            if (ua > 255) ua = 255;
            uint32_t ur = (uint32_t)(rr * a + 0.5f);
            uint32_t ug = (uint32_t)(gg * a + 0.5f);
            uint32_t ub = (uint32_t)(bb * a + 0.5f);
            if (ur > ua) ur = ua;
            if (ug > ua) ug = ua;
            if (ub > ua) ub = ua;

            row[x] = (ua << 24) | (ur << 16) | (ug << 8) | ub;
        }
    }
}

static void push_aura_to_cursor(void) {
    if (!g_aura_hwnd || !g_aura_dc) return;
    POINT pt;
    if (!GetCursorPos(&pt)) return;

    POINT dst = { pt.x - AURA_HALF, pt.y - AURA_HALF };
    SIZE  sz  = { AURA_SIZE, AURA_SIZE };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_aura_hwnd, NULL, &dst, &sz, g_aura_dc, &src, 0, &bf, ULW_ALPHA);
    if (!g_aura_visible) {
        ShowWindow(g_aura_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(g_aura_hwnd, HWND_TOPMOST, dst.x, dst.y, AURA_SIZE, AURA_SIZE,
            SWP_NOACTIVATE | SWP_NOSIZE | SWP_SHOWWINDOW);
        g_aura_visible = 1;
    }
}

static void hide_aura(void) {
    if (g_aura_hwnd && g_aura_visible) {
        ShowWindow(g_aura_hwnd, SW_HIDE);
        g_aura_visible = 0;
    }
    g_aura_alpha = 0.0f;
    g_ripple_t = 1.0f;
    InterlockedExchange(&g_pulse_req, 0);
    InterlockedExchange(&g_dragging, 0);
}

static int resolve_effective_state(int gold_mode, DWORD now, int *out_err_active) {
    int err_active = (g_error_until != 0 && (int)(g_error_until - now) > 0);
    if (out_err_active) *out_err_active = err_active;
    if (err_active) return SB_CURSOR_ERROR;
    g_error_until = 0;
    if (gold_mode) return SB_CURSOR_THINKING;
    return (int)InterlockedCompareExchange(&g_cursor_state, 0, 0);
}

void sb_cursor_set_active(int active, int gold_mode) {
    g_aura_active = active ? 1 : 0;
    g_aura_gold = gold_mode ? 1 : 0;
    DWORD now = GetTickCount();
    int err_active = 0;
    int eff = resolve_effective_state(g_aura_gold, now, &err_active);
    if (!g_aura_active && !err_active) {
        hide_aura();
        return;
    }
    if (!ensure_aura_window()) return;
    g_last_tick = now;
    if (g_aura_alpha < 0.25f) g_aura_alpha = 0.25f;
    render_aura_frame(eff, 0);
    push_aura_to_cursor();
}

int sb_cursor_tick(int paused, int gold_mode) {
    g_aura_gold = gold_mode ? 1 : 0;
    DWORD now = GetTickCount();
    int err_active = 0;
    int eff = resolve_effective_state(g_aura_gold, now, &err_active);
    if ((!g_aura_active && !err_active) || (paused && !err_active)) {
        hide_aura();
        return 0;
    }
    if (!ensure_aura_window()) return 0;

    float dt = (g_last_tick != 0) ? (float)(now - g_last_tick) / 1000.0f : 0.016f;
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.08f)  dt = 0.08f;
    g_last_tick = now;

    if (InterlockedExchange(&g_pulse_req, 0) != 0) {
        g_ripple_t = 0.0f;
    }
    int is_drag = (InterlockedCompareExchange(&g_dragging, 0, 0) != 0);

    float speed = (eff == SB_CURSOR_ERROR) ? 7.8f
                : ((eff == SB_CURSOR_WAITING) ? 2.5f
                : ((eff == SB_CURSOR_THINKING) ? 3.5f
                : (is_drag ? 6.6f : 4.8f)));
    g_aura_phase += dt * speed;
    if (g_aura_phase > SB_TAU) g_aura_phase -= SB_TAU;

    if (err_active && !g_aura_active) {
        int rem = (int)(g_error_until - now);
        g_aura_alpha = (rem < 400) ? clampf_01((float)rem / 400.0f) : 1.0f;
    } else if (g_aura_alpha < 1.0f) {
        g_aura_alpha += dt * 7.5f;
        if (g_aura_alpha > 1.0f) g_aura_alpha = 1.0f;
    }
    if (g_ripple_t < 1.0f) {
        g_ripple_t += dt * 3.1f;
        if (g_ripple_t > 1.0f) g_ripple_t = 1.0f;
    }

    render_aura_frame(eff, is_drag);
    push_aura_to_cursor();
    return 1;
}

void sb_cursor_destroy(void) {
    hide_aura();
    if (g_aura_dc && g_aura_old_bmp) {
        SelectObject(g_aura_dc, g_aura_old_bmp);
        g_aura_old_bmp = NULL;
    }
    if (g_aura_bmp) {
        DeleteObject(g_aura_bmp);
        g_aura_bmp = NULL;
    }
    g_aura_bits = NULL;
    if (g_aura_dc) {
        DeleteDC(g_aura_dc);
        g_aura_dc = NULL;
    }
    if (g_aura_hwnd) {
        DestroyWindow(g_aura_hwnd);
        g_aura_hwnd = NULL;
    }
}
