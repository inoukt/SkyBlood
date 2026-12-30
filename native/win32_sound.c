/* Lightweight pure-C synthesized modern UI audio cues (crystal/marimba harmonics).
   Uses built-in Windows winmm PlaySoundW(SND_MEMORY | SND_ASYNC) — zero audio files on disk,
   zero external deps, zero heap allocations, ~12 KB static PCM buffer. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#define SB_SND_DONE    1
#define SB_SND_WAIT    2
#define SB_SND_STOP    3
#define SB_SND_ERROR   4
#define SB_SND_MIC_ON  5
#define SB_SND_MIC_OFF 6

#define SR 22050
#define MAX_SAMPLES 7200 /* ~326 ms max */

typedef struct {
    double freq_hz;
    int start_ms;
    int dur_ms;
    double amp;
    double shimmer; /* 2nd/3rd harmonic blend for crystal/glass warmth */
} SbNote;

static uint8_t g_wav_buf[44 + MAX_SAMPLES * 2];

static void write_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void play_notes(const SbNote *notes, int count, int total_ms) {
    int n_samples = (total_ms * SR) / 1000;
    if (n_samples <= 0) return;
    if (n_samples > MAX_SAMPLES) n_samples = MAX_SAMPLES;

    /* Stop any overlapping previous cue before rewriting static buffer */
    PlaySoundW(NULL, NULL, 0);

    static double mix[MAX_SAMPLES];
    memset(mix, 0, (size_t)n_samples * sizeof(double));

    const double two_pi = 6.28318530717958647692;
    for (int k = 0; k < count; k++) {
        int s0 = (notes[k].start_ms * SR) / 1000;
        int len = (notes[k].dur_ms * SR) / 1000;
        if (len <= 0 || s0 >= n_samples) continue;
        int atk = (7 * SR) / 1000; /* 7 ms soft cosine attack -> zero click */
        if (atk < 1) atk = 1;
        double f = notes[k].freq_hz;
        double a = notes[k].amp;
        double sh = notes[k].shimmer;

        for (int i = 0; i < len && (s0 + i) < n_samples; i++) {
            double t = (double)i / (double)SR;
            double frac = (double)i / (double)len;
            /* Smooth cosine attack + natural marimba/glass exponential decay + tail fade */
            double env_a = (i < atk) ? (0.5 - 0.5 * cos(3.14159265358979 * (double)i / (double)atk)) : 1.0;
            double env_d = exp(-5.2 * frac);
            double tail = (frac > 0.88) ? (1.0 - (frac - 0.88) / 0.12) : 1.0;
            double env = env_a * env_d * tail;

            double wave = sin(two_pi * f * t)
                        + sh * 0.32 * sin(two_pi * (f * 2.0) * t)
                        + sh * 0.10 * sin(two_pi * (f * 3.0) * t);
            mix[s0 + i] += a * env * wave;
        }
    }

    uint32_t data_bytes = (uint32_t)(n_samples * 2);
    memcpy(g_wav_buf + 0, "RIFF", 4);
    write_u32_le(g_wav_buf + 4, 36 + data_bytes);
    memcpy(g_wav_buf + 8, "WAVEfmt ", 8);
    write_u32_le(g_wav_buf + 16, 16);        /* PCM chunk size */
    write_u16_le(g_wav_buf + 20, 1);         /* PCM format */
    write_u16_le(g_wav_buf + 22, 1);         /* Mono */
    write_u32_le(g_wav_buf + 24, SR);        /* Sample rate */
    write_u32_le(g_wav_buf + 28, SR * 2);    /* Byte rate */
    write_u16_le(g_wav_buf + 32, 2);         /* Block align */
    write_u16_le(g_wav_buf + 34, 16);        /* Bits per sample */
    memcpy(g_wav_buf + 36, "data", 4);
    write_u32_le(g_wav_buf + 40, data_bytes);

    int16_t *pcm = (int16_t *)(void *)(g_wav_buf + 44);
    for (int i = 0; i < n_samples; i++) {
        double v = mix[i];
        if (v > 0.92) v = 0.92;
        if (v < -0.92) v = -0.92;
        pcm[i] = (int16_t)(v * 26000.0); /* Clean, gentle volume */
    }

    PlaySoundW((LPCWSTR)(const void *)g_wav_buf, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void sb_sound_play(int kind) {
    switch (kind) {
        case SB_SND_DONE: {
            /* Warm ascending major-9th crystal chime (C5 -> G5 + soft D6 sparkle) */
            static const SbNote n[] = {
                { 523.25,  0, 180, 0.34, 0.55 },
                { 783.99, 68, 220, 0.38, 0.70 },
                { 1174.66, 90, 200, 0.14, 0.45 },
            };
            play_notes(n, 3, 300);
            break;
        }
        case SB_SND_WAIT: {
            /* Curious airy bell (E5 -> A5) — clearly says "need you for a sec" */
            static const SbNote n[] = {
                { 659.25,  0, 150, 0.32, 0.60 },
                { 880.00, 82, 200, 0.34, 0.65 },
            };
            play_notes(n, 2, 290);
            break;
        }
        case SB_SND_STOP: {
            /* Firm modern descending halt pulse (E4 -> B3) */
            static const SbNote n[] = {
                { 329.63,  0, 110, 0.42, 0.25 },
                { 246.94, 72, 160, 0.44, 0.20 },
            };
            play_notes(n, 2, 240);
            break;
        }
        case SB_SND_ERROR: {
            /* Calm muted minor-third double-note (D4 -> B3) */
            static const SbNote n[] = {
                { 293.66,  0, 130, 0.34, 0.30 },
                { 246.94, 95, 175, 0.32, 0.25 },
            };
            play_notes(n, 2, 280);
            break;
        }
        case SB_SND_MIC_ON: {
            /* Crisp upward glass pop (A5 -> D6) */
            static const SbNote n[] = {
                {  880.00,  0,  75, 0.26, 0.50 },
                { 1174.66, 42, 115, 0.30, 0.55 },
            };
            play_notes(n, 2, 165);
            break;
        }
        case SB_SND_MIC_OFF: {
            /* Soft downward glass tap (D6 -> A5) */
            static const SbNote n[] = {
                { 1174.66,  0,  65, 0.24, 0.45 },
                {  880.00, 38, 105, 0.24, 0.45 },
            };
            play_notes(n, 2, 150);
            break;
        }
        default:
            break;
    }
}
