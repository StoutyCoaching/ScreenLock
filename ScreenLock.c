/* ScreenLock: reserve a strip of the screen for one window (Win32 AppBar). */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <wchar.h>

#define WM_TRAY   (WM_APP+1)
#define WM_APPBAR (WM_APP+2)
#define HK_LOCK 1
#define ID_LOCK 100
#define ID_TOP  101
#define ID_EXIT 103
#define APPKEY L"Software\\ScreenLock"
#define ID_START 104
#define RUNKEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

static HWND bar, target;
static int width;
static UINT edge = ABE_LEFT;
static BOOL keepTop = TRUE, registered, dragging;
static RECT strip;
static UINT taskbarMsg;
static NOTIFYICONDATAW nid;

static void Notify(const wchar_t *msg) {
    nid.uFlags = NIF_INFO;
    lstrcpynW(nid.szInfoTitle, L"ScreenLock", 64);
    lstrcpynW(nid.szInfo, msg, 256);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void AddTray(void) {
    nid.cbSize = sizeof nid; nid.hWnd = bar; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON,
                           GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    lstrcpynW(nid.szTip, L"ScreenLock (Ctrl+Alt+L)", 128);
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static RECT MonRect(HWND w) {
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

/* Visible frame, excluding the invisible resize borders. */
static RECT VisibleRect(HWND w) {
    RECT r;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
        GetWindowRect(w, &r);
    return r;
}

static void SetStrip(void) {
    APPBARDATA a = { sizeof a };
    RECT m = MonRect(target);
    a.hWnd = bar; a.uEdge = edge; a.rc = m;
    if (edge == ABE_LEFT) a.rc.right = m.left + width; else a.rc.left = m.right - width;
    SHAppBarMessage(ABM_QUERYPOS, &a);
    if (edge == ABE_LEFT) a.rc.right = a.rc.left + width; else a.rc.left = a.rc.right - width;
    SHAppBarMessage(ABM_SETPOS, &a);
    strip = a.rc;
    SetWindowPos(bar, HWND_BOTTOM, strip.left, strip.top,
                 strip.right - strip.left, strip.bottom - strip.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void Fit(void) {
    RECT w, v = VisibleRect(target);
    GetWindowRect(target, &w);
    if (EqualRect(&v, &strip)) return;
    SetWindowPos(target, NULL,
        strip.left - (v.left - w.left), strip.top - (v.top - w.top),
        (strip.right - strip.left) + (v.left - w.left) + (w.right - v.right),
        (strip.bottom - strip.top) + (v.top - w.top) + (w.bottom - v.bottom),
        SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ApplyTop(BOOL top) {
    if (target && IsWindow(target))
        SetWindowPos(target, top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void Unlock(void) {
    ApplyTop(FALSE);
    target = NULL;
    if (registered) {
        APPBARDATA a = { sizeof a }; a.hWnd = bar;
        SHAppBarMessage(ABM_REMOVE, &a);
        registered = FALSE;
    }
    ShowWindow(bar, SW_HIDE);
}

static BOOL IsShellWindow(HWND w) {
    wchar_t c[64] = L"";
    GetClassNameW(w, c, 64);
    return !wcscmp(c, L"Progman") || !wcscmp(c, L"WorkerW") || !wcscmp(c, L"Shell_TrayWnd");
}

static void Lock(void) {
    HWND w = GetAncestor(GetForegroundWindow(), GA_ROOT);
    if (!w || w == bar || IsShellWindow(w)) { Notify(L"Click the window you want to lock, then press Ctrl+Alt+L."); return; }
    RECT m = MonRect(w), v = VisibleRect(w);
    int ww = v.right - v.left, mw = m.right - m.left;
    if (IsZoomed(w) || ww > mw * 3 / 4) {
        Notify(L"Un-maximise the window and drag it to the width you want first."); return;
    }
    target = w; width = ww;
    edge = (v.left + v.right) / 2 < (m.left + m.right) / 2 ? ABE_LEFT : ABE_RIGHT;
    APPBARDATA a = { sizeof a }; a.hWnd = bar; a.uCallbackMessage = WM_APPBAR;
    SHAppBarMessage(ABM_NEW, &a);
    registered = TRUE;
    SetStrip(); Fit();
    if (keepTop) ApplyTop(TRUE);
}

static void Tick(void) {
    if (!target) return;
    if (!IsWindow(target)) { Unlock(); Notify(L"Locked window closed, space released."); return; }

    if (dragging) return;
    if (IsIconic(target)) ShowWindow(target, SW_SHOWNOACTIVATE);
    RECT v = VisibleRect(target), m = MonRect(target);
    if (v.left <= m.left && v.top <= m.top && v.right >= m.right && v.bottom >= m.bottom && !IsZoomed(target))
        return; /* the locked window itself is fullscreen: leave it */
    if (IsZoomed(target)) ShowWindow(target, SW_SHOWNOACTIVATE);
    Fit();
    if (keepTop && !(GetWindowLongW(target, GWL_EXSTYLE) & WS_EX_TOPMOST)) ApplyTop(TRUE);
}

/* Dragging the inner edge of the locked window changes the strip width. */
static void CALLBACK MoveEvent(HWINEVENTHOOK h, DWORD ev, HWND w, LONG obj, LONG child, DWORD t, DWORD time) {
    if (!target || w != target) return;
    if (ev == EVENT_SYSTEM_MOVESIZESTART) { dragging = TRUE; return; }
    dragging = FALSE;
    RECT v = VisibleRect(target), m = MonRect(target);
    int nw = v.right - v.left;
    if (!IsZoomed(target) && nw != width && nw <= (m.right - m.left) * 3 / 4) { width = nw; SetStrip(); }
    Fit();
}

static void StartupCommand(wchar_t *cmd, int n) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf(cmd, n, L"\"%ls\"", exe);
}

/* Ticked only if the startup entry points at this copy of the exe. */
static BOOL StartsWithWindows(void) {
    wchar_t want[MAX_PATH + 3], have[MAX_PATH + 3] = L"";
    DWORD size = sizeof have;
    StartupCommand(want, MAX_PATH + 3);
    return RegGetValueW(HKEY_CURRENT_USER, RUNKEY, L"ScreenLock", RRF_RT_REG_SZ, NULL, have, &size) == ERROR_SUCCESS
        && !_wcsicmp(want, have);
}

static void ToggleStartup(void) {
    LONG r;
    if (StartsWithWindows()) r = RegDeleteKeyValueW(HKEY_CURRENT_USER, RUNKEY, L"ScreenLock");
    else {
        wchar_t cmd[MAX_PATH + 3];
        StartupCommand(cmd, MAX_PATH + 3);
        r = RegSetKeyValueW(HKEY_CURRENT_USER, RUNKEY, L"ScreenLock", REG_SZ, cmd, (lstrlenW(cmd) + 1) * sizeof(wchar_t));
    }
    if (r != ERROR_SUCCESS) Notify(L"Could not change the startup setting.");
}

static void Menu(void) {
    POINT p; GetCursorPos(&p);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (target ? 0 : MF_GRAYED), ID_LOCK, L"Unlock");
    AppendMenuW(m, MF_STRING | (keepTop ? MF_CHECKED : 0), ID_TOP, L"Keep locked window on top");
    AppendMenuW(m, MF_STRING | (StartsWithWindows() ? MF_CHECKED : 0), ID_START, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");
    SetForegroundWindow(bar);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, bar, NULL);
    DestroyMenu(m);
    if (c == ID_LOCK) Unlock();
    if (c == ID_TOP) {
        keepTop = !keepTop;
        DWORD v = keepTop;
        RegSetKeyValueW(HKEY_CURRENT_USER, APPKEY, L"KeepTop", REG_DWORD, &v, sizeof v);
        ApplyTop(keepTop);
    }
    if (c == ID_START) ToggleStartup();
    if (c == ID_EXIT) DestroyWindow(bar);
}

static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarMsg && taskbarMsg) { /* Explorer restarted */
        AddTray();
        if (target) { APPBARDATA a = { sizeof a }; a.hWnd = h; a.uCallbackMessage = WM_APPBAR; SHAppBarMessage(ABM_NEW, &a); SetStrip(); }
        return 0;
    }
    switch (msg) {
    case WM_HOTKEY:
        if (wp == HK_LOCK) { if (target) Unlock(); else Lock(); }
        return 0;
    case WM_TIMER: Tick(); return 0;
    case WM_TRAY: if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_LBUTTONUP) Menu(); return 0;
    case WM_APPBAR: if (wp == ABN_POSCHANGED && target) { static BOOL busy; if (!busy) { busy = TRUE; SetStrip(); busy = FALSE; } } return 0;
    case WM_DISPLAYCHANGE: if (target) SetStrip(); return 0;
    case WM_WINDOWPOSCHANGING: { /* the black placeholder must never cover anything */
        WINDOWPOS *pos = (WINDOWPOS *)lp;
        if (!(pos->flags & SWP_NOZORDER)) pos->hwndInsertAfter = HWND_BOTTOM;
        return 0;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ENDSESSION: if (wp) Unlock(); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: Unlock(); Shell_NotifyIconW(NIM_DELETE, &nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    CreateMutexW(NULL, TRUE, L"ScreenLockSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    DWORD saved = 1, size = sizeof saved;
    RegGetValueW(HKEY_CURRENT_USER, APPKEY, L"KeepTop", RRF_RT_REG_DWORD, NULL, &saved, &size);
    keepTop = saved != 0;

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = Proc; wc.hInstance = hi; wc.lpszClassName = L"ScreenLockBar";
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    RegisterClassW(&wc);
    bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"ScreenLock", WS_POPUP,
                          0, 0, 0, 0, NULL, NULL, hi, NULL);
    taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray();
    if (!RegisterHotKey(bar, HK_LOCK, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L')) Notify(L"Ctrl+Alt+L is taken by another program.");
    else Notify(L"Running. Click your stream window and press Ctrl+Alt+L.");
    SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, NULL, MoveEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    SetTimer(bar, 1, 300, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
