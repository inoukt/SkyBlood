#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Bridge hooks implemented in win32_gui.c / win32_bridge.c */
extern volatile LONG g_sb_stop_flag;
extern int  sb_gui_is_paused(void);
extern int  sb_gui_is_reasoning(void);
extern int  sb_gui_is_voice_on(void);
extern void sb_gui_toggle_remote_mic(void);
extern void sb_gui_get_voice_status(int *out_level, char *out_text, size_t cap);
extern int32_t sb_win_capture_bmp(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge);
extern int  sb_gui_submit_remote(const char *utf8, size_t len);
extern void sb_gui_trigger_remote_stop(void);
extern void sb_gui_answer_remote_confirm(int allow);
extern void sb_gui_snapshot_remote_state(
    int *out_busy,
    int *out_done_state,
    char *out_done_msg, size_t done_cap,
    char *out_status, size_t status_cap,
    char *out_log, size_t log_cap,
    char *out_confirm, size_t confirm_cap
);

static HANDLE g_rem_thread = NULL;
static HANDLE g_https_proc = NULL;
static wchar_t g_https_script[MAX_PATH] = {0};
static volatile LONG g_rem_running = 0;
static SOCKET g_listen_sock = INVALID_SOCKET;
static char g_token[40] = {0};
static char g_url[160] = {0};
static int g_bad_attempts = 0;
static ULONGLONG g_lockout_until = 0;

static void generate_token(char out_hex[33]) {
    uint8_t raw[16];
    memset(raw, 0, sizeof(raw));
    if (BCryptGenRandom(NULL, raw, (ULONG)sizeof(raw), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        /* Fallback entropy if BCrypt unavailable */
        ULONGLONG t = GetTickCount64() ^ ((ULONGLONG)GetCurrentProcessId() << 17);
        for (int i = 0; i < 16; i++) {
            t = t * 6364136223846793005ULL + 1442695040888963407ULL;
            raw[i] = (uint8_t)(t >> 56);
        }
    }
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out_hex[i * 2]     = hx[(raw[i] >> 4) & 0xF];
        out_hex[i * 2 + 1] = hx[raw[i] & 0xF];
    }
    out_hex[32] = '\0';
}

static int const_time_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb || la == 0) return 0;
    unsigned char diff = 0;
    for (size_t i = 0; i < la; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

static void detect_lan_ip(char out_ip[64]) {
    strcpy_s(out_ip, 64, "127.0.0.1");
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    inet_pton(AF_INET, "8.8.8.8", &dst.sin_addr);
    if (connect(s, (struct sockaddr *)&dst, sizeof(dst)) == 0) {
        struct sockaddr_in local;
        int slen = sizeof(local);
        if (getsockname(s, (struct sockaddr *)&local, &slen) == 0) {
            char tmp[64] = {0};
            if (inet_ntop(AF_INET, &local.sin_addr, tmp, sizeof(tmp))) {
                strcpy_s(out_ip, 64, tmp);
            }
        }
    }
    closesocket(s);
}

static void json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src) {
    if (!dst || !pos || !src) return;
    for (const unsigned char *p = (const unsigned char *)src; *p && *pos + 8 < cap; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)c;
        } else if (c == '\n') {
            dst[(*pos)++] = '\\'; dst[(*pos)++] = 'n';
        } else if (c == '\r') {
            continue;
        } else if (c == '\t') {
            dst[(*pos)++] = ' ';
        } else if (c < 0x20) {
            continue;
        } else {
            dst[(*pos)++] = (char)c;
        }
    }
    dst[*pos] = '\0';
}

static void send_all(SOCKET c, const char *buf, int len) {
    int sent = 0;
    while (sent < len) {
        int n = send(c, buf + sent, len - sent, 0);
        if (n <= 0) break;
        sent += n;
    }
}

static void send_response(SOCKET c, const char *status, const char *ctype, const char *body, int body_len) {
    char hdr[512];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Connection: close\r\n\r\n",
        status, ctype, body_len);
    send_all(c, hdr, hlen);
    if (body && body_len > 0) send_all(c, body, body_len);
}

static int extract_header_token(const char *req, char out_tok[64]) {
    out_tok[0] = '\0';
    const char *p = req;
    while (*p) {
        const char *eol = strstr(p, "\r\n");
        if (!eol || eol == p) break;
        if (_strnicmp(p, "X-SkyBlood-Token:", 17) == 0) {
            const char *v = p + 17;
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            size_t n = (size_t)(eol - v);
            if (n > 63) n = 63;
            memcpy(out_tok, v, n);
            out_tok[n] = '\0';
            return 1;
        }
        p = eol + 2;
    }
    return 0;
}

/* Compact mobile-first dark SkyBlood Remote UI (~5.5 KB, zero external assets) */
static const char kMobileHtml[] =
"<!doctype html><html lang=en><head><meta charset=utf-8>"
"<meta name=viewport content='width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no'>"
"<meta name=theme-color content='#0b0f16'><title>SkyBlood Remote</title><style>"
"*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}"
"body{margin:0;background:#0b0f16;color:#e6eef8;font:15px/1.4 -apple-system,Segoe UI,Roboto,sans-serif;display:flex;flex-direction:column;min-height:100dvh;padding:12px;gap:10px}"
".top{display:flex;align-items:center;justify-content:space-between;background:#0f151f;border:1px solid #243044;border-radius:14px;padding:10px 14px}"
".brand{font-weight:700;font-size:17px;display:flex;align-items:center;gap:8px}"
".dot{width:9px;height:9px;border-radius:50%;background:#34d399;display:inline-block}"
".estop{width:100%;padding:14px;border-radius:14px;border:1px solid #f87171;background:#991b1b;color:#fff;font:700 15px inherit;letter-spacing:.4px}"
".estop:active{background:#dc2626}"
".card{background:#111722;border:1px solid #243044;border-radius:14px;padding:12px}"
".done{border-color:#34d399;color:#6ee7b7;font-weight:600;display:none}"
".confirm{border-color:#fbbf24;background:#261d0e;display:none}"
".confirm p{margin:0 0 10px;color:#fde68a;font-size:14px}"
".row{display:flex;gap:8px}"
".btn{flex:1;padding:11px;border-radius:11px;border:1px solid #2c3b55;background:#1a2233;color:#e6eef8;font:600 14px inherit}"
".btn.ok{background:#15803d;border-color:#34d399;color:#fff}"
".btn.no{background:#7f1d1d;border-color:#f87171;color:#fff}"
".btn.pri{background:#2563eb;border-color:#60a5fa;color:#fff}"
".btn.mic{background:#2d1f4d;border-color:#a78bfa;color:#ede9fe}"
".btn.mic.on{background:#9d174d;border-color:#f472b6;color:#fff}"
".comp{display:flex;gap:8px}"
"input{flex:1;min-width:0;padding:12px 14px;border-radius:12px;border:1px solid #30415e;background:#141b26;color:#fff;font:15px inherit;outline:none}"
"input:focus{border-color:#3b82f6}"
".log{flex:1;min-height:130px;max-height:38dvh;overflow:auto;font:12px/1.45 ui-monospace,Consolas,monospace;color:#b8c7dc;white-space:pre-wrap;word-break:break-word}"
".chips{display:flex;gap:8px;flex-wrap:wrap}"
".chip{padding:7px 11px;border-radius:99px;border:1px solid #2a3750;background:#151d2b;color:#cbd5e1;font-size:12px}"
"#peek{width:100%;border-radius:10px;margin-top:8px;display:none;border:1px solid #243044}"
".muted{color:#8394b0;font-size:12px}"
"</style></head><body>"
"<div class=top><div class=brand><span class=dot id=dot></span>SkyBlood Remote</div><span class=muted id=st>Connecting...</span></div>"
"<button class=estop onclick='estop()'>&#9632; EMERGENCY STOP</button>"
"<div class='card confirm' id=cbox><p id=ctxt></p><div class=row><button class='btn ok' onclick='ans(\"yes\")'>Approve</button><button class='btn no' onclick='ans(\"no\")'>Deny</button></div></div>"
"<div class='card done' id=dbox></div>"
"<div class=card><div class=comp><input id=inp type=text enterkeyhint=send placeholder='Ask SkyBlood (or tap PC Mic)...' autocomplete=off>"
"<button class='btn mic' id=mic style='flex:0 0 64px' onclick='toggleMic()'>Mic</button>"
"<button class='btn pri' style='flex:0 0 64px' onclick='send()'>Run</button></div>"
"<div class=muted id=mhint style='margin-top:7px'>Tap <b>Mic</b> to speak into your phone (HTTPS active).</div></div>"
"<div class=chips><button class=chip id=lang onclick='toggleLang()'>Lang: EN</button>"
"<button class=chip id=pcmic onclick='togglePcMic()'>PC Mic</button>"
"<button class=chip onclick='peek()'>Peek Screen</button>"
"<button class=chip onclick='quick(\"scroll down\")'>Scroll Down</button>"
"<button class=chip onclick='quick(\"press playpause\")'>Play/Pause</button>"
"<button class=chip onclick='quick(\"press mute\")'>Mute</button></div>"
"<div class='card log' id=log>Ready.</div>"
"<img id=peek alt='PC preview'>"
"<script>"
"let T=sessionStorage.getItem('sb_tok')||'';"
"if(location.hash.startsWith('#t=')){T=location.hash.slice(3).trim();sessionStorage.setItem('sb_tok',T);history.replaceState(null,'',location.pathname);}"
"if(!T){T=prompt('Enter SkyBlood pairing token:')||'';if(T)sessionStorage.setItem('sb_tok',T);}"
"const H=()=>({'X-SkyBlood-Token':T,'Content-Type':'text/plain;charset=utf-8'});"
"async function api(p,m='GET',b=null){const r=await fetch(p,{method:m,headers:H(),body:b});if(r.status===401){sessionStorage.removeItem('sb_tok');document.getElementById('st').textContent='Invalid token';}return r;}"
"async function send(){const i=document.getElementById('inp');const v=i.value.trim();if(!v)return;i.value='';const r=await api('/api/run','POST',v);if(r.status===409){i.value=v;document.getElementById('st').textContent='Busy — wait or tap Stop';}poll();}"
"async function quick(v){await api('/api/run','POST',v);poll();}"
"async function estop(){await api('/api/stop','POST','stop');poll();}"
"async function togglePcMic(){await api('/api/mic','POST','toggle');setTimeout(poll,180);}"
"async function ans(v){await api('/api/confirm','POST',v);document.getElementById('cbox').style.display='none';poll();}"
"let lastPeekUrl='';"
"async function peek(){const r=await api('/api/peek');if(!r.ok)return;if(lastPeekUrl)URL.revokeObjectURL(lastPeekUrl);lastPeekUrl=URL.createObjectURL(await r.blob());const im=document.getElementById('peek');im.src=lastPeekUrl;im.style.display='block';}"
"document.getElementById('inp').addEventListener('keydown',e=>{if(e.key==='Enter')send();});"
"let rec=null,recOn=false,isBusy=false;"
"let micLang=localStorage.getItem('sb_lang')||((navigator.language||'').toLowerCase().startsWith('fr')?'fr-CA':'en-US');"
"function syncLangBtn(){const b=document.getElementById('lang');if(!b)return;const fr=micLang.startsWith('fr');b.textContent=fr?'Lang: FR':'Lang: EN';b.style.borderColor=fr?'#60a5fa':'#2a3750';b.style.color=fr?'#bfdbfe':'#cbd5e1';}"
"function toggleLang(){micLang=micLang.startsWith('fr')?'en-US':'fr-CA';localStorage.setItem('sb_lang',micLang);syncLangBtn();if(recOn&&rec){rec.stop();setTimeout(toggleMic,180);}}"
"syncLangBtn();"
"function toggleMic(){"
"const SR=window.SpeechRecognition||window.webkitSpeechRecognition;"
"if(!SR||(!isSecureContext&&location.hostname!=='localhost')){document.getElementById('mhint').textContent='Phone mic needs HTTPS — open the https:// QR link (port 7879) and accept the local cert once.';return;}"
"if(recOn&&rec){rec.stop();return;}"
"rec=new SR();rec.lang=micLang;rec.interimResults=true;"
"rec.onstart=()=>{recOn=true;document.getElementById('mic').classList.add('on');document.getElementById('mic').textContent='...';};"
"rec.onend=()=>{recOn=false;document.getElementById('mic').classList.remove('on');document.getElementById('mic').textContent='Mic';};"
"rec.onresult=e=>{let tx='';for(let i=0;i<e.results.length;i++)tx+=e.results[i][0].transcript;document.getElementById('inp').value=tx;"
"if((isBusy&&/\\b(stop|wait|abort|halt|freeze|cancel|hold on|arr[eê]te|attends)\\b/i.test(tx))||/emergency stop|stop now/i.test(tx)){estop();rec.stop();return;}"
"if(e.results[e.results.length-1].isFinal)send();};"
"rec.start();}"
"async function poll(){try{const r=await api('/api/state');if(!r.ok)return;const d=await r.json();isBusy=!!d.busy;"
"document.getElementById('st').textContent=d.paused?'Paused (redirect/resume)':(d.reasoning?'✦ High Reasoning...':(d.busy?'Working...':'Ready'));"
"document.getElementById('dot').style.background=d.busy?'#60a5fa':(d.done_state===1?'#34d399':(d.done_state===2?'#fbbf24':(d.done_state===3?'#f87171':'#34d399')));"
"const db=document.getElementById('dbox');if(d.done_state&&d.done_msg){db.style.display='block';db.textContent=d.done_msg;db.style.borderColor=d.done_state===1?'#34d399':(d.done_state===2?'#fbbf24':'#f87171');}else{db.style.display='none';}"
"const pm=document.getElementById('pcmic');if(pm){pm.textContent=d.voice?('PC Mic: ON'+(d.voice_lvl>0?' ('+d.voice_lvl+')':'')):'PC Mic';pm.style.borderColor=d.voice?'#f472b6':'#2c3b57';pm.style.background=d.voice?'#831843':'#1a2436';pm.style.color=d.voice?'#fff':'#cbd5e1';}"
"const mh=document.getElementById('mhint');if(mh&&d.voice){mh.textContent=d.voice_txt?('Mic: '+d.voice_txt):('Listening on PC mic (level '+d.voice_lvl+')... speak now.');}"
"const cb=document.getElementById('cbox');if(d.confirm){cb.style.display='block';document.getElementById('ctxt').textContent=d.confirm;}else{cb.style.display='none';}"
"if(d.log)document.getElementById('log').textContent=d.log;}catch(e){}}"
"poll();setInterval(poll,1200);"
"</script></body></html>";

static void handle_client(SOCKET c) {
    DWORD rcv_to = 1500;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&rcv_to, sizeof(rcv_to));
    char req[4096];
    int total = 0;
    char *hdr_end = NULL;
    int clen = 0;
    while (total < (int)sizeof(req) - 1) {
        int n = recv(c, req + total, (int)sizeof(req) - 1 - total, 0);
        if (n <= 0) break;
        total += n;
        req[total] = '\0';
        hdr_end = strstr(req, "\r\n\r\n");
        if (hdr_end) {
            clen = 0;
            const char *cl = req;
            while (cl < hdr_end) {
                if (_strnicmp(cl, "Content-Length:", 15) == 0) {
                    clen = atoi(cl + 15);
                    break;
                }
                const char *nl = strstr(cl, "\r\n");
                if (!nl) break;
                cl = nl + 2;
            }
            int have_body = total - (int)((hdr_end + 4) - req);
            if (clen <= 0 || have_body >= clen) break;
        }
    }
    if (total <= 0) return;

    /* Parse request line: METHOD PATH HTTP/1.x */
    char method[16] = {0}, path[128] = {0};
    sscanf_s(req, "%15s %127s", method, (unsigned)sizeof(method), path, (unsigned)sizeof(path));

    /* Serve landing mobile UI without token (token stays in URL #t= fragment, sent via header on API calls) */
    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strncmp(path, "/?", 2) == 0)) {
        send_response(c, "200 OK", "text/html; charset=utf-8", kMobileHtml, (int)(sizeof(kMobileHtml) - 1));
        return;
    }

    /* Brute-force lockout check */
    ULONGLONG now = GetTickCount64();
    if (g_lockout_until > now) {
        send_response(c, "429 Too Many Requests", "application/json", "{\"error\":\"locked out\"}", 22);
        return;
    }

    /* Authenticate all API routes with constant-time token comparison */
    char tok[64];
    if (!extract_header_token(req, tok) || !const_time_eq(tok, g_token)) {
        g_bad_attempts++;
        if (g_bad_attempts >= 8) {
            g_lockout_until = now + 60000ULL;
            g_bad_attempts = 0;
        }
        send_response(c, "401 Unauthorized", "application/json", "{\"error\":\"unauthorized\"}", 24);
        return;
    }
    g_bad_attempts = 0;

    char *body = hdr_end ? (hdr_end + 4) : NULL;
    size_t body_len = 0;
    if (body) {
        size_t avail = (size_t)(total - (int)(body - req));
        body_len = (clen > 0 && (size_t)clen < avail) ? (size_t)clen : avail;
        body[body_len] = '\0';
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/state") == 0) {
        int busy = 0, done_state = 0;
        char done_msg[256] = {0}, status[256] = {0}, log_tail[1536] = {0}, confirm[320] = {0};
        sb_gui_snapshot_remote_state(&busy, &done_state, done_msg, sizeof(done_msg),
                                     status, sizeof(status), log_tail, sizeof(log_tail),
                                     confirm, sizeof(confirm));
        char json[4096];
        size_t pos = 0;
        int paused = sb_gui_is_paused();
        int reasoning = sb_gui_is_reasoning();
        int voice = sb_gui_is_voice_on();
        int v_lvl = 0; char v_txt[256] = {0};
        if (voice) sb_gui_get_voice_status(&v_lvl, v_txt, sizeof(v_txt));
        int w = snprintf(json, sizeof(json), "{\"busy\":%s,\"paused\":%s,\"reasoning\":%s,\"voice\":%s,\"voice_lvl\":%d,\"done_state\":%d,\"voice_txt\":\"",
                         busy ? "true" : "false", paused ? "true" : "false", reasoning ? "true" : "false", voice ? "true" : "false", v_lvl, done_state);
        if (w > 0) pos = ((size_t)w < sizeof(json)) ? (size_t)w : (sizeof(json) - 1);
        json_append_escaped(json, sizeof(json), &pos, v_txt);
        if (pos + 16 < sizeof(json)) {
            w = snprintf(json + pos, sizeof(json) - pos, "\",\"done_msg\":\"");
            if (w > 0) pos += ((size_t)w < sizeof(json) - pos) ? (size_t)w : (sizeof(json) - pos - 1);
        }
        json_append_escaped(json, sizeof(json), &pos, done_msg);
        if (pos + 16 < sizeof(json)) {
            w = snprintf(json + pos, sizeof(json) - pos, "\",\"status\":\"");
            if (w > 0) pos += ((size_t)w < sizeof(json) - pos) ? (size_t)w : (sizeof(json) - pos - 1);
        }
        json_append_escaped(json, sizeof(json), &pos, status);
        if (pos + 16 < sizeof(json)) {
            w = snprintf(json + pos, sizeof(json) - pos, "\",\"confirm\":\"");
            if (w > 0) pos += ((size_t)w < sizeof(json) - pos) ? (size_t)w : (sizeof(json) - pos - 1);
        }
        json_append_escaped(json, sizeof(json), &pos, confirm);
        if (pos + 12 < sizeof(json)) {
            w = snprintf(json + pos, sizeof(json) - pos, "\",\"log\":\"");
            if (w > 0) pos += ((size_t)w < sizeof(json) - pos) ? (size_t)w : (sizeof(json) - pos - 1);
        }
        json_append_escaped(json, sizeof(json), &pos, log_tail);
        if (pos + 3 < sizeof(json)) {
            json[pos++] = '"';
            json[pos++] = '}';
            json[pos] = '\0';
        }
        send_response(c, "200 OK", "application/json; charset=utf-8", json, (int)pos);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/run") == 0) {
        if (!body || body_len == 0 || body_len > 1024) {
            send_response(c, "400 Bad Request", "application/json; charset=utf-8", "{\"error\":\"empty prompt\"}", 24);
            return;
        }
        int rc = sb_gui_submit_remote(body, body_len);
        if (rc == 0) {
            send_response(c, "200 OK", "application/json; charset=utf-8", "{\"ok\":true}", 11);
        } else if (rc == -1) {
            send_response(c, "400 Bad Request", "application/json; charset=utf-8", "{\"error\":\"empty prompt\"}", 24);
        } else {
            send_response(c, "409 Conflict", "application/json; charset=utf-8", "{\"error\":\"busy\"}", 16);
        }
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/stop") == 0) {
        InterlockedExchange(&g_sb_stop_flag, 1);
        sb_gui_trigger_remote_stop();
        send_response(c, "200 OK", "application/json; charset=utf-8", "{\"stopped\":true}", 16);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/mic") == 0) {
        sb_gui_toggle_remote_mic();
        send_response(c, "200 OK", "application/json; charset=utf-8", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/confirm") == 0) {
        int allow = (body && (_strnicmp(body, "yes", 3) == 0 || body[0] == '1')) ? 1 : 0;
        sb_gui_answer_remote_confirm(allow);
        send_response(c, "200 OK", "application/json; charset=utf-8", "{\"ok\":true}", 11);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/peek") == 0) {
        char tmp_dir[MAX_PATH] = {0};
        char tmp_p[MAX_PATH + 32] = {0};
        DWORD tlen = GetTempPathA(MAX_PATH, tmp_dir);
        if (tlen > 0 && tlen < MAX_PATH) {
            snprintf(tmp_p, sizeof(tmp_p), "%ssb_peek.bmp", tmp_dir);
        } else {
            strcpy_s(tmp_p, sizeof(tmp_p), "sb_peek.bmp");
        }
        if (sb_win_capture_bmp((const uint8_t *)tmp_p, strlen(tmp_p), 640) != 0) {
            send_response(c, "500 Internal Server Error", "application/json; charset=utf-8", "{\"error\":\"capture failed\"}", 26);
            return;
        }
        FILE *f = NULL;
        if (fopen_s(&f, tmp_p, "rb") != 0 || !f) {
            send_response(c, "500 Internal Server Error", "application/json; charset=utf-8", "{\"error\":\"open failed\"}", 23);
            return;
        }
        fseek(f, 0, SEEK_END);
        long fsz = ftell(f);
        fseek(f, 0, SEEK_SET);
        int sent_img = 0;
        if (fsz > 0 && fsz < 2 * 1024 * 1024) {
            char *img = (char *)malloc((size_t)fsz);
            if (img) {
                size_t rd = fread(img, 1, (size_t)fsz, f);
                send_response(c, "200 OK", "image/bmp", img, (int)rd);
                free(img);
                sent_img = 1;
            }
        }
        fclose(f);
        DeleteFileA(tmp_p);
        if (!sent_img) {
            send_response(c, "500 Internal Server Error", "application/json; charset=utf-8", "{\"error\":\"peek read failed\"}", 28);
        }
        return;
    }

    send_response(c, "404 Not Found", "application/json; charset=utf-8", "{\"error\":\"not found\"}", 21);
}

static DWORD WINAPI remote_server_thread(LPVOID param) {
    (void)param;
    while (InterlockedCompareExchange(&g_rem_running, 0, 0) != 0 && g_listen_sock != INVALID_SOCKET) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(g_listen_sock, &rfds);
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 250000; /* 250 ms idle poll -> ~0% CPU */
        int r = select(0, &rfds, NULL, NULL, &tv);
        if (r > 0 && FD_ISSET(g_listen_sock, &rfds)) {
            SOCKET client = accept(g_listen_sock, NULL, NULL);
            if (client != INVALID_SOCKET) {
                handle_client(client);
                closesocket(client);
            }
        }
    }
    return 0;
}

static int start_https_proxy(uint16_t http_port, uint16_t https_port, const char *lan_ip) {
    wchar_t exe_p[MAX_PATH] = {0}, exe_dir[MAX_PATH] = {0};
    DWORD el = GetModuleFileNameW(NULL, exe_p, MAX_PATH);
    if (el > 0 && el < MAX_PATH) {
        wcscpy_s(exe_dir, MAX_PATH, exe_p);
        wchar_t *sl = wcsrchr(exe_dir, L'\\');
        if (sl) *sl = L'\0';
    } else {
        wcscpy_s(exe_dir, MAX_PATH, L".");
    }
    swprintf_s(g_https_script, MAX_PATH, L"%s\\.sb_https_proxy.ps1", exe_dir);
    HANDLE hf = CreateFileW(g_https_script, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return -1;

    static const char kProxyPs[] =
        "param([int]$HttpPort, [int]$HttpsPort, [string]$LanIp, [int]$ParentPid)\r\n"
        "$ErrorActionPreference = 'Stop'\r\n"
        "$cert = Get-ChildItem Cert:\\CurrentUser\\My | Where-Object { $_.Subject -eq 'CN=SkyBlood-Remote-LAN' -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date).AddDays(7) } | Select-Object -First 1\r\n"
        "if (-not $cert) {\r\n"
        "  $san = @('localhost')\r\n"
        "  if ($LanIp -and $LanIp -ne '127.0.0.1') { $san += $LanIp }\r\n"
        "  $cert = New-SelfSignedCertificate -Subject 'CN=SkyBlood-Remote-LAN' -DnsName $san -KeyExportPolicy Exportable -CertStoreLocation 'Cert:\\CurrentUser\\My' -NotAfter (Get-Date).AddYears(2)\r\n"
        "}\r\n"
        "$cs = @'\r\n"
        "using System;\r\n"
        "using System.IO;\r\n"
        "using System.Net;\r\n"
        "using System.Net.Sockets;\r\n"
        "using System.Net.Security;\r\n"
        "using System.Security.Authentication;\r\n"
        "using System.Security.Cryptography.X509Certificates;\r\n"
        "using System.Threading;\r\n"
        "public class SbTlsProxy {\r\n"
        "  public static void Run(int httpPort, int httpsPort, X509Certificate2 cert, int parentPid) {\r\n"
        "    var listener = new TcpListener(IPAddress.Any, httpsPort);\r\n"
        "    listener.Start();\r\n"
        "    var wt = new Thread(() => {\r\n"
        "      while (true) {\r\n"
        "        Thread.Sleep(1500);\r\n"
        "        try { var p = System.Diagnostics.Process.GetProcessById(parentPid); if (p.HasExited) { listener.Stop(); Environment.Exit(0); } }\r\n"
        "        catch { listener.Stop(); Environment.Exit(0); }\r\n"
        "      }\r\n"
        "    });\r\n"
        "    wt.IsBackground = true; wt.Start();\r\n"
        "    while (true) {\r\n"
        "      TcpClient client;\r\n"
        "      try { client = listener.AcceptTcpClient(); } catch { break; }\r\n"
        "      ThreadPool.QueueUserWorkItem(_ => Handle(client, httpPort, cert));\r\n"
        "    }\r\n"
        "  }\r\n"
        "  static void Handle(TcpClient client, int httpPort, X509Certificate2 cert) {\r\n"
        "    using (client) {\r\n"
        "      try {\r\n"
        "        client.ReceiveTimeout = 5000; client.SendTimeout = 5000;\r\n"
        "        using (var ssl = new SslStream(client.GetStream(), false)) {\r\n"
        "          ssl.AuthenticateAsServer(cert, false, SslProtocols.Tls12, false);\r\n"
        "          using (var back = new TcpClient(\"127.0.0.1\", httpPort)) {\r\n"
        "            back.ReceiveTimeout = 5000; back.SendTimeout = 5000;\r\n"
        "            using (var bstr = back.GetStream()) {\r\n"
        "              var t1 = ssl.CopyToAsync(bstr);\r\n"
        "              var t2 = bstr.CopyToAsync(ssl);\r\n"
        "              System.Threading.Tasks.Task.WhenAny(t1, t2).Wait(6000);\r\n"
        "            }\r\n"
        "          }\r\n"
        "        }\r\n"
        "      } catch {}\r\n"
        "    }\r\n"
        "  }\r\n"
        "}\r\n"
        "'@\r\n"
        "Add-Type -TypeDefinition $cs -Language CSharp\r\n"
        "[SbTlsProxy]::Run($HttpPort, $HttpsPort, $cert, $ParentPid)\r\n";

    DWORD bw = 0;
    WriteFile(hf, kProxyPs, (DWORD)(sizeof(kProxyPs) - 1), &bw, NULL);
    CloseHandle(hf);

    wchar_t wip[64] = {0};
    MultiByteToWideChar(CP_UTF8, 0, lan_ip ? lan_ip : "127.0.0.1", -1, wip, 64);
    wchar_t cmd[1024];
    swprintf_s(cmd, 1024,
        L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%s\" -HttpPort %u -HttpsPort %u -LanIp \"%s\" -ParentPid %lu",
        g_https_script, (unsigned)http_port, (unsigned)https_port, wip, (unsigned long)GetCurrentProcessId());

    STARTUPINFOW si; PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, NULL, exe_dir, &si, &pi)) {
        DeleteFileW(g_https_script);
        g_https_script[0] = L'\0';
        return -2;
    }
    CloseHandle(pi.hThread);
    g_https_proc = pi.hProcess;
    Sleep(350);
    if (WaitForSingleObject(g_https_proc, 0) == WAIT_OBJECT_0) {
        CloseHandle(g_https_proc);
        g_https_proc = NULL;
        return -3;
    }
    return 0;
}

static void stop_https_proxy(void) {
    if (g_https_proc) {
        TerminateProcess(g_https_proc, 0);
        WaitForSingleObject(g_https_proc, 800);
        CloseHandle(g_https_proc);
        g_https_proc = NULL;
    }
    if (g_https_script[0]) {
        DeleteFileW(g_https_script);
        g_https_script[0] = L'\0';
    }
}

int sb_remote_start(uint16_t port, char *out_url, size_t out_cap) {
    if (InterlockedCompareExchange(&g_rem_running, 0, 0) != 0) {
        if (out_url && out_cap > 0) strcpy_s(out_url, out_cap, g_url);
        return 0;
    }
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return -1;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return -2;
    }
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(s, 4) != 0) {
        closesocket(s);
        WSACleanup();
        return -3;
    }

    generate_token(g_token);
    g_bad_attempts = 0;
    g_lockout_until = 0;
    g_listen_sock = s;

    char ip[64];
    detect_lan_ip(ip);
    uint16_t https_port = (uint16_t)(port + 1);
    if (start_https_proxy(port, https_port, ip) == 0) {
        snprintf(g_url, sizeof(g_url), "https://%s:%u/#t=%s", ip, (unsigned)https_port, g_token);
    } else {
        snprintf(g_url, sizeof(g_url), "http://%s:%u/#t=%s", ip, (unsigned)port, g_token);
    }
    if (out_url && out_cap > 0) strcpy_s(out_url, out_cap, g_url);

    InterlockedExchange(&g_rem_running, 1);
    g_rem_thread = CreateThread(NULL, 0, remote_server_thread, NULL, 0, NULL);
    if (!g_rem_thread) {
        InterlockedExchange(&g_rem_running, 0);
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
        WSACleanup();
        return -4;
    }
    return 0;
}

void sb_remote_stop(void) {
    if (InterlockedCompareExchange(&g_rem_running, 0, 0) == 0 && g_listen_sock == INVALID_SOCKET) return;
    InterlockedExchange(&g_rem_running, 0);
    stop_https_proxy();
    if (g_listen_sock != INVALID_SOCKET) {
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
    }
    if (g_rem_thread) {
        WaitForSingleObject(g_rem_thread, 2000);
        CloseHandle(g_rem_thread);
        g_rem_thread = NULL;
    }
    memset(g_token, 0, sizeof(g_token));
    g_url[0] = '\0';
    WSACleanup();
}

int sb_remote_is_running(void) {
    return InterlockedCompareExchange(&g_rem_running, 0, 0) != 0 ? 1 : 0;
}
