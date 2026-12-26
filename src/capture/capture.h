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
    std::wstring device_name, device_id;
};

RECT virtual_screen_rect();
std::vector<MonitorInfo> enum_monitors();
int monitor_index(const std::vector<MonitorInfo>& monitors, const std::wstring& id);
std::unique_ptr<Gdiplus::Bitmap> capture_screen_rect(const RECT& rc);
std::unique_ptr<Gdiplus::Bitmap> capture_window(HWND hwnd, bool include_frame = true);

HWND foreground_capture_window();
RECT window_under_point(POINT screen_pt, HWND exclude_hwnd = nullptr, bool include_frame = true, HWND* target = nullptr);
