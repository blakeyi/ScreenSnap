#include "history.h"
#include "resource.h"
#include "util.h"
#include <windows.h>
#include <ctime>
#include <algorithm>
#include "i18n.h"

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

namespace {
struct Snapshot {
    std::vector<HistoryItem> items;
    FILETIME stamp{};
    DWORD bytes = 0;
    bool valid = false;
} cache;

bool read_all(std::vector<HistoryItem>& items) {
    auto path = history_file_path();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        cache = {};
        return true;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file,&info) || info.nFileSizeHigh || info.nFileSizeLow > 64*1024*1024) {
        CloseHandle(file);
        return false;
    }
    DWORD bytes = info.nFileSizeLow;
    if (cache.valid && cache.bytes == bytes && !CompareFileTime(&cache.stamp,&info.ftLastWriteTime)) {
        CloseHandle(file);
        items = cache.items;
        return true;
    }
    std::vector<char> data(bytes);
    DWORD read = 0;
    bool ok = !bytes || (ReadFile(file,data.data(),bytes,&read,nullptr) && read == bytes);
    CloseHandle(file);
    if (!ok) return false;
    std::wstring text;
    if (bytes >= 2 && (BYTE)data[0] == 255 && (BYTE)data[1] == 254) {
        if (bytes%2) return false;
        text.resize(bytes/2-1);
        memcpy(text.data(),data.data()+2,bytes-2);
    } else if (bytes) {
        bool utf8 = bytes >= 3 && !memcmp(data.data(),"\xef\xbb\xbf",3);
        int offset = utf8 ? 3 : 0;
        text.resize(bytes);
        auto n = MultiByteToWideChar(utf8 ? CP_UTF8 : CP_ACP,0,data.data()+offset,bytes-offset,text.data(),bytes);
        if (!n) return false;
        text.resize(n);
    }
    // Parse the whole section once. Legacy profiles may have keys out of order.
    bool in_items = false;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find(L'\n',start);
        auto line = trim_copy(text.substr(start,end-start));
        start = end == std::wstring::npos ? text.size() : end+1;
        if (line.empty() || line[0]==L';') continue;
        if (line[0]==L'[') {
            in_items = !_wcsicmp(line.c_str(),L"[Items]");
            continue;
        }
        if (!in_items) continue;
        auto eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        auto key = trim_copy(line.substr(0,eq));
        if (key.empty() || key.size()>4 || key.find_first_not_of(L"0123456789")!=std::wstring::npos) continue;
        unsigned i = _wtoi(key.c_str());
        auto parts = split_pipe(line.substr(eq+1),5);
        if (i>=6000 || parts.size()!=5 || parts[1].empty()) continue;
        if (items.size()<=i) items.resize(i+1);
        items[i] = {parts[0],parts[1],_wtoi(parts[2].c_str()),_wtoi(parts[3].c_str()),parts[4]};
    }
    items.erase(std::remove_if(items.begin(),items.end(),[](const HistoryItem& i){return i.path.empty();}),items.end());
    cache = {items,info.ftLastWriteTime,bytes,true};
    return true;
}
}

std::vector<HistoryItem> history_load() {
    std::vector<HistoryItem> result;
    if (!read_all(result) && cache.valid) return cache.items;
    return result;
}

bool history_save_all(const std::vector<HistoryItem>& items) {
    auto path = history_file_path();
    std::wstring text = L"\ufeff[Items]\r\n";
    for (size_t i=0; i<items.size(); ++i) {
        const auto& it = items[i];
        text += std::to_wstring(i) + L"=" + it.time + L"|" + it.path + L"|" +
                std::to_wstring(it.width) + L"|" + std::to_wstring(it.height) + L"|" + it.format + L"\r\n";
    }
    if (!write_snapshot(path,text)) return false;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    bool valid = !!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info);
    cache = {items,info.ftLastWriteTime,info.nFileSizeLow,valid};
    return true;
}

bool history_add(const std::wstring& path, int width, int height, const std::wstring& format, int max_entries) {
    time_t now = time(nullptr);
    struct tm lt{};
    localtime_s(&lt, &now);
    wchar_t ts[32];
    swprintf_s(ts, L"%04d-%02d-%02d %02d:%02d:%02d",
               lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
    HistoryItem item{ ts, path, width, height, format };
    std::vector<HistoryItem> list;
    if (!read_all(list)) return false;
    list.insert(list.begin(), item);
    if ((int)list.size() > max_entries) list.resize(max_entries);
    if (!history_save_all(list)) return false;
    if (HWND history = history_get_hwnd()) SendMessageW(history, WM_APP_HISTORY_CHANGED, 0, 0);
    return true;
}
