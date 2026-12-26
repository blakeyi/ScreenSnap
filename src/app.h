#pragma once
#include <windows.h>
#include <shellapi.h>
#include <string>
#include "config.h"
#include "i18n.h"

struct AppContext {
    Config cfg;
    std::wstring ini_path;
    HWND main_hwnd = nullptr;
    HICON hIcon = nullptr;
    NOTIFYICONDATAW nid{};
    bool tray_added = false;
    bool exiting = false;
    bool capture_busy = false;
    int pin_counter = 0;
};

extern AppContext g_app;

void app_start_capture(CaptureType type, int monitor_index = -1);
void app_apply_hotkeys(bool show_feedback = false);
void app_show_main_window();
void app_exit();
void app_notify(const std::wstring& title, const std::wstring& body);
void app_set_language(Lang l);
void app_refresh_ui();
void app_open_history();
void app_toggle_task(uint32_t bit, bool enabled);
