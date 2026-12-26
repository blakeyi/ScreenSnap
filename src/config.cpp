#include "config.h"
#include "util.h"
#include <cwchar>
#include <vector>
#include <algorithm>
#include <cwctype>

static std::wstring upper(std::wstring s) {
    for (auto& c : s)
        c = (wchar_t)towupper(c);
    return s;
}

static std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

Config default_config() {
    Config c;
    c.shortcuts = {{{0, VK_SNAPSHOT}, CaptureType::Region, TaskClipboard},
                   {{MOD_CONTROL, VK_SNAPSHOT}, CaptureType::Region, kDefaultTasks},
                   {{MOD_SHIFT, VK_SNAPSHOT}, CaptureType::Region, TaskAnnotate},
                   {{MOD_ALT, VK_SNAPSHOT}, CaptureType::ActiveWindow, TaskClipboard},
                   {{MOD_CONTROL | MOD_ALT, 'T'}, CaptureType::Region, TaskPin},
                   {{MOD_CONTROL | MOD_ALT, 'F'}, CaptureType::Fullscreen, TaskClipboard}};
    return c;
}

void restore_shortcuts(Config& cfg) {
    auto defaults = default_config();
    // Keep the destination of the first active auto-save workflow.
    for (const auto& old : cfg.shortcuts) {
        if (!old.enabled || !(old.tasks & TaskSaveFile) || old.save_folder.empty() ||
            old.filename_format.empty()) continue;
        for (auto& rule : defaults.shortcuts) {
            if (!(rule.tasks & TaskSaveFile)) continue;
            rule.save_folder = old.save_folder;
            rule.filename_format = old.filename_format;
            rule.image_format = old.image_format;
        }
        break;
    }
    cfg.shortcuts = std::move(defaults.shortcuts);
    cfg.main_key = defaults.main_key;
    std::copy_n(defaults.recording.keys, 4, cfg.recording.keys);
}

void Shortcut::toggle_output(uint32_t bit) {
    tasks ^= bit;
    if (!(tasks & TaskAnnotate)) ask_annotate = false;
    if (bit == TaskClipboard && (tasks & bit)) tasks &= ~TaskCopyPath;
    if (bit == TaskCopyPath && (tasks & bit)) tasks &= ~TaskClipboard;
    if (!(tasks & kFileTasks)) tasks &= ~(TaskCopyPath | TaskExplorer);
}

static constexpr const wchar_t* captureIds[] = {L"Region",  L"Fullscreen", L"ActiveWindow",
                                                L"Monitor", L"LastRegion", L"Window"};

static std::wstring read_str(const wchar_t* section, const wchar_t* key, const std::wstring& def,
                             const std::wstring& path) {
    wchar_t buf[2048] = {0};
    GetPrivateProfileStringW(section, key, def.c_str(), buf, 2048, path.c_str());
    return buf;
}

static int read_int(const wchar_t* section, const wchar_t* key, int def, const std::wstring& path) {
    return GetPrivateProfileIntW(section, key, def, path.c_str());
}

static const wchar_t* recordKeys[] = {L"GifKey", L"Mp4Key", L"PauseKey", L"StopKey"};

static void read_recording(Config& cfg, const std::wstring& path) {
    auto& r = cfg.recording;
    auto str = [&](LPCWSTR key, const std::wstring& def) { return read_str(L"Recording", key, def, path); };
    auto num = [&](LPCWSTR key, int def) { return read_int(L"Recording", key, def, path); };
    for (int i = 0; i < 4; ++i) {
        if (!string_to_hotkey(str(recordKeys[i], hotkey_to_string(r.keys[i])), r.keys[i])) r.keys[i] = {};
    }
    r.countdown = std::clamp(num(L"CountdownSeconds", 3), 0, 10);
    r.cursor = num(L"ShowCursor", 1) != 0;
    r.reveal_file = num(L"ShowInExplorer", 1) != 0;
    r.clicks = num(L"ShowClicks", 0) != 0;
    r.system_audio = num(L"SystemAudio", 0) != 0;
    r.microphone = num(L"Microphone", 0) != 0;
    r.hardware = upper(str(L"HardwareEncoding", L"auto")) != L"SOFTWARE";
    r.folder = str(L"SaveFolder", r.folder);
    r.filename = str(L"FileNameFormat", r.filename);
    int gif = num(L"GifFps", 10), mp4 = num(L"Mp4Fps", 30);
    if (gif == 5 || gif == 10 || gif == 15 || gif == 20) r.gif_fps = gif;
    if (mp4 == 15 || mp4 == 30 || mp4 == 60) r.mp4_fps = mp4;
    r.gif_width = std::clamp(num(L"GifMaxWidth", 1280), 64, 8192);
    r.mp4_width = std::clamp(num(L"Mp4MaxWidth", 1920), 64, 8192);
    r.mp4_height = std::clamp(num(L"Mp4MaxHeight", 1080), 64, 8192);
    r.bitrate = std::clamp(num(L"Mp4BitrateKbps", 6000), 100, 100000);
}

void load_config(Config& cfg, const std::wstring& path) {
    cfg = default_config();
    auto lang = upper(read_str(L"General", L"Language", L"auto", path));
    if (lang == L"ZH-CN") cfg.language = Lang::ZhCN;
    if (lang == L"EN-US") cfg.language = Lang::EnUS;
    cfg.show_balloon = read_int(L"General", L"ShowBalloon", 1, path) != 0;
    cfg.start_hidden = read_int(L"General", L"StartHidden", 0, path) != 0;
    cfg.max_history = std::clamp(read_int(L"History", L"MaxEntries", 200, path), 10, 5000);
    string_to_hotkey(read_str(L"General", L"OpenMainWindow", hotkey_to_string(cfg.main_key), path), cfg.main_key);

    auto lr = read_str(L"Capture", L"LastRegion", L"", path);
    int x, y, w, h;
    if (swscanf_s(lr.c_str(), L"%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 0 && h > 0 && x <= INT_MAX - w &&
        y <= INT_MAX - h) {
        cfg.last_region = {x, y, x + w, y + h};
        cfg.has_last_region = true;
    }

    int count = read_int(L"Shortcuts", L"Count", -1, path);
    if (count >= 0 && count <= kMaxShortcuts) cfg.shortcuts.clear();
    else count = 0;
    for (int i = 0; i < count; ++i) {
        auto section = L"Shortcut" + std::to_wstring(i + 1);
        auto str = [&](const wchar_t* key, const std::wstring& def) {
            return read_str(section.c_str(), key, def, path);
        };
        auto num = [&](const wchar_t* key, int def) { return read_int(section.c_str(), key, def, path); };
        Shortcut r;
        string_to_hotkey(str(L"Key", L""), r.key);
        auto mode = str(L"Capture", L"Region");
        for (unsigned j = 0; j < _countof(captureIds); ++j)
            if (mode == captureIds[j]) r.type = (CaptureType)j;
        r.tasks = num(L"Tasks", TaskClipboard) & 255;
        if (!(r.tasks & kFileTasks)) r.tasks &= ~(TaskExplorer | TaskCopyPath);
        if (r.tasks & TaskCopyPath) r.tasks &= ~TaskClipboard;
        r.enabled = num(L"Enabled", 1) && !r.key.empty() && (r.tasks & kOutputTasks);
        r.ask_annotate = num(L"AskBeforeAnnotate", 0) != 0;
        r.include_frame = num(L"IncludeFrame", 1) != 0;
        r.monitor = std::clamp(num(L"Monitor", 0), 0, 255);
        r.monitor_id = str(L"MonitorId", L"");
        r.save_folder = str(L"SaveFolder", r.save_folder);
        r.filename_format = str(L"FileNameFormat", r.filename_format);
        auto fmt = str(L"ImageFormat", L"png");
        if (fmt == L"jpg" || fmt == L"bmp") r.image_format = fmt;
        cfg.shortcuts.push_back(std::move(r));
    }
    read_recording(cfg, path);
    // Explicit screenshot bindings take priority over the recording defaults.
    for (int i = 0; i < 4; ++i) {
        auto& key = cfg.recording.keys[i];
        auto same = [key](HotkeyDef h) { return key.vk == h.vk && key.modifiers == h.modifiers; };
        if (same(cfg.main_key)) key = {};
        for (const auto& rule : cfg.shortcuts)
            if (rule.enabled && same(rule.key)) key = {};
        for (int j = 0; j < i; ++j)
            if (same(cfg.recording.keys[j])) key = {};
    }
}

// Write one UTF-16 snapshot so removing or reordering rules cannot leave stale sections.
bool save_config(const Config& cfg, const std::wstring& path) {
    std::wstring text = L"\uFEFF[General]\r\n";
    auto put = [&](const wchar_t* key, const std::wstring& value) {
        text += key;
        text += L"=" + value + L"\r\n";
    };
    auto num = [&](const wchar_t* key, int n) { put(key, std::to_wstring(n)); };
    put(L"Language", cfg.language == Lang::ZhCN ? L"zh-CN" : cfg.language == Lang::EnUS ? L"en-US" : L"auto");
    put(L"OpenMainWindow", hotkey_to_string(cfg.main_key));
    num(L"StartHidden", cfg.start_hidden);
    num(L"ShowBalloon", cfg.show_balloon);
    text += L"\r\n[Recording]\r\n";
    const auto& rec = cfg.recording;
    num(L"Version", 1);
    for (int i = 0; i < 4; ++i) put(recordKeys[i], hotkey_to_string(rec.keys[i]));
    num(L"CountdownSeconds", rec.countdown);
    num(L"ShowCursor", rec.cursor);
    num(L"ShowInExplorer", rec.reveal_file);
    num(L"ShowClicks", rec.clicks);
    num(L"SystemAudio", rec.system_audio);
    num(L"Microphone", rec.microphone);
    put(L"HardwareEncoding", rec.hardware ? L"auto" : L"software");
    put(L"SaveFolder", rec.folder);
    put(L"FileNameFormat", rec.filename);
    num(L"GifFps", rec.gif_fps);
    num(L"GifMaxWidth", rec.gif_width);
    num(L"Mp4Fps", rec.mp4_fps);
    num(L"Mp4MaxWidth", rec.mp4_width);
    num(L"Mp4MaxHeight", rec.mp4_height);
    num(L"Mp4BitrateKbps", rec.bitrate);
    text += L"\r\n[History]\r\n";
    num(L"MaxEntries", cfg.max_history);
    if (cfg.has_last_region) {
        text += L"\r\n[Capture]\r\n";
        const auto& r = cfg.last_region;
        put(L"LastRegion", std::to_wstring(r.left) + L"," + std::to_wstring(r.top) + L"," +
                               std::to_wstring(r.right - r.left) + L"," + std::to_wstring(r.bottom - r.top));
    }
    text += L"\r\n[Shortcuts]\r\n";
    num(L"Count", (int)cfg.shortcuts.size());
    int index = 0;
    for (const auto& r : cfg.shortcuts) {
        text += L"\r\n[Shortcut" + std::to_wstring(++index) + L"]\r\n";
        put(L"Key", hotkey_to_string(r.key));
        num(L"Enabled", r.enabled);
        put(L"Capture", captureIds[(int)r.type]);
        num(L"Tasks", r.tasks);
        num(L"AskBeforeAnnotate", r.ask_annotate);
        num(L"IncludeFrame", r.include_frame);
        num(L"Monitor", r.monitor);
        put(L"MonitorId", r.monitor_id);
        put(L"SaveFolder", r.save_folder);
        put(L"FileNameFormat", r.filename_format);
        put(L"ImageFormat", r.image_format);
    }
    return write_snapshot(path,text);
}

std::wstring hotkey_to_string(const HotkeyDef& hk) {
    if (hk.empty()) return L"None";
    std::wstring s;
    if (hk.modifiers & MOD_CONTROL) s += L"Ctrl+";
    if (hk.modifiers & MOD_ALT) s += L"Alt+";
    if (hk.modifiers & MOD_SHIFT) s += L"Shift+";
    if (hk.modifiers & MOD_WIN) s += L"Win+";
    UINT v = hk.vk;
    if (v == VK_SNAPSHOT)
        s += L"PrintScreen";
    else if (v >= VK_F1 && v <= VK_F24)
        s += L"F" + std::to_wstring(v - VK_F1 + 1);
    else if (v == VK_SPACE)
        s += L"Space";
    else if (v == VK_RETURN)
        s += L"Enter";
    else if (v == VK_ESCAPE)
        s += L"Esc";
    else if (v == VK_TAB)
        s += L"Tab";
    else if (v == VK_INSERT)
        s += L"Insert";
    else if (v == VK_DELETE)
        s += L"Delete";
    else if (v == VK_HOME)
        s += L"Home";
    else if (v == VK_END)
        s += L"End";
    else if (v == VK_PRIOR)
        s += L"PageUp";
    else if (v == VK_NEXT)
        s += L"PageDown";
    else if (v >= 'A' && v <= 'Z')
        s += (wchar_t)v;
    else if (v >= '0' && v <= '9')
        s += (wchar_t)v;
    else
        s += L"VK" + std::to_wstring(v);
    return s;
}

bool string_to_hotkey(const std::wstring& input, HotkeyDef& out) {
    std::wstring s = trim(input);
    if (s.empty() || upper(s) == L"NONE") {
        out = {0, 0};
        return true;
    }
    HotkeyDef hk{0, 0};
    size_t pos = 0;
    std::vector<std::wstring> parts;
    while (true) {
        size_t plus = s.find(L'+', pos);
        if (plus == std::wstring::npos) {
            parts.push_back(trim(s.substr(pos)));
            break;
        }
        parts.push_back(trim(s.substr(pos, plus - pos)));
        pos = plus + 1;
    }
    if (parts.empty()) return false;
    std::wstring key = upper(parts.back());
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        std::wstring m = upper(parts[i]);
        if (m == L"CTRL" || m == L"CONTROL")
            hk.modifiers |= MOD_CONTROL;
        else if (m == L"ALT")
            hk.modifiers |= MOD_ALT;
        else if (m == L"SHIFT")
            hk.modifiers |= MOD_SHIFT;
        else if (m == L"WIN")
            hk.modifiers |= MOD_WIN;
        else
            return false;
    }
    if (key == L"PRINTSCREEN" || key == L"PRTSC" || key == L"PRTSCN")
        hk.vk = VK_SNAPSHOT;
    else if (key == L"SPACE")
        hk.vk = VK_SPACE;
    else if (key == L"ENTER")
        hk.vk = VK_RETURN;
    else if (key == L"ESC" || key == L"ESCAPE")
        hk.vk = VK_ESCAPE;
    else if (key == L"TAB")
        hk.vk = VK_TAB;
    else if (key == L"INSERT" || key == L"INS")
        hk.vk = VK_INSERT;
    else if (key == L"DELETE" || key == L"DEL")
        hk.vk = VK_DELETE;
    else if (key == L"HOME")
        hk.vk = VK_HOME;
    else if (key == L"END")
        hk.vk = VK_END;
    else if (key == L"PAGEUP" || key == L"PGUP")
        hk.vk = VK_PRIOR;
    else if (key == L"PAGEDOWN" || key == L"PGDN")
        hk.vk = VK_NEXT;
    else if (key.rfind(L"VK", 0) == 0 || (key.size() > 1 && key[0] == L'F')) {
        bool raw = key[0] == L'V';
        auto digits = key.substr(raw ? 2 : 1);
        if (digits.empty() || digits.size() > 3 || digits.find_first_not_of(L"0123456789") != std::wstring::npos)
            return false;
        int n = _wtoi(digits.c_str());
        if (n < 1 || n > (raw ? 254 : 24)) return false;
        hk.vk = raw ? n : VK_F1 + n - 1;
    } else if (key.size() == 1) {
        wchar_t c = key[0];
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9'))
            hk.vk = c;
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
    out = hk;
    return hk.vk != 0;
}
