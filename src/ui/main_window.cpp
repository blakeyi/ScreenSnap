#include "main_window.h"
#include "recording/recording_ui.h"
#include <wtsapi32.h>
#include "shortcut_view.h"
#include <shlwapi.h>
#include "app.h"
#include "config.h"
#include "i18n.h"
#include "resource.h"
#include "util.h"
#include "history.h"
#include "capture/capture.h"
#include "hotkeys.h"
#include "tray.h"
#include <commctrl.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <memory>
#include <vector>
#include <algorithm>
#include <shlobj.h>

const wchar_t* const kMainWindowClass = L"ScreenSnap.MainWindow";

namespace {

using namespace shortcuts;
View view;

constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring startup_command() {
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
    if (!length || length >= _countof(path)) return {};
    return L"\"" + std::wstring(path) + L"\"";
}

LSTATUS read_startup(bool& enabled) {
    enabled = false;
    wchar_t value[1024];
    DWORD bytes = sizeof(value);
    auto result = RegGetValueW(HKEY_CURRENT_USER, runKey, L"ScreenSnap", RRF_RT_REG_SZ,
                               nullptr, value, &bytes);
    if (result == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (result != ERROR_SUCCESS) return result;
    auto command = startup_command();
    if (command.empty()) return ERROR_BAD_PATHNAME;
    enabled = _wcsicmp(value, command.c_str()) == 0;
    return ERROR_SUCCESS;
}

void load_startup() {
    read_startup(view.auto_start);
    view.saved_auto_start = view.auto_start;
}

bool set_auto_start(bool enable) {
    if (!enable) {
        bool current;
        if (read_startup(current) != ERROR_SUCCESS) return false;
        return !current || RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"ScreenSnap") == ERROR_SUCCESS;
    }
    auto command = startup_command();
    return !command.empty() && command.size() <= 260 &&
           RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"ScreenSnap", REG_SZ, command.c_str(),
                           (DWORD)((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

struct Control {
    HWND handle;
    int x, y, w, h;
};
std::vector<Control> controls;

int px(int n) {
    return view.px(n);
}
HWND child(HWND hwnd, int id) {
    return GetDlgItem(hwnd, id);
}
int selection(HWND hwnd, int id) {
    return (int)SendDlgItemMessageW(hwnd, id, CB_GETCURSEL, 0, 0);
}
void select_item(HWND hwnd, int id, int index) {
    SendDlgItemMessageW(hwnd, id, CB_SETCURSEL, index, 0);
}
void combo_item(HWND hwnd, int id, const std::wstring& name) {
    SendDlgItemMessageW(hwnd, id, CB_ADDSTRING, 0, (LPARAM)name.c_str());
}

void layout_main(HWND hwnd, UINT dpi, const RECT* suggested = nullptr) {
    RECT pos{};
    GetWindowRect(hwnd, &pos);
    if (suggested) pos = *suggested;
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromRect(&pos, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT area = monitor.rcWork, frame{};
    AdjustWindowRectExForDpi(&frame, GetWindowLongW(hwnd, GWL_STYLE), FALSE, 0, dpi);
    int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    int scale = std::min({(int)dpi, (int)(area.right - area.left - fw) * 96 / width,
                          (int)(area.bottom - area.top - fh) * 96 / height});
    view.fonts(std::max(1, scale));
    int w = px(width) + fw, h = px(height) + fh;
    int x = std::max(area.left, std::min(pos.left, area.right - w));
    int y = std::max(area.top, std::min(pos.top, area.bottom - h));
    SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    for (const auto& c : controls) {
        SendMessageW(c.handle, WM_SETFONT, (WPARAM)view.regular, FALSE);
        int id = GetDlgCtrlID(c.handle);
        if (id == IDC_RULES) SendMessageW(c.handle, LB_SETITEMHEIGHT, 0, px(rowHeight));
        if (c.h > 100 && id != IDC_RULES) {
            SendMessageW(c.handle, CB_SETITEMHEIGHT, 0, px(27));
            SendMessageW(c.handle, CB_SETITEMHEIGHT, (WPARAM)-1, px(37) - 6);
        }
        MoveWindow(c.handle, px(c.x), px(c.y), px(c.w), px(c.h), FALSE);
    }
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

} // namespace

std::wstring browse_folder(HWND owner, const std::wstring& initial) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return L"";
    std::wstring result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(tr(S::FolderDialogTitle));
    IShellItem* folder = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dlg->SetFolder(folder);
        folder->Release();
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

namespace {
void feedback(HWND hwnd, const std::wstring& label, bool warning = false) {
    view.feedback = label;
    view.warning = warning;
    InvalidateRect(hwnd, nullptr, FALSE);
    KillTimer(hwnd, 1);
    if (!warning && !label.empty()) SetTimer(hwnd, 1, 2300, nullptr);
}

void changed(HWND hwnd) {
    view.dirty = true;
    feedback(hwnd, L"");
    InvalidateRect(child(hwnd, IDC_RULES), nullptr, FALSE);
    ShowWindow(child(hwnd, IDC_REVERT), SW_SHOWNA);
}

std::wstring key_name(HotkeyDef key) {
    if (key.empty()) return tr(S::Unbound);
    auto name = hotkey_to_string(key);
    auto pos = name.find(L"PrintScreen");
    if (pos != std::wstring::npos) name.replace(pos, 11, L"PrtSc");
    for (size_t i = 0; (i = name.find(L'+', i)) != std::wstring::npos; i += 3)
        name.replace(i, 1, L" + ");
    return name;
}

void stop_recording() {
    HWND field = view.recording;
    view.recording = nullptr;
    if (field) InvalidateRect(field, nullptr, FALSE);
}

void set_key(HWND field, HotkeyDef key) {
    const int id = GetDlgCtrlID(field);
    if (id == IDC_MAIN_KEY)
        view.draft.main_key = key;
    else if (id == IDC_REC_PAUSE_KEY || id == IDC_REC_STOP_KEY)
        view.draft.recording.keys[id == IDC_REC_PAUSE_KEY ? 2 : 3] = key;
    else if (view.recording_index() >= 0)
        view.draft.recording.keys[view.recording_index()] = key;
    else if (auto* r = view.current())
        r->key = key;
    SetWindowTextW(field, key_name(key).c_str());
    stop_recording();
    changed(GetParent(field));
}

LRESULT CALLBACK key_proc(HWND field, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (view.recording == field) {
        if (msg == WM_KILLFOCUS) stop_recording();
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN ||
            ((msg == WM_KEYUP || msg == WM_SYSKEYUP) && wp == VK_SNAPSHOT)) {
            if (wp == VK_ESCAPE) {
                stop_recording();
                return 0;
            }
            if (wp == VK_CONTROL || wp == VK_MENU || wp == VK_SHIFT || wp == VK_LWIN || wp == VK_RWIN ||
                wp == VK_PROCESSKEY)
                return 0;
            UINT mods = 0;
            if (GetKeyState(VK_CONTROL) < 0) mods |= MOD_CONTROL;
            if (GetKeyState(VK_MENU) < 0) mods |= MOD_ALT;
            if (GetKeyState(VK_SHIFT) < 0) mods |= MOD_SHIFT;
            if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= MOD_WIN;
            set_key(field, wp == VK_BACK && !mods ? HotkeyDef{} : HotkeyDef{mods, (UINT)wp});
            return 0;
        }
    }
    return DefSubclassProc(field, msg, wp, lp);
}

// Keep native keyboard navigation and the system drop-down list.
LRESULT CALLBACK combo_proc(HWND field, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(field, &ps);
        view.draw_combo(field, dc);
        EndPaint(field, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
    case WM_PRINT:
        view.draw_combo(field, (HDC)wp);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case CB_SETCURSEL:
    case WM_MOUSELEAVE: {
        auto result = DefSubclassProc(field, msg, wp, lp);
        InvalidateRect(field, nullptr, FALSE);
        return result;
    }
    }
    return DefSubclassProc(field, msg, wp, lp);
}

void create_controls(HWND hwnd) {
    auto make = [&](int id, const wchar_t* cls, DWORD style, int x, int y, int w, int h) {
        HWND c = CreateWindowExW(0, cls, L"", WS_CHILD | WS_TABSTOP | style, x, y, w, h, hwnd, (HMENU)(INT_PTR)id,
                                 GetModuleHandleW(nullptr), nullptr);
        controls.push_back({c, x, y, w, h});
        return c;
    };
    auto button = [&](int id, int x, int y, int w, int h) { return make(id, L"BUTTON", BS_OWNERDRAW, x, y, w, h); };
    auto combo = [&](int id, int x, int y, int w) {
        auto field = make(id, L"COMBOBOX", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, x,
                          y, w, 260);
        SetWindowSubclass(field, combo_proc, 1, 0);
        return field;
    };
    auto check = [&](int id, int x, int y, int w) { return make(id, L"BUTTON", BS_AUTOCHECKBOX, x, y, w, 26); };
    button(IDC_ADD, 267, 16, 63, 33);
    make(IDC_RULES, L"LISTBOX", LBS_OWNERDRAWFIXED | LBS_NODATA | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL,
         12, 64, 318, 474);
    button(IDC_BTN_HISTORY, 20, 560, 146, 36);
    button(IDC_SETTINGS, 174, 560, 150, 36);
    button(IDC_ENABLED, 838, 17, 116, 32);
    SetWindowSubclass(button(IDC_RULE_KEY, 368, 100, 284, 37), key_proc, 1, 0);
    combo(IDC_MODE, 670, 100, 284);
    check(IDC_ASK_ANNOTATE, 368, 156, 286);
    combo(IDC_MONITOR_COMBO, 670, 151, 284);
    check(IDC_INCLUDE_FRAME, 670, 156, 284);
    for (int i = 0; i < outputCount; ++i)
        button(IDC_TASK_FIRST + i, 368 + i % 3 * 199, 254 + i / 3 * 52, 188, 43);
    auto edit = [&](int id, int x, int y, int w) {
        HWND c = make(id, L"EDIT", ES_AUTOHSCROLL, x + 10, y + 6, w - 20, 22);
        SendMessageW(c, EM_SETLIMITTEXT, 2047, 0);
    };
    edit(IDC_SAVE_EDIT, 459, 414, 443);
    button(IDC_BROWSE_BTN, 912, 412, 42, 37);
    edit(IDC_FMT_EDIT, 459, 462, 381);
    combo(IDC_FORMAT_COMBO, 851, 461, 103);
    for (auto name : {L"PNG", L"JPG", L"BMP"})
        combo_item(hwnd, IDC_FORMAT_COMBO, name);
    check(IDC_COPY_PATH, 459, 508, 178);
    check(IDC_EXPLORE, 648, 508, 306);
    button(IDC_REMOVE, 366, 566, 75, 34);
    button(IDC_RUN, 577, 566, 121, 34);
    button(IDC_DUPLICATE, 706, 566, 147, 34);
    button(IDC_REVERT, 444, 566, 130, 34);
    button(IDC_HK_APPLY, 862, 565, 92, 36);

    combo(IDC_LANG_COMBO, 560, 77, 300);
    SetWindowSubclass(button(IDC_MAIN_KEY, 560, 137, 200, 37), key_proc, 1, 0);
    check(IDC_AUTOSTART, 368, 252, 270);
    check(IDC_START_HIDDEN, 650, 252, 304);
    check(IDC_LBL_BALLOON, 368, 297, 500);
    button(IDC_BTN_EXIT, 367, 509, 144, 30);
    button(IDC_SHORTCUT_DEFAULTS, 368, 359, 210, 37);
    SetWindowSubclass(button(IDC_REC_PAUSE_KEY, 368, 276, 284, 37), key_proc, 1, 0);
    SetWindowSubclass(button(IDC_REC_STOP_KEY, 670, 276, 284, 37), key_proc, 1, 0);
    button(IDC_REC_OPTIONS, 786, 384, 168, 35);
}

void update_visibility(HWND hwnd) {
    auto* r = view.current();
    bool editing = !view.settings && r;
    bool media = !view.settings && view.recording_index() >= 0;
    bool files = editing && (r->tasks & kFileTasks);
    for (auto& c : controls) {
        int id = GetDlgCtrlID(c.handle);
        bool show = editing;
        switch (id) {
        case IDC_ADD:
        case IDC_RULES:
        case IDC_BTN_HISTORY:
        case IDC_SETTINGS:
        case IDC_HK_APPLY:
            show = true;
            break;
        case IDC_RULE_KEY:
        case IDC_RUN:
            show = editing || media;
            break;
        case IDC_REC_PAUSE_KEY:
        case IDC_REC_STOP_KEY:
        case IDC_REC_OPTIONS:
            show = media;
            break;
        case IDC_REVERT:
            show = view.dirty;
            break;
        case IDC_SAVE_EDIT:
        case IDC_FMT_EDIT:
        case IDC_FORMAT_COMBO:
        case IDC_BROWSE_BTN:
        case IDC_COPY_PATH:
        case IDC_EXPLORE:
            show = files;
            break;
        case IDC_ASK_ANNOTATE:
            show = editing && (r->tasks & TaskAnnotate) && !r->editor_only();
            break;
        case IDC_INCLUDE_FRAME:
            show = editing && (r->type == CaptureType::ActiveWindow || r->type == CaptureType::Window);
            break;
        case IDC_MONITOR_COMBO:
            show = editing && r->type == CaptureType::Monitor;
            break;
        case IDC_LANG_COMBO:
        case IDC_LBL_BALLOON:
        case IDC_AUTOSTART:
        case IDC_START_HIDDEN:
        case IDC_MAIN_KEY:
        case IDC_BTN_EXIT:
        case IDC_SHORTCUT_DEFAULTS:
            show = view.settings;
            break;
        }
        ShowWindow(c.handle, show ? SW_SHOWNA : SW_HIDE);
    }
    bool canAdd = view.draft.shortcuts.size() < kMaxShortcuts;
    EnableWindow(child(hwnd, IDC_ADD), canAdd);
    EnableWindow(child(hwnd, IDC_DUPLICATE), canAdd);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void resolve_monitor_numbers(Config& cfg, const std::vector<MonitorInfo>& monitors) {
    for (auto& rule : cfg.shortcuts) {
        if (rule.type != CaptureType::Monitor) continue;
        int index = monitor_index(monitors,rule.monitor_id);
        if (index >= 0) rule.monitor = index;
    }
}

void refresh_monitors(HWND hwnd) {
    auto* r = view.current();
    HWND combo = child(hwnd, IDC_MONITOR_COMBO);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    auto monitors = enum_monitors();
    for (size_t i = 0; i < monitors.size(); ++i) {
        auto m = monitors[i].rect;
        std::wstring label = trs(S::MonitorPrefix) + std::to_wstring(i + 1) + L" · " +
                             std::to_wstring(m.right - m.left) + L"×" + std::to_wstring(m.bottom - m.top);
        combo_item(hwnd, IDC_MONITOR_COMBO, label);
    }
    if (r) select_item(hwnd, IDC_MONITOR_COMBO, monitor_index(monitors,r->monitor_id));
}

void sync(HWND hwnd) {
    view.syncing = true;
    stop_recording();
    HWND list = child(hwnd, IDC_RULES);
    if ((int)SendMessageW(list, LB_GETCOUNT, 0, 0) != view.row_count())
        SendMessageW(list, LB_SETCOUNT, view.row_count(), 0);
    SendMessageW(list, LB_SETCURSEL, view.settings ? -1 : view.selected, 0);
    SetDlgItemTextW(hwnd, IDC_SETTINGS, tr(view.settings ? S::Back : S::SettingsGroup));
    if (auto* r = view.current()) {
        SetDlgItemTextW(hwnd, IDC_RULE_KEY, key_name(r->key).c_str());
        SetDlgItemTextW(hwnd, IDC_ENABLED, tr(r->enabled ? S::Enabled : S::Disabled));
        select_item(hwnd, IDC_MODE, (int)r->type);
        CheckDlgButton(hwnd, IDC_ASK_ANNOTATE, r->ask_annotate);
        CheckDlgButton(hwnd, IDC_COPY_PATH, (r->tasks & TaskCopyPath) != 0);
        CheckDlgButton(hwnd, IDC_INCLUDE_FRAME, r->include_frame);
        CheckDlgButton(hwnd, IDC_EXPLORE, (r->tasks & TaskExplorer) != 0);
        SetDlgItemTextW(hwnd, IDC_SAVE_EDIT, r->save_folder.c_str());
        SetDlgItemTextW(hwnd, IDC_FMT_EDIT, r->filename_format.c_str());
        select_item(hwnd, IDC_FORMAT_COMBO, r->image_format == L"jpg" ? 1 : r->image_format == L"bmp" ? 2 : 0);
        refresh_monitors(hwnd);
    }
    int media = view.recording_index();
    if (media >= 0) {
        const auto& keys = view.draft.recording.keys;
        SetDlgItemTextW(hwnd, IDC_RULE_KEY, key_name(keys[media]).c_str());
        SetDlgItemTextW(hwnd, IDC_REC_PAUSE_KEY, key_name(keys[2]).c_str());
        SetDlgItemTextW(hwnd, IDC_REC_STOP_KEY, key_name(keys[3]).c_str());
    }
    SetDlgItemTextW(hwnd, IDC_RUN, media < 0 ? tr(S::Run) :
        (media == 0 ? (i18n_is_zh() ? L"录制 GIF" : L"Record GIF") : (i18n_is_zh() ? L"录制 MP4" : L"Record MP4")));
    SetDlgItemTextW(hwnd, IDC_MAIN_KEY, key_name(view.draft.main_key).c_str());
    CheckDlgButton(hwnd, IDC_LBL_BALLOON, view.draft.show_balloon);
    CheckDlgButton(hwnd, IDC_START_HIDDEN, view.draft.start_hidden);
    CheckDlgButton(hwnd, IDC_AUTOSTART, view.auto_start);
    select_item(hwnd, IDC_LANG_COMBO, (int)g_app.cfg.language);
    update_visibility(hwnd);
    view.syncing = false;
}

void show_rule(HWND hwnd, int index) {
    view.selected = index;
    view.settings = false;
    feedback(hwnd, L"");
    sync(hwnd);
}

void add_rule(HWND hwnd, bool copy) {
    auto& rules = view.draft.shortcuts;
    if (rules.size() >= kMaxShortcuts) return;
    Shortcut r = copy && view.current() ? *view.current() : Shortcut{};
    r.key = {};
    r.enabled = true;
    int at = copy ? view.selected + 1 : (int)rules.size();
    rules.insert(rules.begin() + at, std::move(r));
    changed(hwnd);
    show_rule(hwnd, at);
    SetFocus(child(hwnd, IDC_RULE_KEY));
    view.recording = child(hwnd, IDC_RULE_KEY);
}

bool validate(HWND hwnd, Config& cfg) {
    for (int i = 0; i < (int)cfg.shortcuts.size(); ++i) {
        auto& r = cfg.shortcuts[i];
        if (!r.enabled || r.key.empty() || (r.tasks & kOutputTasks)) continue;
        auto prompt = key_name(r.key) + L"\n\n" + tr(S::DisableEmptyRule);
        if (MessageBoxW(hwnd, prompt.c_str(), tr(S::AppTitle),
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            show_rule(hwnd, i);
            feedback(hwnd, tr(S::MissingOutput), true);
            return false;
        }
        r.enabled = false;
    }
    int conflict = duplicate_key(cfg);
    int rec = recording_conflict(cfg);
    if (rec >= 0) {
        int media = rec < 2 ? rec : std::max(0, view.recording_index());
        show_rule(hwnd, (int)cfg.shortcuts.size() + media);
        SetFocus(child(hwnd, rec < 2 ? IDC_RULE_KEY : (rec == 2 ? IDC_REC_PAUSE_KEY : IDC_REC_STOP_KEY)));
        feedback(hwnd, hotkey_to_string(cfg.recording.keys[rec]) + L"  " + tr(S::DuplicateKey), true);
        return false;
    }
    for (int i = 0; i < (int)cfg.shortcuts.size(); ++i) {
        auto& r = cfg.shortcuts[i];
        if (!r.enabled) continue;
        S message = S::Count;
        if (r.key.empty() || !(r.tasks & kOutputTasks))
            message = S::InvalidRule;
        else if (conflict == i + 1)
            message = S::DuplicateKey;
        else if ((r.tasks & kFileTasks) && (trim_copy(r.save_folder).empty() ||
                                            PathIsRelativeW(expand_env(trim_copy(r.save_folder)).c_str()) ||
                                            trim_copy(r.filename_format).empty()))
            message = S::BadFolder;
        else if (r.type == CaptureType::Monitor && monitor_index(enum_monitors(),r.monitor_id) < 0)
            message = S::MonitorMissing;
        if (message != S::Count) {
            show_rule(hwnd, i);
            feedback(hwnd, tr(message), true);
            return false;
        }
    }
    return true;
}

bool save(HWND hwnd) {
    stop_recording();
    // Keep the draft intact if validation is cancelled or writing the file fails.
    Config cfg = view.draft;
    if (!validate(hwnd, cfg)) return false;
    for (auto& r : cfg.shortcuts) {
        r.save_folder = trim_copy(r.save_folder);
        r.filename_format = trim_copy(r.filename_format);
    }
    cfg.language = g_app.cfg.language;
    cfg.last_region = g_app.cfg.last_region;
    cfg.has_last_region = g_app.cfg.has_last_region;
    if (!save_config(cfg, g_app.ini_path)) {
        feedback(hwnd, tr(S::ConfigError), true);
        return false;
    }
    view.draft = g_app.cfg = cfg;
    app_apply_hotkeys();
    if (view.auto_start != view.saved_auto_start && !set_auto_start(view.auto_start)) {
        feedback(hwnd, tr(S::AutoStartError), true);
        return false;
    }
    view.saved_auto_start = view.auto_start;
    view.dirty = false;
    sync(hwnd);
    std::wstring msg;
    for (int id : g_app.failed_keys) {
        auto key = key_for_id(cfg, id);
        msg += L"  " + key_name(key);
    }
    feedback(hwnd, msg.empty() ? trs(S::Saved) : trs(S::Conflict) + msg, !msg.empty());
    return true;
}

void exit_app(HWND hwnd) {
    if (recording::request_exit()) return;
    if (view.dirty) {
        if (!IsWindowVisible(hwnd)) app_show_main_window();
        int answer = MessageBoxW(hwnd, tr(S::Unsaved), tr(S::AppTitle), MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDCANCEL || (answer == IDYES && !save(hwnd))) return;
    }
    app_exit();
}

void run_rule(HWND hwnd) {
    if (view.recording_index() >= 0) {
        recording::control(IDM_REC_GIF + view.recording_index());
        return;
    }
    if (!view.current()) return;
    auto r = *view.current();
    if (!(r.tasks & kOutputTasks)) {
        feedback(hwnd, tr(S::InvalidRule), true);
        return;
    }
    r.save_folder = trim_copy(r.save_folder);
    r.filename_format = trim_copy(r.filename_format);
    if ((r.tasks & kFileTasks) && (r.save_folder.empty() || r.filename_format.empty() ||
                                   PathIsRelativeW(expand_env(r.save_folder).c_str()))) {
        feedback(hwnd, tr(S::BadFolder), true);
        return;
    }
    app_start_capture(std::move(r));
}

void command(HWND hwnd, int id, int code) {
    if (view.syncing) return;
    if (recording::control(id)) return;
    if (id == IDC_REC_OPTIONS) {
        recording::settings(hwnd, view.draft);
        sync(hwnd);
        return;
    }
    if (id >= IDM_RUN_FIRST && id < IDM_RUN_FIRST + kMaxShortcuts) {
        if (auto* r = shortcut_for_id(g_app.cfg, id - IDM_RUN_FIRST + 1)) app_start_capture(*r);
        return;
    }
    auto* r = view.current();
    switch (id) {
    case IDM_LANG_AUTO:
    case IDM_LANG_ZH:
    case IDM_LANG_EN:
        app_set_language((Lang)(id - IDM_LANG_AUTO));
        return;
    case IDM_TRAY_HISTORY:
    case IDC_BTN_HISTORY:
        app_open_history();
        return;
    case IDM_TRAY_MAIN:
        app_show_main_window();
        return;
    case IDM_TRAY_EXIT:
    case IDC_BTN_EXIT:
        exit_app(hwnd);
        return;
    case IDC_RULES:
        if (code == LBN_SELCHANGE) {
            int index = (int)SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCURSEL, 0, 0);
            if (index >= 0) show_rule(hwnd, index);
        } else if (code == LBN_DBLCLK)
            run_rule(hwnd);
        return;
    case IDC_SETTINGS:
        view.settings = !view.settings;
        feedback(hwnd, L"");
        sync(hwnd);
        return;
    case IDC_SHORTCUT_DEFAULTS: {
        restore_shortcuts(view.draft);
        changed(hwnd);
        show_rule(hwnd, 0);
        feedback(hwnd, i18n_is_zh() ? L"已载入常用方案，保存后替换原快捷键。" :
                                      L"Preset loaded. Save to replace existing shortcuts.");
        return;
    }
    case IDC_ADD:
    case IDC_DUPLICATE:
        if (id == IDC_DUPLICATE && !r) return;
        add_rule(hwnd, id == IDC_DUPLICATE);
        return;
    case IDC_HK_APPLY:
        save(hwnd);
        return;
    case IDC_REVERT:
        if (view.recording_index() >= 0)
            view.selected = (int)g_app.cfg.shortcuts.size() + view.recording_index();
        else
            view.selected = std::clamp(view.selected, 0, std::max(0, (int)g_app.cfg.shortcuts.size() - 1));
        view.draft = g_app.cfg;
        load_startup();
        view.dirty = false;
        feedback(hwnd, L"");
        sync(hwnd);
        return;
    case IDC_MAIN_KEY:
    case IDC_REC_PAUSE_KEY:
    case IDC_REC_STOP_KEY:
    case IDC_RULE_KEY:
        if (code == BN_CLICKED) {
            view.recording = child(hwnd, id);
            SetFocus(view.recording);
            InvalidateRect(view.recording, nullptr, FALSE);
        }
        return;
    case IDC_LANG_COMBO:
        if (code == CBN_SELCHANGE) app_set_language((Lang)selection(hwnd, id));
        return;
    case IDC_AUTOSTART:
        view.auto_start = IsDlgButtonChecked(hwnd, id) == BST_CHECKED;
        changed(hwnd);
        return;
    case IDC_LBL_BALLOON:
    case IDC_START_HIDDEN:
        (id == IDC_LBL_BALLOON ? view.draft.show_balloon : view.draft.start_hidden) =
            IsDlgButtonChecked(hwnd, id) == BST_CHECKED;
        changed(hwnd);
        return;
    case IDC_RUN:
        run_rule(hwnd);
        return;
    }
    if (!r) return;
    if (id >= IDC_TASK_FIRST && id < IDC_TASK_FIRST + outputCount) {
        r->toggle_output(outputs[id - IDC_TASK_FIRST].task);
        CheckDlgButton(hwnd, IDC_ASK_ANNOTATE, r->ask_annotate);
        CheckDlgButton(hwnd, IDC_COPY_PATH, (r->tasks & TaskCopyPath) != 0);
        CheckDlgButton(hwnd, IDC_EXPLORE, (r->tasks & TaskExplorer) != 0);
    } else
        switch (id) {
        case IDC_REMOVE:
            view.draft.shortcuts.erase(view.draft.shortcuts.begin() + view.selected);
            changed(hwnd);
            show_rule(hwnd, std::clamp(view.selected, 0, std::max(0, (int)view.draft.shortcuts.size() - 1)));
            return;
        case IDC_ENABLED:
            r->enabled = !r->enabled;
            SetDlgItemTextW(hwnd, id, tr(r->enabled ? S::Enabled : S::Disabled));
            break;
        case IDC_ASK_ANNOTATE:
            r->ask_annotate = IsDlgButtonChecked(hwnd, id) == BST_CHECKED;
            break;
        case IDC_MODE:
        case IDC_MONITOR_COMBO:
        case IDC_FORMAT_COMBO: {
            if (code == CBN_CLOSEUP) InvalidateRect(child(hwnd, id), nullptr, FALSE);
            if (code != CBN_SELCHANGE) return;
            int sel = selection(hwnd, id);
            if (sel < 0) return;
            if (id == IDC_MODE) {
                r->type = (CaptureType)sel;
                if (r->type == CaptureType::Monitor && r->monitor_id.empty()) {
                    auto list = enum_monitors();
                    if (!list.empty()) {
                        r->monitor = 0;
                        r->monitor_id = list[0].device_id;
                        refresh_monitors(hwnd);
                    }
                }
            }
            if (id == IDC_MONITOR_COMBO) {
                auto list = enum_monitors();
                if (sel >= (int)list.size()) { refresh_monitors(hwnd); return; }
                r->monitor = sel;
                r->monitor_id = list[sel].device_id;
            }
            if (id == IDC_FORMAT_COMBO) r->image_format = sel == 1 ? L"jpg" : sel == 2 ? L"bmp" : L"png";
            break;
        }
        case IDC_COPY_PATH:
            r->toggle_output(TaskCopyPath);
            break;
        case IDC_EXPLORE:
            r->toggle_output(TaskExplorer);
            break;
        case IDC_INCLUDE_FRAME:
            r->include_frame = IsDlgButtonChecked(hwnd, id) == BST_CHECKED;
            break;
        case IDC_SAVE_EDIT:
        case IDC_FMT_EDIT: {
            if (code != EN_CHANGE) return;
            wchar_t value[2048]{};
            GetDlgItemTextW(hwnd, id, value, _countof(value));
            (id == IDC_SAVE_EDIT ? r->save_folder : r->filename_format) = value;
            changed(hwnd);
            return;
        }
        case IDC_BROWSE_BTN: {
            auto dir = browse_folder(hwnd, expand_env(r->save_folder));
            if (!dir.empty()) SetDlgItemTextW(hwnd, IDC_SAVE_EDIT, dir.c_str());
            return;
        }
        default:
            return;
        }
    changed(hwnd);
    update_visibility(hwnd);
}

LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == taskbarCreated && taskbarCreated) {
        g_app.tray_added = false;
        tray_add(hwnd);
        recording::check_controls();
        return 0;
    }
    switch (msg) {
    case WM_CREATE:
        resolve_monitor_numbers(g_app.cfg,enum_monitors());
        view.draft = g_app.cfg;
        load_startup();
        view.selected = 0;
        create_controls(hwnd);
        layout_main(hwnd, GetDpiForWindow(hwnd));
        main_window_refresh_texts(hwnd);
        return 0;
    case WM_DPICHANGED:
        layout_main(hwnd, HIWORD(wp), reinterpret_cast<RECT*>(lp));
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK || wp == WTS_REMOTE_DISCONNECT ||
            wp == WTS_CONSOLE_DISCONNECT) recording::interrupt();
        return 0;
    case WM_ENDSESSION:
        if (wp) recording::shutdown();
        return 0;
    case WM_DISPLAYCHANGE:
        recording::interrupt();
        resolve_monitor_numbers(g_app.cfg,enum_monitors());
        resolve_monitor_numbers(view.draft,enum_monitors());
        refresh_monitors(hwnd);
        layout_main(hwnd, GetDpiForWindow(hwnd));
        return 0;
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = px(wp == IDC_RULES ? rowHeight : 27);
        return TRUE;
    case WM_DRAWITEM: {
        auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (item.CtlType == ODT_COMBOBOX && (item.itemState & ODS_COMBOBOXEDIT))
            view.draw_combo(item.hwndItem, item.hDC);
        else
            view.draw_item(item);
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLORLISTBOX:
        if ((HWND)lp == child(hwnd, IDC_RULES)) {
            SetBkColor((HDC)wp, sidebar);
            return (LRESULT)view.background;
        }
        break;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, RGB(255, 255, 255));
        return (LRESULT)GetStockObject(WHITE_BRUSH);
    case WM_PRINTCLIENT:
        view.paint((HDC)wp);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        view.paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) feedback(hwnd, L"");
        return 0;
    case WM_COMMAND:
        if (!g_app.capture_busy) command(hwnd, LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_HOTKEY: {
        if (g_app.capture_busy || !IsWindowEnabled(hwnd)) return 0;
        if (view.recording && wp >= kRecordKeyId && wp < kRecordKeyId+2) {
            set_key(view.recording, key_for_id(g_app.cfg, (int)wp));
            return 0;
        }
        if (recording::handle_key((int)wp,lp)) return 0;
        bool main = wp == kMainKeyId;
        auto* rule = shortcut_for_id(g_app.cfg, (int)wp);
        if (!main && !rule) return 0;
        HotkeyDef expected = main ? g_app.cfg.main_key : rule->key;
        if (expected.vk != HIWORD(lp) || expected.modifiers != (LOWORD(lp) & 15)) return 0;
        if (view.recording)
            set_key(view.recording, expected);
        else if (main)
            app_show_main_window();
        else
            app_start_capture(*rule);
        return 0;
    }
    case WM_APP_TRAY:
        if (g_app.capture_busy || !IsWindowEnabled(hwnd)) return 0;
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONUP:
            app_show_main_window();
            break;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            tray_show_menu(hwnd);
            break;
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) stop_recording();
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_MINIMIZE && g_app.tray_added) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;
    case WM_CLOSE:
        stop_recording();
        if (g_app.tray_added)
            ShowWindow(hwnd, SW_HIDE);
        else
            exit_app(hwnd);
        return 0;
    case WM_DESTROY:
        hotkeys_release(hwnd);
        view.release();
        controls.clear();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

bool main_window_create(HINSTANCE inst) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = main_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APPICON));
    wc.hIconSm = g_app.hIcon;
    wc.lpszClassName = kMainWindowClass;
    if (!RegisterClassExW(&wc)) return false;
    g_app.main_hwnd = CreateWindowExW(0, kMainWindowClass, tr(S::AppTitle),
                                      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                                      CW_USEDEFAULT, CW_USEDEFAULT, width, height, nullptr, nullptr, inst, nullptr);
    return g_app.main_hwnd != nullptr;
}

void main_window_refresh_texts(HWND hwnd) {
    if (!hwnd) return;
    SetWindowTextW(hwnd, tr(S::AppTitle));
    SetDlgItemTextW(hwnd, IDC_ADD, (L"＋ " + trs(S::Add)).c_str());
    SetDlgItemTextW(hwnd, IDC_REC_OPTIONS, i18n_is_zh() ? L"录制设置" : L"Recording settings");
    SetDlgItemTextW(hwnd, IDC_SHORTCUT_DEFAULTS, i18n_is_zh() ? L"恢复常用快捷键方案" : L"Restore default shortcuts");
    const struct {
        int id;
        S label;
    } labels[] = {{IDC_BTN_HISTORY, S::BtnHistory},
                  {IDC_HK_APPLY, S::Save},
                  {IDC_REMOVE, S::Remove},
                  {IDC_DUPLICATE, S::Duplicate},
                  {IDC_ASK_ANNOTATE, S::AskAnnotate},
                  {IDC_COPY_PATH, S::TaskCopyPath},
                  {IDC_EXPLORE, S::TaskExplorer},
                  {IDC_BROWSE_BTN, S::BtnBrowse},
                  {IDC_REVERT, S::Revert},
                  {IDC_RUN, S::Run},
                  {IDC_BTN_EXIT, S::BtnExit},
                  {IDC_INCLUDE_FRAME, S::Frame},
                  {IDC_LBL_BALLOON, S::LblShowBalloon},
                  {IDC_AUTOSTART, S::AutoStart},
                  {IDC_START_HIDDEN, S::StartHidden}};
    for (auto item : labels)
        SetDlgItemTextW(hwnd, item.id, tr(item.label));
    for (int i = 0; i < outputCount; ++i)
        SetDlgItemTextW(hwnd, IDC_TASK_FIRST + i, tr(outputs[i].label));
    for (int id : {IDC_MODE, IDC_LANG_COMBO})
        SendDlgItemMessageW(hwnd, id, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 6; ++i)
        combo_item(hwnd, IDC_MODE, capture_name((CaptureType)i));
    for (S id : {S::LangAuto, S::LangZh, S::LangEn})
        combo_item(hwnd, IDC_LANG_COMBO, tr(id));
    sync(hwnd);
}
