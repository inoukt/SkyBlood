#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

static int utf8_to_wide_m(const uint8_t *src, uint64_t len, wchar_t *dst, int cap) {
    if (!src || len == 0 || !dst || cap <= 1) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, dst, cap - 1);
    if (n <= 0) return 0;
    dst[n] = L'\0';
    return n;
}

static uint16_t rd_u16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32_le(const uint8_t *p) {
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---------- 0-Token CPU-Only WAV Audio Analyzer ("Gives SkyBlood Ears") ---------- */
/* Reports duration, sample rate, channels, peak dBFS, clipping count, RMS dBFS,
   leading/trailing silence (ms), and rough low/mid/high energy balance (muddy vs bright). */
int32_t sb_audio_analyze_wav(const uint8_t *path_ptr, uint64_t path_len, uint8_t *out_buf, uint64_t out_cap) {
    if (!out_buf || out_cap < 32) return -1;
    out_buf[0] = '\0';
    wchar_t wpath[512];
    if (utf8_to_wide_m(path_ptr, path_len, wpath, 512) <= 0) return -1;

    FILE *fp = NULL;
    if (_wfopen_s(&fp, wpath, L"rb") != 0 || !fp) return -2;

    uint8_t hdr[12];
    if (fread(hdr, 1, 12, fp) != 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(fp);
        return -3;
    }

    uint16_t audio_fmt = 0, channels = 0, bits = 0;
    uint32_t sample_rate = 0, data_size = 0;
    int64_t data_pos = -1;

    while (1) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, fp) != 8) break;
        uint32_t csize = rd_u32_le(chdr + 4);
        if (memcmp(chdr, "fmt ", 4) == 0 && csize >= 16) {
            uint8_t fbuf[40];
            size_t take = csize < 40 ? csize : 40;
            if (fread(fbuf, 1, take, fp) != take) break;
            audio_fmt = rd_u16_le(fbuf + 0);
            channels = rd_u16_le(fbuf + 2);
            sample_rate = rd_u32_le(fbuf + 4);
            bits = rd_u16_le(fbuf + 14);
            if (csize > take) _fseeki64(fp, (int64_t)(csize - take), SEEK_CUR);
        } else if (memcmp(chdr, "data", 4) == 0) {
            data_pos = _ftelli64(fp);
            data_size = csize;
            break;
        } else {
            _fseeki64(fp, (int64_t)csize, SEEK_CUR);
        }
        if (csize & 1) _fseeki64(fp, 1, SEEK_CUR);
    }

    if (data_pos < 0 || channels == 0 || sample_rate == 0 || (bits != 16 && bits != 24 && bits != 32)) {
        fclose(fp);
        return -4;
    }

    int bytes_per_sample = bits / 8;
    int frame_bytes = bytes_per_sample * (int)channels;
    uint64_t total_frames = (uint64_t)data_size / (uint64_t)frame_bytes;
    if (total_frames == 0) {
        fclose(fp);
        return -5;
    }

    /* Cap scan at first 180s for ultra-fast <50ms diagnostics even on huge stems */
    uint64_t max_frames = (uint64_t)sample_rate * 180ULL;
    uint64_t scan_frames = total_frames < max_frames ? total_frames : max_frames;

    const double pi2 = 6.28318530717958647692;
    /* Simple 1-pole low-pass (~250 Hz) and high-pass (~4000 Hz) split on mono mix */
    double a_lp = 1.0 - exp(-pi2 * 250.0 / (double)sample_rate);
    double a_hp = 1.0 - exp(-pi2 * 4000.0 / (double)sample_rate);
    double lp_state = 0.0, lp_hi_state = 0.0;

    double peak = 0.0;
    double sum_sq = 0.0;
    double e_low = 0.0, e_mid = 0.0, e_high = 0.0;
    uint64_t clips = 0;
    uint64_t first_active = scan_frames;
    uint64_t last_active = 0;
    uint64_t samples_read = 0;

    const uint64_t chunk_frames = 1024;
    uint8_t *buf = (uint8_t *)malloc((size_t)chunk_frames * (size_t)frame_bytes);
    if (!buf) { fclose(fp); return -6; }

    uint64_t fidx = 0;
    while (fidx < scan_frames) {
        uint64_t want = scan_frames - fidx;
        if (want > chunk_frames) want = chunk_frames;
        size_t got_bytes = fread(buf, 1, (size_t)(want * (uint64_t)frame_bytes), fp);
        uint64_t got_frames = (uint64_t)got_bytes / (uint64_t)frame_bytes;
        if (got_frames == 0) break;

        for (uint64_t i = 0; i < got_frames; i++) {
            double mono = 0.0;
            for (uint16_t ch = 0; ch < channels; ch++) {
                const uint8_t *sp = buf + (i * (uint64_t)frame_bytes) + (uint64_t)ch * (uint64_t)bytes_per_sample;
                double s = 0.0;
                if (bits == 16) {
                    int16_t v = (int16_t)rd_u16_le(sp);
                    s = (double)v / 32768.0;
                } else if (bits == 24) {
                    int32_t v = ((int32_t)sp[0] << 8) | ((int32_t)sp[1] << 16) | ((int32_t)sp[2] << 24);
                    s = (double)(v >> 8) / 8388608.0;
                } else if (audio_fmt == 3) {
                    float fv = 0.0f;
                    memcpy(&fv, sp, 4);
                    s = (double)fv;
                } else {
                    int32_t v = (int32_t)rd_u32_le(sp);
                    s = (double)v / 2147483648.0;
                }
                double av = fabs(s);
                if (av > peak) peak = av;
                if (av >= 0.999) clips++;
                sum_sq += s * s;
                samples_read++;
                mono += s;
            }
            mono /= (double)channels;
            if (fabs(mono) > 0.005) { /* ~ -46 dBFS silence threshold */
                if (first_active == scan_frames) first_active = fidx + i;
                last_active = fidx + i;
            }
            lp_state += a_lp * (mono - lp_state);
            lp_hi_state += a_hp * (mono - lp_hi_state);
            double high = mono - lp_hi_state;
            double mid = mono - lp_state - high;
            e_low += lp_state * lp_state;
            e_mid += mid * mid;
            e_high += high * high;
        }
        fidx += got_frames;
    }

    free(buf);
    fclose(fp);

    double dur_s = (double)total_frames / (double)sample_rate;
    double rms = (samples_read > 0) ? sqrt(sum_sq / (double)samples_read) : 0.0;
    double peak_db = (peak > 1e-9) ? (20.0 * log10(peak)) : -120.0;
    double rms_db  = (rms  > 1e-9) ? (20.0 * log10(rms))  : -120.0;
    double crest_db = peak_db - rms_db;
    int lead_ms = (first_active < scan_frames) ? (int)((double)first_active * 1000.0 / (double)sample_rate) : (int)(dur_s * 1000.0);
    int trail_ms = (last_active > 0 && last_active < fidx) ? (int)((double)(fidx - 1 - last_active) * 1000.0 / (double)sample_rate) : 0;

    double e_tot = e_low + e_mid + e_high;
    int p_low = 0, p_mid = 0, p_high = 0;
    if (e_tot > 1e-12) {
        p_low  = (int)llround(e_low  * 100.0 / e_tot);
        p_mid  = (int)llround(e_mid  * 100.0 / e_tot);
        p_high = 100 - p_low - p_mid;
        if (p_high < 0) p_high = 0;
    }

    const char *verdict = "balanced";
    if (clips > 0) verdict = "CLIPPING";
    else if (rms_db < -32.0) verdict = "very quiet";
    else if (p_low >= 62) verdict = "bass-heavy/muddy";
    else if (p_high >= 45) verdict = "bright/sibilant";

    int n = snprintf((char *)out_buf, (size_t)out_cap,
        "WAV %.2fs | %uHz %uch %ubit | peak=%.1fdBFS rms=%.1fdBFS crest=%.1fdB | clips=%llu | silence lead=%dms trail=%dms | eq low=%d%% mid=%d%% high=%d%% (%s)",
        dur_s, (unsigned)sample_rate, (unsigned)channels, (unsigned)bits,
        peak_db, rms_db, crest_db, (unsigned long long)clips,
        lead_ms, trail_ms, p_low, p_mid, p_high, verdict);
    return (n > 0) ? (int32_t)n : -7;
}

/* ---------- 0-Token Standard MIDI File (Format 0 .mid) Writer ---------- */
/* Spec format: "bpm=120;C4:0:1:90,E4:0:1:90,G4:0:1:90,C5:1:2:100" (note:beat:len:vel, optional ch=0..15) */

typedef struct {
    uint32_t tick;
    uint8_t  status;
    uint8_t  data1;
    uint8_t  data2;
    int      order; /* NoteOff (0) before NoteOn (1) at same tick */
} MidiEvt;

static int cmp_midi_evt(const void *a, const void *b) {
    const MidiEvt *ea = (const MidiEvt *)a;
    const MidiEvt *eb = (const MidiEvt *)b;
    if (ea->tick != eb->tick) return (ea->tick < eb->tick) ? -1 : 1;
    if (ea->order != eb->order) return (ea->order < eb->order) ? -1 : 1;
    return 0;
}

static int parse_note_name(const char *s, const char **out_end) {
    while (*s && isspace((unsigned char)*s)) s++;
    if (isdigit((unsigned char)*s)) {
        char *ep = NULL;
        long v = strtol(s, &ep, 10);
        *out_end = ep;
        if (v < 0) v = 0; if (v > 127) v = 127;
        return (int)v;
    }
    int base = -1;
    switch (toupper((unsigned char)*s)) {
        case 'C': base = 0; break;
        case 'D': base = 2; break;
        case 'E': base = 4; break;
        case 'F': base = 5; break;
        case 'G': base = 7; break;
        case 'A': base = 9; break;
        case 'B': base = 11; break;
        default: *out_end = s; return -1;
    }
    s++;
    if (*s == '#') { base++; s++; }
    else if (*s == 'b' || *s == 'B') { base--; s++; }
    char *ep = NULL;
    long oct = strtol(s, &ep, 10);
    if (ep == s) oct = 4;
    *out_end = ep;
    long midi = (oct + 1) * 12 + base;
    if (midi < 0) midi = 0;
    if (midi > 127) midi = 127;
    return (int)midi;
}

static void wr_be16(uint8_t *buf, size_t *pos, uint16_t v) {
    buf[(*pos)++] = (uint8_t)((v >> 8) & 0xFF);
    buf[(*pos)++] = (uint8_t)(v & 0xFF);
}

static void wr_be32(uint8_t *buf, size_t *pos, uint32_t v) {
    buf[(*pos)++] = (uint8_t)((v >> 24) & 0xFF);
    buf[(*pos)++] = (uint8_t)((v >> 16) & 0xFF);
    buf[(*pos)++] = (uint8_t)((v >> 8) & 0xFF);
    buf[(*pos)++] = (uint8_t)(v & 0xFF);
}

static void wr_vlq(uint8_t *buf, size_t *pos, uint32_t v) {
    uint8_t tmp[4];
    int n = 0;
    tmp[n++] = (uint8_t)(v & 0x7F);
    v >>= 7;
    while (v > 0 && n < 4) {
        tmp[n++] = (uint8_t)((v & 0x7F) | 0x80);
        v >>= 7;
    }
    while (n > 0) {
        buf[(*pos)++] = tmp[--n];
    }
}

int32_t sb_midi_write_score(const uint8_t *spec_ptr, uint64_t spec_len, const uint8_t *out_ptr, uint64_t out_len) {
    if (!spec_ptr || spec_len == 0 || !out_ptr || out_len == 0) return -1;
    wchar_t wout[512];
    if (utf8_to_wide_m(out_ptr, out_len, wout, 512) <= 0) return -1;

    char *spec = (char *)malloc((size_t)spec_len + 1);
    if (!spec) return -2;
    memcpy(spec, spec_ptr, (size_t)spec_len);
    spec[spec_len] = '\0';

    int bpm = 120;
    int channel = 0;
    const uint16_t ppq = 480;
    MidiEvt evts[1024];
    int ne = 0;

    char *p = spec;
    while (*p && ne + 2 <= 1024) {
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ';')) p++;
        if (!*p) break;
        if (_strnicmp(p, "bpm=", 4) == 0) {
            bpm = (int)strtol(p + 4, &p, 10);
            if (bpm < 30) bpm = 30;
            if (bpm > 300) bpm = 300;
            continue;
        }
        if (_strnicmp(p, "ch=", 3) == 0) {
            channel = (int)strtol(p + 3, &p, 10);
            if (channel < 0) channel = 0;
            if (channel > 15) channel = 15;
            continue;
        }
        const char *ep = p;
        int note = parse_note_name(p, &ep);
        if (note < 0 || ep == p) {
            while (*p && *p != ',' && *p != ';') p++;
            continue;
        }
        p = (char *)ep;
        double beat = 0.0, len_b = 1.0;
        int vel = 96;
        if (*p == ':') { beat = strtod(p + 1, &p); }
        if (*p == ':') { len_b = strtod(p + 1, &p); }
        if (*p == ':') { vel = (int)strtol(p + 1, &p, 10); }
        if (beat < 0.0) beat = 0.0;
        if (len_b < 0.05) len_b = 0.05;
        if (vel < 1) vel = 1;
        if (vel > 127) vel = 127;

        uint32_t t0 = (uint32_t)llround(beat * (double)ppq);
        uint32_t t1 = t0 + (uint32_t)llround(len_b * (double)ppq);
        if (t1 <= t0) t1 = t0 + 1;

        evts[ne].tick = t0; evts[ne].status = (uint8_t)(0x90 | channel); evts[ne].data1 = (uint8_t)note; evts[ne].data2 = (uint8_t)vel; evts[ne].order = 1; ne++;
        evts[ne].tick = t1; evts[ne].status = (uint8_t)(0x80 | channel); evts[ne].data1 = (uint8_t)note; evts[ne].data2 = 0;            evts[ne].order = 0; ne++;
    }
    free(spec);
    if (ne == 0) return -3;

    qsort(evts, (size_t)ne, sizeof(MidiEvt), cmp_midi_evt);

    size_t cap = 64 + (size_t)ne * 8;
    uint8_t *trk = (uint8_t *)malloc(cap);
    if (!trk) return -4;
    size_t tp = 0;

    /* Tempo meta-event: FF 51 03 tt tt tt (microseconds per quarter note) */
    uint32_t mpq = (uint32_t)(60000000UL / (uint32_t)bpm);
    wr_vlq(trk, &tp, 0);
    trk[tp++] = 0xFF; trk[tp++] = 0x51; trk[tp++] = 0x03;
    trk[tp++] = (uint8_t)((mpq >> 16) & 0xFF);
    trk[tp++] = (uint8_t)((mpq >> 8) & 0xFF);
    trk[tp++] = (uint8_t)(mpq & 0xFF);

    uint32_t prev_tick = 0;
    for (int i = 0; i < ne; i++) {
        uint32_t dt = (evts[i].tick >= prev_tick) ? (evts[i].tick - prev_tick) : 0;
        prev_tick = evts[i].tick;
        wr_vlq(trk, &tp, dt);
        trk[tp++] = evts[i].status;
        trk[tp++] = evts[i].data1;
        trk[tp++] = evts[i].data2;
    }

    /* End-of-track meta-event */
    wr_vlq(trk, &tp, 0);
    trk[tp++] = 0xFF; trk[tp++] = 0x2F; trk[tp++] = 0x00;

    uint8_t hdr[22];
    size_t hp = 0;
    memcpy(hdr + hp, "MThd", 4); hp += 4;
    wr_be32(hdr, &hp, 6);
    wr_be16(hdr, &hp, 0);   /* Format 0 */
    wr_be16(hdr, &hp, 1);   /* 1 track */
    wr_be16(hdr, &hp, ppq);
    memcpy(hdr + hp, "MTrk", 4); hp += 4;
    wr_be32(hdr, &hp, (uint32_t)tp);

    FILE *fp = NULL;
    if (_wfopen_s(&fp, wout, L"wb") != 0 || !fp) { free(trk); return -5; }
    int ok = (fwrite(hdr, 1, hp, fp) == hp) && (fwrite(trk, 1, tp, fp) == tp);
    fclose(fp);
    free(trk);
    return ok ? (int32_t)(ne / 2) : -6;
}
