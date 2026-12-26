#include "config.h"
#include <commctrl.h>
#include <cwchar>
#include <vector>
#include <algorithm>
#include <cwctype>

static std::wstring upper(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towupper(c);
    return s;
}

static std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::wstring expand_env(const std::wstring& in) {
    DWORD n = ExpandEnvironmentStringsW(in.c_str(), nullptr, 0);
    if (!n) return in;
    std::vector<wchar_t> buf(n);
    if (ExpandEnvironmentStringsW(in.c_str(), buf.data(), n) == 0) return in;
    return std::wstring(buf.data());
}

Config default_config() {
    Config c;
    wchar_t profile[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    c.save_folder = std::wstring(profile) + L"\\Pictures\\ScreenSnap";
    c.hotkeys[HK_Region]       = { 0, VK_SNAPSHOT };
    c.hotkeys[HK_Fullscreen]   = { MOD_CONTROL, VK_SNAPSHOT };
    c.hotkeys[HK_ActiveWindow] = { MOD_ALT, VK_SNAPSHOT };
    c.hotkeys[HK_LastRegion]   = { MOD_SHIFT, VK_SNAPSHOT };
    c.hotkeys[HK_MainWindow]   = { MOD_CONTROL | MOD_SHIFT, 'S' };
    return c;
}

static std::wstring read_str(const wchar_t* section, const wchar_t* key, const std::wstring& def, const std::wstring& path) {
    wchar_t buf[2048] = {0};
    GetPrivateProfileStringW(section, key, def.c_str(), buf, 2048, path.c_str());
    return buf;
}

static int read_int(const wchar_t* section, const wchar_t* key, int def, const std::wstring& path) {
    return GetPrivateProfileIntW(section, key, def, path.c_str());
}

void load_config(Config& cfg, const std::wstring& path) {
    Config def = default_config();
    cfg.language = (Lang)read_int(L"General", L"LanguageMode", (int)def.language, path);
    std::wstring langStr = read_str(L"General", L"Language", L"", path);
    if (!langStr.empty()) {
        std::wstring u = upper(langStr);
        if (u == L"AUTO") cfg.language = Lang::Auto;
        else if (u == L"ZH-CN" || u == L"ZH") cfg.language = Lang::ZhCN;
        else if (u == L"EN-US" || u == L"EN") cfg.language = Lang::EnUS;
    }
    if ((int)cfg.language < 0 || (int)cfg.language > 2) cfg.language = Lang::Auto;

    std::wstring folder = read_str(L"General", L"SaveFolder", def.save_folder, path);
    cfg.save_folder = expand_env(folder);
    cfg.filename_format = read_str(L"General", L"FileNameFormat", def.filename_format, path);
    if (cfg.filename_format.empty()) cfg.filename_format = def.filename_format;
    std::wstring fmt = read_str(L"General", L"ImageFormat", def.image_format, path);
    fmt = trim(fmt);
    for (auto& ch : fmt) ch = (wchar_t)towlower(ch);
    if (fmt != L"png" && fmt != L"jpg" && fmt != L"bmp") fmt = L"png";
    cfg.image_format = fmt;
    cfg.show_balloon = read_int(L"General", L"ShowBalloon", 1, path) != 0;
    cfg.start_hidden = read_int(L"General", L"StartHidden", 0, path) != 0;

    uint32_t t = (uint32_t)read_int(L"AfterCaptureTasks", L"Mask", (int)kDefaultTasks, path);
    // Also honor individual checkboxes so hand-edited INI from DESIGN.md works.
    int annotate = read_int(L"AfterCaptureTasks", L"AnnotateImage", -1, path);
    if (annotate >= 0) {
        struct Item { const wchar_t* key; uint32_t bit; };
        static const Item items[] = {
            { L"AnnotateImage", TaskAnnotate }, { L"CopyImageToClipboard", TaskClipboard },
            { L"SaveImageToFile", TaskSaveFile }, { L"SaveImageToFileWithDialog", TaskSaveDialog },
            { L"CopyFilePathToClipboard", TaskCopyPath }, { L"ShowInExplorer", TaskExplorer },
            { L"PinToScreen", TaskPin }, { L"SendImageToPrinter", TaskPrint }
        };
        uint32_t mask = 0;
        for (auto& it : items) {
            if (read_int(L"AfterCaptureTasks", it.key, 0, path)) mask |= it.bit;
        }
        t = mask;
    }
    cfg.tasks = t;

    cfg.max_history = read_int(L"History", L"MaxEntries", 200, path);
    if (cfg.max_history < 10) cfg.max_history = 10;
    if (cfg.max_history > 5000) cfg.max_history = 5000;

    static const wchar_t* names[kHotkeyCount] = {
        L"CaptureRegion", L"CaptureFullscreen", L"CaptureActiveWindow",
        L"CaptureLastRegion", L"OpenMainWindow"
    };
    for (int i = 0; i < kHotkeyCount; ++i) {
        std::wstring s = read_str(L"Hotkeys", names[i], hotkey_to_string(def.hotkeys[i]), path);
        HotkeyDef hk;
        if (string_to_hotkey(s, hk)) cfg.hotkeys[i] = hk;
        else cfg.hotkeys[i] = def.hotkeys[i];
    }

    std::wstring lr = read_str(L"Capture", L"LastRegion", L"", path);
    if (!lr.empty()) {
        int x = 0, y = 0, w = 0, h = 0;
        if (swscanf_s(lr.c_str(), L"%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 0 && h > 0) {
            cfg.last_region = { x, y, x + w, y + h };
            cfg.has_last_region = true;
        }
    }
    cfg.selected_monitor = read_int(L"Capture", L"SelectedMonitor", 0, path);
}

static void write_str(const wchar_t* section, const wchar_t* key, const std::wstring& val, const std::wstring& path) {
    WritePrivateProfileStringW(section, key, val.c_str(), path.c_str());
}
static void write_int(const wchar_t* section, const wchar_t* key, int val, const std::wstring& path) {
    WritePrivateProfileStringW(section, key, std::to_wstring(val).c_str(), path.c_str());
}

void save_config(const Config& cfg, const std::wstring& path) {
    const wchar_t* lang = L"AUTO";
    if (cfg.language == Lang::ZhCN) lang = L"zh-CN";
    else if (cfg.language == Lang::EnUS) lang = L"en-US";
    write_str(L"General", L"Language", lang, path);
    write_str(L"General", L"SaveFolder", cfg.save_folder, path);
    write_str(L"General", L"FileNameFormat", cfg.filename_format, path);
    write_str(L"General", L"ImageFormat", cfg.image_format, path);
    write_int(L"General", L"ShowBalloon", cfg.show_balloon ? 1 : 0, path);
    write_int(L"General", L"StartHidden", cfg.start_hidden ? 1 : 0, path);

    write_int(L"AfterCaptureTasks", L"Mask", (int)cfg.tasks, path);
    struct Item { const wchar_t* key; uint32_t bit; };
    static const Item items[] = {
        { L"AnnotateImage", TaskAnnotate }, { L"CopyImageToClipboard", TaskClipboard },
        { L"SaveImageToFile", TaskSaveFile }, { L"SaveImageToFileWithDialog", TaskSaveDialog },
        { L"CopyFilePathToClipboard", TaskCopyPath }, { L"ShowInExplorer", TaskExplorer },
        { L"PinToScreen", TaskPin }, { L"SendImageToPrinter", TaskPrint }
    };
    for (auto& it : items) write_int(L"AfterCaptureTasks", it.key, (cfg.tasks & it.bit) ? 1 : 0, path);

    static const wchar_t* names[kHotkeyCount] = {
        L"CaptureRegion", L"CaptureFullscreen", L"CaptureActiveWindow",
        L"CaptureLastRegion", L"OpenMainWindow"
    };
    for (int i = 0; i < kHotkeyCount; ++i) {
        write_str(L"Hotkeys", names[i], hotkey_to_string(cfg.hotkeys[i]), path);
    }
    write_int(L"History", L"MaxEntries", cfg.max_history, path);

    if (cfg.has_last_region) {
        int w = cfg.last_region.right - cfg.last_region.left;
        int h = cfg.last_region.bottom - cfg.last_region.top;
        std::wstring s = std::to_wstring(cfg.last_region.left) + L"," +
                         std::to_wstring(cfg.last_region.top) + L"," +
                         std::to_wstring(w) + L"," + std::to_wstring(h);
        write_str(L"Capture", L"LastRegion", s, path);
    }
    write_int(L"Capture", L"SelectedMonitor", cfg.selected_monitor, path);
}

std::wstring hotkey_to_string(const HotkeyDef& hk) {
    if (hk.empty()) return L"None";
    std::wstring s;
    if (hk.modifiers & MOD_CONTROL) s += L"Ctrl+";
    if (hk.modifiers & MOD_ALT) s += L"Alt+";
    if (hk.modifiers & MOD_SHIFT) s += L"Shift+";
    if (hk.modifiers & MOD_WIN) s += L"Win+";
    UINT v = hk.vk;
    if (v == VK_SNAPSHOT) s += L"PrintScreen";
    else if (v >= VK_F1 && v <= VK_F24) s += L"F" + std::to_wstring(v - VK_F1 + 1);
    else if (v == VK_SPACE) s += L"Space";
    else if (v == VK_RETURN) s += L"Enter";
    else if (v == VK_ESCAPE) s += L"Esc";
    else if (v == VK_TAB) s += L"Tab";
    else if (v == VK_INSERT) s += L"Insert";
    else if (v == VK_DELETE) s += L"Delete";
    else if (v == VK_HOME) s += L"Home";
    else if (v == VK_END) s += L"End";
    else if (v == VK_PRIOR) s += L"PageUp";
    else if (v == VK_NEXT) s += L"PageDown";
    else if (v >= 'A' && v <= 'Z') s += (wchar_t)v;
    else if (v >= '0' && v <= '9') s += (wchar_t)v;
    else {
        wchar_t name[64] = {0};
        LONG lparam = (LONG)(v << 16);
        if (GetKeyNameTextW(lparam, name, 64) > 0) s += name;
        else s += L"VK" + std::to_wstring(v);
    }
    return s;
}

bool string_to_hotkey(const std::wstring& input, HotkeyDef& out) {
    std::wstring s = trim(input);
    if (s.empty() || upper(s) == L"NONE") { out = {0, 0}; return true; }
    HotkeyDef hk{0, 0};
    size_t pos = 0;
    std::vector<std::wstring> parts;
    while (true) {
        size_t plus = s.find(L'+', pos);
        if (plus == std::wstring::npos) { parts.push_back(trim(s.substr(pos))); break; }
        parts.push_back(trim(s.substr(pos, plus - pos)));
        pos = plus + 1;
    }
    if (parts.empty()) return false;
    std::wstring key = upper(parts.back());
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        std::wstring m = upper(parts[i]);
        if (m == L"CTRL" || m == L"CONTROL") hk.modifiers |= MOD_CONTROL;
        else if (m == L"ALT") hk.modifiers |= MOD_ALT;
        else if (m == L"SHIFT") hk.modifiers |= MOD_SHIFT;
        else if (m == L"WIN") hk.modifiers |= MOD_WIN;
        else return false;
    }
    if (key == L"PRINTSCREEN" || key == L"PRTSC" || key == L"PRTSCN") hk.vk = VK_SNAPSHOT;
    else if (key == L"SPACE") hk.vk = VK_SPACE;
    else if (key == L"ENTER") hk.vk = VK_RETURN;
    else if (key == L"ESC" || key == L"ESCAPE") hk.vk = VK_ESCAPE;
    else if (key == L"TAB") hk.vk = VK_TAB;
    else if (key == L"INSERT" || key == L"INS") hk.vk = VK_INSERT;
    else if (key == L"DELETE" || key == L"DEL") hk.vk = VK_DELETE;
    else if (key == L"HOME") hk.vk = VK_HOME;
    else if (key == L"END") hk.vk = VK_END;
    else if (key == L"PAGEUP" || key == L"PGUP") hk.vk = VK_PRIOR;
    else if (key == L"PAGEDOWN" || key == L"PGDN") hk.vk = VK_NEXT;
    else if (key.size() >= 2 && key[0] == L'F' && iswdigit(key[1])) {
        int n = _wtoi(key.c_str() + 1);
        if (n >= 1 && n <= 24) hk.vk = VK_F1 + n - 1;
    } else if (key.size() == 1) {
        wchar_t c = key[0];
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) hk.vk = c;
        else {
            UINT v = VkKeyScanW(c);
            if (v != (UINT)-1) {
                hk.vk = v & 0xFF;
                UINT shift = (v >> 8) & 0xFF;
                if (shift & 1) hk.modifiers |= MOD_SHIFT;
                if (shift & 2) hk.modifiers |= MOD_CONTROL;
                if (shift & 4) hk.modifiers |= MOD_ALT;
            }
        }
    }
    if (!hk.vk) {
        UINT v = MapVirtualKeyW((UINT)_wtoi(key.c_str()), MAPVK_VSC_TO_VK);
        (void)v;
    }
    out = hk;
    return hk.vk != 0;
}

HotkeyDef hotkey_from_control(DWORD hkm) {
    HotkeyDef hk;
    hk.vk = (UINT)LOBYTE(LOWORD(hkm));
    UINT f = HIWORD(hkm) & 0xFFFF;
    if (f & HOTKEYF_CONTROL) hk.modifiers |= MOD_CONTROL;
    if (f & HOTKEYF_ALT) hk.modifiers |= MOD_ALT;
    if (f & HOTKEYF_SHIFT) hk.modifiers |= MOD_SHIFT;
    // HOTKEYF_EXT marks extended keys (e.g. PrintScreen), not the Win modifier.
    return hk;
}

DWORD hotkey_to_control(const HotkeyDef& hk) {
    UINT f = 0;
    if (hk.modifiers & MOD_CONTROL) f |= HOTKEYF_CONTROL;
    if (hk.modifiers & MOD_ALT) f |= HOTKEYF_ALT;
    if (hk.modifiers & MOD_SHIFT) f |= HOTKEYF_SHIFT;
    if (hk.vk != VK_SNAPSHOT && (hk.modifiers & MOD_WIN)) f |= HOTKEYF_EXT;
    return (DWORD)MAKELONG((WORD)(hk.vk & 0xFF), (WORD)f);
}
