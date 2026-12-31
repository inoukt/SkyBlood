#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* Built-in 0-Token Offline Windows OCR (`Windows.Media.Ocr`) via a lazy warm background PowerShell worker.
   - 0 MB / 0% CPU until first invoked (only triggered on opaque/zero-UIA windows, failed label clicks, or explicit `ocr`).
   - ~40-80 ms warm latency, zero external dependencies, works offline on Windows 10/11 x64. */

typedef struct {
    int32_t cx;
    int32_t cy;
    char text[96];
} SbOcrItem;

static HANDLE g_ocr_proc    = NULL;
static HANDLE g_ocr_in_wr   = NULL;
static HANDLE g_ocr_out_rd  = NULL;
static CRITICAL_SECTION g_ocr_cs;
static int g_ocr_cs_init    = 0;

void sb_ocr_shutdown(void);

static void ocr_cs_ensure(void) {
    if (!g_ocr_cs_init) {
        InitializeCriticalSection(&g_ocr_cs);
        g_ocr_cs_init = 1;
        atexit(sb_ocr_shutdown);
    }
}

static void ocr_close_worker(void) {
    if (g_ocr_in_wr)  { CloseHandle(g_ocr_in_wr);  g_ocr_in_wr = NULL; }
    if (g_ocr_out_rd) { CloseHandle(g_ocr_out_rd); g_ocr_out_rd = NULL; }
    if (g_ocr_proc) {
        TerminateProcess(g_ocr_proc, 0);
        CloseHandle(g_ocr_proc);
        g_ocr_proc = NULL;
    }
}

static int ocr_ensure_worker(void) {
    if (g_ocr_proc && g_ocr_in_wr && g_ocr_out_rd) {
        DWORD ec = 0;
        if (GetExitCodeProcess(g_ocr_proc, &ec) && ec == STILL_ACTIVE) return 1;
        ocr_close_worker();
    }

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE in_rd = NULL, in_wr = NULL, out_rd = NULL, out_wr = NULL;
    if (!CreatePipe(&in_rd, &in_wr, &sa, 0)) return 0;
    if (!CreatePipe(&out_rd, &out_wr, &sa, 65536)) {
        CloseHandle(in_rd); CloseHandle(in_wr);
        return 0;
    }
    SetHandleInformation(in_wr, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_rd, HANDLE_FLAG_INHERIT, 0);

    static const wchar_t *kPsOcr =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
        L"$ErrorActionPreference='SilentlyContinue'; "
        L"[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; "
        L"Add-Type -AssemblyName System.Runtime.WindowsRuntime; "
        L"$m=([System.WindowsRuntimeSystemExtensions].GetMethods()|Where-Object{$_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'})[0]; "
        L"function Aw($t,$ty){$x=$m.MakeGenericMethod($ty).Invoke($null,@($t));$x.Wait(4000)|Out-Null;if($x.IsCompleted){$x.Result}else{$null}}; "
        L"[Windows.Storage.StorageFile,Windows.Storage,ContentType=WindowsRuntime]|Out-Null; "
        L"[Windows.Graphics.Imaging.BitmapDecoder,Windows.Graphics.Imaging,ContentType=WindowsRuntime]|Out-Null; "
        L"[Windows.Graphics.Imaging.SoftwareBitmap,Windows.Graphics.Imaging,ContentType=WindowsRuntime]|Out-Null; "
        L"[Windows.Media.Ocr.OcrEngine,Windows.Media.Ocr,ContentType=WindowsRuntime]|Out-Null; "
        L"[Windows.Media.Ocr.OcrResult,Windows.Media.Ocr,ContentType=WindowsRuntime]|Out-Null; "
        L"$eng=[Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages(); "
        L"if(-not $eng){$eng=[Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage([Windows.Globalization.Language]::new('en-US'))}; "
        L"[Console]::Out.WriteLine('SB_OCR_READY'); [Console]::Out.Flush(); "
        L"while($null -ne ($p=[Console]::In.ReadLine())){ "
        L"  $p=$p.Trim(); if($p -eq ''){continue}; "
        L"  if($eng -and (Test-Path -LiteralPath $p)){ "
        L"    $f=Aw ([Windows.Storage.StorageFile]::GetFileFromPathAsync($p)) ([Windows.Storage.StorageFile]); "
        L"    if($f){ "
        L"      $st=Aw ($f.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream]); "
        L"      if($st){ "
        L"        $dec=Aw ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($st)) ([Windows.Graphics.Imaging.BitmapDecoder]); "
        L"        if($dec){ "
        L"          $sb=Aw ($dec.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap]); "
        L"          if($sb){ "
        L"            $res=Aw ($eng.RecognizeAsync($sb)) ([Windows.Media.Ocr.OcrResult]); "
        L"            if($res){ foreach($ln in $res.Lines){ "
        L"              $x0=99999;$y0=99999;$x1=0;$y1=0; "
        L"              foreach($w in $ln.Words){$r=$w.BoundingRect;if($r.X -lt $x0){$x0=$r.X};if($r.Y -lt $y0){$y0=$r.Y};if($r.X+$r.Width -gt $x1){$x1=$r.X+$r.Width};if($r.Y+$r.Height -gt $y1){$y1=$r.Y+$r.Height}}; "
        L"              if($x1 -gt $x0){ $cx=[int](($x0+$x1)/2); $cy=[int](($y0+$y1)/2); $tx=($ln.Text -replace '[\\r\\n\\|]',' ').Trim(); if($tx.Length -gt 0){ [Console]::Out.WriteLine(\\\"$cx|$cy|$tx\\\") } } "
        L"            } }; $sb.Dispose() "
        L"          } "
        L"        }; $st.Dispose() "
        L"      } "
        L"    } "
        L"  }; "
        L"  [Console]::Out.WriteLine('SB_OCR_END'); [Console]::Out.Flush() "
        L"}\"";

    wchar_t *cmd = (wchar_t *)malloc((wcslen(kPsOcr) + 1) * sizeof(wchar_t));
    if (!cmd) {
        CloseHandle(in_rd); CloseHandle(in_wr); CloseHandle(out_rd); CloseHandle(out_wr);
        return 0;
    }
    wcscpy(cmd, kPsOcr);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = in_rd;
    si.hStdOutput = out_wr;
    si.hStdError = out_wr;

    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(cmd);
    CloseHandle(in_rd);
    CloseHandle(out_wr);
    if (!ok) {
        CloseHandle(in_wr);
        CloseHandle(out_rd);
        return 0;
    }
    CloseHandle(pi.hThread);
    g_ocr_proc = pi.hProcess;
    g_ocr_in_wr = in_wr;
    g_ocr_out_rd = out_rd;

    /* Wait up to 4.5s for SB_OCR_READY banner on cold start */
    char buf[512];
    size_t pos = 0;
    DWORD deadline = GetTickCount() + 4500;
    while ((int)(deadline - GetTickCount()) > 0) {
        DWORD avail = 0;
        if (!PeekNamedPipe(g_ocr_out_rd, NULL, 0, NULL, &avail, NULL)) break;
        if (avail == 0) { Sleep(15); continue; }
        DWORD want = (DWORD)(sizeof(buf) - 1 - pos);
        if (want == 0) { pos = 0; want = (DWORD)(sizeof(buf) - 1); }
        if (avail < want) want = avail;
        DWORD got = 0;
        if (!ReadFile(g_ocr_out_rd, buf + pos, want, &got, NULL) || got == 0) break;
        pos += got;
        buf[pos] = '\0';
        if (strstr(buf, "SB_OCR_READY") != NULL) return 1;
    }
    ocr_close_worker();
    return 0;
}

static int save_rect_bmp24(RECT rc, const wchar_t *wpath) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w < 16 || h < 16) return 0;
    if (w > 2560) w = 2560;
    if (h > 1440) h = 1440;

    HDC screen = GetDC(NULL);
    if (!screen) return 0;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(screen, w, h) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return 0;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    BOOL ok = BitBlt(mem, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);
    SelectObject(mem, old);

    int saved = 0;
    if (ok) {
        int stride = ((w * 3) + 3) & ~3;
        DWORD img_sz = (DWORD)stride * (DWORD)h;
        uint8_t *pix = (uint8_t *)malloc(img_sz);
        if (pix) {
            BITMAPINFOHEADER bi;
            memset(&bi, 0, sizeof(bi));
            bi.biSize = sizeof(bi);
            bi.biWidth = w;
            bi.biHeight = h;
            bi.biPlanes = 1;
            bi.biBitCount = 24;
            bi.biCompression = BI_RGB;
            bi.biSizeImage = img_sz;

            if (GetDIBits(mem, bmp, 0, (UINT)h, pix, (BITMAPINFO *)&bi, DIB_RGB_COLORS) > 0) {
                HANDLE hf = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hf != INVALID_HANDLE_VALUE) {
                    BITMAPFILEHEADER bfh;
                    memset(&bfh, 0, sizeof(bfh));
                    bfh.bfType = 0x4D42;
                    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
                    bfh.bfSize = bfh.bfOffBits + img_sz;
                    DWORD wr_n = 0;
                    WriteFile(hf, &bfh, sizeof(bfh), &wr_n, NULL);
                    WriteFile(hf, &bi, sizeof(bi), &wr_n, NULL);
                    WriteFile(hf, pix, img_sz, &wr_n, NULL);
                    CloseHandle(hf);
                    saved = 1;
                }
            }
            free(pix);
        }
    }
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return saved;
}

/* Run 0-token Windows.Media.Ocr on an existing BMP/PNG image file, shifting coords by (off_x, off_y). */
int sb_ocr_scan_bmp_file(const wchar_t *bmp_p, int off_x, int off_y, SbOcrItem *out, int max_out) {
    if (!bmp_p || !bmp_p[0] || !out || max_out <= 0) return 0;
    ocr_cs_ensure();
    EnterCriticalSection(&g_ocr_cs);

    if (!ocr_ensure_worker()) {
        LeaveCriticalSection(&g_ocr_cs);
        return 0;
    }

    char path_u8[512];
    int pu = WideCharToMultiByte(CP_UTF8, 0, bmp_p, -1, path_u8, (int)sizeof(path_u8) - 2, NULL, NULL);
    if (pu <= 1) {
        LeaveCriticalSection(&g_ocr_cs);
        return 0;
    }
    path_u8[pu - 1] = '\n';
    path_u8[pu] = '\0';

    DWORD written = 0;
    if (!WriteFile(g_ocr_in_wr, path_u8, (DWORD)pu, &written, NULL)) {
        ocr_close_worker();
        LeaveCriticalSection(&g_ocr_cs);
        return 0;
    }

    char *acc = (char *)malloc(32768);
    if (!acc) {
        LeaveCriticalSection(&g_ocr_cs);
        return 0;
    }
    size_t acc_len = 0;
    acc[0] = '\0';
    DWORD deadline = GetTickCount() + 4000;
    int got_end = 0;
    while ((int)(deadline - GetTickCount()) > 0) {
        DWORD avail = 0;
        if (!PeekNamedPipe(g_ocr_out_rd, NULL, 0, NULL, &avail, NULL)) break;
        if (avail == 0) { Sleep(10); continue; }
        DWORD want = (DWORD)(32767 - acc_len);
        if (want == 0) break;
        if (avail < want) want = avail;
        DWORD got = 0;
        if (!ReadFile(g_ocr_out_rd, acc + acc_len, want, &got, NULL) || got == 0) break;
        acc_len += got;
        acc[acc_len] = '\0';
        if (strstr(acc, "SB_OCR_END") != NULL) { got_end = 1; break; }
    }

    if (!got_end) {
        ocr_close_worker();
        free(acc);
        LeaveCriticalSection(&g_ocr_cs);
        return 0;
    }

    int count = 0;
    char *line = acc;
    while (line && *line && count < max_out) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        size_t ll = strlen(line);
        while (ll > 0 && (line[ll - 1] == '\r' || line[ll - 1] == ' ')) line[--ll] = '\0';
        if (strcmp(line, "SB_OCR_END") == 0) break;
        char *p1 = strchr(line, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
        if (p1 && p2 && p2[1] != '\0') {
            *p1 = '\0';
            *p2 = '\0';
            int cx = atoi(line);
            int cy = atoi(p1 + 1);
            const char *txt = p2 + 1;
            out[count].cx = off_x + cx;
            out[count].cy = off_y + cy;
            strncpy(out[count].text, txt, sizeof(out[count].text) - 1);
            out[count].text[sizeof(out[count].text) - 1] = '\0';
            count++;
        }
        line = nl ? (nl + 1) : NULL;
    }

    free(acc);
    LeaveCriticalSection(&g_ocr_cs);
    return count;
}

/* Run 0-token Windows.Media.Ocr on screen rectangle `rc`.
   Returns number of recognized lines placed into `out` (screen coordinates!). */
int sb_ocr_scan_rect(RECT rc, SbOcrItem *out, int max_out) {
    if (!out || max_out <= 0) return 0;
    wchar_t exe_p[MAX_PATH];
    DWORD el = GetModuleFileNameW(NULL, exe_p, MAX_PATH);
    wchar_t bmp_p[MAX_PATH];
    if (el > 0 && el < MAX_PATH) {
        wchar_t *sl = wcsrchr(exe_p, L'\\');
        if (sl) *sl = L'\0';
        swprintf_s(bmp_p, MAX_PATH, L"%s\\sb_ocr_tmp.bmp", exe_p);
    } else {
        wcscpy_s(bmp_p, MAX_PATH, L"sb_ocr_tmp.bmp");
    }
    if (!save_rect_bmp24(rc, bmp_p)) return 0;
    int n = sb_ocr_scan_bmp_file(bmp_p, rc.left, rc.top, out, max_out);
    DeleteFileW(bmp_p);
    return n;
}

/* Public FFI helper: run offline Windows OCR on the active target window and format readable lines. */
extern HWND sb_win_active_target_hwnd_pub(void);
extern int32_t sb_win_ghost_active(void);
extern int32_t sb_ghost_capture_png(const uint8_t *path_ptr, uint64_t path_len, int32_t max_edge);

uint64_t sb_win_ocr_active(uint8_t *buf, uint64_t cap) {
    if (!buf || cap < 32) return 0;
    SbOcrItem items[64];
    int n = 0;
    if (sb_win_ghost_active()) {
        wchar_t tmp_dir[MAX_PATH] = {0}, bmp_w[MAX_PATH] = {0};
        char bmp_u8[MAX_PATH * 2] = {0};
        DWORD tl = GetTempPathW(MAX_PATH, tmp_dir);
        if (tl > 0 && tl < MAX_PATH - 32) {
            swprintf_s(bmp_w, MAX_PATH, L"%ssb_ghost_ocr.bmp", tmp_dir);
            int bl = WideCharToMultiByte(CP_UTF8, 0, bmp_w, -1, bmp_u8, (int)sizeof(bmp_u8) - 1, NULL, NULL);
            if (bl > 1 && sb_ghost_capture_png((const uint8_t *)bmp_u8, (uint64_t)(bl - 1), 1600) == 0) {
                n = sb_ocr_scan_bmp_file(bmp_w, 0, 0, items, 64);
                DeleteFileW(bmp_w);
            }
        }
    } else {
        HWND hwnd = sb_win_active_target_hwnd_pub();
        if (!hwnd || !IsWindow(hwnd)) return 0;
        RECT wr;
        if (!GetWindowRect(hwnd, &wr)) return 0;
        n = sb_ocr_scan_rect(wr, items, 64);
    }
    uint64_t pos = 0;
    int hdr = snprintf((char *)buf, (size_t)cap, "OCR (%d lines, 0-token Windows.Media.Ocr):\n", n);
    if (hdr > 0 && (uint64_t)hdr < cap) pos = (uint64_t)hdr;
    for (int i = 0; i < n && pos + 128 < cap; i++) {
        int m = snprintf((char *)buf + pos, (size_t)(cap - pos), "  #%d [OCR] \"%s\" @ (%d,%d)\n",
                         i + 1, items[i].text, items[i].cx, items[i].cy);
        if (m > 0) pos += (uint64_t)m;
    }
    return pos;
}

/* Find a label via offline Windows OCR on `hwnd` (case-insensitive substring match). Returns 1 if found. */
int sb_ocr_find_label_in_hwnd(HWND hwnd, const char *needle_u8, int32_t *out_x, int32_t *out_y) {
    if (!hwnd || !IsWindow(hwnd) || !needle_u8 || !needle_u8[0] || !out_x || !out_y) return 0;
    RECT wr;
    if (!GetWindowRect(hwnd, &wr)) return 0;

    char nl[128];
    size_t nlen = strlen(needle_u8);
    if (nlen >= sizeof(nl)) nlen = sizeof(nl) - 1;
    for (size_t i = 0; i < nlen; i++) nl[i] = (char)tolower((unsigned char)needle_u8[i]);
    nl[nlen] = '\0';

    SbOcrItem items[64];
    int n = sb_ocr_scan_rect(wr, items, 64);
    int best = -1;
    for (int i = 0; i < n; i++) {
        char hl[128];
        size_t hlen = strlen(items[i].text);
        if (hlen >= sizeof(hl)) hlen = sizeof(hl) - 1;
        for (size_t j = 0; j < hlen; j++) hl[j] = (char)tolower((unsigned char)items[i].text[j]);
        hl[hlen] = '\0';
        if (strcmp(hl, nl) == 0) {
            best = i;
            break;
        }
        if (best < 0 && strstr(hl, nl) != NULL) {
            best = i;
        }
    }
    if (best >= 0) {
        *out_x = items[best].cx;
        *out_y = items[best].cy;
        return 1;
    }
    return 0;
}

void sb_ocr_shutdown(void) {
    if (!g_ocr_cs_init) return;
    EnterCriticalSection(&g_ocr_cs);
    ocr_close_worker();
    LeaveCriticalSection(&g_ocr_cs);
}
