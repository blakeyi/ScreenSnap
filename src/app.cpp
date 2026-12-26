#include "app.h"
#include "util.h"
#include "capture.h"
#include "region_overlay.h"
#include "tasks.h"
#include "hotkeys.h"
#include "tray.h"
#include "main_window.h"
#include "history.h"
#include "pin.h"
#include <shlwapi.h>

AppContext g_app;

void app_notify(const std::wstring& title, const std::wstring& body) {
    if (!g_app.tray_added) return;
    NOTIFYICONDATAW nid = g_app.nid;
    nid.uFlags = NIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO;
    nid.uTimeout = 4000;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void app_apply_hotkeys(bool show_feedback) {
    std::vector<int> failed;
    hotkeys_apply(g_app.main_hwnd, g_app.cfg, failed);
    if (!failed.empty()) {
        app_notify(tr(S::HotkeyConflictTitle), tr(S::HotkeyConflictMsg));
        if (IsWindowVisible(g_app.main_hwnd)) {
            MessageBoxW(g_app.main_hwnd, tr(S::HotkeyConflictMsg), tr(S::HotkeyConflictTitle),
                        MB_OK | MB_ICONWARNING);
        }
    } else if (show_feedback) {
        app_notify(tr(S::HotkeyApplied), tr(S::AppTitle));
    }
}

void app_show_main_window() {
    if (!g_app.main_hwnd || g_app.exiting) return;
    main_window_sync_from_config(g_app.main_hwnd);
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
    save_config(g_app.cfg, g_app.ini_path);
    app_refresh_ui();
}

void app_refresh_ui() {
    main_window_refresh_texts(g_app.main_hwnd);
    main_window_sync_from_config(g_app.main_hwnd);
    tray_update_tip();
    history_refresh_language();
}

void app_toggle_task(uint32_t bit, bool enabled) {
    if (enabled) g_app.cfg.tasks |= bit;
    else g_app.cfg.tasks &= ~bit;
    save_config(g_app.cfg, g_app.ini_path);
    if (g_app.main_hwnd) {
        for (int i = 0; i < 8; ++i) {
            if ((1u << i) == bit) {
                HWND chk = GetDlgItem(g_app.main_hwnd, 2010 + i);
                if (chk) SendMessageW(chk, BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
            }
        }
    }
}

void app_exit() {
    if (g_app.exiting) return;
    g_app.exiting = true;
    main_window_flush_edits(g_app.main_hwnd);
    save_config(g_app.cfg, g_app.ini_path);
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

void app_start_capture(CaptureType type, int monitor_index) {
    if (g_app.capture_busy || g_app.exiting) return;
    main_window_flush_edits(g_app.main_hwnd);
    save_config(g_app.cfg, g_app.ini_path);

    g_app.capture_busy = true;

    bool wasMainVisible = g_app.main_hwnd && IsWindowVisible(g_app.main_hwnd);
    HWND hist = history_get_hwnd();
    bool wasHistVisible = hist && IsWindowVisible(hist);

    if (wasMainVisible) ShowWindow(g_app.main_hwnd, SW_HIDE);
    if (wasHistVisible) ShowWindow(hist, SW_HIDE);
    Sleep(180);

    std::unique_ptr<Gdiplus::Bitmap> bmp;
    switch (type) {
    case CaptureType::Region: {
        RECT r{};
        bmp = run_region_overlay(OverlayMode::Region, &r);
        if (bmp) {
            g_app.cfg.last_region = r;
            g_app.cfg.has_last_region = true;
            save_config(g_app.cfg, g_app.ini_path);
        }
        break;
    }
    case CaptureType::LastRegion: {
        RECT vr = virtual_screen_rect();
        RECT rc{};
        if (g_app.cfg.has_last_region && IntersectRect(&rc, &g_app.cfg.last_region, &vr) &&
            rc.right - rc.left > 0 && rc.bottom - rc.top > 0) {
            bmp = capture_screen_rect(rc);
        } else {
            RECT r{};
            bmp = run_region_overlay(OverlayMode::Region, &r);
            if (bmp) {
                g_app.cfg.last_region = r;
                g_app.cfg.has_last_region = true;
                save_config(g_app.cfg, g_app.ini_path);
            }
        }
        break;
    }
    case CaptureType::Fullscreen:
        bmp = capture_screen_rect(virtual_screen_rect());
        break;
    case CaptureType::ActiveWindow: {
        HWND target = foreground_capture_window();
        if (target) bmp = capture_window(target);
        if (!bmp) {
            // Fall back to region selection if foreground window isn't capturable.
            RECT r{};
            bmp = run_region_overlay(OverlayMode::Region, &r);
        }
        break;
    }
    case CaptureType::Monitor: {
        auto mons = enum_monitors();
        if (!mons.empty()) {
            int idx = monitor_index >= 0 ? monitor_index : g_app.cfg.selected_monitor;
            if (idx < 0) idx = 0;
            if (idx >= (int)mons.size()) idx = (int)mons.size() - 1;
            g_app.cfg.selected_monitor = idx;
            bmp = capture_screen_rect(mons[idx].rect);
        }
        break;
    }
    case CaptureType::Window: {
        bmp = run_region_overlay(OverlayMode::PickWindow, nullptr);
        break;
    }
    }

    g_app.capture_busy = false;
    if (wasHistVisible && hist && IsWindow(hist)) ShowWindow(hist, SW_SHOW);
    if (wasMainVisible && !g_app.exiting && g_app.main_hwnd && IsWindow(g_app.main_hwnd)) {
        ShowWindow(g_app.main_hwnd, SW_SHOW);
    }

    if (bmp) {
        run_after_capture(std::move(bmp), g_app.main_hwnd, g_app.cfg);
    }
}
