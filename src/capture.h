#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>
#include <vector>
#include <string>

struct MonitorInfo {
    HMONITOR handle = nullptr;
    RECT rect{0, 0, 0, 0};
    bool primary = false;
    std::wstring device_name;
};

RECT virtual_screen_rect();
std::vector<MonitorInfo> enum_monitors();
std::unique_ptr<Gdiplus::Bitmap> capture_screen_rect(const RECT& rc);
std::unique_ptr<Gdiplus::Bitmap> capture_window(HWND hwnd);

HWND foreground_capture_window();
RECT window_under_point(POINT screen_pt, HWND exclude_hwnd = nullptr);
