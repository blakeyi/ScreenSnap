#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct HistoryItem {
    std::wstring time;
    std::wstring path;
    int width = 0;
    int height = 0;
    std::wstring format;
};

std::vector<HistoryItem> history_load();
void history_save_all(const std::vector<HistoryItem>& items);
void history_add(const std::wstring& path, int width, int height, const std::wstring& format, int max_entries);

// History window UI (modeless singleton).
void history_show_window(HWND owner);
void history_refresh_language();
void history_close_window();
HWND history_get_hwnd();
