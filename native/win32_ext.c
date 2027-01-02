/* SkyBlood native Named Pipe & Chrome/Edge Native Messaging Bridge (pure C11, zero external deps).
 * Implements Phase B4 optional real-browser companion bridge:
 *   - sb_ext_start_server : starts \\.\pipe\skyblood-ext-v1 background server (idempotent)
 *   - sb_ext_connected    : returns 1 iff pipe connected AND extension tab attached (0ms, no lazy start)
 *   - sb_ext_run_nm_host  : Chrome/Edge stdio <-> Named Pipe 4-byte-LE frame relay
 *   - sb_ext_install      : zero-admin HKCU Chrome + Edge Native Messaging manifest installer
 *   - sb_ext_status       : reports pipe, connection, attached tab (redacted if sensitive), and HKCU status
 *   - sb_ext_call         : sends req frame, waits up to 5000ms for matching resp frame
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXT_PIPE_NAME       L"\\\\.\\pipe\\skyblood-ext-v1"
#define EXT_MAX_FRAME       262144u
#define EXT_CALL_TIMEOUT_MS 5000u
#define EXT_REG_CHROME      L"Software\\Google\\Chrome\\NativeMessagingHosts\\com.skyblood.bridge"
#define EXT_REG_EDGE        L"Software\\Microsoft\\Edge\\NativeMessagingHosts\\com.skyblood.bridge"
#define EXT_REG_BRAVE       L"Software\\BraveSoftware\\Brave-Browser\\NativeMessagingHosts\\com.skyblood.bridge"
#define EXT_MAX_IDS         16
#define EXT_MAX_PREFS_BYTES (8u * 1024u * 1024u)

static const char k_default_ext_id[] = "ebmmahhblepcpbjhcldiaghkmajkplbd";

/* ============================================================================
 * Synchronization & Shared State
 * ============================================================================ */

static INIT_ONCE        g_sync_once          = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_ext_cs;
static CRITICAL_SECTION g_write_cs;
static CRITICAL_SECTION g_call_cs;
static HANDLE           g_resp_event         = NULL;

static volatile LONG    g_auto_reg_done      = 0;
static volatile LONG    g_server_started     = 0;
static volatile LONG    g_server_listening   = 0;
static volatile LONG    g_ext_pipe_connected = 0;
static volatile LONG    g_ext_attached       = 0;
static volatile LONG    g_next_id            = 0;

static HANDLE           g_active_pipe        = INVALID_HANDLE_VALUE;
static int32_t          g_ext_tab_id         = 0;
static char             g_ext_title[512];
static char             g_ext_url[2048];

static int32_t          g_pending_id         = 0;
static int              g_resp_ready         = 0;
static int              g_resp_ok            = 0;
static char            *g_resp_text          = NULL;
static size_t           g_resp_cap           = 0;

static BOOL CALLBACK ext_sync_init_cb(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once;
    (void)param;
    (void)ctx;
    InitializeCriticalSection(&g_ext_cs);
    InitializeCriticalSection(&g_write_cs);
    InitializeCriticalSection(&g_call_cs);
    g_resp_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    return TRUE;
}

static void ext_ensure_sync(void) {
    InitOnceExecuteOnce(&g_sync_once, ext_sync_init_cb, NULL, NULL);
}

/* ============================================================================
 * String / URL / JSON Helpers
 * ============================================================================ */

static uint64_t ext_write_out(uint8_t *out_buf, uint64_t out_cap, const char *s) {
    if (!out_buf || out_cap == 0) return 0;
    if (!s) {
        out_buf[0] = 0;
        return 0;
    }
    uint64_t n = (uint64_t)strlen(s);
    if (n > out_cap) n = out_cap;
    memcpy(out_buf, s, (size_t)n);
    return n;
}

static uint64_t ext_write_out_len(uint8_t *out_buf, uint64_t out_cap, const char *s, size_t len) {
    if (!out_buf || out_cap == 0) return 0;
    if (!s || len == 0) return 0;
    uint64_t n = (uint64_t)len;
    if (n > out_cap) n = out_cap;
    memcpy(out_buf, s, (size_t)n);
    return n;
}

static int ext_ci_contains(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static int ext_is_sensitive_url(const char *url) {
    static const char *const k_blocked[] = {
        "paypal.", "stripe.", "bank", "desjardins", "wealthsimple",
        "coinbase", "turbotax", "mychart", "1password", "bitwarden",
        "accounts.google.com", "/login", "/signin", "/checkout"
    };
    if (!url || !url[0]) return 0;
    for (size_t i = 0; i < sizeof(k_blocked) / sizeof(k_blocked[0]); i++) {
        if (ext_ci_contains(url, k_blocked[i])) return 1;
    }
    return 0;
}

static void ext_json_escape_append(char *dst, size_t cap, size_t *pos, const char *s) {
    if (!dst || !pos || !s) return;
    for (const unsigned char *p = (const unsigned char *)s; *p && *pos + 7 < cap; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)c;
        } else if (c == '\b') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'b';
        } else if (c == '\f') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'f';
        } else if (c == '\n') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'n';
        } else if (c == '\r') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'r';
        } else if (c == '\t') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 't';
        } else if (c < 0x20) {
            int w = snprintf(dst + *pos, cap - *pos, "\\u%04x", (unsigned)c);
            if (w > 0) *pos += (size_t)w;
        } else {
            dst[(*pos)++] = (char)c;
        }
    }
    if (*pos < cap) dst[*pos] = '\0';
}

static const char *ext_json_read_string(const char *p, char *out, size_t out_cap) {
    if (!p || *p != '"') return NULL;
    p++;
    size_t pos = 0;
    while (*p && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c == '\\' && *p) {
            char e = *p++;
            if (e == '"') c = '"';
            else if (e == '\\') c = '\\';
            else if (e == '/') c = '/';
            else if (e == 'b') c = '\b';
            else if (e == 'f') c = '\f';
            else if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else if (e == 'u') {
                unsigned code = 0;
                int ok = 1;
                for (int i = 0; i < 4; i++) {
                    char h = p[i];
                    code <<= 4;
                    if (h >= '0' && h <= '9') code |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') code |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') code |= (unsigned)(h - 'A' + 10);
                    else { ok = 0; break; }
                }
                if (ok) {
                    p += 4;
                    if (code < 0x80) {
                        if (out && pos + 1 < out_cap) out[pos++] = (char)code;
                    } else if (code < 0x800) {
                        if (out && pos + 2 < out_cap) {
                            out[pos++] = (char)(0xC0 | (code >> 6));
                            out[pos++] = (char)(0x80 | (code & 0x3F));
                        }
                    } else {
                        if (code >= 0xD800 && code <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                            unsigned low = 0;
                            int lok = 1;
                            for (int i = 0; i < 4; i++) {
                                char h = p[2 + i];
                                low <<= 4;
                                if (h >= '0' && h <= '9') low |= (unsigned)(h - '0');
                                else if (h >= 'a' && h <= 'f') low |= (unsigned)(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') low |= (unsigned)(h - 'A' + 10);
                                else { lok = 0; break; }
                            }
                            if (lok && low >= 0xDC00 && low <= 0xDFFF) {
                                p += 6;
                                unsigned cp = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
                                if (out && pos + 4 < out_cap) {
                                    out[pos++] = (char)(0xF0 | (cp >> 18));
                                    out[pos++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                                    out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                                    out[pos++] = (char)(0x80 | (cp & 0x3F));
                                }
                                continue;
                            }
                        }
                        if (out && pos + 3 < out_cap) {
                            out[pos++] = (char)(0xE0 | (code >> 12));
                            out[pos++] = (char)(0x80 | ((code >> 6) & 0x3F));
                            out[pos++] = (char)(0x80 | (code & 0x3F));
                        }
                    }
                    continue;
                }
            }
        }
        if (out && pos + 1 < out_cap) out[pos++] = (char)c;
    }
    if (out && out_cap > 0) out[pos] = '\0';
    return (*p == '"') ? (p + 1) : p;
}

static const char *ext_json_find_value(const char *obj, const char *key) {
    char pat[96];
    int plen = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (plen <= 0 || (size_t)plen >= sizeof(pat)) return NULL;
    const char *p = obj;
    while (p) {
        const char *hit = strstr(p, pat);
        if (!hit) return NULL;
        const char *q = hit + plen;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') {
            p = hit + 1;
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        return q;
    }
    return NULL;
}

static int ext_json_get_string(const char *obj, const char *key, char *out, size_t out_cap) {
    if (out && out_cap > 0) out[0] = '\0';
    const char *v = ext_json_find_value(obj, key);
    if (!v || *v != '"') return 0;
    ext_json_read_string(v, out, out_cap);
    return 1;
}

static int ext_json_get_int(const char *obj, const char *key, int32_t *out) {
    const char *v = ext_json_find_value(obj, key);
    if (!v) return 0;
    if (*v == '-' || (*v >= '0' && *v <= '9')) {
        if (out) *out = (int32_t)strtol(v, NULL, 10);
        return 1;
    }
    return 0;
}

static int ext_json_get_bool(const char *obj, const char *key, int *out) {
    const char *v = ext_json_find_value(obj, key);
    if (!v) return 0;
    if (strncmp(v, "true", 4) == 0) {
        if (out) *out = 1;
        return 1;
    }
    if (strncmp(v, "false", 5) == 0) {
        if (out) *out = 0;
        return 1;
    }
    return 0;
}

/* ============================================================================
 * 4-Byte Little-Endian Framing over Win32 HANDLE
 * ============================================================================ */

static int ext_read_exact(HANDLE h, void *buf, uint32_t len) {
    uint8_t *p = (uint8_t *)buf;
    uint32_t got = 0;
    while (got < len) {
        DWORD n = 0;
        if (!ReadFile(h, p + got, (DWORD)(len - got), &n, NULL) || n == 0) {
            return 0;
        }
        got += (uint32_t)n;
    }
    return 1;
}

static int ext_write_all(HANDLE h, const void *buf, uint32_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t sent = 0;
    while (sent < len) {
        DWORD n = 0;
        if (!WriteFile(h, p + sent, (DWORD)(len - sent), &n, NULL) || n == 0) {
            return 0;
        }
        sent += (uint32_t)n;
    }
    return 1;
}

static int ext_pipe_read_exact(HANDLE h, void *buf, uint32_t len) {
    uint8_t *p = (uint8_t *)buf;
    uint32_t got = 0;
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ev) return 0;
    while (got < len) {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ev;
        ResetEvent(ev);
        DWORD n = 0;
        BOOL ok = ReadFile(h, p + got, (DWORD)(len - got), &n, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                CloseHandle(ev);
                return 0;
            }
            if (!GetOverlappedResult(h, &ov, &n, TRUE)) {
                CloseHandle(ev);
                return 0;
            }
        }
        if (n == 0) {
            CloseHandle(ev);
            return 0;
        }
        got += (uint32_t)n;
    }
    CloseHandle(ev);
    return 1;
}

static int ext_pipe_write_all(HANDLE h, const void *buf, uint32_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t sent = 0;
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ev) return 0;
    while (sent < len) {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ev;
        ResetEvent(ev);
        DWORD n = 0;
        BOOL ok = WriteFile(h, p + sent, (DWORD)(len - sent), &n, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                CloseHandle(ev);
                return 0;
            }
            if (!GetOverlappedResult(h, &ov, &n, TRUE)) {
                CloseHandle(ev);
                return 0;
            }
        }
        if (n == 0) {
            CloseHandle(ev);
            return 0;
        }
        sent += (uint32_t)n;
    }
    CloseHandle(ev);
    return 1;
}

static int ext_read_frame_ex(HANDLE h, uint8_t **out_data, uint32_t *out_len, int is_pipe) {
    uint8_t hdr[4];
    int ok = is_pipe ? ext_pipe_read_exact(h, hdr, 4) : ext_read_exact(h, hdr, 4);
    if (!ok) return 0;
    uint32_t len = (uint32_t)hdr[0]
                 | ((uint32_t)hdr[1] << 8)
                 | ((uint32_t)hdr[2] << 16)
                 | ((uint32_t)hdr[3] << 24);
    if (len < 1u || len > EXT_MAX_FRAME) return 0;
    uint8_t *buf = (uint8_t *)malloc((size_t)len + 1u);
    if (!buf) return 0;
    ok = is_pipe ? ext_pipe_read_exact(h, buf, len) : ext_read_exact(h, buf, len);
    if (!ok) {
        free(buf);
        return 0;
    }
    buf[len] = '\0';
    *out_data = buf;
    *out_len = len;
    return 1;
}

static int ext_write_frame_ex(HANDLE h, const void *data, uint32_t len, int is_pipe) {
    if (len < 1u || len > EXT_MAX_FRAME) return 0;
    uint8_t hdr[4];
    hdr[0] = (uint8_t)(len & 0xFFu);
    hdr[1] = (uint8_t)((len >> 8) & 0xFFu);
    hdr[2] = (uint8_t)((len >> 16) & 0xFFu);
    hdr[3] = (uint8_t)((len >> 24) & 0xFFu);
    if (!(is_pipe ? ext_pipe_write_all(h, hdr, 4) : ext_write_all(h, hdr, 4))) return 0;
    return is_pipe ? ext_pipe_write_all(h, data, len) : ext_write_all(h, data, len);
}

static int ext_read_frame(HANDLE h, uint8_t **out_data, uint32_t *out_len) {
    return ext_read_frame_ex(h, out_data, out_len, 0);
}

static int ext_write_frame(HANDLE h, const void *data, uint32_t len) {
    return ext_write_frame_ex(h, data, len, 0);
}

static int ext_pipe_read_frame(HANDLE h, uint8_t **out_data, uint32_t *out_len) {
    return ext_read_frame_ex(h, out_data, out_len, 1);
}

static int ext_pipe_write_frame(HANDLE h, const void *data, uint32_t len) {
    return ext_write_frame_ex(h, data, len, 1);
}

/* ============================================================================
 * Named Pipe Server
 * ============================================================================ */

static void ext_handle_incoming(const char *json) {
    char msg_type[32];
    if (!ext_json_get_string(json, "type", msg_type, sizeof(msg_type))) return;

    if (strcmp(msg_type, "hello") == 0) {
        int attached = 0;
        int32_t tab_id = 0;
        char title[512];
        char url[2048];
        (void)ext_json_get_bool(json, "attached", &attached);
        (void)ext_json_get_int(json, "tabId", &tab_id);
        (void)ext_json_get_string(json, "title", title, sizeof(title));
        (void)ext_json_get_string(json, "url", url, sizeof(url));

        EnterCriticalSection(&g_ext_cs);
        InterlockedExchange(&g_ext_attached, attached ? 1 : 0);
        g_ext_tab_id = attached ? tab_id : 0;
        if (attached) {
            snprintf(g_ext_title, sizeof(g_ext_title), "%s", title);
            snprintf(g_ext_url, sizeof(g_ext_url), "%s", url);
        } else {
            g_ext_title[0] = '\0';
            g_ext_url[0] = '\0';
        }
        LeaveCriticalSection(&g_ext_cs);
        return;
    }

    if (strcmp(msg_type, "resp") == 0) {
        int32_t id = 0;
        int ok = 0;
        if (!ext_json_get_int(json, "id", &id)) return;
        (void)ext_json_get_bool(json, "ok", &ok);

        size_t jlen = strlen(json);
        size_t pcap = jlen + 16u;
        if (pcap > EXT_MAX_FRAME + 16u) pcap = EXT_MAX_FRAME + 16u;
        char *payload = (char *)malloc(pcap);
        if (!payload) return;
        payload[0] = '\0';

        if (ok) {
            (void)ext_json_get_string(json, "text", payload, pcap);
        } else {
            if (!ext_json_get_string(json, "error", payload, pcap) || !payload[0]) {
                snprintf(payload, pcap, "unknown extension error");
            }
        }

        EnterCriticalSection(&g_ext_cs);
        if (g_pending_id != 0 && id == g_pending_id) {
            size_t plen = strlen(payload);
            if (plen + 1u > g_resp_cap) {
                char *nb = (char *)realloc(g_resp_text, plen + 1u);
                if (nb) {
                    g_resp_text = nb;
                    g_resp_cap = plen + 1u;
                }
            }
            if (g_resp_text && g_resp_cap > 0) {
                size_t copy = plen;
                if (copy >= g_resp_cap) copy = g_resp_cap - 1u;
                memcpy(g_resp_text, payload, copy);
                g_resp_text[copy] = '\0';
            }
            g_resp_ok = ok ? 1 : 0;
            g_resp_ready = 1;
            if (g_resp_event) SetEvent(g_resp_event);
        }
        LeaveCriticalSection(&g_ext_cs);
        free(payload);
    }
}

static DWORD WINAPI ext_server_thread(LPVOID param) {
    (void)param;
    for (;;) {
        HANDLE hPipe = CreateNamedPipeW(
            EXT_PIPE_NAME,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            4,
            65536,
            65536,
            0,
            NULL);
        if (hPipe == INVALID_HANDLE_VALUE) {
            InterlockedExchange(&g_server_listening, 0);
            Sleep(250);
            continue;
        }
        InterlockedExchange(&g_server_listening, 1);

        OVERLAPPED cov;
        memset(&cov, 0, sizeof(cov));
        cov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        BOOL connected = FALSE;
        if (cov.hEvent) {
            if (ConnectNamedPipe(hPipe, &cov)) {
                connected = TRUE;
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else if (err == ERROR_IO_PENDING) {
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(hPipe, &cov, &dummy, TRUE);
                }
            }
            CloseHandle(cov.hEvent);
        }
        if (!connected) {
            CloseHandle(hPipe);
            continue;
        }

        EnterCriticalSection(&g_write_cs);
        g_active_pipe = hPipe;
        LeaveCriticalSection(&g_write_cs);

        EnterCriticalSection(&g_ext_cs);
        InterlockedExchange(&g_ext_pipe_connected, 1);
        InterlockedExchange(&g_ext_attached, 0);
        g_ext_tab_id = 0;
        g_ext_title[0] = '\0';
        g_ext_url[0] = '\0';
        LeaveCriticalSection(&g_ext_cs);

        for (;;) {
            uint8_t *msg = NULL;
            uint32_t mlen = 0;
            if (!ext_pipe_read_frame(hPipe, &msg, &mlen)) break;
            ext_handle_incoming((const char *)msg);
            free(msg);
        }

        EnterCriticalSection(&g_write_cs);
        g_active_pipe = INVALID_HANDLE_VALUE;
        LeaveCriticalSection(&g_write_cs);

        EnterCriticalSection(&g_ext_cs);
        InterlockedExchange(&g_ext_pipe_connected, 0);
        InterlockedExchange(&g_ext_attached, 0);
        g_ext_tab_id = 0;
        g_ext_title[0] = '\0';
        g_ext_url[0] = '\0';
        if (g_pending_id != 0 && g_resp_event) {
            SetEvent(g_resp_event);
        }
        LeaveCriticalSection(&g_ext_cs);

        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
    return 0;
}

static void ext_auto_register_once(void);

int32_t sb_ext_start_server(void) {
    ext_ensure_sync();
    ext_auto_register_once();
    if (InterlockedCompareExchange(&g_server_started, 1, 0) != 0) {
        return 1;
    }
    HANDLE th = CreateThread(NULL, 0, ext_server_thread, NULL, 0, NULL);
    if (!th) {
        InterlockedExchange(&g_server_started, 0);
        return 0;
    }
    CloseHandle(th);
    return 1;
}

int32_t sb_ext_connected(void) {
    return (InterlockedCompareExchange(&g_ext_pipe_connected, 0, 0) != 0 &&
            InterlockedCompareExchange(&g_ext_attached, 0, 0) != 0)
               ? 1
               : 0;
}

/* ============================================================================
 * Command RPC: sb_ext_call
 * ============================================================================ */

uint64_t sb_ext_call(const char *method, int32_t ref_id, const char *arg,
                     uint8_t *out_buf, uint64_t out_cap) {
    if (!method || !method[0]) {
        return ext_write_out(out_buf, out_cap, "ERR: empty extension method");
    }
    ext_ensure_sync();
    if (!sb_ext_connected()) {
        return ext_write_out(out_buf, out_cap, "ERR: extension not attached");
    }

    const char *safe_arg = arg ? arg : "";
    size_t alen = strlen(safe_arg);
    size_t req_cap = alen * 6u + strlen(method) + 128u;
    if (req_cap > EXT_MAX_FRAME + 1u) req_cap = EXT_MAX_FRAME + 1u;
    char *req = (char *)malloc(req_cap);
    if (!req) {
        return ext_write_out(out_buf, out_cap, "ERR: out of memory");
    }

    EnterCriticalSection(&g_call_cs);

    if (!sb_ext_connected()) {
        LeaveCriticalSection(&g_call_cs);
        free(req);
        return ext_write_out(out_buf, out_cap, "ERR: extension not attached");
    }

    int32_t req_id = (int32_t)InterlockedIncrement(&g_next_id);
    if (req_id <= 0) req_id = (int32_t)InterlockedExchange(&g_next_id, 1);

    size_t pos = 0;
    int hdr = snprintf(req, req_cap,
                       "{\"type\":\"req\",\"id\":%d,\"method\":\"", (int)req_id);
    if (hdr > 0 && (size_t)hdr < req_cap) pos = (size_t)hdr;
    ext_json_escape_append(req, req_cap, &pos, method);
    int mid = snprintf(req + pos, req_cap - pos, "\",\"ref\":%d,\"arg\":\"", (int)ref_id);
    if (mid > 0 && pos + (size_t)mid < req_cap) pos += (size_t)mid;
    ext_json_escape_append(req, req_cap, &pos, safe_arg);
    if (pos + 2u < req_cap) {
        req[pos++] = '"';
        req[pos++] = '}';
        req[pos] = '\0';
    } else {
        LeaveCriticalSection(&g_call_cs);
        free(req);
        return ext_write_out(out_buf, out_cap, "ERR: request too large");
    }

    EnterCriticalSection(&g_ext_cs);
    g_pending_id = req_id;
    g_resp_ready = 0;
    g_resp_ok = 0;
    if (g_resp_text && g_resp_cap > 0) g_resp_text[0] = '\0';
    if (g_resp_event) ResetEvent(g_resp_event);
    LeaveCriticalSection(&g_ext_cs);

    int sent = 0;
    EnterCriticalSection(&g_write_cs);
    if (g_active_pipe != INVALID_HANDLE_VALUE) {
        sent = ext_pipe_write_frame(g_active_pipe, req, (uint32_t)pos);
    }
    LeaveCriticalSection(&g_write_cs);
    free(req);

    if (!sent) {
        EnterCriticalSection(&g_ext_cs);
        g_pending_id = 0;
        LeaveCriticalSection(&g_ext_cs);
        LeaveCriticalSection(&g_call_cs);
        return ext_write_out(out_buf, out_cap, "ERR: extension write failed");
    }

    DWORD wait_rc = g_resp_event
                        ? WaitForSingleObject(g_resp_event, EXT_CALL_TIMEOUT_MS)
                        : WAIT_FAILED;

    int ready = 0;
    int ok = 0;
    int connected_now = 0;
    uint64_t written = 0;

    EnterCriticalSection(&g_ext_cs);
    ready = g_resp_ready;
    ok = g_resp_ok;
    g_pending_id = 0;
    connected_now = (InterlockedCompareExchange(&g_ext_pipe_connected, 0, 0) != 0);
    if (ready) {
        const char *txt = g_resp_text ? g_resp_text : "";
        if (ok) {
            written = ext_write_out_len(out_buf, out_cap, txt, strlen(txt));
        } else {
            const char *prefix = "ERR: ";
            size_t plen = 5u;
            size_t tlen = strlen(txt);
            if (out_buf && out_cap > 0) {
                if (plen >= out_cap) {
                    memcpy(out_buf, prefix, (size_t)out_cap);
                    written = out_cap;
                } else {
                    memcpy(out_buf, prefix, plen);
                    uint64_t rem = out_cap - (uint64_t)plen;
                    uint64_t copy = (tlen < (size_t)rem) ? (uint64_t)tlen : rem;
                    if (copy > 0) memcpy(out_buf + plen, txt, (size_t)copy);
                    written = (uint64_t)plen + copy;
                }
            }
        }
    }
    LeaveCriticalSection(&g_ext_cs);
    LeaveCriticalSection(&g_call_cs);

    if (ready) return written;
    if (wait_rc == WAIT_TIMEOUT) {
        return ext_write_out(out_buf, out_cap, "ERR: extension timed out");
    }
    if (!connected_now) {
        return ext_write_out(out_buf, out_cap, "ERR: extension disconnected");
    }
    return ext_write_out(out_buf, out_cap, "ERR: extension wait failed");
}

/* ============================================================================
 * Native Messaging Host Relay (Chrome/Edge stdio <-> Named Pipe)
 * ============================================================================ */

typedef struct {
    CRITICAL_SECTION nm_cs;
    CRITICAL_SECTION nm_write_cs;
    volatile LONG    stop_flag;
    HANDLE           hPipe;
    HANDLE           hStdout;
    uint8_t         *last_hello;
    uint32_t         last_hello_len;
} NmRelayCtx;

static int nm_is_hello_frame(const char *json) {
    char msg_type[32];
    if (!json) return 0;
    if (!ext_json_get_string(json, "type", msg_type, sizeof(msg_type))) return 0;
    return strcmp(msg_type, "hello") == 0;
}

static DWORD WINAPI nm_pipe_loop_thread(LPVOID param) {
    NmRelayCtx *ctx = (NmRelayCtx *)param;
    while (InterlockedCompareExchange(&ctx->stop_flag, 0, 0) == 0) {
        HANDLE p = CreateFileW(
            EXT_PIPE_NAME,
            GENERIC_READ | GENERIC_WRITE,
            0,
            NULL,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            NULL);
        if (p == INVALID_HANDLE_VALUE) {
            Sleep(250);
            continue;
        }

        DWORD mode = PIPE_READMODE_BYTE;
        SetNamedPipeHandleState(p, &mode, NULL, NULL);

        uint8_t *hello_copy = NULL;
        uint32_t hello_len = 0;
        int replay_ok = 1;

        EnterCriticalSection(&ctx->nm_write_cs);
        EnterCriticalSection(&ctx->nm_cs);
        ctx->hPipe = p;
        if (ctx->last_hello && ctx->last_hello_len > 0) {
            hello_copy = (uint8_t *)malloc((size_t)ctx->last_hello_len + 1u);
            if (hello_copy) {
                memcpy(hello_copy, ctx->last_hello, ctx->last_hello_len);
                hello_copy[ctx->last_hello_len] = '\0';
                hello_len = ctx->last_hello_len;
            }
        }
        LeaveCriticalSection(&ctx->nm_cs);

        if (hello_copy && hello_len > 0) {
            replay_ok = ext_pipe_write_frame(p, hello_copy, hello_len);
        }
        LeaveCriticalSection(&ctx->nm_write_cs);
        free(hello_copy);

        if (replay_ok) {
            while (InterlockedCompareExchange(&ctx->stop_flag, 0, 0) == 0) {
                uint8_t *msg = NULL;
                uint32_t mlen = 0;
                if (!ext_pipe_read_frame(p, &msg, &mlen)) break;
                int ok = ext_write_frame(ctx->hStdout, msg, mlen);
                free(msg);
                if (!ok) break;
            }
        }

        EnterCriticalSection(&ctx->nm_write_cs);
        EnterCriticalSection(&ctx->nm_cs);
        if (ctx->hPipe == p) {
            ctx->hPipe = INVALID_HANDLE_VALUE;
        }
        LeaveCriticalSection(&ctx->nm_cs);
        LeaveCriticalSection(&ctx->nm_write_cs);
        CloseHandle(p);

        if (InterlockedCompareExchange(&ctx->stop_flag, 0, 0) == 0) {
            Sleep(150);
        }
    }
    return 0;
}

int32_t sb_ext_run_nm_host(void) {
    (void)_setmode(_fileno(stdin), _O_BINARY);
    (void)_setmode(_fileno(stdout), _O_BINARY);

    HANDLE hStdin  = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE hStdout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hStdin == INVALID_HANDLE_VALUE || hStdout == INVALID_HANDLE_VALUE ||
        hStdin == NULL || hStdout == NULL) {
        return 1;
    }

    NmRelayCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    InitializeCriticalSection(&ctx.nm_cs);
    InitializeCriticalSection(&ctx.nm_write_cs);
    ctx.hPipe = INVALID_HANDLE_VALUE;
    ctx.hStdout = hStdout;

    HANDLE relay_th = CreateThread(NULL, 0, nm_pipe_loop_thread, &ctx, 0, NULL);
    if (!relay_th) {
        DeleteCriticalSection(&ctx.nm_write_cs);
        DeleteCriticalSection(&ctx.nm_cs);
        return 1;
    }

    for (;;) {
        uint8_t *msg = NULL;
        uint32_t mlen = 0;
        if (!ext_read_frame(hStdin, &msg, &mlen)) {
            break; /* clean EOF on stdin */
        }

        if (nm_is_hello_frame((const char *)msg)) {
            uint8_t *copy = (uint8_t *)malloc((size_t)mlen + 1u);
            if (copy) {
                memcpy(copy, msg, mlen);
                copy[mlen] = '\0';
                EnterCriticalSection(&ctx.nm_cs);
                free(ctx.last_hello);
                ctx.last_hello = copy;
                ctx.last_hello_len = mlen;
                LeaveCriticalSection(&ctx.nm_cs);
            }
        }

        EnterCriticalSection(&ctx.nm_write_cs);
        EnterCriticalSection(&ctx.nm_cs);
        HANDLE p = ctx.hPipe;
        LeaveCriticalSection(&ctx.nm_cs);
        if (p != INVALID_HANDLE_VALUE) {
            (void)ext_pipe_write_frame(p, msg, mlen);
        }
        LeaveCriticalSection(&ctx.nm_write_cs);
        free(msg);
    }

    InterlockedExchange(&ctx.stop_flag, 1);
    EnterCriticalSection(&ctx.nm_cs);
    HANDLE p = ctx.hPipe;
    if (p != INVALID_HANDLE_VALUE) {
        CancelIoEx(p, NULL);
    }
    LeaveCriticalSection(&ctx.nm_cs);

    WaitForSingleObject(relay_th, 2000);
    CloseHandle(relay_th);

    EnterCriticalSection(&ctx.nm_cs);
    HANDLE leftover = ctx.hPipe;
    ctx.hPipe = INVALID_HANDLE_VALUE;
    free(ctx.last_hello);
    ctx.last_hello = NULL;
    ctx.last_hello_len = 0;
    LeaveCriticalSection(&ctx.nm_cs);
    if (leftover != INVALID_HANDLE_VALUE) {
        CloseHandle(leftover);
    }

    DeleteCriticalSection(&ctx.nm_write_cs);
    DeleteCriticalSection(&ctx.nm_cs);
    return 0;
}

/* ============================================================================
 * Zero-Admin HKCU Chrome, Edge & Brave Installer (Automatic + Manual)
 * ============================================================================ */

static int ext_validate_id(const char *id, size_t len) {
    if (len < 8 || len > 64) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)id[i];
        if (!isalnum(c) && c != '_' && c != '-') return 0;
    }
    return 1;
}

static int ext_is_chrome_id_32(const char *s) {
    for (int i = 0; i < 32; i++) {
        if (s[i] < 'a' || s[i] > 'p') return 0;
    }
    return 1;
}

static void ext_id_list_add(char ids[][80], int *count, const char *id, size_t len) {
    if (!ids || !count || !id || *count >= EXT_MAX_IDS) return;
    if (len == 0 || len >= 80 || !ext_validate_id(id, len)) return;
    for (int i = 0; i < *count; i++) {
        if (strlen(ids[i]) == len && memcmp(ids[i], id, len) == 0) {
            return;
        }
    }
    memcpy(ids[*count], id, len);
    ids[*count][len] = '\0';
    (*count)++;
}

static int ext_write_file_bytes(const wchar_t *path, const char *data, size_t len) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = ext_write_all(h, data, (uint32_t)len);
    CloseHandle(h);
    return ok;
}

static int ext_read_file_bounded(const wchar_t *path, size_t max_bytes,
                                 char **out_buf, size_t *out_len) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart <= 0 || (uint64_t)fsz.QuadPart > (uint64_t)max_bytes) {
        CloseHandle(h);
        return 0;
    }
    size_t sz = (size_t)fsz.QuadPart;
    char *buf = (char *)malloc(sz + 1u);
    if (!buf) {
        CloseHandle(h);
        return 0;
    }
    int ok = ext_read_exact(h, buf, (uint32_t)sz);
    CloseHandle(h);
    if (!ok) {
        free(buf);
        return 0;
    }
    buf[sz] = '\0';
    if (out_buf) *out_buf = buf;
    else free(buf);
    if (out_len) *out_len = sz;
    return 1;
}

static int ext_file_equals_bytes(const wchar_t *path, const char *data, size_t len) {
    char *existing = NULL;
    size_t elen = 0;
    if (!ext_read_file_bounded(path, len + 16u, &existing, &elen)) return 0;
    int same = (elen == len && memcmp(existing, data, len) == 0);
    free(existing);
    return same;
}

static void ext_collect_ids_from_manifest(const wchar_t *manifest_path,
                                            char ids[][80], int *count) {
    char *buf = NULL;
    size_t len = 0;
    if (!ext_read_file_bounded(manifest_path, 65536u, &buf, &len)) return;
    static const char prefix[] = "chrome-extension://";
    const size_t plen = sizeof(prefix) - 1u;
    const char *p = buf;
    while (p && *p) {
        const char *hit = strstr(p, prefix);
        if (!hit) break;
        const char *id_start = hit + plen;
        const char *q = id_start;
        while (*q && *q != '/' && *q != '"' && *q != ' ' && *q != '\r' && *q != '\n') {
            q++;
        }
        ext_id_list_add(ids, count, id_start, (size_t)(q - id_start));
        p = q;
    }
    free(buf);
}

static void ext_scan_prefs_file(const wchar_t *prefs_path,
                                char ids[][80], int *count) {
    char *buf = NULL;
    size_t len = 0;
    if (!ext_read_file_bounded(prefs_path, EXT_MAX_PREFS_BYTES, &buf, &len)) return;
    static const char needle[] = "SkyBlood Companion Bridge";
    const char *p = buf;
    while (p && *p) {
        const char *hit = strstr(p, needle);
        if (!hit) break;
        /* Search backward up to 4096 bytes for the enclosing "<32-char a-p>": { key */
        size_t offset = (size_t)(hit - buf);
        size_t start = (offset > 4096u) ? (offset - 4096u) : 0u;
        const char *found_id = NULL;
        for (size_t i = offset; i > start + 35u; i--) {
            if (buf[i] != '"') continue;
            if (i < 33u || buf[i - 33u] != '"') continue;
            const char *cand = buf + (i - 32u);
            if (!ext_is_chrome_id_32(cand)) continue;
            size_t j = i + 1u;
            while (j < offset && (buf[j] == ' ' || buf[j] == '\t')) j++;
            if (j < offset && buf[j] == ':') {
                j++;
                while (j < offset && (buf[j] == ' ' || buf[j] == '\t')) j++;
                if (j < offset && buf[j] == '{') {
                    found_id = cand;
                    break;
                }
            }
        }
        if (found_id) {
            ext_id_list_add(ids, count, found_id, 32u);
        }
        p = hit + (sizeof(needle) - 1u);
    }
    free(buf);
}

static void ext_scan_browser_profiles(char ids[][80], int *count) {
    wchar_t local_app[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;

    static const wchar_t *const k_roots[] = {
        L"Google\\Chrome\\User Data",
        L"Microsoft\\Edge\\User Data",
        L"BraveSoftware\\Brave-Browser\\User Data"
    };
    static const wchar_t *const k_profiles[] = {
        L"Default",
        L"Profile 1",
        L"Profile 2",
        L"Profile 3",
        L"Profile 4",
        L"Profile 5"
    };
    static const wchar_t *const k_files[] = {
        L"Preferences",
        L"Secure Preferences"
    };

    wchar_t path[MAX_PATH];
    for (size_t r = 0; r < sizeof(k_roots) / sizeof(k_roots[0]); r++) {
        for (size_t pr = 0; pr < sizeof(k_profiles) / sizeof(k_profiles[0]); pr++) {
            for (size_t f = 0; f < sizeof(k_files) / sizeof(k_files[0]); f++) {
                if (swprintf_s(path, MAX_PATH, L"%ls\\%ls\\%ls\\%ls",
                               local_app, k_roots[r], k_profiles[pr], k_files[f]) > 0) {
                    ext_scan_prefs_file(path, ids, count);
                }
            }
        }
    }
}

static int ext_reg_set_default_sz(const wchar_t *subkey, const wchar_t *value) {
    HKEY hk = NULL;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, NULL,
                              REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &hk, NULL);
    if (rc != ERROR_SUCCESS || !hk) return 0;
    DWORD cb = (DWORD)((wcslen(value) + 1u) * sizeof(wchar_t));
    rc = RegSetValueExW(hk, NULL, 0, REG_SZ, (const BYTE *)value, cb);
    RegCloseKey(hk);
    return (rc == ERROR_SUCCESS);
}

static int ext_reg_read_default_sz(const wchar_t *subkey, char *out, size_t out_cap) {
    if (out && out_cap > 0) out[0] = '\0';
    HKEY hk = NULL;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &hk);
    if (rc != ERROR_SUCCESS || !hk) return 0;
    wchar_t wval[MAX_PATH];
    DWORD type = 0;
    DWORD cb = sizeof(wval);
    rc = RegQueryValueExW(hk, NULL, NULL, &type, (LPBYTE)wval, &cb);
    RegCloseKey(hk);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return 0;
    wval[MAX_PATH - 1] = L'\0';
    if (out && out_cap > 0) {
        WideCharToMultiByte(CP_UTF8, 0, wval, -1, out, (int)out_cap, NULL, NULL);
    }
    return 1;
}

static int ext_reg_matches_w(const wchar_t *subkey, const wchar_t *expected) {
    HKEY hk = NULL;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &hk);
    if (rc != ERROR_SUCCESS || !hk) return 0;
    wchar_t wval[MAX_PATH];
    DWORD type = 0;
    DWORD cb = sizeof(wval);
    rc = RegQueryValueExW(hk, NULL, NULL, &type, (LPBYTE)wval, &cb);
    RegCloseKey(hk);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return 0;
    wval[MAX_PATH - 1] = L'\0';
    return (_wcsicmp(wval, expected) == 0);
}

static int ext_build_manifest_json(const char *cmd_utf8, char ids[][80], int id_count,
                                   char *buf, size_t cap) {
    char cmd_escaped[MAX_PATH * 4];
    size_t epos = 0;
    ext_json_escape_append(cmd_escaped, sizeof(cmd_escaped), &epos, cmd_utf8);

    size_t pos = 0;
    int w = snprintf(buf, cap,
                     "{\r\n"
                     "  \"name\": \"com.skyblood.bridge\",\r\n"
                     "  \"description\": \"SkyBlood Optional Real-Browser Companion Bridge\",\r\n"
                     "  \"path\": \"%s\",\r\n"
                     "  \"type\": \"stdio\",\r\n"
                     "  \"allowed_origins\": [",
                     cmd_escaped);
    if (w <= 0 || (size_t)w >= cap) return -1;
    pos = (size_t)w;

    for (int i = 0; i < id_count; i++) {
        w = snprintf(buf + pos, cap - pos, "%s\"chrome-extension://%s/\"",
                     (i > 0) ? ", " : "", ids[i]);
        if (w <= 0 || pos + (size_t)w >= cap) return -1;
        pos += (size_t)w;
    }

    w = snprintf(buf + pos, cap - pos, "]\r\n}\r\n");
    if (w <= 0 || pos + (size_t)w >= cap) return -1;
    pos += (size_t)w;
    return (int)pos;
}

static int ext_sync_registration(const char *extra_id, int force_write,
                                 char *err_buf, size_t err_cap,
                                 char *summary_buf, size_t summary_cap) {
    wchar_t wexe[MAX_PATH];
    DWORD elen = GetModuleFileNameW(NULL, wexe, MAX_PATH);
    if (elen == 0 || elen >= MAX_PATH) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: GetModuleFileNameW failed");
        return 0;
    }

    wchar_t wdir[MAX_PATH];
    wcscpy_s(wdir, MAX_PATH, wexe);
    wchar_t *sep = wcsrchr(wdir, L'\\');
    wchar_t *sep2 = wcsrchr(wdir, L'/');
    if (sep2 && (!sep || sep2 > sep)) sep = sep2;
    if (!sep) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: could not resolve executable directory");
        return 0;
    }
    *sep = L'\0';

    wchar_t wcmd[MAX_PATH];
    wchar_t wmanifest[MAX_PATH];
    if (swprintf_s(wcmd, MAX_PATH, L"%ls\\skyblood-nm-host.cmd", wdir) <= 0 ||
        swprintf_s(wmanifest, MAX_PATH, L"%ls\\com.skyblood.bridge.json", wdir) <= 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: path too long");
        return 0;
    }

    char ids[EXT_MAX_IDS][80];
    int id_count = 0;
    if (extra_id && extra_id[0]) {
        ext_id_list_add(ids, &id_count, extra_id, strlen(extra_id));
    }
    ext_id_list_add(ids, &id_count, k_default_ext_id, strlen(k_default_ext_id));
    ext_collect_ids_from_manifest(wmanifest, ids, &id_count);
    ext_scan_browser_profiles(ids, &id_count);

    char exe_utf8[MAX_PATH * 3];
    char cmd_utf8[MAX_PATH * 3];
    char manifest_utf8[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, wexe, -1, exe_utf8, sizeof(exe_utf8), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, wcmd, -1, cmd_utf8, sizeof(cmd_utf8), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, wmanifest, -1, manifest_utf8, sizeof(manifest_utf8), NULL, NULL);

    char cmd_body[MAX_PATH * 3 + 64];
    int clen = snprintf(cmd_body, sizeof(cmd_body), "@echo off\r\n\"%s\" --nm-host\r\n", exe_utf8);
    if (clen <= 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: failed to format launcher");
        return 0;
    }

    char manifest_body[MAX_PATH * 4 + EXT_MAX_IDS * 100 + 256];
    int mlen = ext_build_manifest_json(cmd_utf8, ids, id_count, manifest_body, sizeof(manifest_body));
    if (mlen <= 0) {
        if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: failed to format manifest");
        return 0;
    }

    if (force_write || !ext_file_equals_bytes(wcmd, cmd_body, (size_t)clen)) {
        if (!ext_write_file_bytes(wcmd, cmd_body, (size_t)clen)) {
            if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: failed to write skyblood-nm-host.cmd");
            return 0;
        }
    }
    if (force_write || !ext_file_equals_bytes(wmanifest, manifest_body, (size_t)mlen)) {
        if (!ext_write_file_bytes(wmanifest, manifest_body, (size_t)mlen)) {
            if (err_buf && err_cap > 0) snprintf(err_buf, err_cap, "ERR: failed to write com.skyblood.bridge.json");
            return 0;
        }
    }

    int chrome_ok = ext_reg_matches_w(EXT_REG_CHROME, wmanifest);
    int edge_ok   = ext_reg_matches_w(EXT_REG_EDGE, wmanifest);
    int brave_ok  = ext_reg_matches_w(EXT_REG_BRAVE, wmanifest);

    if (force_write || !chrome_ok) chrome_ok = ext_reg_set_default_sz(EXT_REG_CHROME, wmanifest);
    if (force_write || !edge_ok)   edge_ok   = ext_reg_set_default_sz(EXT_REG_EDGE, wmanifest);
    if (force_write || !brave_ok)  brave_ok  = ext_reg_set_default_sz(EXT_REG_BRAVE, wmanifest);

    if (!chrome_ok && !edge_ok && !brave_ok) {
        if (err_buf && err_cap > 0) {
            snprintf(err_buf, err_cap, "ERR: failed to register HKCU NativeMessagingHosts keys");
        }
        return 0;
    }

    if (summary_buf && summary_cap > 0) {
        char id_list[EXT_MAX_IDS * 82];
        size_t lpos = 0;
        id_list[0] = '\0';
        for (int i = 0; i < id_count && lpos + 84 < sizeof(id_list); i++) {
            int lw = snprintf(id_list + lpos, sizeof(id_list) - lpos, "%s%s",
                              (i > 0) ? ", " : "", ids[i]);
            if (lw > 0) lpos += (size_t)lw;
        }
        snprintf(summary_buf, summary_cap,
                 "Installed SkyBlood Native Messaging Host:\n"
                 "  Allowed IDs:  %d (%s)\n"
                 "  Launcher:     %s\n"
                 "  Manifest:     %s\n"
                 "  HKCU Chrome:  %s\n"
                 "  HKCU Edge:    %s\n"
                 "  HKCU Brave:   %s",
                 id_count,
                 id_list,
                 cmd_utf8,
                 manifest_utf8,
                 chrome_ok ? "OK" : "FAILED",
                 edge_ok ? "OK" : "FAILED",
                 brave_ok ? "OK" : "FAILED");
    }
    return 1;
}

static void ext_auto_register_once(void) {
    if (InterlockedCompareExchange(&g_auto_reg_done, 1, 0) != 0) {
        return;
    }
    wchar_t no_auto[16];
    DWORD n = GetEnvironmentVariableW(L"SKYBLOOD_NO_AUTO_EXT", no_auto, 16);
    if (n == 1 && no_auto[0] == L'1') {
        return;
    }
    (void)ext_sync_registration(NULL, 0, NULL, 0, NULL, 0);
}

uint64_t sb_ext_install(const uint8_t *id_ptr, uint64_t id_len,
                        uint8_t *out_buf, uint64_t out_cap) {
    char ext_id[128];
    if (!id_ptr || id_len == 0) {
        return ext_write_out(out_buf, out_cap, "ERR: extension ID is required (8..64 alphanumeric chars)");
    }
    size_t n = (size_t)id_len;
    if (n >= sizeof(ext_id)) {
        return ext_write_out(out_buf, out_cap, "ERR: invalid extension ID (must be 8..64 chars)");
    }
    memcpy(ext_id, id_ptr, n);
    ext_id[n] = '\0';
    while (n > 0 && (ext_id[n - 1] == ' ' || ext_id[n - 1] == '\t' ||
                     ext_id[n - 1] == '\r' || ext_id[n - 1] == '\n')) {
        ext_id[--n] = '\0';
    }
    if (!ext_validate_id(ext_id, n)) {
        return ext_write_out(out_buf, out_cap,
                             "ERR: invalid extension ID (only a-z, A-Z, 0-9, _, - allowed; 8..64 chars)");
    }

    char err[256];
    char summary[4096];
    err[0] = '\0';
    summary[0] = '\0';
    if (!ext_sync_registration(ext_id, 1, err, sizeof(err), summary, sizeof(summary))) {
        return ext_write_out(out_buf, out_cap, err[0] ? err : "ERR: registration failed");
    }
    return ext_write_out(out_buf, out_cap, summary);
}

/* ============================================================================
 * Status Inspection: sb_ext_status
 * ============================================================================ */

uint64_t sb_ext_status(uint8_t *out_buf, uint64_t out_cap) {
    (void)sb_ext_start_server();

    int listening = (InterlockedCompareExchange(&g_server_listening, 0, 0) != 0);
    int connected = (InterlockedCompareExchange(&g_ext_pipe_connected, 0, 0) != 0);
    int attached  = (InterlockedCompareExchange(&g_ext_attached, 0, 0) != 0);

    int32_t tab_id = 0;
    char title[512];
    char url[2048];
    title[0] = '\0';
    url[0] = '\0';

    EnterCriticalSection(&g_ext_cs);
    tab_id = g_ext_tab_id;
    snprintf(title, sizeof(title), "%s", g_ext_title);
    snprintf(url, sizeof(url), "%s", g_ext_url);
    LeaveCriticalSection(&g_ext_cs);

    char chrome_path[MAX_PATH];
    char edge_path[MAX_PATH];
    char brave_path[MAX_PATH];
    int chrome_reg = ext_reg_read_default_sz(EXT_REG_CHROME, chrome_path, sizeof(chrome_path));
    int edge_reg   = ext_reg_read_default_sz(EXT_REG_EDGE, edge_path, sizeof(edge_path));
    int brave_reg  = ext_reg_read_default_sz(EXT_REG_BRAVE, brave_path, sizeof(brave_path));

    int allowed_count = 0;
    const char *mpath = chrome_reg ? chrome_path : (edge_reg ? edge_path : (brave_reg ? brave_path : NULL));
    if (mpath && mpath[0]) {
        wchar_t wmpath[MAX_PATH];
        if (MultiByteToWideChar(CP_UTF8, 0, mpath, -1, wmpath, MAX_PATH) > 0) {
            char ids[EXT_MAX_IDS][80];
            ext_collect_ids_from_manifest(wmpath, ids, &allowed_count);
        }
    }

    const char *shown_url = url;
    if (ext_is_sensitive_url(url)) {
        shown_url = "[REDACTED: sensitive URL]";
    }

    char out[4096];
    int w = snprintf(out, sizeof(out),
                     "Extension Bridge Status:\n"
                     "  Pipe:        \\\\.\\pipe\\skyblood-ext-v1 (%s)\n"
                     "  Connected:   %s\n"
                     "  Attached:    %s\n"
                     "  Allowed IDs: %d\n"
                     "  HKCU Chrome: %s%s%s\n"
                     "  HKCU Edge:   %s%s%s\n"
                     "  HKCU Brave:  %s%s%s",
                     listening ? "listening" : "starting",
                     connected ? "yes" : "no",
                     attached ? "yes" : "no",
                     allowed_count,
                     chrome_reg ? "installed" : "not installed",
                     chrome_reg ? " -> " : "",
                     chrome_reg ? chrome_path : "",
                     edge_reg ? "installed" : "not installed",
                     edge_reg ? " -> " : "",
                     edge_reg ? edge_path : "",
                     brave_reg ? "installed" : "not installed",
                     brave_reg ? " -> " : "",
                     brave_reg ? brave_path : "");

    if (attached && w > 0 && (size_t)w < sizeof(out)) {
        snprintf(out + w, sizeof(out) - (size_t)w,
                 "\n  Tab ID:      %d\n  Title:       %s\n  URL:         %s",
                 (int)tab_id,
                 title[0] ? title : "(untitled)",
                 shown_url[0] ? shown_url : "(unknown)");
    }
    return ext_write_out(out_buf, out_cap, out);
}
