#include "history.h"
#include "util.h"
#include <windows.h>
#include <ctime>

static std::vector<std::wstring> split_pipe(const std::wstring& s, int maxParts) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while ((int)out.size() < maxParts - 1) {
        size_t p = s.find(L'|', start);
        if (p == std::wstring::npos) break;
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    out.push_back(s.substr(start));
    return out;
}

std::vector<HistoryItem> history_load() {
    std::vector<HistoryItem> out;
    std::wstring path = history_file_path();
    for (int i = 0; i < 6000; ++i) {
        std::wstring key = std::to_wstring(i);
        wchar_t buf[4096] = {0};
        DWORD n = GetPrivateProfileStringW(L"Items", key.c_str(), L"", buf, 4096, path.c_str());
        if (n == 0) break;
        auto parts = split_pipe(buf, 5);
        if (parts.size() == 5) {
            HistoryItem item;
            item.time = parts[0];
            item.path = parts[1];
            item.width = _wtoi(parts[2].c_str());
            item.height = _wtoi(parts[3].c_str());
            item.format = parts[4];
            if (!item.path.empty()) out.push_back(item);
        }
    }
    return out;
}

void history_save_all(const std::vector<HistoryItem>& items) {
    std::wstring path = history_file_path();
    // Remove old keys.
    WritePrivateProfileStringW(L"Items", nullptr, nullptr, path.c_str());
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        std::wstring key = std::to_wstring(i);
        std::wstring val = it.time + L"|" + it.path + L"|" +
                           std::to_wstring(it.width) + L"|" +
                           std::to_wstring(it.height) + L"|" + it.format;
        WritePrivateProfileStringW(L"Items", key.c_str(), val.c_str(), path.c_str());
    }
}

void history_add(const std::wstring& path, int width, int height, const std::wstring& format, int max_entries) {
    time_t now = time(nullptr);
    struct tm lt{};
    localtime_s(&lt, &now);
    wchar_t ts[32];
    swprintf_s(ts, L"%04d-%02d-%02d %02d:%02d:%02d",
               lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
    HistoryItem item{ ts, path, width, height, format };
    auto list = history_load();
    list.insert(list.begin(), item);
    if ((int)list.size() > max_entries) list.resize(max_entries);
    history_save_all(list);
}
