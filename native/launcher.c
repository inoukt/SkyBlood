#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <wchar.h>

static void summon_existing(HWND hwnd) {
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else {
        ShowWindow(hwnd, SW_SHOW);
    }
    SetForegroundWindow(hwnd);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    (void)hInstance;
    (void)hPrevInstance;
    (void)pCmdLine;
    (void)nCmdShow;

    SetCurrentProcessExplicitAppUserModelID(L"SkyBlood.Desktop.App");

    /* Single-instance: if SkyBlood GUI is already open, summon and focus it. */
    HWND existing = FindWindowW(L"SkyBloodMainWindow", NULL);
    if (existing) {
        summon_existing(existing);
        return 0;
    }

    wchar_t self_path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, self_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        MessageBoxW(NULL, L"Could not locate SkyBlood directory.", L"SkyBlood", MB_OK | MB_ICONERROR);
        return 1;
    }

    /* Trim filename to get directory containing skyblood.exe */
    wchar_t dir[MAX_PATH];
    wcsncpy_s(dir, MAX_PATH, self_path, _TRUNCATE);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) *slash = L'\0';

    wchar_t exe_path[MAX_PATH];
    swprintf_s(exe_path, MAX_PATH, L"%s\\skyblood.exe", dir);

    wchar_t cmdline[MAX_PATH + 32];
    swprintf_s(cmdline, MAX_PATH + 32, L"\"%s\" gui", exe_path);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    /* Launch skyblood.exe gui with CREATE_NO_WINDOW so zero console window ever flashes. */
    BOOL ok = CreateProcessW(
        exe_path,
        cmdline,
        NULL,
        NULL,
        FALSE,
        CREATE_NO_WINDOW,
        NULL,
        dir,
        &si,
        &pi
    );
    if (!ok) {
        MessageBoxW(NULL, L"Failed to launch skyblood.exe.\nMake sure skyblood.exe is in the same folder as SkyBloodApp.exe.", L"SkyBlood", MB_OK | MB_ICONERROR);
        return 2;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
