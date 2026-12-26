#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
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

constexpr int kMaxShortcuts = 1000;
constexpr uint32_t kFileTasks = TaskSaveFile | TaskSaveDialog;
constexpr uint32_t kOutputTasks = TaskClipboard | TaskAnnotate | kFileTasks | TaskPin | TaskPrint;

struct Shortcut {
    HotkeyDef key;
    CaptureType type = CaptureType::Region;
    uint32_t tasks = TaskClipboard;
    bool enabled = true;
    bool ask_annotate = false;
    bool include_frame = true;
    int monitor = 0;
    std::wstring monitor_id = L"";
    std::wstring save_folder = L"%USERPROFILE%\\Pictures\\ScreenSnap";
    std::wstring filename_format = L"Screenshot-%y%mo%d-%h%mi%s";
    std::wstring image_format = L"png";

    void toggle_output(uint32_t bit);
    bool editor_only() const { return (tasks & kOutputTasks) == TaskAnnotate; }
};

struct RecordingConfig {
    HotkeyDef keys[4] = {{MOD_CONTROL | MOD_ALT, 'G'}, {MOD_CONTROL | MOD_ALT, 'R'},
                         {0, VK_F9}, {0, VK_F10}};
    int countdown = 3;
    bool cursor = true, hardware = true;
    bool reveal_file = true;
    int gif_fps = 10, gif_width = 1280;
    int mp4_fps = 30, mp4_width = 1920, mp4_height = 1080, bitrate = 6000;
    std::wstring folder = L"%USERPROFILE%\\Videos\\ScreenSnap";
    std::wstring filename = L"Recording-%y%mo%d-%h%mi%s";
    bool clicks = false, system_audio = false, microphone = false;
};

struct Config {
    RecordingConfig recording;
    Lang language = Lang::Auto;
    std::vector<Shortcut> shortcuts;
    HotkeyDef main_key{MOD_CONTROL | MOD_ALT, 'S'};
    int max_history = 200;
    bool show_balloon = true;
    bool start_hidden = false;
    RECT last_region{};
    bool has_last_region = false;
};

Config default_config();
void restore_shortcuts(Config& cfg);
void load_config(Config& cfg, const std::wstring& path);
bool save_config(const Config& cfg, const std::wstring& path);
std::wstring shortcut_summary(const Shortcut& shortcut);
const wchar_t* capture_name(CaptureType type);
std::wstring hotkey_to_string(const HotkeyDef& hk);
bool string_to_hotkey(const std::wstring& s, HotkeyDef& out);
