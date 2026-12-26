#include "recording_ui.h"
#include "recorder.h"
#include "app.h"
#include "ui/hotkeys.h"
#include "history.h"
#include "ui/tray.h"
#include "capture/region_overlay.h"
#include "capture/capture.h"
#include "util.h"
#include <commctrl.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <wtsapi32.h>
#include <algorithm>

std::wstring browse_folder(HWND owner, const std::wstring& initial);

namespace recording {
namespace {
LPCWSTR label(LPCWSTR zh, LPCWSTR en) {
    return i18n_is_zh() ? zh : en;
}
LPCWSTR title() {
    return label(L"屏幕录制", L"Screen recording");
}
LPCWSTR pointer_label() {
    return label(L"录制鼠标指针", L"Record mouse pointer");
}
void warning(HWND owner, const std::wstring& text) {
    MessageBoxW(owner, text.c_str(), title(), MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}
std::wstring field(HWND hwnd, int id) {
    wchar_t buf[2048]{};
    GetDlgItemTextW(hwnd, id, buf, _countof(buf));
    return trim_copy(buf);
}
void set(HWND hwnd, int id, const std::wstring& value) {
    SetDlgItemTextW(hwnd, id, value.c_str());
}

void add_choice(HWND hwnd, int id, const std::wstring& name, int value, int selected) {
    auto index = SendDlgItemMessageW(hwnd, id, CB_ADDSTRING, 0, (LPARAM)name.c_str());
    SendDlgItemMessageW(hwnd, id, CB_SETITEMDATA, index, value);
    if (selected == value)
        SendDlgItemMessageW(hwnd, id, CB_SETCURSEL, index, 0);
}
int choice(HWND hwnd, int id) {
    auto index = SendDlgItemMessageW(hwnd, id, CB_GETCURSEL, 0, 0);
    return (int)SendDlgItemMessageW(hwnd, id, CB_GETITEMDATA, index, 0);
}
void init_settings(HWND hwnd, const RecordingConfig& r) {
    SetWindowTextW(hwnd, label(L"录制设置", L"Recording settings"));
    const wchar_t* labels[] = {label(L"区域录制 · 无声", L"Region recording · No audio"),
                               label(L"倒计时", L"Countdown"), tr(S::LblSaveFolder), tr(S::Filename)};
    for (int i = 0; i < (int)_countof(labels); ++i)
        set(hwnd, IDC_REC_LABEL + i, labels[i]);
    set(hwnd, IDC_REC_CURSOR, pointer_label());
    set(hwnd, IDC_REC_REVEAL, label(L"保存后打开文件夹并选中录制文件", L"Show saved recordings in File Explorer"));
    CheckDlgButton(hwnd, IDC_REC_REVEAL, r.reveal_file);
    set(hwnd, IDOK, tr(S::Save));
    set(hwnd, IDCANCEL, tr(S::EdCancel));
    CheckDlgButton(hwnd, IDC_REC_CURSOR, r.cursor);
    CheckDlgButton(hwnd, IDC_REC_HW, r.hardware);
    for (int i : {5, 10, 15, 20})
        add_choice(hwnd, IDC_REC_GFPS, std::to_wstring(i) + L" fps", i, r.gif_fps);
    for (int i : {15, 30, 60})
        add_choice(hwnd, IDC_REC_MFPS, std::to_wstring(i) + L" fps", i, r.mp4_fps);
    for (int i = 0; i <= 10; ++i)
        add_choice(hwnd, IDC_REC_DELAY, std::to_wstring(i) + L" s", i, r.countdown);
    for (int i : {640, 960, 1280, 1920, 8192})
        add_choice(hwnd, IDC_REC_WIDTH,
                   i == 8192 ? label(L"原尺寸", L"Original")
                             : label(L"最大宽度 ", L"Max width ") + std::to_wstring(i),
                   i, r.gif_width);
    if (choice(hwnd, IDC_REC_WIDTH) < 0)
        add_choice(hwnd, IDC_REC_WIDTH, std::to_wstring(r.gif_width), r.gif_width, r.gif_width);
    for (int w : {1280, 1920, 2560, 3840, 8192}) {
        int h = w == 8192 ? w : w * 9 / 16;
        int value = MAKELONG(w, h);
        add_choice(hwnd, IDC_REC_SIZE,
                   w == 8192 ? label(L"原尺寸", L"Original") : std::to_wstring(w) + L" × " + std::to_wstring(h),
                   value, MAKELONG(r.mp4_width, r.mp4_height));
    }
    if (choice(hwnd, IDC_REC_SIZE) < 0) {
        int value = MAKELONG(r.mp4_width, r.mp4_height);
        add_choice(hwnd, IDC_REC_SIZE, std::to_wstring(r.mp4_width) + L" × " + std::to_wstring(r.mp4_height),
                   value, value);
    }
    for (int id : {IDC_SAVE_EDIT, IDC_FMT_EDIT})
        SendDlgItemMessageW(hwnd, id, EM_SETLIMITTEXT, 2047, 0);
    set(hwnd, IDC_SAVE_EDIT, r.folder);
    set(hwnd, IDC_FMT_EDIT, r.filename);
}

INT_PTR CALLBACK settings_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        init_settings(hwnd, *reinterpret_cast<RecordingConfig*>(lp));
        return TRUE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    auto& r = *reinterpret_cast<RecordingConfig*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    int id = LOWORD(wp);
    switch (id) {
    case IDC_BROWSE_BTN: {
        auto path = browse_folder(hwnd, expand_env(field(hwnd, IDC_SAVE_EDIT)));
        if (!path.empty())
            set(hwnd, IDC_SAVE_EDIT, path);
        return TRUE;
    }
    case IDOK: {
        r.reveal_file = IsDlgButtonChecked(hwnd, IDC_REC_REVEAL) == BST_CHECKED;
        r.cursor = IsDlgButtonChecked(hwnd, IDC_REC_CURSOR) == BST_CHECKED;
        r.hardware = IsDlgButtonChecked(hwnd, IDC_REC_HW) == BST_CHECKED;
        r.countdown = choice(hwnd, IDC_REC_DELAY);
        r.gif_fps = choice(hwnd, IDC_REC_GFPS);
        r.mp4_fps = choice(hwnd, IDC_REC_MFPS);
        r.gif_width = choice(hwnd, IDC_REC_WIDTH);
        int size = choice(hwnd, IDC_REC_SIZE);
        r.mp4_width = LOWORD(size);
        r.mp4_height = HIWORD(size);
        r.folder = field(hwnd, IDC_SAVE_EDIT);
        r.filename = field(hwnd, IDC_FMT_EDIT);
        auto cfg = g_app.cfg;
        cfg.recording = r;
        if (r.folder.empty() || PathIsRelativeW(expand_env(r.folder).c_str()) || r.filename.empty()) {
            warning(hwnd, tr(S::BadFolder));
            return TRUE;
        }
        if (!save_config(cfg, g_app.ini_path)) {
            warning(hwnd, tr(S::ConfigError));
            return TRUE;
        }
        g_app.cfg.recording = r;
        EndDialog(hwnd, id);
        return TRUE;
    }
    case IDCANCEL:
        EndDialog(hwnd, id);
        return TRUE;
    }
    return FALSE;
}

std::wstring last_recording;

struct Controls {
    bool active = false, prompting = false, quitting = false;
    bool main_visible = false, history_visible = false, keys[2]{};
    bool invalid = false;
    bool emergency = false, hide_bar = false;
    bool (*select_area)(Options&) = nullptr;
    RevealFile reveal = nullptr;
    std::wstring status;
    HWND bar = nullptr;
    Options options;
    ULONGLONG deadline = 0;
    std::unique_ptr<FrameSource> source;
    std::unique_ptr<Session> session;
} ui;

void reset() {
    for (int i = 0; i < 2; ++i)
        if (ui.keys[i])
            UnregisterHotKey(g_app.main_hwnd, kRecordKeyId + 2 + i);
    WTSUnRegisterSessionNotification(g_app.main_hwnd);
    if (ui.bar)
        DestroyWindow(ui.bar);
    if (ui.main_visible)
        ShowWindow(g_app.main_hwnd, SW_SHOW);
    if (ui.history_visible && history_get_hwnd())
        ShowWindow(history_get_hwnd(), SW_SHOW);
    bool quit = ui.quitting;
    ui = {};
    tray_update_tip();
    if (quit)
        PostMessageW(g_app.main_hwnd, WM_COMMAND, IDM_TRAY_EXIT, 0);
}

void completed() {
    auto result = ui.session->join();
    auto spec = ui.options.spec();
    auto reveal = ui.options.config.reveal_file ? ui.reveal : nullptr;
    reset();
    if (!result.file.empty()) {
        last_recording = result.file;
        bool logged =
            history_add(result.file, spec.width, spec.height, spec.gif ? L"gif" : L"mp4", g_app.cfg.max_history);
        // The encoder has closed the file and published its final, collision-free path.
        bool shown = reveal && reveal(result.file);
        if (!logged)
            warning(g_app.main_hwnd, tr(S::HistoryAddError));
        if (reveal && !shown)
            warning(g_app.main_hwnd, label(L"文件已保存，无法打开所在文件夹。\n",
                                           L"Saved, but Explorer could not show the file.\n") +
                                         result.file);
        if (result.interrupted)
            warning(g_app.main_hwnd,
                    label(L"录制中断，已保存部分内容：\n", L"Interrupted. Saved partial recording:\n") +
                        result.file);
        else if (result.dropped >= 5 && result.dropped > result.acquired / 20)
            warning(g_app.main_hwnd, label(L"已保存录制。丢帧较多，请降低输出尺寸或帧率。\n",
                                           L"Saved with dropped frames. Try a lower frame rate or resolution.\n") +
                                         result.file);
        else if (!reveal && g_app.cfg.show_balloon)
            app_notify(tr(S::BalloonSavedTitle), result.file);
    } else if (FAILED(result.error)) {
        wchar_t hex[32];
        swprintf_s(hex, L" (0x%08lX)", result.error);
        warning(g_app.main_hwnd,
                std::wstring(label(L"无法完成录制", L"Recording failed")) + hex + L"\n" + result.partial);
    }
}

LPCWSTR pause_caption() {
    return ui.session && ui.session->state() == State::Paused ? label(L"继续", L"Resume")
                                                              : label(L"暂停", L"Pause");
}

void prepare_recording();

void show_countdown(bool countdown) {
    for (int id : {IDC_REC_COUNTDOWN, IDC_REC_CURSOR, IDC_REC_AGAIN, IDC_REC_NOW})
        ShowWindow(GetDlgItem(ui.bar, id), countdown ? SW_SHOWNA : SW_HIDE);
    for (int id : {IDC_REC_TIME, IDM_REC_PAUSE, IDM_REC_STOP})
        ShowWindow(GetDlgItem(ui.bar, id), countdown ? SW_HIDE : SW_SHOWNA);
    set(ui.bar, IDM_REC_DISCARD, countdown ? tr(S::EdCancel) : label(L"丢弃", L"Discard"));
}

void update_bar() {
    if (ui.prompting || !ui.bar)
        return;
    auto t = GetTickCount64();
    if (!ui.session && t < ui.deadline) {
        auto seconds = std::to_wstring((ui.deadline - t + 999) / 1000);
        auto value = (ui.options.gif ? L"GIF · " : L"MP4 · ") + seconds + label(L" 秒后录制", L" s to start");
        if (ui.hide_bar) {
            auto stop =
                ui.keys[1] ? hotkey_to_string(ui.options.config.keys[3]) : std::wstring(label(L"托盘", L"Tray"));
            value = seconds + L" s · " + label(L"停止 ", L"Stop ") + stop;
        }
        if (ui.status != value) {
            ui.status = value;
            set(ui.bar, IDC_REC_COUNTDOWN, value);
        }
        return;
    }
    if (!ui.session) {
        if (ui.invalid) {
            reset();
            return;
        }
        if (ui.hide_bar)
            ShowWindow(ui.bar, SW_HIDE);
        show_countdown(false);
        DwmFlush();
        ui.session = std::make_unique<Session>(ui.options);
        if (!ui.session->start(std::move(ui.source))) {
            reset();
            warning(g_app.main_hwnd, label(L"无法启动录制。", L"Cannot start recording."));
            return;
        }
    }
    Tick elapsed = 0;
    State state = ui.session->state(&elapsed);
    if (state == State::Done) {
        completed();
        return;
    }
    bool paused = state == State::Paused;
    bool can_stop = state == State::Recording || paused;
    EnableWindow(GetDlgItem(ui.bar, IDM_REC_PAUSE), can_stop && !ui.emergency);
    EnableWindow(GetDlgItem(ui.bar, IDM_REC_STOP), can_stop);
    EnableWindow(GetDlgItem(ui.bar, IDM_REC_DISCARD), can_stop || state == State::Starting);
    wchar_t value[96];
    auto seconds = elapsed / second;
    auto status = state == State::Starting    ? label(L"准备中", L"Starting")
                  : paused                    ? label(L"已暂停", L"Paused")
                  : state == State::Recording ? label(L"录制中", L"REC")
                                              : label(L"处理中", L"Finishing");
    swprintf_s(value, L"%ls · %ls   %ls   %02lld:%02lld", ui.options.gif ? L"GIF" : L"MP4",
               label(L"无声", L"Silent"), status, seconds / 60, seconds % 60);
    if (ui.status != value) {
        ui.status = value;
        set(ui.bar, IDM_REC_PAUSE, pause_caption());
        set(ui.bar, IDC_REC_TIME, value);
        if (!IsWindowVisible(ui.bar))
            tray_update_tip();
    }
}

INT_PTR CALLBACK bar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        set(hwnd, IDM_REC_STOP, label(L"停止保存", L"Stop"));
        set(hwnd, IDC_REC_CURSOR, label(L"录制指针", L"Pointer"));
        set(hwnd, IDC_REC_AGAIN, label(L"重选", L"Reselect"));
        set(hwnd, IDC_REC_NOW, label(L"立即录制", L"Start now"));
        return TRUE;
    case WM_COMMAND:
        if (hwnd != ui.bar || ui.prompting)
            return FALSE;
        if (!ui.session) {
            switch (LOWORD(wp)) {
            case IDC_REC_CURSOR:
                ui.options.config.cursor = IsDlgButtonChecked(hwnd, IDC_REC_CURSOR) == BST_CHECKED;
                return TRUE;
            case IDC_REC_AGAIN:
                prepare_recording();
                return TRUE;
            case IDC_REC_NOW:
                ui.deadline = 0;
                update_bar();
                return TRUE;
            case IDCANCEL:
                reset();
                return TRUE;
            }
        }
        return control(LOWORD(wp));
    case WM_CLOSE:
        return control(IDM_REC_DISCARD);
    case WM_TIMER:
        if (hwnd == ui.bar)
            update_bar();
        return TRUE;
    case WM_LBUTTONDOWN:
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return TRUE;
    case WM_WINDOWPOSCHANGING: {
        if (hwnd != ui.bar || ui.emergency || ui.hide_bar)
            return FALSE;
        auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
        RECT current{}, overlap{};
        GetWindowRect(hwnd, &current);
        LONG x = (pos->flags & SWP_NOMOVE) ? current.left : pos->x;
        LONG y = (pos->flags & SWP_NOMOVE) ? current.top : pos->y;
        LONG w = (pos->flags & SWP_NOSIZE) ? current.right - current.left : pos->cx;
        LONG h = (pos->flags & SWP_NOSIZE) ? current.bottom - current.top : pos->cy;
        RECT next{x, y, x + w, y + h};
        if (IntersectRect(&overlap, &ui.options.area, &next))
            pos->flags |= SWP_NOMOVE | SWP_NOSIZE;
        return FALSE;
    }
    case WM_MOVING: {
        RECT overlap{};
        auto* r = reinterpret_cast<RECT*>(lp);
        if (IntersectRect(&overlap, &ui.options.area, r))
            GetWindowRect(hwnd, r);
        return TRUE;
    }
    }
    return FALSE;
}

bool position_bar() {
    RECT bounds{};
    GetWindowRect(ui.bar, &bounds);
    LONG w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    auto r = ui.options.area;
    auto screens = enum_monitors();
    auto target = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    auto selected = std::find_if(screens.begin(), screens.end(), [target](const auto& m) {
        return m.handle == target;
    });
    if (selected != screens.end())
        std::rotate(screens.begin(), selected, selected + 1);
    for (auto& m : screens) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(m.handle, &mi))
            continue;
        RECT a = mi.rcWork;
        if (a.right - a.left < w || a.bottom - a.top < h)
            continue;
        LONG x = std::clamp(r.left, a.left, a.right - w);
        LONG y = std::clamp(r.top, a.top, a.bottom - h);
        for (POINT p : {POINT{x, r.bottom + 6}, POINT{x, r.top - h - 6}, POINT{a.left, y}, POINT{a.right - w, y},
                        POINT{x, a.top}, POINT{x, a.bottom - h}}) {
            RECT test{p.x, p.y, p.x + w, p.y + h}, hit{};
            if (p.y < a.top || p.y + h > a.bottom || IntersectRect(&hit, &test, &r))
                continue;
            SetWindowPos(ui.bar, HWND_TOPMOST, p.x, p.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            GetWindowRect(ui.bar, &test);
            if (!IntersectRect(&hit, &test, &r))
                return true;
            ShowWindow(ui.bar, SW_HIDE);
        }
    }
    return false;
}

// Re-selection reuses the same session options and temporary hotkey registrations.
void prepare_recording() {
    ui.prompting = true;
    ui.hide_bar = false;
    ShowWindow(ui.bar, SW_HIDE);
    for (;;) {
        DwmFlush();
        if (!ui.select_area(ui.options) || !ui.bar || ui.invalid) {
            reset();
            return;
        }
        auto& r = ui.options.area;
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        RECT hit{};
        auto s = ui.options.spec();
        if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONULL), &mi) ||
            !IntersectRect(&hit, &r, &mi.rcMonitor) || !EqualRect(&hit, &r) || s.width < (s.gif ? 2 : 16) ||
            s.height < (s.gif ? 2 : 16) || s.width > 8192 || s.height > 8192) {
            warning(g_app.main_hwnd,
                    label(L"请在同一显示器内选择有效大小的区域。", L"Select a valid area on one monitor."));
            if (ui.invalid || !ui.bar) {
                reset();
                return;
            }
            continue;
        }
        break;
    }
    bool countdown = ui.options.config.countdown > 0;
    ui.status.clear();
    CheckDlgButton(ui.bar, IDC_REC_CURSOR, ui.options.config.cursor);
    show_countdown(countdown);
    bool visible = position_bar();
    if (!visible && !ui.keys[1] && !g_app.tray_added) {
        warning(g_app.main_hwnd,
                label(L"无可用的停止入口，请设置停止键。", L"Set a working stop key before recording."));
        reset();
        return;
    }
    if (!visible) {
        ui.hide_bar = true;
        if (countdown) {
            // Only the countdown can overlap the selection. Hide it before acquiring any frames.
            RECT bounds{};
            GetWindowRect(ui.bar, &bounds);
            const RECT& r = ui.options.area;
            int x = (r.left + r.right - (bounds.right - bounds.left)) / 2;
            int y = (r.top + r.bottom - (bounds.bottom - bounds.top)) / 2;
            SetWindowPos(ui.bar, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        if (!countdown) {
            auto stop = ui.keys[1] ? hotkey_to_string(ui.options.config.keys[3])
                                   : std::wstring(label(L"托盘菜单", L"tray menu"));
            warning(g_app.main_hwnd, label(L"控制条将隐藏，停止并保存请用 ", L"Bar hidden. Stop with ") + stop);
        }
    }
    if (!ui.bar || ui.invalid) {
        reset();
        return;
    }
    ui.deadline = GetTickCount64() + ui.options.config.countdown * 1000;
    ui.prompting = false;
    update_bar();
}

} // namespace

void launch(bool gif, bool (*select_area)(Options&), RevealFile reveal, std::unique_ptr<FrameSource> source) {
    if (busy() || g_app.capture_busy || g_app.exiting)
        return;
    ui.active = true;
    ui.prompting = true;
    ui.source = std::move(source);
    ui.select_area = select_area;
    ui.reveal = reveal;
    ui.options.config = g_app.cfg.recording;
    ui.options.gif = gif;
    if (!gif && !media_available()) {
        warning(g_app.main_hwnd,
                label(L"无法加载 Windows 媒体组件。", L"Windows media components are unavailable."));
        reset();
        return;
    }
    if (FAILED(check_folder(ui.options.config))) {
        warning(g_app.main_hwnd, trs(S::ErrorSaveBody) + ui.options.config.folder);
        reset();
        return;
    }
    ui.main_visible = IsWindowVisible(g_app.main_hwnd);
    ui.history_visible = history_get_hwnd() && IsWindowVisible(history_get_hwnd());
    if (ui.main_visible)
        ShowWindow(g_app.main_hwnd, SW_HIDE);
    if (ui.history_visible)
        ShowWindow(history_get_hwnd(), SW_HIDE);
    ui.bar = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_REC_BAR), nullptr, bar_proc, 0);
    if (!ui.bar || !SetTimer(ui.bar, 1, 100, nullptr)) {
        reset();
        return;
    }
    std::wstring failed;
    for (int i = 0; i < 2; ++i) {
        auto key = ui.options.config.keys[i + 2];
        if (key.empty())
            continue;
        ui.keys[i] = !!RegisterHotKey(g_app.main_hwnd, kRecordKeyId + 2 + i, key.modifiers | MOD_NOREPEAT, key.vk);
        if (!ui.keys[i])
            failed += L" " + hotkey_to_string(key);
    }
    if (!failed.empty())
        warning(g_app.main_hwnd,
                trs(S::Conflict) + failed + label(L"\n请使用控制条或托盘。", L"\nUse the bar or tray."));
    if (!ui.bar || ui.invalid) {
        reset();
        return;
    }
    WTSRegisterSessionNotification(g_app.main_hwnd, NOTIFY_FOR_THIS_SESSION);
    prepare_recording();
}

namespace {
void decide(bool exit) {
    auto before = ui.session->state();
    if (before == State::Recording)
        ui.session->pause(true);
    ui.prompting = true;
    int answer = MessageBoxW(
        ui.bar,
        exit ? label(L"保存后退出？选择“否”将丢弃本次录制。", L"Save and exit? No discards this recording.")
             : label(L"丢弃本次录制？", L"Discard this recording?"),
        title(),
        (exit ? MB_YESNOCANCEL | MB_DEFBUTTON3 : MB_YESNO | MB_DEFBUTTON2) | MB_ICONQUESTION | MB_TOPMOST);
    ui.prompting = false;
    if (!ui.session)
        return;
    if (answer == IDYES || (exit && answer == IDNO)) {
        ui.quitting = exit;
        ui.session->stop(!exit || answer == IDNO);
    } else if (before == State::Recording && !ui.emergency) {
        DwmFlush();
        ui.session->pause(false);
    }
}
} // namespace

bool busy() {
    return ui.active;
}
bool control(int id) {
    if (id == IDM_REC_OPEN || id == IDM_REC_LOCATE) {
        if (!busy() && !last_recording.empty()) {
            if (id == IDM_REC_OPEN)
                open_file(last_recording);
            else
                open_in_explorer(last_recording);
        }
        return true;
    }
    if (id < IDM_REC_GIF || id > IDM_REC_DISCARD)
        return false;
    if (!busy()) {
        if (id <= IDM_REC_MP4)
            launch(id == IDM_REC_GIF, select_recording_area, open_in_explorer);
        return true;
    }
    if (ui.prompting || !ui.bar)
        return true;
    if (id <= IDM_REC_MP4) {
        app_notify(title(), label(L"请先停止当前录制。", L"Stop the current recording first."));
    } else if (!ui.session) {
        if (id != IDM_REC_PAUSE)
            reset();
    } else if (id == IDM_REC_PAUSE) {
        if (ui.emergency)
            return true;
        ui.session->pause(ui.session->state() != State::Paused);
    } else if (id == IDM_REC_STOP)
        ui.session->stop();
    else if (ui.session->state() == State::Starting)
        ui.session->stop(true);
    else if (ui.session->state() == State::Recording || ui.session->state() == State::Paused)
        decide(false);
    return true;
}

bool handle_key(int id, LPARAM keys) {
    if (id < kRecordKeyId || id >= kRecordKeyId + 4)
        return false;
    int i = id - kRecordKeyId;
    if (i >= 2 && !ui.keys[i - 2])
        return true;
    auto key = (i >= 2 ? ui.options.config : g_app.cfg.recording).keys[i];
    if (key.vk == HIWORD(keys) && key.modifiers == (LOWORD(keys) & 15))
        control(IDM_REC_GIF + i);
    return true;
}
void interrupt() {
    if (!busy())
        return;
    ui.invalid = true;
    if (ui.session)
        ui.session->stop(false, true);
    else if (ui.bar && !ui.prompting)
        reset();
}
void check_controls() {
    if (!ui.bar || (!ui.hide_bar && IsWindowVisible(ui.bar)) || g_app.tray_added || ui.keys[1])
        return;
    if (!ui.session) {
        interrupt();
        return;
    }
    ui.session->pause(true);
    if (ui.session->state() != State::Paused) {
        interrupt();
        return;
    }
    // A last-resort bar may overlap the capture region. Only save or discard is safe.
    ui.emergency = true;
    ShowWindow(ui.bar, SW_SHOW);
    update_bar();
}
bool request_exit() {
    if (!busy())
        return false;
    if (ui.prompting || !ui.bar)
        return true;
    if (!ui.session) {
        reset();
        return false;
    }
    if (ui.session->state() == State::Recording || ui.session->state() == State::Paused)
        decide(true);
    else {
        ui.quitting = true;
        ui.session->stop();
    }
    return true;
}
void shutdown() {
    if (ui.session)
        ui.session->stop(false, true);
    ui.quitting = false;
    if (busy())
        reset();
}

std::wstring tray_status() {
    return ui.bar && !IsWindowVisible(ui.bar) ? ui.status : L"";
}

void check_recovery() {
    auto dir = expand_env(trim_copy(g_app.cfg.recording.folder));
    if (dir.empty() || PathIsRelativeW(dir.c_str()))
        return;
    if (dir.back() != L'\\')
        dir += L'\\';
    WIN32_FIND_DATAW file{};
    for (auto suffix : {L".gif", L".mp4"}) {
        auto mask = dir + L".ScreenSnap-{*}.part" + suffix;
        HANDLE search = FindFirstFileW(mask.c_str(), &file);
        if (search == INVALID_HANDLE_VALUE)
            continue;
        FindClose(search);
        auto path = dir + file.cFileName;
        auto message = label(L"发现未完成的录制文件，可能无法播放。是否在文件夹中查看？\n",
                             L"An unfinished recording may be unplayable. Show in Explorer?\n") +
                       path;
        if (MessageBoxW(g_app.main_hwnd, message.c_str(), title(), MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) ==
            IDYES)
            open_in_explorer(path);
        break;
    }
}

void add_menu(HMENU menu) {
    if (busy()) {
        if (!ui.status.empty())
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, ui.status.c_str());
        if (ui.session) {
            AppendMenuW(menu, MF_STRING | (ui.emergency ? MF_GRAYED : 0), IDM_REC_PAUSE, pause_caption());
            AppendMenuW(menu, MF_STRING, IDM_REC_STOP, label(L"停止并保存", L"Stop and save"));
            AppendMenuW(menu, MF_STRING, IDM_REC_DISCARD, label(L"丢弃录制", L"Discard recording"));
        } else {
            AppendMenuW(menu, MF_STRING, IDM_REC_DISCARD, label(L"取消录制", L"Cancel recording"));
        }
    } else {
        for (int i = 0; i < 2; ++i) {
            std::wstring name = i ? label(L"录制 MP4", L"Record MP4") : label(L"录制 GIF", L"Record GIF");
            auto key = g_app.cfg.recording.keys[i];
            if (!key.empty())
                name += L"\t" + hotkey_to_string(key);
            AppendMenuW(menu, MF_STRING, IDM_REC_GIF + i, name.c_str());
        }
        AppendMenuW(menu, MF_STRING, IDC_REC_OPTIONS, label(L"录制设置", L"Recording settings"));
        if (!last_recording.empty()) {
            AppendMenuW(menu, MF_STRING, IDM_REC_OPEN, label(L"打开上次录制", L"Open last recording"));
            AppendMenuW(menu, MF_STRING, IDM_REC_LOCATE,
                        label(L"定位上次录制", L"Show last recording in Explorer"));
        }
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

void settings(HWND owner, Config& draft) {
    if (busy())
        return;
    RecordingConfig options = g_app.cfg.recording;
    auto action = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RECORDING), owner, settings_proc,
                                  (LPARAM)&options);
    if (action != IDOK)
        return;
    // The dialog commits media options only. Shortcut edits stay in the main window's draft.
    std::copy_n(draft.recording.keys, 4, options.keys);
    draft.recording = std::move(options);
}
} // namespace recording
