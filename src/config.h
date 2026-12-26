#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "i18n.h"

enum class CaptureType {
    Region = 0,
    Fullscreen,
    ActiveWindow,
    Monitor,
    LastRegion,
    Window
};

enum AfterTask : uint32_t {
    TaskAnnotate      = 1u << 0,
    TaskClipboard     = 1u << 1,
    TaskSaveFile      = 1u << 2,
    TaskSaveDialog    = 1u << 3,
    TaskCopyPath      = 1u << 4,
    TaskExplorer      = 1u << 5,
    TaskPin           = 1u << 6,
    TaskPrint         = 1u << 7
};

constexpr uint32_t kDefaultTasks = TaskClipboard | TaskSaveFile;

struct HotkeyDef {
    UINT modifiers = 0; // MOD_ALT / MOD_CONTROL / MOD_SHIFT / MOD_WIN
    UINT vk = 0;
    bool empty() const { return vk == 0; }
};

constexpr int kHotkeyCount = 5;
enum HotkeySlot { HK_Region = 0, HK_Fullscreen, HK_ActiveWindow, HK_LastRegion, HK_MainWindow };

struct Config {
    Lang language = Lang::Auto;
    std::wstring save_folder;
    std::wstring filename_format = L"Screenshot-%y%mo%d-%h%mi%s";
    std::wstring image_format = L"png";
    uint32_t tasks = kDefaultTasks;
    int max_history = 200;
    bool show_balloon = true;
    bool start_hidden = false;
    HotkeyDef hotkeys[kHotkeyCount];
    RECT last_region{0, 0, 0, 0};
    bool has_last_region = false;
    int selected_monitor = 0;
};

Config default_config();
void load_config(Config& cfg, const std::wstring& path);
void save_config(const Config& cfg, const std::wstring& path);

std::wstring hotkey_to_string(const HotkeyDef& hk);
bool string_to_hotkey(const std::wstring& s, HotkeyDef& out);
HotkeyDef hotkey_from_control(DWORD hkm);
DWORD hotkey_to_control(const HotkeyDef& hk);
