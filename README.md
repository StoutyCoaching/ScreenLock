# ScreenLock

Reserves a strip at the left or right of your screen for one window, so maximised and snapped windows never cover it. Windows still sees a single monitor.

## Use

1. Run `ScreenLock.exe`. A monitor-and-padlock icon appears in the system tray.
2. Drag a window to the left or right side and size it to the width you want (not maximised).
3. Click it and press **Ctrl+Alt+L**. Press again to unlock.

Drag the inner edge of the locked window to change the width. Right-click the tray icon for **Keep locked window on top**, **Start with Windows** and **Exit**.

## Limits

- With **Keep locked window on top** ticked (the default), the locked window stays above fullscreen videos and borderless games. Untick it to let them cover it.
- In Firefox, set `full-screen-api.ignore-widgets` to `true` in `about:config` to keep fullscreen video inside its window.
- The window is not re-locked automatically after a restart.

## Build

    x86_64-w64-mingw32-windres ScreenLock.rc -O coff -o icon.o
    x86_64-w64-mingw32-gcc -O2 -municode -mwindows -static -s ScreenLock.c icon.o -o ScreenLock.exe -ldwmapi -lshell32 -luser32 -lgdi32 -ladvapi32
