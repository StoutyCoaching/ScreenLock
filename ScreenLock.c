/* ScreenLock: reserve a strip at one side of the screen and stack chosen windows in it (Win32 AppBar). */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <wchar.h>

#define WM_TRAY   (WM_APP+1)
#define WM_APPBAR (WM_APP+2)
#define HK_LOCK 1
#define ID_UNLOCKALL 100
#define ID_TOP  101
#define ID_EXIT 103
#define ID_START 104
#define ID_REPAIR 105
#define MAXLOCKS 4
#define MINH 120
#define RUNKEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define APPKEY L"Software\\ScreenLock"

typedef struct {
    HWND target;
    int weight;      /* height share within the strip */
    int key;         /* vertical position, used for ordering */
    BOOL dragging;
} Lock;

static Lock locks[MAXLOCKS];
static HWND mainWnd, bar, oldBar;
static HINSTANCE inst;
static HMONITOR stripMon;
static int width;
static UINT edge = ABE_LEFT;
static BOOL keepTop = TRUE, registered;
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
    nid.cbSize = sizeof nid; nid.hWnd = mainWnd; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                           GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    lstrcpynW(nid.szTip, L"ScreenLock (Ctrl+Alt+L)", 128);
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static RECT MonRectOf(HMONITOR mon) {
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(mon, &mi);
    return mi.rcMonitor;
}

/* Visible frame, excluding the invisible resize borders. */
static RECT VisibleRect(HWND w) {
    RECT r;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
        GetWindowRect(w, &r);
    return r;
}

static Lock *ByTarget(HWND w) {
    for (int i = 0; i < MAXLOCKS; i++) if (locks[i].target && locks[i].target == w) return &locks[i];
    return NULL;
}

/* Locked windows, ordered top to bottom. */
static int Members(Lock **out) {
    int n = 0;
    for (int i = 0; i < MAXLOCKS; i++) if (locks[i].target) out[n++] = &locks[i];
    for (int i = 1; i < n; i++) {
        Lock *x = out[i]; int j = i - 1;
        while (j >= 0 && out[j]->key > x->key) { out[j + 1] = out[j]; j--; }
        out[j + 1] = x;
    }
    return n;
}

static void ApplyTop(Lock *l, BOOL top) {
    if (l->target && IsWindow(l->target))
        SetWindowPos(l->target, top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void SetStrip(void) {
    APPBARDATA a = { sizeof a };
    RECT m = MonRectOf(stripMon);
    a.hWnd = bar; a.uEdge = edge; a.rc = m;
    if (edge == ABE_LEFT) a.rc.right = m.left + width; else a.rc.left = m.right - width;
    SHAppBarMessage(ABM_QUERYPOS, &a);
    if (edge == ABE_LEFT) a.rc.right = a.rc.left + width; else a.rc.left = a.rc.right - width;
    if (EqualRect(&a.rc, &strip)) return;
    SHAppBarMessage(ABM_SETPOS, &a);
    strip = a.rc;
    SetWindowPos(bar, HWND_BOTTOM, strip.left, strip.top,
                 strip.right - strip.left, strip.bottom - strip.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void FitRect(Lock *l, RECT want) {
    RECT w, v = VisibleRect(l->target);
    GetWindowRect(l->target, &w);
    if (EqualRect(&v, &want)) return;
    SetWindowPos(l->target, NULL,
        want.left - (v.left - w.left), want.top - (v.top - w.top),
        (want.right - want.left) + (v.left - w.left) + (w.right - v.right),
        (want.bottom - want.top) + (v.top - w.top) + (w.bottom - v.bottom),
        SWP_NOZORDER | SWP_NOACTIVATE);
}

/* Divide the strip's height between the stacked windows, in proportion to their weights. */
static void Layout(void) {
    Lock *m[MAXLOCKS];
    int n = Members(m);
    if (!n || !bar) return;
    for (int i = 0; i < n; i++) if (m[i]->dragging) return;
    SetStrip();
    int top = strip.top, total = strip.bottom - strip.top, y = top;
    long long sum = 0;
    for (int i = 0; i < n; i++) { if (m[i]->weight < MINH) m[i]->weight = MINH; sum += m[i]->weight; }
    RECT mr = MonRectOf(stripMon);
    for (int i = 0; i < n; i++) {
        int h = (i == n - 1) ? top + total - y : (int)(total * (long long)m[i]->weight / sum);
        RECT r = { strip.left, y, strip.right, y + h };
        RECT v = VisibleRect(m[i]->target);
        BOOL full = v.left <= mr.left && v.top <= mr.top && v.right >= mr.right && v.bottom >= mr.bottom;
        if (!full) FitRect(m[i], r);          /* a fullscreen locked window is left alone */
        m[i]->weight = h;
        y += h;
    }
}

/* Release the reserved space and the placeholder window. */
static void TearDownStrip(void) {
    if (!bar) return;
    if (registered) {
        APPBARDATA a = { sizeof a }; a.hWnd = bar;
        a.uEdge = edge; a.rc = strip;          /* shrink the reservation to nothing first... */
        if (edge == ABE_LEFT) a.rc.right = a.rc.left; else a.rc.left = a.rc.right;
        SHAppBarMessage(ABM_SETPOS, &a);
        SHAppBarMessage(ABM_REMOVE, &a);       /* ...then release it */
        registered = FALSE;
    }
    ShowWindow(bar, SW_HIDE);
    oldBar = bar; bar = NULL;
    SetTimer(mainWnd, 2, 500, NULL);           /* destroy the placeholder a moment later */
    SetRectEmpty(&strip);
}

static void Unlock(Lock *l) {
    ApplyTop(l, FALSE);
    l->target = NULL; l->dragging = FALSE;
    Lock *m[MAXLOCKS];
    if (Members(m) == 0) TearDownStrip();      /* last window: give the space back */
}

static void UnlockAll(void) {
    for (int i = 0; i < MAXLOCKS; i++) if (locks[i].target) { ApplyTop(&locks[i], FALSE); locks[i].target = NULL; locks[i].dragging = FALSE; }
    TearDownStrip();
}

static BOOL IsShellWindow(HWND w) {
    wchar_t c[64] = L"";
    GetClassNameW(w, c, 64);
    return !wcscmp(c, L"Progman") || !wcscmp(c, L"WorkerW") || !wcscmp(c, L"Shell_TrayWnd");
}

static void LockForeground(void) {
    HWND w = GetAncestor(GetForegroundWindow(), GA_ROOT);
    if (!w || w == mainWnd || (bar && w == bar) || IsShellWindow(w)) {
        Notify(L"Click the window you want to lock, then press Ctrl+Alt+L."); return;
    }
    Lock *l = ByTarget(w);
    if (l) { Unlock(l); return; }              /* hotkey on a locked window unlocks it */

    for (int i = 0; i < MAXLOCKS && !l; i++) if (!locks[i].target) l = &locks[i];
    if (!l) { Notify(L"The maximum number of windows is already locked."); return; }
    if (IsZoomed(w)) { Notify(L"Un-maximise the window first."); return; }

    RECT v = VisibleRect(w);
    if (!bar) {                                /* first window: reserve the strip */
        HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
        RECT m = MonRectOf(mon);
        int ww = v.right - v.left;
        if (ww > (m.right - m.left) * 3 / 4) {
            Notify(L"Drag the window to the width you want first."); return;
        }
        stripMon = mon; width = ww;
        edge = (v.left + v.right) / 2 < (m.left + m.right) / 2 ? ABE_LEFT : ABE_RIGHT;
        bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ScreenLockBar", L"ScreenLock strip", WS_POPUP,
                              0, 0, 0, 0, NULL, NULL, inst, NULL);
        APPBARDATA a = { sizeof a }; a.hWnd = bar; a.uCallbackMessage = WM_APPBAR;
        SHAppBarMessage(ABM_NEW, &a);
        registered = TRUE;
        SetRectEmpty(&strip);
    }
    l->target = w; l->dragging = FALSE;
    l->key = (v.top + v.bottom) / 2;
    l->weight = v.bottom - v.top;
    SetStrip(); Layout();
    if (keepTop) ApplyTop(l, TRUE);
}

static void Tick(void) {
    for (int i = 0; i < MAXLOCKS; i++) {
        Lock *l = &locks[i];
        if (!l->target) continue;
        if (!IsWindow(l->target)) { Unlock(l); Notify(L"Locked window closed."); continue; }
        if (l->dragging) continue;
        if (IsIconic(l->target)) ShowWindow(l->target, SW_SHOWNOACTIVATE);
        if (IsZoomed(l->target)) ShowWindow(l->target, SW_SHOWNOACTIVATE);
        if (keepTop && !(GetWindowLongW(l->target, GWL_EXSTYLE) & WS_EX_TOPMOST)) ApplyTop(l, TRUE);
    }
    Layout();
}

/* Dragging the inner edge changes the strip width; dragging a top/bottom edge changes the split;
   dragging a window up or down reorders the stack. */
static void CALLBACK MoveEvent(HWINEVENTHOOK h, DWORD ev, HWND w, LONG obj, LONG child, DWORD t, DWORD time) {
    Lock *l = ByTarget(w);
    if (!l || !bar) return;
    if (ev == EVENT_SYSTEM_MOVESIZESTART) { l->dragging = TRUE; return; }
    l->dragging = FALSE;
    if (IsZoomed(w)) return;
    RECT v = VisibleRect(w), m = MonRectOf(stripMon);
    int nw = v.right - v.left, nh = v.bottom - v.top;

    if (nw != width && nw <= (m.right - m.left) * 3 / 4) {
        width = nw; SetRectEmpty(&strip); SetStrip();
    }
    if (nh != l->weight) {                     /* take or give the difference to the neighbour */
        Lock *mem[MAXLOCKS];
        int n = Members(mem), idx = 0;
        for (int i = 0; i < n; i++) if (mem[i] == l) idx = i;
        Lock *nb = idx + 1 < n ? mem[idx + 1] : (idx > 0 ? mem[idx - 1] : NULL);
        if (nb) {
            int d = nh - l->weight;
            if (nb->weight - d < MINH) d = nb->weight - MINH;
            nb->weight -= d; nh = l->weight + d;
        }
        l->weight = nh;
    }
    l->key = (v.top + v.bottom) / 2;
    Layout();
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

/* Repair: recompute the primary work area (screen minus taskbar) and set it directly,
   clearing any space still held by a stuck strip. */
static void RepairWorkArea(void) {
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT work = mi.rcMonitor;
    APPBARDATA tb = { sizeof tb };
    if (!(SHAppBarMessage(ABM_GETSTATE, &tb) & ABS_AUTOHIDE) && SHAppBarMessage(ABM_GETTASKBARPOS, &tb)) {
        RECT t = tb.rc;
        if (tb.uEdge == ABE_BOTTOM && t.top > work.top) work.bottom = t.top;
        else if (tb.uEdge == ABE_TOP && t.bottom < work.bottom) work.top = t.bottom;
        else if (tb.uEdge == ABE_LEFT && t.right < work.right) work.left = t.right;
        else if (tb.uEdge == ABE_RIGHT && t.left > work.left) work.right = t.left;
    }
    SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);
}

static void Menu(void) {
    POINT p; GetCursorPos(&p);
    Lock *tmp[MAXLOCKS];
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (Members(tmp) ? 0 : MF_GRAYED), ID_UNLOCKALL, L"Unlock all");
    AppendMenuW(m, MF_STRING | (keepTop ? MF_CHECKED : 0), ID_TOP, L"Keep locked windows on top");
    AppendMenuW(m, MF_STRING | (StartsWithWindows() ? MF_CHECKED : 0), ID_START, L"Start with Windows");
    AppendMenuW(m, MF_STRING, ID_REPAIR, L"Repair screen space");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");
    SetForegroundWindow(mainWnd);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, mainWnd, NULL);
    DestroyMenu(m);
    if (c == ID_UNLOCKALL) UnlockAll();
    if (c == ID_TOP) {
        keepTop = !keepTop;
        DWORD v = keepTop;
        RegSetKeyValueW(HKEY_CURRENT_USER, APPKEY, L"KeepTop", REG_DWORD, &v, sizeof v);
        for (int i = 0; i < MAXLOCKS; i++) ApplyTop(&locks[i], keepTop);
    }
    if (c == ID_START) ToggleStartup();
    if (c == ID_REPAIR) { UnlockAll(); RepairWorkArea(); Notify(L"Screen space reset."); }
    if (c == ID_EXIT) DestroyWindow(mainWnd);
}

static LRESULT CALLBACK BarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_APPBAR: if (wp == ABN_POSCHANGED && h == bar) SetStrip(); return 0;
    case WM_WINDOWPOSCHANGING: { /* the black placeholder must never cover anything */
        WINDOWPOS *pos = (WINDOWPOS *)lp;
        if (!(pos->flags & SWP_NOZORDER)) pos->hwndInsertAfter = HWND_BOTTOM;
        return 0;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarMsg && taskbarMsg) { /* Explorer restarted */
        AddTray();
        if (bar) {
            APPBARDATA a = { sizeof a }; a.hWnd = bar; a.uCallbackMessage = WM_APPBAR;
            SHAppBarMessage(ABM_NEW, &a);
            SetRectEmpty(&strip); SetStrip();
        }
        return 0;
    }
    switch (msg) {
    case WM_HOTKEY: if (wp == HK_LOCK) LockForeground(); return 0;
    case WM_TIMER:
        if (wp == 2) { KillTimer(h, 2); if (oldBar) { DestroyWindow(oldBar); oldBar = NULL; } }
        else Tick();
        return 0;
    case WM_TRAY: if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_LBUTTONUP) Menu(); return 0;
    case WM_DISPLAYCHANGE: if (bar) { SetRectEmpty(&strip); SetStrip(); } return 0;
    case WM_ENDSESSION: if (wp) UnlockAll(); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: UnlockAll(); Shell_NotifyIconW(NIM_DELETE, &nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    CreateMutexW(NULL, TRUE, L"ScreenLockSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    inst = hi;

    DWORD saved = 1, size = sizeof saved;
    RegGetValueW(HKEY_CURRENT_USER, APPKEY, L"KeepTop", RRF_RT_REG_DWORD, NULL, &saved, &size);
    keepTop = saved != 0;

    WNDCLASSW bc = {0}, mc = {0};
    bc.lpfnWndProc = BarProc; bc.hInstance = hi; bc.lpszClassName = L"ScreenLockBar";
    bc.hbrBackground = GetStockObject(BLACK_BRUSH);
    bc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    mc.lpfnWndProc = MainProc; mc.hInstance = hi; mc.lpszClassName = L"ScreenLockMain";
    RegisterClassW(&bc); RegisterClassW(&mc);

    mainWnd = CreateWindowExW(WS_EX_TOOLWINDOW, mc.lpszClassName, L"ScreenLock", WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray();
    if (!RegisterHotKey(mainWnd, HK_LOCK, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L')) Notify(L"Ctrl+Alt+L is taken by another program.");
    else Notify(L"Running. Click a window and press Ctrl+Alt+L to lock it.");
    SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, NULL, MoveEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    SetTimer(mainWnd, 1, 300, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
