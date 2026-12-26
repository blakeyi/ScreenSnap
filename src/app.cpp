#include "app.h"
#include "recording/recording_ui.h"
#include "resource.h"
#include "util.h"
#include "capture/capture.h"
#include "capture/region_overlay.h"
#include "capture/tasks.h"
#include "ui/hotkeys.h"
#include "ui/tray.h"
#include "ui/main_window.h"
#include "history.h"
#include "capture/pin.h"
#include <shlwapi.h>

AppContext g_app;

void app_notify(const std::wstring& title, const std::wstring& body) {
    if (!g_app.tray_added) return;
    NOTIFYICONDATAW nid = g_app.nid;
    nid.uFlags = NIF_INFO | NIF_SHOWTIP;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO;
    nid.uTimeout = 4000;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void app_apply_hotkeys() {
    hotkeys_apply(g_app.main_hwnd, g_app.cfg, g_app.failed_keys);
    if (!g_app.failed_keys.empty()) {
        std::wstring message = tr(S::HotkeyConflictMsg);
        for (int id : g_app.failed_keys) {
            auto key = key_for_id(g_app.cfg, id);
            message += L"\n" + hotkey_to_string(key);
        }
        app_notify(tr(S::HotkeyConflictTitle), message);
    }
    InvalidateRect(GetDlgItem(g_app.main_hwnd, IDC_RULES), nullptr, FALSE);
}

void app_show_main_window() {
    if (!g_app.main_hwnd || g_app.exiting) return;
    ShowWindow(g_app.main_hwnd, SW_SHOW);
    if (IsIconic(g_app.main_hwnd)) ShowWindow(g_app.main_hwnd, SW_RESTORE);
    SetForegroundWindow(g_app.main_hwnd);
}

void app_open_history() {
    history_show_window(g_app.main_hwnd);
}

void app_set_language(Lang l) {
    g_app.cfg.language = l;
    i18n_set(l);
    if (!save_config(g_app.cfg, g_app.ini_path)) app_notify(tr(S::AppTitle), tr(S::ConfigError));
    app_refresh_ui();
}

void app_refresh_ui() {
    main_window_refresh_texts(g_app.main_hwnd);
    tray_update_tip();
    history_refresh_language();
}

void app_exit() {
    if (g_app.exiting) return;
    g_app.exiting = true;
    close_all_pins();
    history_close_window();
    tray_remove();
    if (g_app.main_hwnd && IsWindow(g_app.main_hwnd)) {
        hotkeys_release(g_app.main_hwnd);
        DestroyWindow(g_app.main_hwnd);
        g_app.main_hwnd = nullptr;
    }
    PostQuitMessage(0);
}

void app_start_capture(Shortcut shortcut) {
    if (recording::busy()) {
        app_notify(tr(S::AppTitle), i18n_is_zh() ? L"请先停止录制。" : L"Stop recording before taking a screenshot.");
        return;
    }
    auto type = shortcut.type;
    if (g_app.capture_busy || g_app.exiting) return;
    g_app.capture_busy = true;

    HWND foreground = type == CaptureType::ActiveWindow ? foreground_capture_window() : nullptr;
    bool wasMainVisible = g_app.main_hwnd && IsWindowVisible(g_app.main_hwnd);
    HWND hist = history_get_hwnd();
    bool wasHistVisible = hist && IsWindowVisible(hist);

    if (wasMainVisible) ShowWindow(g_app.main_hwnd, SW_HIDE);
    if (wasHistVisible) ShowWindow(hist, SW_HIDE);
    Sleep(180);

    std::unique_ptr<Gdiplus::Bitmap> bmp;
    auto select_region = [&] {
        RECT r{};
        bmp = run_region_overlay(OverlayMode::Region, &r);
        if (bmp) {
            g_app.cfg.last_region = r;
            g_app.cfg.has_last_region = true;
            if (!save_config(g_app.cfg, g_app.ini_path)) app_notify(tr(S::AppTitle), tr(S::ConfigError));
        }
    };
    switch (type) {
    case CaptureType::Region:
        select_region();
        break;
    case CaptureType::LastRegion: {
        RECT vr = virtual_screen_rect(), rc{};
        if (g_app.cfg.has_last_region && MonitorFromRect(&g_app.cfg.last_region, MONITOR_DEFAULTTONULL) &&
            IntersectRect(&rc, &g_app.cfg.last_region, &vr)) {
            bmp = capture_screen_rect(rc);
        } else select_region();
        break;
    }
    case CaptureType::Fullscreen:
        bmp = capture_screen_rect(virtual_screen_rect());
        break;
    case CaptureType::ActiveWindow: {
        HWND target = foreground ? foreground : foreground_capture_window();
        if (target) bmp = capture_window(target, shortcut.include_frame);
        else select_region();
        break;
    }
    case CaptureType::Monitor: {
        auto mons = enum_monitors();
        int idx = monitor_index(mons, shortcut.monitor_id);
        if (idx < 0) MessageBoxW(g_app.main_hwnd, tr(S::MonitorMissing), tr(S::AppTitle), MB_OK | MB_ICONWARNING);
        else bmp = capture_screen_rect(mons[idx].rect);
        break;
    }
    case CaptureType::Window: {
        bmp = run_region_overlay(OverlayMode::PickWindow, nullptr, shortcut.include_frame);
        break;
    }
    }

    if (wasHistVisible && hist && IsWindow(hist)) ShowWindow(hist, SW_SHOW);
    if (wasMainVisible && !g_app.exiting && g_app.main_hwnd && IsWindow(g_app.main_hwnd)) {
        ShowWindow(g_app.main_hwnd, SW_SHOW);
    }

    if (bmp && !g_app.exiting) {
        shortcut.save_folder = expand_env(shortcut.save_folder);
        run_after_capture(std::move(bmp), g_app.main_hwnd, shortcut);
    }
    g_app.capture_busy = false;
}
