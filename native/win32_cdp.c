/* SkyBlood native WinHTTP fast-lane & Loopback CDP browser engine (pure C11, zero external deps).
 * Connects ONLY to 127.0.0.1:9229 (Ghost Browser's isolated .ghost-browser profile).
 * Implements:
 *   - sb_web_cdp_ready
 *   - sb_web_fetch   (WinHTTP HTML->compact text fast lane)
 *   - sb_web_goto    (CDP Page.navigate + settle + snapshot)
 *   - sb_web_snapshot(DOM @eN ref tagging + anti-injection filter + capabilities)
 *   - sb_web_click   (trusted CDP Input.dispatchMouseEvent + action receipt)
 *   - sb_web_fill    (native setter + input/change events + action receipt)
 *   - sb_web_find    (case-insensitive search + scroll into view + ref)
 *   - sb_web_read    (table TSV or clean visible Reader text)
 *   - sb_web_tabs    (list / new / close / activate)
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CDP_HOST "127.0.0.1"
#define CDP_PORT 9229
#define CDP_TIMEOUT_MS 4000
#define FETCH_MAX_RAW (256u * 1024u)

extern int32_t  sb_win_open_app(const uint8_t *name_ptr, uint64_t name_len);
extern int32_t  sb_win_ghost_active(void);
extern int32_t  sb_ext_connected(void);
extern uint64_t sb_ext_call(const char *method, int32_t ref_id, const char *arg, uint8_t *out_buf, uint64_t out_cap);

static int g_wsa_ready = 0;

static void cdp_ensure_wsa(void) {
    if (!g_wsa_ready) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd) == 0) {
            g_wsa_ready = 1;
        }
    }
}

static uint64_t write_out(uint8_t *out_buf, uint64_t out_cap, const char *s) {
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

static uint64_t write_out_len(uint8_t *out_buf, uint64_t out_cap, const char *s, size_t len) {
    if (!out_buf || out_cap == 0) return 0;
    if (!s || len == 0) return 0;
    uint64_t n = (uint64_t)len;
    if (n > out_cap) n = out_cap;
    memcpy(out_buf, s, (size_t)n);
    return n;
}

static int ci_contains(const char *hay, const char *needle) {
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

static int is_sensitive_url(const char *url) {
    static const char *const k_blocked[] = {
        "paypal.", "stripe.", "bank", "desjardins", "wealthsimple",
        "coinbase", "turbotax", "mychart", "1password", "bitwarden",
        "accounts.google.com", "/login", "/signin", "/checkout"
    };
    if (!url || !url[0]) return 0;
    for (size_t i = 0; i < sizeof(k_blocked) / sizeof(k_blocked[0]); i++) {
        if (ci_contains(url, k_blocked[i])) return 1;
    }
    return 0;
}

static int copy_input_str(const uint8_t *ptr, uint64_t len, char *dst, size_t cap) {
    if (!dst || cap == 0) return 0;
    dst[0] = '\0';
    if (!ptr || len == 0) return 0;
    size_t n = (size_t)len;
    if (n >= cap) n = cap - 1;
    memcpy(dst, ptr, n);
    dst[n] = '\0';
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\t' || dst[n - 1] == '\r' || dst[n - 1] == '\n')) {
        dst[--n] = '\0';
    }
    return (int)n;
}

static void json_escape_append(char *dst, size_t cap, size_t *pos, const char *s) {
    if (!dst || !pos || !s) return;
    for (const unsigned char *p = (const unsigned char *)s; *p && *pos + 6 < cap; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)c;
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

/* Decode a JSON string value starting at opening quote '"' into out. Returns pointer past closing quote, or NULL. */
static const char *json_read_string(const char *p, char *out, size_t out_cap) {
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

static int json_get_string_field(const char *obj, const char *end, const char *key, char *out, size_t out_cap) {
    char pat[128];
    int plen = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (plen <= 0 || (size_t)plen >= sizeof(pat)) return 0;
    const char *p = obj;
    while (p && (!end || p < end)) {
        const char *hit = strstr(p, pat);
        if (!hit || (end && hit >= end)) return 0;
        const char *q = hit + plen;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') {
            p = hit + 1;
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == '"') {
            json_read_string(q, out, out_cap);
            return 1;
        }
        return 0;
    }
    return 0;
}

static int json_get_int_field(const char *obj, const char *end, const char *key, long *out) {
    char pat[128];
    int plen = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (plen <= 0 || (size_t)plen >= sizeof(pat)) return 0;
    const char *p = obj;
    while (p && (!end || p < end)) {
        const char *hit = strstr(p, pat);
        if (!hit || (end && hit >= end)) return 0;
        const char *q = hit + plen;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != ':') {
            p = hit + 1;
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == '-' || (*q >= '0' && *q <= '9')) {
            if (out) *out = strtol(q, NULL, 10);
            return 1;
        }
        return 0;
    }
    return 0;
}

static void url_encode_append(char *dst, size_t cap, size_t *pos, const char *s) {
    static const char k_hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)s; *p && *pos + 4 < cap; p++) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[(*pos)++] = (char)c;
        } else {
            dst[(*pos)++] = '%';
            dst[(*pos)++] = k_hex[(c >> 4) & 0xF];
            dst[(*pos)++] = k_hex[c & 0xF];
        }
    }
    if (*pos < cap) dst[*pos] = '\0';
}

/* ============================================================================
 * 1. WinHTTP Fast Lane: sb_web_fetch
 * ============================================================================ */

static int tag_starts_ci(const char *p, const char *tag) {
    size_t n = strlen(tag);
    for (size_t i = 0; i < n; i++) {
        if (!p[i] || tolower((unsigned char)p[i]) != tolower((unsigned char)tag[i])) return 0;
    }
    unsigned char next = (unsigned char)p[n];
    return (next == '>' || next == '/' || isspace(next));
}

static void append_text_ch(char *out, size_t cap, size_t *pos, char c) {
    if (*pos + 1 >= cap) return;
    if (c == '\r') return;
    if (c == '\n') {
        while (*pos > 0 && out[*pos - 1] == ' ') (*pos)--;
        if (*pos > 0 && out[*pos - 1] == '\n') return;
        out[(*pos)++] = '\n';
        return;
    }
    if (isspace((unsigned char)c)) {
        if (*pos == 0 || out[*pos - 1] == ' ' || out[*pos - 1] == '\n') return;
        out[(*pos)++] = ' ';
        return;
    }
    out[(*pos)++] = c;
}

static void html_to_text(const char *html, size_t hlen, char *out, size_t out_cap) {
    size_t pos = 0;
    char title[256] = {0};

    /* Quick title extraction */
    const char *p = html;
    const char *end = html + hlen;
    while (p < end) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt) break;
        if (lt + 6 < end && tag_starts_ci(lt + 1, "title")) {
            const char *gt = memchr(lt, '>', (size_t)(end - lt));
            if (gt) {
                gt++;
                size_t tp = 0;
                while (gt < end && *gt != '<' && tp + 1 < sizeof(title)) {
                    char c = *gt++;
                    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
                    if (c == ' ' && (tp == 0 || title[tp - 1] == ' ')) continue;
                    title[tp++] = c;
                }
                while (tp > 0 && title[tp - 1] == ' ') tp--;
                title[tp] = '\0';
            }
            break;
        }
        p = lt + 1;
    }

    if (title[0]) {
        int w = snprintf(out, out_cap, "Title: %s\n\n", title);
        if (w > 0 && (size_t)w < out_cap) pos = (size_t)w;
    }

    int skip_depth = 0;
    const char *skip_tag = NULL;

    p = html;
    while (p < end && pos + 2 < out_cap) {
        if (*p == '<') {
            /* HTML comment <!-- ... --> */
            if (p + 4 <= end && memcmp(p, "<!--", 4) == 0) {
                const char *ce = strstr(p + 4, "-->");
                p = ce ? (ce + 3) : end;
                continue;
            }
            if (skip_depth > 0 && skip_tag) {
                if (p + 2 < end && p[1] == '/' && tag_starts_ci(p + 2, skip_tag)) {
                    const char *gt = memchr(p, '>', (size_t)(end - p));
                    skip_depth = 0;
                    skip_tag = NULL;
                    p = gt ? (gt + 1) : end;
                    continue;
                }
                p++;
                continue;
            }
            if (p + 1 < end) {
                if (tag_starts_ci(p + 1, "script")) { skip_depth = 1; skip_tag = "script"; }
                else if (tag_starts_ci(p + 1, "style")) { skip_depth = 1; skip_tag = "style"; }
                else if (tag_starts_ci(p + 1, "noscript")) { skip_depth = 1; skip_tag = "noscript"; }
                else if (tag_starts_ci(p + 1, "svg")) { skip_depth = 1; skip_tag = "svg"; }
                else if (tag_starts_ci(p + 1, "br") || tag_starts_ci(p + 1, "p") ||
                         tag_starts_ci(p + 1, "div") || tag_starts_ci(p + 1, "li") ||
                         tag_starts_ci(p + 1, "tr") ||
                         tag_starts_ci(p + 1, "h1") || tag_starts_ci(p + 1, "h2") ||
                         tag_starts_ci(p + 1, "h3") || tag_starts_ci(p + 1, "h4") ||
                         tag_starts_ci(p + 1, "h5") || tag_starts_ci(p + 1, "h6")) {
                    append_text_ch(out, out_cap, &pos, '\n');
                } else if (p[1] == '/' && (
                         tag_starts_ci(p + 2, "p") || tag_starts_ci(p + 2, "div") ||
                         tag_starts_ci(p + 2, "li") || tag_starts_ci(p + 2, "tr") ||
                         tag_starts_ci(p + 2, "h1") || tag_starts_ci(p + 2, "h2") ||
                         tag_starts_ci(p + 2, "h3") || tag_starts_ci(p + 2, "h4") ||
                         tag_starts_ci(p + 2, "h5") || tag_starts_ci(p + 2, "h6"))) {
                    append_text_ch(out, out_cap, &pos, '\n');
                }
            }
            const char *gt = memchr(p, '>', (size_t)(end - p));
            p = gt ? (gt + 1) : end;
            continue;
        }
        if (skip_depth > 0) {
            p++;
            continue;
        }
        if (*p == '&') {
            if (p + 5 <= end && _strnicmp(p, "&amp;", 5) == 0) { append_text_ch(out, out_cap, &pos, '&'); p += 5; continue; }
            if (p + 4 <= end && _strnicmp(p, "&lt;", 4) == 0) { append_text_ch(out, out_cap, &pos, '<'); p += 4; continue; }
            if (p + 4 <= end && _strnicmp(p, "&gt;", 4) == 0) { append_text_ch(out, out_cap, &pos, '>'); p += 4; continue; }
            if (p + 6 <= end && _strnicmp(p, "&quot;", 6) == 0) { append_text_ch(out, out_cap, &pos, '"'); p += 6; continue; }
            if (p + 5 <= end && _strnicmp(p, "&#39;", 5) == 0) { append_text_ch(out, out_cap, &pos, '\''); p += 5; continue; }
            if (p + 6 <= end && _strnicmp(p, "&nbsp;", 6) == 0) { append_text_ch(out, out_cap, &pos, ' '); p += 6; continue; }
        }
        append_text_ch(out, out_cap, &pos, *p++);
    }
    while (pos > 0 && (out[pos - 1] == ' ' || out[pos - 1] == '\n')) pos--;
    out[pos] = '\0';
}

uint64_t sb_web_fetch(const uint8_t *url_ptr, uint64_t url_len, uint8_t *out_buf, uint64_t out_cap) {
    char url[2048];
    if (!copy_input_str(url_ptr, url_len, url, sizeof(url))) {
        return write_out(out_buf, out_cap, "ERR: empty URL");
    }
    if (_strnicmp(url, "http://", 7) != 0 && _strnicmp(url, "https://", 8) != 0) {
        return write_out(out_buf, out_cap, "ERR: only http/https allowed");
    }
    if (is_sensitive_url(url)) {
        return write_out(out_buf, out_cap, "ERR: sensitive URL blocked — use human handoff");
    }

    wchar_t wurl[2048];
    if (MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 2048) <= 0) {
        return write_out(out_buf, out_cap, "ERR: invalid UTF-8 URL");
    }

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    wchar_t host[256] = {0};
    wchar_t path[1536] = {0};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 1535;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        return write_out(out_buf, out_cap, "ERR: could not parse URL");
    }
    if (!path[0]) wcscpy_s(path, 1536, L"/");

    HINTERNET hSession = WinHttpOpen(L"SkyBlood/0.6", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return write_out(out_buf, out_cap, "ERR: WinHttpOpen failed");

    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 8000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return write_out(out_buf, out_cap, "ERR: WinHttpConnect failed");
    }

    DWORD req_flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path, NULL,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, req_flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return write_out(out_buf, out_cap, "ERR: WinHttpOpenRequest failed");
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) ok = WinHttpReceiveResponse(hRequest, NULL);
    if (!ok) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        char msg[96];
        snprintf(msg, sizeof(msg), "ERR: HTTP request failed (win32=%lu)", (unsigned long)err);
        return write_out(out_buf, out_cap, msg);
    }

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);

    char *raw = (char *)malloc(FETCH_MAX_RAW + 1);
    if (!raw) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return write_out(out_buf, out_cap, "ERR: out of memory");
    }

    size_t total = 0;
    while (total < FETCH_MAX_RAW) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
        DWORD want = avail;
        if (want > FETCH_MAX_RAW - total) want = (DWORD)(FETCH_MAX_RAW - total);
        DWORD got = 0;
        if (!WinHttpReadData(hRequest, raw + total, want, &got) || got == 0) break;
        total += got;
    }
    raw[total] = '\0';

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    size_t out_sz = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 65536;
    char *text = (char *)malloc(out_sz + 1);
    if (!text) {
        free(raw);
        return write_out(out_buf, out_cap, "ERR: out of memory");
    }

    int hdr_len = snprintf(text, out_sz, "URL: %s\nStatus: %lu\n", url, (unsigned long)status);
    if (hdr_len < 0) hdr_len = 0;
    if ((size_t)hdr_len < out_sz) {
        html_to_text(raw, total, text + hdr_len, out_sz - (size_t)hdr_len);
    }
    free(raw);

    uint64_t written = write_out_len(out_buf, out_cap, text, strlen(text));
    free(text);
    return written;
}

/* ============================================================================
 * 2. Loopback HTTP/1.1 + RFC 6455 WebSocket CDP Client (127.0.0.1:9229)
 * ============================================================================ */

static SOCKET cdp_connect_socket(void) {
    cdp_ensure_wsa();
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(CDP_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    /* Non-blocking connect with short 150ms timeout so closed loopback port fails fast
     * instead of stalling ~2s on Windows TCP SYN retries. */
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 150000; /* 150ms */
        int sr = select(0, NULL, &wfds, &efds, &tv);
        if (sr <= 0 || FD_ISSET(s, &efds) || !FD_ISSET(s, &wfds)) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        int so_err = 0;
        int so_len = (int)sizeof(so_err);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so_err, &so_len) != 0 || so_err != 0) {
            closesocket(s);
            return INVALID_SOCKET;
        }
    }

    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);

    DWORD to = CDP_TIMEOUT_MS;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof(to));
    return s;
}

static int cdp_send_all(SOCKET s, const char *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, buf + sent, (int)(len - sent), 0);
        if (r <= 0) return 0;
        sent += (size_t)r;
    }
    return 1;
}

static int cdp_recv_exact(SOCKET s, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        int r = recv(s, (char *)(buf + got), (int)(len - got), 0);
        if (r <= 0) return 0;
        got += (size_t)r;
    }
    return 1;
}

/* Returns HTTP status code (e.g. 200), or -1 on network error. Body written NUL-terminated to body_out. */
static int cdp_http_req(const char *method, const char *path, char *body_out, size_t body_cap) {
    if (body_out && body_cap > 0) body_out[0] = '\0';
    SOCKET s = cdp_connect_socket();
    if (s == INVALID_SOCKET) return -1;

    char req[2048];
    int rlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\nContent-Length: 0\r\n\r\n",
                        method, path, CDP_HOST, CDP_PORT);
    if (rlen <= 0 || !cdp_send_all(s, req, (size_t)rlen)) {
        closesocket(s);
        return -1;
    }

    size_t raw_cap = (body_cap > 0 ? body_cap : 16384) + 2048;
    if (raw_cap > 262144) raw_cap = 262144;
    char *raw = (char *)malloc(raw_cap);
    if (!raw) {
        closesocket(s);
        return -1;
    }

    size_t total = 0;
    while (total + 1 < raw_cap) {
        int r = recv(s, raw + total, (int)(raw_cap - 1 - total), 0);
        if (r <= 0) break;
        total += (size_t)r;
    }
    raw[total] = '\0';
    closesocket(s);

    int status = -1;
    const char *sp = strchr(raw, ' ');
    if (sp) status = atoi(sp + 1);

    const char *hdr_end = strstr(raw, "\r\n\r\n");
    if (hdr_end && body_out && body_cap > 0) {
        const char *b = hdr_end + 4;
        size_t blen = strlen(b);
        if (blen >= body_cap) blen = body_cap - 1;
        memcpy(body_out, b, blen);
        body_out[blen] = '\0';
    }
    free(raw);
    return status;
}

static void base64_encode_16(const uint8_t in[16], char out[25]) {
    static const char k_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < 16; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < 16) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < 16) v |= ((uint32_t)in[i + 2]);
        out[o++] = k_b64[(v >> 18) & 0x3F];
        out[o++] = k_b64[(v >> 12) & 0x3F];
        out[o++] = (i + 1 < 16) ? k_b64[(v >> 6) & 0x3F] : '=';
        out[o++] = (i + 2 < 16) ? k_b64[v & 0x3F] : '=';
    }
    out[o] = '\0';
}

static void random_bytes(uint8_t *buf, size_t len) {
    if (BCryptGenRandom(NULL, buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0) {
        return;
    }
    uint32_t seed = (uint32_t)GetTickCount() ^ (uint32_t)GetCurrentProcessId();
    for (size_t i = 0; i < len; i++) {
        seed = seed * 1664525u + 1013904223u;
        buf[i] = (uint8_t)(seed >> 24);
    }
}

static int ws_send_frame(SOCKET s, uint8_t opcode, const uint8_t *payload, size_t len) {
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (len <= 125) {
        hdr[hlen++] = (uint8_t)(0x80 | len);
    } else if (len <= 65535) {
        hdr[hlen++] = (uint8_t)(0x80 | 126);
        hdr[hlen++] = (uint8_t)((len >> 8) & 0xFF);
        hdr[hlen++] = (uint8_t)(len & 0xFF);
    } else {
        hdr[hlen++] = (uint8_t)(0x80 | 127);
        for (int i = 7; i >= 0; i--) {
            hdr[hlen++] = (uint8_t)(((uint64_t)len >> (i * 8)) & 0xFF);
        }
    }
    uint8_t mask[4];
    random_bytes(mask, 4);
    memcpy(hdr + hlen, mask, 4);
    hlen += 4;

    if (!cdp_send_all(s, (const char *)hdr, hlen)) return 0;
    if (len == 0) return 1;

    uint8_t *masked = (uint8_t *)malloc(len);
    if (!masked) return 0;
    for (size_t i = 0; i < len; i++) {
        masked[i] = (uint8_t)(payload[i] ^ mask[i & 3]);
    }
    int ok = cdp_send_all(s, (const char *)masked, len);
    free(masked);
    return ok;
}

/* Receives a complete (possibly fragmented) text message. Handles Ping->Pong automatically. */
static int ws_recv_text_message(SOCKET s, char *out, size_t out_cap, size_t *out_len) {
    size_t pos = 0;
    int in_frag = 0;

    for (;;) {
        uint8_t h2[2];
        if (!cdp_recv_exact(s, h2, 2)) return 0;
        int fin = (h2[0] & 0x80) != 0;
        uint8_t opcode = (uint8_t)(h2[0] & 0x0F);
        int masked = (h2[1] & 0x80) != 0;
        uint64_t plen = (uint64_t)(h2[1] & 0x7F);

        if (plen == 126) {
            uint8_t ext[2];
            if (!cdp_recv_exact(s, ext, 2)) return 0;
            plen = ((uint64_t)ext[0] << 8) | (uint64_t)ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (!cdp_recv_exact(s, ext, 8)) return 0;
            plen = 0;
            for (int i = 0; i < 8; i++) {
                plen = (plen << 8) | (uint64_t)ext[i];
            }
        }
        uint8_t mkey[4] = {0};
        if (masked) {
            if (!cdp_recv_exact(s, mkey, 4)) return 0;
        }
        if (plen > 4u * 1024u * 1024u) return 0;

        uint8_t *buf = (plen > 0) ? (uint8_t *)malloc((size_t)plen) : NULL;
        if (plen > 0 && !buf) return 0;
        if (plen > 0 && !cdp_recv_exact(s, buf, (size_t)plen)) {
            free(buf);
            return 0;
        }
        if (masked && buf) {
            for (size_t i = 0; i < (size_t)plen; i++) {
                buf[i] = (uint8_t)(buf[i] ^ mkey[i & 3]);
            }
        }

        if (opcode == 0x8) { /* Close */
            free(buf);
            return 0;
        }
        if (opcode == 0x9) { /* Ping -> Pong */
            ws_send_frame(s, 0xA, buf, (size_t)plen);
            free(buf);
            continue;
        }
        if (opcode == 0xA) { /* Pong */
            free(buf);
            continue;
        }
        if (opcode == 0x1 || (opcode == 0x0 && in_frag)) {
            in_frag = !fin;
            if (buf && out && pos + 1 < out_cap) {
                size_t copy = (size_t)plen;
                if (pos + copy >= out_cap) copy = out_cap - 1 - pos;
                memcpy(out + pos, buf, copy);
                pos += copy;
            }
            free(buf);
            if (fin) {
                if (out && out_cap > 0) out[pos] = '\0';
                if (out_len) *out_len = pos;
                return 1;
            }
        } else {
            free(buf);
        }
    }
}

static int cdp_ws_open(const char *ws_path, SOCKET *sock_out) {
    SOCKET s = cdp_connect_socket();
    if (s == INVALID_SOCKET) return 0;

    uint8_t rnd[16];
    char key_b64[25];
    random_bytes(rnd, 16);
    base64_encode_16(rnd, key_b64);

    char req[1024];
    int rlen = snprintf(req, sizeof(req),
                        "GET %s HTTP/1.1\r\n"
                        "Host: %s:%d\r\n"
                        "Upgrade: websocket\r\n"
                        "Connection: Upgrade\r\n"
                        "Sec-WebSocket-Key: %s\r\n"
                        "Sec-WebSocket-Version: 13\r\n\r\n",
                        ws_path, CDP_HOST, CDP_PORT, key_b64);
    if (rlen <= 0 || !cdp_send_all(s, req, (size_t)rlen)) {
        closesocket(s);
        return 0;
    }

    char hdr[2048];
    size_t hpos = 0;
    while (hpos + 1 < sizeof(hdr)) {
        char c = 0;
        int r = recv(s, &c, 1, 0);
        if (r <= 0) {
            closesocket(s);
            return 0;
        }
        hdr[hpos++] = c;
        hdr[hpos] = '\0';
        if (hpos >= 4 && memcmp(hdr + hpos - 4, "\r\n\r\n", 4) == 0) break;
    }
    if (!strstr(hdr, " 101 ")) {
        closesocket(s);
        return 0;
    }
    *sock_out = s;
    return 1;
}

static int cdp_ws_send_recv(SOCKET s, int cmd_id, const char *json_cmd, char *resp_out, size_t resp_cap) {
    if (!ws_send_frame(s, 0x1, (const uint8_t *)json_cmd, strlen(json_cmd))) {
        return 0;
    }
    char id_pat[48];
    snprintf(id_pat, sizeof(id_pat), "\"id\":%d", cmd_id);
    for (int tries = 0; tries < 24; tries++) {
        size_t mlen = 0;
        if (!ws_recv_text_message(s, resp_out, resp_cap, &mlen)) break;
        if (strstr(resp_out, id_pat) != NULL) {
            return 1;
        }
    }
    return 0;
}

static int cdp_ws_cmd(const char *ws_path, int cmd_id, const char *json_cmd, char *resp_out, size_t resp_cap) {
    SOCKET s = INVALID_SOCKET;
    if (!cdp_ws_open(ws_path, &s)) return 0;
    int ok = cdp_ws_send_recv(s, cmd_id, json_cmd, resp_out, resp_cap);
    closesocket(s);
    return ok;
}

static int cdp_ws_eval(const char *ws_path, const char *js_expr, char *val_out, size_t val_cap) {
    if (val_out && val_cap > 0) val_out[0] = '\0';
    size_t jlen = strlen(js_expr);
    size_t cmd_cap = jlen * 2 + 256;
    char *cmd = (char *)malloc(cmd_cap);
    if (!cmd) return 0;
    size_t pos = (size_t)snprintf(cmd, cmd_cap,
                                  "{\"id\":1,\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"");
    json_escape_append(cmd, cmd_cap, &pos, js_expr);
    pos += (size_t)snprintf(cmd + pos, cmd_cap - pos, "\",\"returnByValue\":true}}");

    size_t resp_cap = (val_cap > 4096 ? val_cap * 2 : 16384);
    if (resp_cap > 262144) resp_cap = 262144;
    char *resp = (char *)malloc(resp_cap);
    if (!resp) {
        free(cmd);
        return 0;
    }
    int ok = cdp_ws_cmd(ws_path, 1, cmd, resp, resp_cap);
    free(cmd);
    if (!ok) {
        free(resp);
        return 0;
    }

    const char *vkey = strstr(resp, "\"value\"");
    if (vkey) {
        const char *q = strchr(vkey + 7, ':');
        if (q) {
            q++;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            if (*q == '"') {
                json_read_string(q, val_out, val_cap);
                free(resp);
                return 1;
            }
            /* Non-string primitive (number/bool/null) */
            size_t vp = 0;
            while (*q && *q != ',' && *q != '}' && vp + 1 < val_cap) {
                val_out[vp++] = *q++;
            }
            val_out[vp] = '\0';
            free(resp);
            return 1;
        }
    }
    free(resp);
    return 0;
}

/* Parse /json/list to pick the first valid "type":"page" target (skipping devtools:// & chrome-extension://). */
static int cdp_pick_page_ws(char *ws_path_out, size_t ws_cap, char *url_out, size_t url_cap,
                            char *title_out, size_t title_cap, char *id_out, size_t id_cap) {
    char list[65536];
    int status = cdp_http_req("GET", "/json/list", list, sizeof(list));
    if (status != 200 || !list[0]) return 0;

    const char *p = list;
    while ((p = strchr(p, '{')) != NULL) {
        const char *end = strchr(p, '}');
        if (!end) break;

        char type[32] = {0};
        char url[1024] = {0};
        char title[512] = {0};
        char ws_full[512] = {0};
        char tid[128] = {0};

        json_get_string_field(p, end, "type", type, sizeof(type));
        json_get_string_field(p, end, "url", url, sizeof(url));
        json_get_string_field(p, end, "title", title, sizeof(title));
        json_get_string_field(p, end, "webSocketDebuggerUrl", ws_full, sizeof(ws_full));
        json_get_string_field(p, end, "id", tid, sizeof(tid));

        if (strcmp(type, "page") == 0 && ws_full[0] &&
            strncmp(url, "devtools://", 11) != 0 &&
            strncmp(url, "chrome-extension://", 19) != 0) {
            const char *path = strstr(ws_full, "/devtools/");
            if (!path) path = ws_full;
            if (ws_path_out && ws_cap > 0) snprintf(ws_path_out, ws_cap, "%s", path);
            if (url_out && url_cap > 0) snprintf(url_out, url_cap, "%s", url);
            if (title_out && title_cap > 0) snprintf(title_out, title_cap, "%s", title);
            if (id_out && id_cap > 0) snprintf(id_out, id_cap, "%s", tid);
            return 1;
        }
        p = end + 1;
    }
    return 0;
}

/* ============================================================================
 * 3. Exported CDP FFI Functions
 * ============================================================================ */

int32_t sb_web_cdp_ready(void) {
    if (!sb_win_ghost_active() && sb_ext_connected()) return 1;
    char ws[256];
    return cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0) ? 1 : 0;
}

static const char *const k_js_cookie_janitor =
    "(() => {"
    "  const bad = /sign\\s*in|log\\s*in|\\bpay\\b|\\bbuy\\b|checkout|delete|confirm|captcha|verify you are human/i;"
    "  const good = ['reject all','decline','necessary only','accept cookies','accept all','got it','i agree'];"
    "  const isVis = (el) => {"
    "    if (!el || el.nodeType !== 1) return false;"
    "    const st = getComputedStyle(el);"
    "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0) return false;"
    "    const r = el.getBoundingClientRect();"
    "    return r.width > 20 && r.height > 20;"
    "  };"
    "  const cands = Array.from(document.querySelectorAll('dialog,[role=dialog],[aria-modal=true],div,section,aside,footer'));"
    "  for (const box of cands) {"
    "    if (!isVis(box)) continue;"
    "    const st = getComputedStyle(box);"
    "    const isOverlay = (box.tagName === 'DIALOG' || box.getAttribute('role') === 'dialog' || box.getAttribute('aria-modal') === 'true' || st.position === 'fixed' || st.position === 'sticky');"
    "    if (!isOverlay) continue;"
    "    const bt = (box.innerText || '').toLowerCase();"
    "    if (!bt || bt.length > 2500) continue;"
    "    if (!bt.includes('cookie') && !bt.includes('consent')) continue;"
    "    if (box.querySelector('input[type=password]')) continue;"
    "    if (bad.test(bt)) continue;"
    "    const btns = Array.from(box.querySelectorAll('button,a[role=button],[role=button],input[type=button],input[type=submit]'));"
    "    for (const want of good) {"
    "      for (const b of btns) {"
    "        if (!isVis(b)) continue;"
    "        if (b.closest('form') && b.closest('form').querySelector('input[type=password]')) continue;"
    "        const t = ((b.innerText || b.value || b.getAttribute('aria-label') || '').replace(/\\s+/g,' ').trim()).toLowerCase();"
    "        if (!t || t.length > 40 || bad.test(t)) continue;"
    "        if (t === want || t.includes(want)) {"
    "          b.click();"
    "          return 'DISMISSED';"
    "        }"
    "      }"
    "    }"
    "  }"
    "  return 'NONE';"
    "})()";

static const char *const k_js_state_sig_pre =
    "(() => {"
    "  if (!window.__sbErrHook) { window.__sbErrHook = true; window.__sbErrs = []; window.addEventListener('error', e => { if (window.__sbErrs.length < 5) window.__sbErrs.push(String(e.message || 'error').slice(0, 100)); }); }"
    "  const isVis = (el) => {"
    "    if (!el || el.nodeType !== 1) return false;"
    "    const st = getComputedStyle(el);"
    "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0) return false;"
    "    const r = el.getBoundingClientRect();"
    "    return r.width > 1 && r.height > 1;"
    "  };"
    "  const pickText = (sel, lim) => {"
    "    for (const el of document.querySelectorAll(sel)) {"
    "      if (!isVis(el)) continue;"
    "      const s = (el.innerText || el.textContent || '').replace(/\\s+/g,' ').trim();"
    "      if (s) return s.slice(0, lim);"
    "    }"
    "    return '';"
    "  };"
    "  const len = document.body ? (document.body.innerText || '').length : 0;"
    "  const status = pickText('[role=status],[role=alert],[aria-live],#status,.status,.toast,.alert', 120);"
    "  const modal = pickText('dialog[open],[role=dialog],[aria-modal=true]', 80);"
    "  return JSON.stringify({url: location.href || '', len: len, status: status, modal: modal, errs: ''});"
    "})()";

static const char *const k_js_state_sig_post =
    "(() => {"
    "  const isVis = (el) => {"
    "    if (!el || el.nodeType !== 1) return false;"
    "    const st = getComputedStyle(el);"
    "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0) return false;"
    "    const r = el.getBoundingClientRect();"
    "    return r.width > 1 && r.height > 1;"
    "  };"
    "  const pickText = (sel, lim) => {"
    "    for (const el of document.querySelectorAll(sel)) {"
    "      if (!isVis(el)) continue;"
    "      const s = (el.innerText || el.textContent || '').replace(/\\s+/g,' ').trim();"
    "      if (s) return s.slice(0, lim);"
    "    }"
    "    return '';"
    "  };"
    "  const len = document.body ? (document.body.innerText || '').length : 0;"
    "  const status = pickText('[role=status],[role=alert],[aria-live],#status,.status,.toast,.alert', 120);"
    "  const modal = pickText('dialog[open],[role=dialog],[aria-modal=true]', 80);"
    "  const errs = (window.__sbErrs && window.__sbErrs.length) ? window.__sbErrs.join('; ') : '';"
    "  if (window.__sbErrs) window.__sbErrs = [];"
    "  return JSON.stringify({url: location.href || '', len: len, status: status, modal: modal, errs: errs});"
    "})()";

typedef struct {
    char url[512];
    long len;
    char status[160];
    char modal[128];
    char errs[512];
} SbPageState;

static void parse_page_state(const char *json, SbPageState *st) {
    memset(st, 0, sizeof(*st));
    if (!json || !json[0]) return;
    json_get_string_field(json, NULL, "url", st->url, sizeof(st->url));
    json_get_int_field(json, NULL, "len", &st->len);
    json_get_string_field(json, NULL, "status", st->status, sizeof(st->status));
    json_get_string_field(json, NULL, "modal", st->modal, sizeof(st->modal));
    json_get_string_field(json, NULL, "errs", st->errs, sizeof(st->errs));
}

static int format_action_receipt(char *out, size_t cap, const char *verb, int32_t ref_id,
                                 const char *label, const SbPageState *pre, const SbPageState *post,
                                 const char *el_diff) {
    char changes[512];
    size_t cp = 0;
    changes[0] = '\0';

    if (el_diff && el_diff[0]) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%s", el_diff);
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    }
    if (post->url[0] && strcmp(pre->url, post->url) != 0) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%surl=\"%s\"", cp ? ", " : "", post->url);
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    }
    if (!pre->modal[0] && post->modal[0]) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%smodal opened (\"%s\")", cp ? ", " : "", post->modal);
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    } else if (pre->modal[0] && !post->modal[0]) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%smodal closed", cp ? ", " : "");
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    } else if (post->modal[0] && strcmp(pre->modal, post->modal) != 0) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%smodal=\"%s\"", cp ? ", " : "", post->modal);
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    }
    if (post->status[0] && strcmp(pre->status, post->status) != 0) {
        int w = snprintf(changes + cp, sizeof(changes) - cp, "%sstatus=\"%s\"", cp ? ", " : "", post->status);
        if (w > 0 && cp + (size_t)w < sizeof(changes)) cp += (size_t)w;
    }
    if (cp == 0 && post->len != pre->len) {
        long d = post->len - pre->len;
        snprintf(changes, sizeof(changes), "body %+ld chars", d);
        cp = strlen(changes);
    }

    int written = 0;
    if (label && label[0]) {
        if (cp > 0) {
            written = snprintf(out, cap, "Receipt: %s @e%d \"%s\" | Changed: %s\n", verb, (int)ref_id, label, changes);
        } else {
            written = snprintf(out, cap, "Receipt: %s @e%d \"%s\" | Unchanged (DOM + URL unchanged)\n", verb, (int)ref_id, label);
        }
    } else {
        if (cp > 0) {
            written = snprintf(out, cap, "Receipt: %s @e%d | Changed: %s\n", verb, (int)ref_id, changes);
        } else {
            written = snprintf(out, cap, "Receipt: %s @e%d | Unchanged (DOM + URL unchanged)\n", verb, (int)ref_id);
        }
    }
    if (written < 0) written = 0;
    if ((size_t)written < cap && post->errs[0]) {
        int ew = snprintf(out + written, cap - (size_t)written, "JsErrors: %s\n", post->errs);
        if (ew > 0 && (size_t)(written + ew) < cap) written += ew;
    }
    return written;
}

static const char *const k_js_snapshot =
    "(() => {"
    "  if (!window.__sbErrHook) { window.__sbErrHook = true; window.__sbErrs = []; window.addEventListener('error', e => { if (window.__sbErrs.length < 5) window.__sbErrs.push(String(e.message || 'error').slice(0, 100)); }); }"
    "  const href = location.href || '';"
    "  const title = document.title || '';"
    "  const sens = /paypal\\.|stripe\\.|bank|desjardins|wealthsimple|coinbase|turbotax|mychart|1password|bitwarden|accounts\\.google\\.com|\\/login|\\/signin|\\/checkout/i;"
    "  if (sens.test(href)) return 'ERR: sensitive URL blocked — use ask-human';"
    "  const isVis = (el) => {"
    "    if (!el || el.nodeType !== 1) return false;"
    "    const st = getComputedStyle(el);"
    "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0 || parseFloat(st.fontSize) === 0) return false;"
    "    const r = el.getBoundingClientRect();"
    "    if (r.width <= 1 || r.height <= 1) return false;"
    "    if (r.right <= 2 || r.bottom <= 2 || r.left >= window.innerWidth - 2) return false;"
    "    return true;"
    "  };"
    "  const region = (el) => {"
    "    if (el.closest('dialog,[role=dialog],[aria-modal=true]')) return 'modal';"
    "    if (el.closest('header,nav,[role=navigation],[role=banner]')) return 'top-nav';"
    "    if (el.closest('aside,[role=complementary]')) return 'sidebar';"
    "    if (el.closest('footer,[role=contentinfo]')) return 'footer';"
    "    return 'main';"
    "  };"
    "  const sels = 'a[href],button,input,textarea,select,[role=button],[role=link],[role=textbox],[contenteditable=true]';"
    "  const nodes = Array.from(document.querySelectorAll(sels));"
    "  let nextRef = 1;"
    "  document.querySelectorAll('[data-sb-ref]').forEach(e => {"
    "    const n = parseInt(e.getAttribute('data-sb-ref') || '0', 10);"
    "    if (n >= nextRef) nextRef = n + 1;"
    "  });"
    "  const refs = [];"
    "  for (const el of nodes) {"
    "    if (refs.length >= 70) break;"
    "    if (!isVis(el)) continue;"
    "    const tag = el.tagName.toLowerCase();"
    "    if (tag === 'input' && (el.type || '').toLowerCase() === 'hidden') continue;"
    "    let lbl = (el.getAttribute('aria-label') || el.placeholder || el.innerText || el.title || el.value || el.name || el.id || '').replace(/\\s+/g,' ').trim();"
    "    if (!lbl && tag !== 'input' && tag !== 'select' && tag !== 'textarea') continue;"
    "    if (lbl.length > 60) lbl = lbl.slice(0,57) + '...';"
    "    let ref = el.getAttribute('data-sb-ref');"
    "    if (!ref) { ref = String(nextRef++); el.setAttribute('data-sb-ref', ref); }"
    "    const role = el.getAttribute('role') || (tag === 'a' ? 'link' : tag === 'input' ? (el.type || 'text') : tag);"
    "    const reg = region(el);"
    "    let val = '';"
    "    if (tag === 'input' || tag === 'textarea' || tag === 'select') {"
    "      if ((el.type || '').toLowerCase() === 'password') val = ' val=\"***SENSITIVE***\"';"
    "      else if (el.value) val = ' val=\"' + String(el.value).replace(/\\s+/g,' ').slice(0,40) + '\"';"
    "    }"
    "    const stp = [];"
    "    const ap = el.getAttribute('aria-pressed'); if (ap === 'true' || ap === 'false') stp.push('pressed=' + ap);"
    "    const ae = el.getAttribute('aria-expanded'); if (ae === 'true' || ae === 'false') stp.push('expanded=' + ae);"
    "    const ac = el.getAttribute('aria-checked'); if (ac === 'true' || ac === 'false' || ac === 'mixed') stp.push('checked=' + ac);"
    "    const stStr = stp.length ? (' ' + stp.join(' ')) : '';"
    "    refs.push('@e' + ref + ' [' + reg + '] ' + role + ' \"' + lbl + '\"' + val + stStr);"
    "  }"
    "  const caps = [];"
    "  const seenCv = new Set();"
    "  let cvCount = 0;"
    "  for (const cv of document.querySelectorAll('canvas')) {"
    "    if (cvCount >= 3) break;"
    "    if (!isVis(cv)) continue;"
    "    const r = cv.getBoundingClientRect();"
    "    if (r.left < -100 || r.right <= 0 || r.bottom <= 0) continue;"
    "    const rk = '(' + Math.round(r.left) + ',' + Math.round(r.top) + ')-(' + Math.round(r.right) + ',' + Math.round(r.bottom) + ')';"
    "    if (seenCv.has(rk)) continue;"
    "    seenCv.add(rk);"
    "    caps.push('Canvas: rect=' + rk + ' dpr=' + (window.devicePixelRatio || 1));"
    "    cvCount++;"
    "  }"
    "  const ph = [];"
    "  if (document.querySelector('table')) ph.push('table');"
    "  if (document.querySelector('input[type=file]')) ph.push('file-upload');"
    "  if (ph.length) caps.push('PageHas: ' + ph.join(' '));"
    "  let txt = '';"
    "  const w = document.createTreeWalker(document.body || document.documentElement, NodeFilter.SHOW_TEXT);"
    "  let node;"
    "  while ((node = w.nextNode()) && txt.length < 1200) {"
    "    const p = node.parentElement;"
    "    if (!p) continue;"
    "    const pt = p.tagName;"
    "    if (pt === 'SCRIPT' || pt === 'STYLE' || pt === 'NOSCRIPT' || pt === 'SVG') continue;"
    "    if (!isVis(p)) continue;"
    "    const s = (node.nodeValue || '').replace(/\\s+/g,' ').trim();"
    "    if (!s) continue;"
    "    txt += (txt ? ' ' : '') + s;"
    "  }"
    "  if (txt.length > 1200) txt = txt.slice(0,1197) + '...';"
    "  const out = ['URL: ' + href, 'Title: ' + title];"
    "  if (caps.length) out.push(caps.join(' | '));"
    "  if (txt) out.push('PageText: ' + txt);"
    "  if (refs.length) out.push('Elements:\\n' + refs.join('\\n'));"
    "  return out.join('\\n');"
    "})()";

uint64_t sb_web_snapshot(uint8_t *out_buf, uint64_t out_cap) {
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("snapshot", 0, "", out_buf, out_cap);
    }
    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }
    size_t cap = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 32768;
    char *val = (char *)malloc(cap + 1);
    if (!val) return write_out(out_buf, out_cap, "ERR: out of memory");
    if (!cdp_ws_eval(ws, k_js_snapshot, val, cap)) {
        free(val);
        return write_out(out_buf, out_cap, "ERR: CDP snapshot evaluate failed");
    }
    uint64_t n = write_out_len(out_buf, out_cap, val, strlen(val));
    free(val);
    return n;
}

uint64_t sb_web_goto(const uint8_t *url_ptr, uint64_t url_len, uint8_t *out_buf, uint64_t out_cap) {
    char url[2048];
    if (!copy_input_str(url_ptr, url_len, url, sizeof(url))) {
        return write_out(out_buf, out_cap, "ERR: empty URL");
    }
    if (is_sensitive_url(url)) {
        return write_out(out_buf, out_cap, "ERR: sensitive URL blocked — use ask-human");
    }
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("goto", 0, url, out_buf, out_cap);
    }

    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        if (sb_win_ghost_active()) {
            const char *launch = "chrome";
            (void)sb_win_open_app((const uint8_t *)launch, (uint64_t)strlen(launch));
        }
        int ready = 0;
        for (int i = 0; i < 18; i++) {
            Sleep(250);
            if (cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
                ready = 1;
                break;
            }
        }
        if (!ready) {
            return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
        }
    }

    char cmd[4352];
    size_t pos = (size_t)snprintf(cmd, sizeof(cmd), "{\"id\":1,\"method\":\"Page.navigate\",\"params\":{\"url\":\"");
    json_escape_append(cmd, sizeof(cmd), &pos, url);
    pos += (size_t)snprintf(cmd + pos, sizeof(cmd) - pos, "\"}}");

    char resp[4096];
    if (!cdp_ws_cmd(ws, 1, cmd, resp, sizeof(resp))) {
        return write_out(out_buf, out_cap, "ERR: CDP Page.navigate failed");
    }

    for (int i = 0; i < 14; i++) {
        Sleep(250);
        char state[64] = {0};
        if (cdp_ws_eval(ws, "document.readyState", state, sizeof(state))) {
            if (strcmp(state, "complete") == 0) break;
        }
    }
    Sleep(150);

    char cookie_res[32] = {0};
    int dismissed = 0;
    if (cdp_ws_eval(ws, k_js_cookie_janitor, cookie_res, sizeof(cookie_res)) &&
        strcmp(cookie_res, "DISMISSED") == 0) {
        dismissed = 1;
        Sleep(120);
    }

    if (!dismissed) {
        return sb_web_snapshot(out_buf, out_cap);
    }
    const char *note = "AutoDismissed: cookie banner\n";
    size_t nlen = strlen(note);
    if (out_cap <= nlen) {
        return write_out_len(out_buf, out_cap, note, nlen);
    }
    memcpy(out_buf, note, nlen);
    uint64_t rest = sb_web_snapshot(out_buf + nlen, out_cap - (uint64_t)nlen);
    return (uint64_t)nlen + rest;
}

static int cdp_dispatch_mouse(const char *ws, const char *type, int x, int y, int click_count) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
             "{\"id\":2,\"method\":\"Input.dispatchMouseEvent\","
             "\"params\":{\"type\":\"%s\",\"x\":%d,\"y\":%d,\"button\":\"left\",\"clickCount\":%d}}",
             type, x, y, click_count);
    char resp[1024];
    return cdp_ws_cmd(ws, 2, cmd, resp, sizeof(resp));
}

uint64_t sb_web_click(int32_t ref_id, uint8_t *out_buf, uint64_t out_cap) {
    if (ref_id <= 0) return write_out(out_buf, out_cap, "ERR: invalid ref_id");
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("click", ref_id, "", out_buf, out_cap);
    }
    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    char pre_json[1024] = {0};
    SbPageState pre_st, post_st;
    (void)cdp_ws_eval(ws, k_js_state_sig_pre, pre_json, sizeof(pre_json));
    parse_page_state(pre_json, &pre_st);

    char js[1024];
    snprintf(js, sizeof(js),
             "(() => {"
             "  const el = document.querySelector('[data-sb-ref=\"%d\"]');"
             "  if (!el) return 'ERR: ref not found';"
             "  el.scrollIntoView({block:'center', inline:'center'});"
             "  const r = el.getBoundingClientRect();"
             "  const lbl = (el.getAttribute('aria-label') || el.placeholder || el.innerText || el.title || el.value || el.name || el.id || '').replace(/\\s+/g,' ').trim().slice(0,60);"
             "  const st = {cx: Math.round(r.left + r.width/2), cy: Math.round(r.top + r.height/2), lbl: lbl, "
             "    pressed: el.getAttribute('aria-pressed') || '', expanded: el.getAttribute('aria-expanded') || '', "
             "    checked: el.getAttribute('aria-checked') || '', cls: String(el.className || '').slice(0,60), "
             "    rect: Math.round(r.left)+','+Math.round(r.top)+','+Math.round(r.width)+'x'+Math.round(r.height), "
             "    theater: document.querySelector('[theater],[fullscreen]') ? 1 : 0};"
             "  window.__sbPreEl = st;"
             "  return st.cx + ',' + st.cy + '|' + lbl;"
             "})()",
             (int)ref_id);

    char pt[192] = {0};
    if (!cdp_ws_eval(ws, js, pt, sizeof(pt)) || strncmp(pt, "ERR:", 4) == 0) {
        return write_out(out_buf, out_cap, pt[0] ? pt : "ERR: click target lookup failed");
    }
    int cx = 0, cy = 0;
    if (sscanf_s(pt, "%d,%d", &cx, &cy) != 2) {
        return write_out(out_buf, out_cap, "ERR: invalid click coordinates");
    }
    const char *lbl = strchr(pt, '|');
    lbl = lbl ? (lbl + 1) : "";

    (void)cdp_dispatch_mouse(ws, "mouseMoved", cx, cy, 0);
    if (!cdp_dispatch_mouse(ws, "mousePressed", cx, cy, 1) ||
        !cdp_dispatch_mouse(ws, "mouseReleased", cx, cy, 1)) {
        return write_out(out_buf, out_cap, "ERR: CDP mouse dispatch failed");
    }
    Sleep(180);

    char diff_js[1024];
    snprintf(diff_js, sizeof(diff_js),
             "(() => {"
             "  const pre = window.__sbPreEl;"
             "  window.__sbPreEl = null;"
             "  const el = document.querySelector('[data-sb-ref=\"%d\"]');"
             "  const th = document.querySelector('[theater],[fullscreen]') ? 1 : 0;"
             "  if (!pre) return '';"
             "  if (!el) return (th !== pre.theater) ? 'layout/state updated' : '';"
             "  const r = el.getBoundingClientRect();"
             "  const lbl = (el.getAttribute('aria-label') || el.placeholder || el.innerText || el.title || el.value || el.name || el.id || '').replace(/\\s+/g,' ').trim().slice(0,60);"
             "  const p = el.getAttribute('aria-pressed') || '';"
             "  const e = el.getAttribute('aria-expanded') || '';"
             "  const cls = String(el.className || '').slice(0,60);"
             "  const rect = Math.round(r.left)+','+Math.round(r.top)+','+Math.round(r.width)+'x'+Math.round(r.height);"
             "  if (lbl !== pre.lbl) return 'button now \"' + lbl + '\"';"
             "  if (p !== pre.pressed) return 'pressed=' + p;"
             "  if (e !== pre.expanded) return 'expanded=' + e;"
             "  if (rect !== pre.rect || cls !== pre.cls || th !== pre.theater) return 'layout/state updated';"
             "  return '';"
             "})()",
             (int)ref_id);
    char el_diff[256] = {0};
    (void)cdp_ws_eval(ws, diff_js, el_diff, sizeof(el_diff));

    char post_json[1536] = {0};
    (void)cdp_ws_eval(ws, k_js_state_sig_post, post_json, sizeof(post_json));
    parse_page_state(post_json, &post_st);

    size_t snap_cap = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 32768;
    char *snap = (char *)malloc(snap_cap + 64);
    if (!snap) return write_out(out_buf, out_cap, "ERR: out of memory");
    int hdr = format_action_receipt(snap, snap_cap, "Clicked", ref_id, lbl, &pre_st, &post_st, el_diff);
    if (hdr < 0) hdr = 0;
    if ((size_t)hdr < snap_cap) {
        (void)cdp_ws_eval(ws, k_js_snapshot, snap + hdr, snap_cap - (size_t)hdr);
    }
    uint64_t n = write_out_len(out_buf, out_cap, snap, strlen(snap));
    free(snap);
    return n;
}

uint64_t sb_web_fill(int32_t ref_id, const uint8_t *val_ptr, uint64_t val_len, uint8_t *out_buf, uint64_t out_cap) {
    if (ref_id <= 0) return write_out(out_buf, out_cap, "ERR: invalid ref_id");
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        char ext_val[2048];
        ext_val[0] = '\0';
        if (val_ptr && val_len > 0) {
            size_t n = (size_t)val_len;
            if (n >= sizeof(ext_val)) n = sizeof(ext_val) - 1;
            memcpy(ext_val, val_ptr, n);
            ext_val[n] = '\0';
        }
        return sb_ext_call("fill", ref_id, ext_val, out_buf, out_cap);
    }
    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    char val[2048];
    val[0] = '\0';
    if (val_ptr && val_len > 0) {
        size_t n = (size_t)val_len;
        if (n >= sizeof(val)) n = sizeof(val) - 1;
        memcpy(val, val_ptr, n);
        val[n] = '\0';
    }

    char escaped_val[4200];
    size_t epos = 0;
    json_escape_append(escaped_val, sizeof(escaped_val), &epos, val);

    char pre_json[1024] = {0};
    SbPageState pre_st, post_st;
    (void)cdp_ws_eval(ws, k_js_state_sig_pre, pre_json, sizeof(pre_json));
    parse_page_state(pre_json, &pre_st);

    char js[6144];
    snprintf(js, sizeof(js),
             "(() => {"
             "  const el = document.querySelector('[data-sb-ref=\"%d\"]');"
             "  if (!el) return 'ERR: ref not found';"
             "  const v = \"%s\";"
             "  const tag = el.tagName.toLowerCase();"
             "  el.scrollIntoView({block:'center'});"
             "  el.focus();"
             "  if (tag === 'select') {"
             "    const vl = v.toLowerCase();"
             "    let matched = false;"
             "    for (const o of el.options) {"
             "      if (o.value.toLowerCase() === vl || o.text.toLowerCase() === vl || o.text.toLowerCase().includes(vl)) {"
             "        el.value = o.value; matched = true; break;"
             "      }"
             "    }"
             "    if (!matched) el.value = v;"
             "    el.dispatchEvent(new Event('input', {bubbles:true}));"
             "    el.dispatchEvent(new Event('change', {bubbles:true}));"
             "  } else if (el.isContentEditable) {"
             "    el.textContent = v;"
             "    el.dispatchEvent(new Event('input', {bubbles:true}));"
             "    el.dispatchEvent(new Event('change', {bubbles:true}));"
             "  } else if (tag === 'textarea') {"
             "    const d = Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, 'value');"
             "    if (d && d.set) d.set.call(el, v); else el.value = v;"
             "    el.dispatchEvent(new Event('input', {bubbles:true}));"
             "    el.dispatchEvent(new Event('change', {bubbles:true}));"
             "  } else {"
             "    const d = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value');"
             "    if (d && d.set) d.set.call(el, v); else el.value = v;"
             "    el.dispatchEvent(new Event('input', {bubbles:true}));"
             "    el.dispatchEvent(new Event('change', {bubbles:true}));"
             "  }"
             "  const lbl = (el.getAttribute('aria-label') || el.placeholder || el.name || el.id || tag).replace(/\\s+/g,' ').trim().slice(0,48);"
             "  return 'OK|' + lbl;"
             "})()",
             (int)ref_id, escaped_val);

    char res[192] = {0};
    if (!cdp_ws_eval(ws, js, res, sizeof(res)) || strncmp(res, "ERR:", 4) == 0) {
        return write_out(out_buf, out_cap, res[0] ? res : "ERR: fill evaluate failed");
    }
    const char *lbl = strchr(res, '|');
    lbl = lbl ? (lbl + 1) : "";
    Sleep(120);

    char post_json[1536] = {0};
    (void)cdp_ws_eval(ws, k_js_state_sig_post, post_json, sizeof(post_json));
    parse_page_state(post_json, &post_st);

    size_t snap_cap = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 32768;
    char *snap = (char *)malloc(snap_cap + 64);
    if (!snap) return write_out(out_buf, out_cap, "ERR: out of memory");
    int hdr = format_action_receipt(snap, snap_cap, "Filled", ref_id, lbl, &pre_st, &post_st, "");
    if (hdr < 0) hdr = 0;
    if ((size_t)hdr < snap_cap) {
        (void)cdp_ws_eval(ws, k_js_snapshot, snap + hdr, snap_cap - (size_t)hdr);
    }
    uint64_t n = write_out_len(out_buf, out_cap, snap, strlen(snap));
    free(snap);
    return n;
}

static int is_sensitive_upload_path(const char *path) {
    if (!path || !path[0]) return 1;
    char norm[1024];
    size_t i = 0;
    for (; path[i] && i + 1 < sizeof(norm); i++) {
        char c = path[i];
        if (c == '/') c = '\\';
        norm[i] = (char)tolower((unsigned char)c);
    }
    norm[i] = '\0';
    static const char *const k_blocked[] = {
        ".env", ".pem", ".key", ".p12", ".pfx", ".kdbx",
        "id_rsa", "id_ed25519", "credentials", "secrets",
        "wallet.dat", "login data", "cookies",
        "\\.ssh\\", "\\.aws\\", "\\.gnupg\\",
        "\\chrome\\user data", "\\edge\\user data"
    };
    for (size_t k = 0; k < sizeof(k_blocked) / sizeof(k_blocked[0]); k++) {
        if (strstr(norm, k_blocked[k]) != NULL) return 1;
    }
    return 0;
}

uint64_t sb_web_upload(int32_t ref_id, const uint8_t *path_ptr, uint64_t path_len, uint8_t *out_buf, uint64_t out_cap) {
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return write_out(out_buf, out_cap, "ERR: web upload requires Ghost CDP (MV3 content scripts cannot read arbitrary disk paths)");
    }
    if (ref_id <= 0) {
        return write_out(out_buf, out_cap, "ERR: invalid ref_id");
    }
    char raw_path[600];
    if (!copy_input_str(path_ptr, path_len, raw_path, sizeof(raw_path))) {
        return write_out(out_buf, out_cap, "ERR: empty file path");
    }
    /* Strip surrounding matching quotes if caller passed them */
    size_t rlen = strlen(raw_path);
    if (rlen >= 2 && ((raw_path[0] == '"' && raw_path[rlen - 1] == '"') ||
                      (raw_path[0] == '\'' && raw_path[rlen - 1] == '\''))) {
        memmove(raw_path, raw_path + 1, rlen - 2);
        raw_path[rlen - 2] = '\0';
        rlen -= 2;
    }
    if (rlen == 0 || rlen > 512) {
        return write_out(out_buf, out_cap, "ERR: invalid file path length");
    }
    if (is_sensitive_upload_path(raw_path)) {
        return write_out(out_buf, out_cap, "ERR: sensitive file upload blocked");
    }

    wchar_t wraw[600];
    if (MultiByteToWideChar(CP_UTF8, 0, raw_path, -1, wraw, 600) <= 0) {
        return write_out(out_buf, out_cap, "ERR: invalid UTF-8 file path");
    }
    wchar_t wabs[1024];
    DWORD flen = GetFullPathNameW(wraw, 1024, wabs, NULL);
    if (flen == 0 || flen >= 1024) {
        return write_out(out_buf, out_cap, "ERR: could not resolve file path");
    }
    DWORD attr = GetFileAttributesW(wabs);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return write_out(out_buf, out_cap, "ERR: file not found");
    }

    char abs_path[1024];
    if (WideCharToMultiByte(CP_UTF8, 0, wabs, -1, abs_path, sizeof(abs_path), NULL, NULL) <= 0) {
        return write_out(out_buf, out_cap, "ERR: file path conversion failed");
    }
    if (is_sensitive_upload_path(abs_path)) {
        return write_out(out_buf, out_cap, "ERR: sensitive file upload blocked");
    }

    const char *base = strrchr(abs_path, '\\');
    const char *base2 = strrchr(abs_path, '/');
    if (base2 && (!base || base2 > base)) base = base2;
    base = base ? (base + 1) : abs_path;

    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    /* Keep DOM.getDocument, DOM.querySelector, and DOM.setFileInputFiles on ONE WebSocket
     * because CDP nodeIds are scoped to the open session. */
    SOCKET s = INVALID_SOCKET;
    if (!cdp_ws_open(ws, &s)) {
        return write_out(out_buf, out_cap, "ERR: CDP WebSocket connect failed");
    }

    /* Step 1: verify element exists and is <input type="file"> */
    char check_js[384];
    snprintf(check_js, sizeof(check_js),
             "(() => {"
             "  const el = document.querySelector('[data-sb-ref=\"%d\"]');"
             "  if (!el) return 'NOT_FOUND';"
             "  if (el.tagName.toLowerCase() !== 'input' || (el.type || '').toLowerCase() !== 'file') return 'NOT_FILE';"
             "  return 'OK';"
             "})()",
             (int)ref_id);

    char cmd_buf[3072];
    char resp_buf[8192];
    size_t pos = (size_t)snprintf(cmd_buf, sizeof(cmd_buf),
                                  "{\"id\":1,\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"");
    json_escape_append(cmd_buf, sizeof(cmd_buf), &pos, check_js);
    pos += (size_t)snprintf(cmd_buf + pos, sizeof(cmd_buf) - pos, "\",\"returnByValue\":true}}");

    char check_val[64] = {0};
    if (!cdp_ws_send_recv(s, 1, cmd_buf, resp_buf, sizeof(resp_buf))) {
        closesocket(s);
        return write_out(out_buf, out_cap, "ERR: CDP file input check failed");
    }
    json_get_string_field(resp_buf, NULL, "value", check_val, sizeof(check_val));
    if (strcmp(check_val, "NOT_FOUND") == 0) {
        closesocket(s);
        char msg[96];
        snprintf(msg, sizeof(msg), "ERR: @e%d not found", (int)ref_id);
        return write_out(out_buf, out_cap, msg);
    }
    if (strcmp(check_val, "NOT_FILE") == 0) {
        closesocket(s);
        char msg[96];
        snprintf(msg, sizeof(msg), "ERR: @e%d is not a file input", (int)ref_id);
        return write_out(out_buf, out_cap, msg);
    }

    /* Step 2: DOM.getDocument */
    if (!cdp_ws_send_recv(s, 2, "{\"id\":2,\"method\":\"DOM.getDocument\",\"params\":{\"depth\":0}}",
                          resp_buf, sizeof(resp_buf))) {
        closesocket(s);
        return write_out(out_buf, out_cap, "ERR: CDP DOM.getDocument failed");
    }
    long root_id = 0;
    const char *root_obj = strstr(resp_buf, "\"root\"");
    if (!root_obj || !json_get_int_field(root_obj, NULL, "nodeId", &root_id) || root_id <= 0) {
        closesocket(s);
        return write_out(out_buf, out_cap, "ERR: CDP DOM root nodeId missing");
    }

    /* Step 3: DOM.querySelector */
    snprintf(cmd_buf, sizeof(cmd_buf),
             "{\"id\":3,\"method\":\"DOM.querySelector\",\"params\":{\"nodeId\":%ld,\"selector\":\"[data-sb-ref=\\\"%d\\\"]\"}}",
             root_id, (int)ref_id);
    if (!cdp_ws_send_recv(s, 3, cmd_buf, resp_buf, sizeof(resp_buf))) {
        closesocket(s);
        return write_out(out_buf, out_cap, "ERR: CDP DOM.querySelector failed");
    }
    long el_node_id = 0;
    if (!json_get_int_field(resp_buf, NULL, "nodeId", &el_node_id) || el_node_id <= 0) {
        closesocket(s);
        char msg[96];
        snprintf(msg, sizeof(msg), "ERR: @e%d not found", (int)ref_id);
        return write_out(out_buf, out_cap, msg);
    }

    /* Step 4: DOM.setFileInputFiles */
    pos = (size_t)snprintf(cmd_buf, sizeof(cmd_buf),
                           "{\"id\":4,\"method\":\"DOM.setFileInputFiles\",\"params\":{\"nodeId\":%ld,\"files\":[\"",
                           el_node_id);
    json_escape_append(cmd_buf, sizeof(cmd_buf), &pos, abs_path);
    pos += (size_t)snprintf(cmd_buf + pos, sizeof(cmd_buf) - pos, "\"]}}");

    if (!cdp_ws_send_recv(s, 4, cmd_buf, resp_buf, sizeof(resp_buf)) ||
        strstr(resp_buf, "\"error\"") != NULL) {
        closesocket(s);
        return write_out(out_buf, out_cap, "ERR: CDP DOM.setFileInputFiles failed");
    }
    closesocket(s);

    /* Step 5: settle for onchange handlers and return receipt + fresh snapshot */
    Sleep(150);

    size_t snap_cap = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 32768;
    char *snap = (char *)malloc(snap_cap + 64);
    if (!snap) return write_out(out_buf, out_cap, "ERR: out of memory");
    int hdr = snprintf(snap, snap_cap, "Receipt: Uploaded \"%s\" -> @e%d\n", base, (int)ref_id);
    if (hdr < 0) hdr = 0;
    if ((size_t)hdr < snap_cap) {
        (void)cdp_ws_eval(ws, k_js_snapshot, snap + hdr, snap_cap - (size_t)hdr);
    }
    uint64_t n = write_out_len(out_buf, out_cap, snap, strlen(snap));
    free(snap);
    return n;
}

uint64_t sb_web_find(const uint8_t *q_ptr, uint64_t q_len, uint8_t *out_buf, uint64_t out_cap) {
    char query[512];
    if (!copy_input_str(q_ptr, q_len, query, sizeof(query))) {
        return write_out(out_buf, out_cap, "ERR: empty search query");
    }
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("find", 0, query, out_buf, out_cap);
    }
    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    char eq[1100];
    size_t epos = 0;
    json_escape_append(eq, sizeof(eq), &epos, query);

    char js[3072];
    snprintf(js, sizeof(js),
             "(() => {"
             "  const q = \"%s\".toLowerCase();"
             "  const isVis = (el) => {"
             "    if (!el || el.nodeType !== 1) return false;"
             "    const st = getComputedStyle(el);"
             "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0 || parseFloat(st.fontSize) === 0) return false;"
             "    const r = el.getBoundingClientRect();"
             "    return r.width > 1 && r.height > 1;"
             "  };"
             "  const ensureRef = (el) => {"
             "    let ref = el.getAttribute('data-sb-ref');"
             "    if (!ref) {"
             "      let nx = 1;"
             "      document.querySelectorAll('[data-sb-ref]').forEach(x => { const n = parseInt(x.getAttribute('data-sb-ref')||'0',10); if (n>=nx) nx=n+1; });"
             "      ref = String(nx); el.setAttribute('data-sb-ref', ref);"
             "    }"
             "    return ref;"
             "  };"
             "  const inter = Array.from(document.querySelectorAll('a[href],button,input,textarea,select,[role=button],[role=link],[role=textbox],[contenteditable=true]'));"
             "  for (const el of inter) {"
             "    if (!isVis(el)) continue;"
             "    const hay = ((el.innerText||'') + ' ' + (el.getAttribute('aria-label')||'') + ' ' + (el.placeholder||'') + ' ' + (el.value||'')).toLowerCase();"
             "    if (hay.includes(q)) {"
             "      el.scrollIntoView({block:'center'});"
             "      const ref = ensureRef(el);"
             "      return 'Found @e' + ref + ' ' + el.tagName.toLowerCase() + ': ' + hay.replace(/\\s+/g,' ').trim().slice(0,160);"
             "    }"
             "  }"
             "  const w = document.createTreeWalker(document.body || document.documentElement, NodeFilter.SHOW_TEXT);"
             "  let n;"
             "  while ((n = w.nextNode())) {"
             "    const p = n.parentElement;"
             "    if (!p || !isVis(p)) continue;"
             "    const s = (n.nodeValue || '').replace(/\\s+/g,' ').trim();"
             "    if (s.toLowerCase().includes(q)) {"
             "      p.scrollIntoView({block:'center'});"
             "      const near = p.closest('a[href],button,[role=button],[role=link]');"
             "      const tag = near ? (' near @e' + ensureRef(near)) : '';"
             "      return 'Found text' + tag + ': ' + s.slice(0,220);"
             "    }"
             "  }"
             "  return 'Not found: ' + q;"
             "})()",
             eq);

    char res[1024] = {0};
    if (!cdp_ws_eval(ws, js, res, sizeof(res))) {
        return write_out(out_buf, out_cap, "ERR: CDP find evaluate failed");
    }
    return write_out(out_buf, out_cap, res);
}

uint64_t sb_web_read(const uint8_t *mode_ptr, uint64_t mode_len, uint8_t *out_buf, uint64_t out_cap) {
    char mode[64];
    copy_input_str(mode_ptr, mode_len, mode, sizeof(mode));
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("read", 0, mode, out_buf, out_cap);
    }

    char ws[256];
    if (!cdp_pick_page_ws(ws, sizeof(ws), NULL, 0, NULL, 0, NULL, 0)) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    const char *js =
        (_stricmp(mode, "table") == 0)
            ? "(() => {"
              "  const tbls = Array.from(document.querySelectorAll('table'));"
              "  if (!tbls.length) return 'No visible table found';"
              "  const lines = [];"
              "  for (const t of tbls) {"
              "    const st = getComputedStyle(t);"
              "    if (st.display === 'none' || st.visibility === 'hidden') continue;"
              "    for (const tr of t.querySelectorAll('tr')) {"
              "      const cells = Array.from(tr.querySelectorAll('th,td')).map(c => (c.innerText||'').replace(/\\s+/g,' ').trim());"
              "      if (cells.length) lines.push(cells.join('\\t'));"
              "      if (lines.length >= 200) break;"
              "    }"
              "    if (lines.length) lines.push('');"
              "  }"
              "  return lines.join('\\n').trim() || 'No visible table rows';"
              "})()"
            : "(() => {"
              "  const isVis = (el) => {"
              "    if (!el || el.nodeType !== 1) return false;"
              "    const st = getComputedStyle(el);"
              "    if (st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) === 0 || parseFloat(st.fontSize) === 0) return false;"
              "    const r = el.getBoundingClientRect();"
              "    return r.width > 1 && r.height > 1;"
              "  };"
              "  const parts = [];"
              "  const w = document.createTreeWalker(document.body || document.documentElement, NodeFilter.SHOW_TEXT);"
              "  let n, total = 0;"
              "  while ((n = w.nextNode()) && total < 16000) {"
              "    const p = n.parentElement;"
              "    if (!p) continue;"
              "    if (p.closest('script,style,noscript,svg,nav,footer')) continue;"
              "    if (!isVis(p)) continue;"
              "    const s = (n.nodeValue || '').replace(/\\s+/g,' ').trim();"
              "    if (!s) continue;"
              "    parts.push(s);"
              "    total += s.length + 1;"
              "  }"
              "  return 'URL: ' + location.href + '\\nTitle: ' + document.title + '\\n\\n' + parts.join(' ');"
              "})()";

    size_t cap = (out_cap > 0 && out_cap < 131072) ? (size_t)out_cap : 32768;
    char *val = (char *)malloc(cap + 1);
    if (!val) return write_out(out_buf, out_cap, "ERR: out of memory");
    if (!cdp_ws_eval(ws, js, val, cap)) {
        free(val);
        return write_out(out_buf, out_cap, "ERR: CDP read evaluate failed");
    }
    uint64_t n = write_out_len(out_buf, out_cap, val, strlen(val));
    free(val);
    return n;
}

uint64_t sb_web_tabs(const uint8_t *act_ptr, uint64_t act_len, uint8_t *out_buf, uint64_t out_cap) {
    char act[1024];
    copy_input_str(act_ptr, act_len, act, sizeof(act));
    if (!sb_win_ghost_active() && sb_ext_connected()) {
        return sb_ext_call("tabs", 0, act, out_buf, out_cap);
    }

    /* new <url> */
    if (_strnicmp(act, "new ", 4) == 0 || _stricmp(act, "new") == 0) {
        const char *url = (_strnicmp(act, "new ", 4) == 0) ? (act + 4) : "about:blank";
        while (*url == ' ') url++;
        if (is_sensitive_url(url)) {
            return write_out(out_buf, out_cap, "ERR: sensitive URL blocked — use ask-human");
        }
        char path[2048];
        size_t pos = (size_t)snprintf(path, sizeof(path), "/json/new?");
        url_encode_append(path, sizeof(path), &pos, url);
        char body[8192];
        int status = cdp_http_req("PUT", path, body, sizeof(body));
        if (status != 200) {
            status = cdp_http_req("GET", path, body, sizeof(body));
        }
        if (status != 200) {
            return write_out(out_buf, out_cap, "ERR: could not open new tab");
        }
        char title[256] = {0}, rurl[512] = {0};
        json_get_string_field(body, NULL, "title", title, sizeof(title));
        json_get_string_field(body, NULL, "url", rurl, sizeof(rurl));
        char msg[1024];
        snprintf(msg, sizeof(msg), "Opened tab: [%s] %s", title, rurl[0] ? rurl : url);
        return write_out(out_buf, out_cap, msg);
    }

    /* close active tab */
    if (_stricmp(act, "close") == 0) {
        char tid[128] = {0};
        if (!cdp_pick_page_ws(NULL, 0, NULL, 0, NULL, 0, tid, sizeof(tid)) || !tid[0]) {
            return write_out(out_buf, out_cap, "ERR: no active tab to close");
        }
        char path[256], body[1024];
        snprintf(path, sizeof(path), "/json/close/%s", tid);
        int status = cdp_http_req("GET", path, body, sizeof(body));
        if (status != 200) return write_out(out_buf, out_cap, "ERR: close tab failed");
        return write_out(out_buf, out_cap, "Closed active tab");
    }

    char list[65536];
    int status = cdp_http_req("GET", "/json/list", list, sizeof(list));
    if (status != 200 || !list[0]) {
        return write_out(out_buf, out_cap, "ERR: CDP not ready on 127.0.0.1:9229");
    }

    /* list */
    if (!act[0] || _stricmp(act, "list") == 0) {
        char out[16384];
        size_t opos = 0;
        int idx = 0;
        const char *p = list;
        while ((p = strchr(p, '{')) != NULL) {
            const char *end = strchr(p, '}');
            if (!end) break;
            char type[32] = {0}, title[256] = {0}, url[512] = {0};
            json_get_string_field(p, end, "type", type, sizeof(type));
            json_get_string_field(p, end, "title", title, sizeof(title));
            json_get_string_field(p, end, "url", url, sizeof(url));
            if (strcmp(type, "page") == 0 &&
                strncmp(url, "devtools://", 11) != 0 &&
                strncmp(url, "chrome-extension://", 19) != 0) {
                idx++;
                int w = snprintf(out + opos, sizeof(out) - opos, "%d. [%s] %s\n", idx, title, url);
                if (w > 0 && opos + (size_t)w < sizeof(out)) opos += (size_t)w;
            }
            p = end + 1;
        }
        if (idx == 0) return write_out(out_buf, out_cap, "No tabs open");
        return write_out_len(out_buf, out_cap, out, opos);
    }

    /* activate by numeric index or substring match */
    int target_idx = atoi(act);
    int idx = 0;
    const char *p = list;
    while ((p = strchr(p, '{')) != NULL) {
        const char *end = strchr(p, '}');
        if (!end) break;
        char type[32] = {0}, title[256] = {0}, url[512] = {0}, tid[128] = {0};
        json_get_string_field(p, end, "type", type, sizeof(type));
        json_get_string_field(p, end, "title", title, sizeof(title));
        json_get_string_field(p, end, "url", url, sizeof(url));
        json_get_string_field(p, end, "id", tid, sizeof(tid));
        if (strcmp(type, "page") == 0 &&
            strncmp(url, "devtools://", 11) != 0 &&
            strncmp(url, "chrome-extension://", 19) != 0) {
            idx++;
            int match = (target_idx > 0 && idx == target_idx) ||
                        (target_idx == 0 && (ci_contains(title, act) || ci_contains(url, act)));
            if (match && tid[0]) {
                char path[256], body[512];
                snprintf(path, sizeof(path), "/json/activate/%s", tid);
                (void)cdp_http_req("GET", path, body, sizeof(body));
                char msg[1024];
                snprintf(msg, sizeof(msg), "Activated tab %d: [%s] %s", idx, title, url);
                return write_out(out_buf, out_cap, msg);
            }
        }
        p = end + 1;
    }
    return write_out(out_buf, out_cap, "ERR: matching tab not found");
}
