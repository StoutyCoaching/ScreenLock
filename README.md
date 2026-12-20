# ScreenLock

Reserves a strip at the left or right of your screen and keeps chosen windows in it, so maximised and snapped windows never cover it. Windows still sees a single monitor.

## Use

1. Run `ScreenLock.exe`. A monitor-and-padlock icon appears in the system tray.
2. Drag a window to the left or right side and size it to the width you want (not maximised).
3. Click it and press **Ctrl+Alt+L**. Press it again on the same window to unlock.
4. To add more windows (up to four), click each one and press **Ctrl+Alt+L**. They join the same strip and stack vertically.

In the strip:

- Drag the inner edge of a locked window to change the strip width.
- Drag a top or bottom edge to change how the height is split.
- Drag a window up or down past another to reorder the stack.

Right-click the tray icon for **Unlock all**, **Keep locked windows on top**, **Start with Windows**, **Repair screen space** and **Exit**.

## Limits

- With **Keep locked windows on top** ticked (the default), locked windows stay above fullscreen videos and borderless games. Untick it to let them cover them.
- In Firefox, set `full-screen-api.ignore-widgets` to `true` in `about:config` to keep fullscreen video inside its window.
- If windows can't use space after unlocking, choose **Repair screen space** in the tray menu.
- Windows are not re-locked automatically after a restart.

## Build

    x86_64-w64-mingw32-windres ScreenLock.rc -O coff -o icon.o
    x86_64-w64-mingw32-gcc -O2 -municode -mwindows -static -s ScreenLock.c icon.o -o ScreenLock.exe -ldwmapi -lshell32 -luser32 -lgdi32 -ladvapi32
