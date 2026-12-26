#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <objbase.h>
#include <string>
#include "app.h"
#include "util.h"
#include "i18n.h"
#include "config.h"
#include "main_window.h"
#include "tray.h"
#include "hotkeys.h"
#include "resource.h"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    // Per-monitor DPI awareness V2 (manifest also declares it; call early as fallback).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartupInput gsi;
    if (Gdiplus::GdiplusStartup(&gdipToken, &gsi, nullptr) != Gdiplus::Ok) {
        CoUninitialize();
        return 1;
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\ScreenSnap.Portable.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kMainWindowClass, nullptr);
        if (existing) {
            ShowWindow(existing, SW_SHOW);
            if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        if (mutex) CloseHandle(mutex);
        Gdiplus::GdiplusShutdown(gdipToken);
        CoUninitialize();
        return 0;
    }

    g_app.ini_path = config_file_path();
    load_config(g_app.cfg, g_app.ini_path);
    i18n_init(g_app.cfg.language);
    ensure_directory(g_app.cfg.save_folder);

    g_app.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);

    int rc = 0;
    if (!main_window_create(hInst)) {
        rc = 2;
    } else {
        tray_add(g_app.main_hwnd);
        app_apply_hotkeys(false);

        bool silent = wcsstr(GetCommandLineW(), L"-silent") != nullptr;
        if (!silent && !g_app.cfg.start_hidden) {
            app_show_main_window();
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        rc = (int)msg.wParam;
    }

    hotkeys_release(g_app.main_hwnd);
    tray_remove();
    if (g_app.hIcon) DestroyIcon(g_app.hIcon);
    Gdiplus::GdiplusShutdown(gdipToken);
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    CoUninitialize();
    return rc;
}
