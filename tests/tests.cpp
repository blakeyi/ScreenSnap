#include "app.h"
#include "capture/capture.h"
#include "recording/recorder.h"
#include "recording/recording_ui.h"
#include "ui/hotkeys.h"
#include "ui/tray.h"
#include "capture/region_overlay.h"
#include "capture/pin.h"
#include "editor/editor.h"
#include "history.h"
#include "ui/main_window.h"
#include "resource.h"
#include "capture/tasks.h"
#include "util.h"
#include <commctrl.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                                                \
    do {                                                                                                           \
        if (!(cond)) {                                                                                             \
            std::fprintf(stderr, "%s:%d failed: %s\n", __FILE__, __LINE__, #cond);                                 \
            std::exit(1);                                                                                          \
        }                                                                                                          \
    } while (false)

using Gdiplus::Bitmap;
using Gdiplus::Color;

static void test_config(const std::wstring& ini) {
    Config cfg = default_config();
    CHECK(cfg.shortcuts.size() == 6);
    const wchar_t* expected[] = {L"PrintScreen", L"Ctrl+PrintScreen", L"Shift+PrintScreen", L"Alt+PrintScreen",
                                  L"Ctrl+Alt+T", L"Ctrl+Alt+F", L"Ctrl+Alt+G", L"Ctrl+Alt+R"};
    for (int i = 0; i < 8; ++i)
        CHECK(hotkey_to_string(i < 6 ? cfg.shortcuts[i].key : cfg.recording.keys[i-6]) == expected[i]);
    CHECK(!duplicate_key(cfg) && recording_conflict(cfg) < 0);
    CHECK(cfg.shortcuts[0].type == cfg.shortcuts[1].type);
    CHECK(cfg.shortcuts[2].editor_only() && cfg.shortcuts[3].type == CaptureType::ActiveWindow);
    CHECK(cfg.shortcuts[4].tasks == TaskPin && cfg.shortcuts[5].type == CaptureType::Fullscreen);
    CHECK(cfg.shortcuts[0].tasks == TaskClipboard && cfg.shortcuts[1].tasks == kDefaultTasks);
    CHECK(shortcut_for_id(cfg, 0) == nullptr && shortcut_for_id(cfg, kMainKeyId) == nullptr);
    for (const auto& r : cfg.shortcuts) {
        HotkeyDef value;
        CHECK(string_to_hotkey(hotkey_to_string(r.key), value));
        CHECK(value.vk == r.key.vk && value.modifiers == r.key.modifiers);
    }
    HotkeyDef h;
    CHECK(!string_to_hotkey(L"Ctrl+F12zzz", h));
    CHECK(!string_to_hotkey(L"F25", h));
    CHECK(string_to_hotkey(L"Win+Ctrl+VK37", h));
    CHECK(h.vk == VK_LEFT && h.modifiers == (MOD_CONTROL | MOD_WIN));
    cfg.shortcuts[1].key = h;
    auto& r = cfg.shortcuts[1];
    r.filename_format = L"截图-Ω-😀";
    r.save_folder = L"D:\\test folder\\项目";
    r.image_format = L"jpg";
    r.monitor = 1;
    r.monitor_id = L"DISPLAY#测试";
    r.type = CaptureType::Monitor;
    r.tasks = TaskAnnotate | TaskSaveFile | TaskPin;
    r.ask_annotate = true;
    r.include_frame = false;
    cfg.language = Lang::EnUS;
    cfg.start_hidden = cfg.has_last_region = true;
    cfg.last_region = {-1200, -40, -100, 800};
    CHECK(save_config(cfg, ini));
    Config got;
    load_config(got, ini);
    CHECK(got.shortcuts.size() == 6);
    auto& saved = got.shortcuts[1];
    CHECK(saved.filename_format == r.filename_format && saved.save_folder == r.save_folder);
    CHECK(saved.monitor_id == r.monitor_id);
    Config preset = got;
    preset.recording.cursor = false;
    preset.recording.keys[0] = {};
    restore_shortcuts(preset);
    CHECK(preset.shortcuts[1].save_folder == r.save_folder && preset.shortcuts[1].image_format == L"jpg");
    CHECK(!preset.recording.cursor && preset.recording.keys[0].vk == 'G' && preset.language == got.language);
    CHECK(saved.ask_annotate && !saved.include_frame && saved.tasks == r.tasks);
    CHECK(saved.type == CaptureType::Monitor && saved.monitor == 1 && saved.image_format == L"jpg");
    CHECK(got.start_hidden && got.language == cfg.language && got.has_last_region &&
          EqualRect(&got.last_region, &cfg.last_region));
    CHECK(hotkey_to_string(saved.key) == L"Ctrl+Win+VK37");
    saved.key = got.shortcuts[0].key;
    CHECK(duplicate_key(got) == 2);
    saved.enabled = false;
    CHECK(!duplicate_key(got) && !shortcut_for_id(got, 2));
    CHECK(shortcut_for_id(got, 5)->tasks == TaskPin);
    got.main_key = got.shortcuts[0].key;
    CHECK(duplicate_key(got) == 1);
    got.shortcuts.clear();
    CHECK(save_config(got, ini));
    load_config(cfg, ini);
    CHECK(cfg.shortcuts.empty());
    CHECK(DeleteFileW(ini.c_str()));
    CHECK(sanitize_filename(L"a:b/c...") == L"a_b_c");
    CHECK(expand_filename_template(L"%y%mo%d-%h%mi%s").size() == 15);
    CHECK(expand_env(L"%USERPROFILE%") != L"%USERPROFILE%");
}

class Frames : public recording::FrameSource {
    unsigned n = 0;
public:
    HRESULT read(recording::Pixels& p) override {
        p.assign(320 * 240, n++ % 2 ? 0xff000000 : 0xffffffff);
        return S_OK;
    }
};
class FullDisk : public recording::Writer {
public:
    const char* backend() const override { return "failure"; }
    HRESULT open(const std::wstring&) override { return S_OK; }
    HRESULT write(const recording::Pixels&, recording::Tick, recording::Tick) override {
        return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    }
    HRESULT finish() override { return E_FAIL; }
};

class SlowWriter : public recording::Writer {
    recording::Tick last = 0;
public:
    const char* backend() const override { return "slow"; }
    HRESULT open(const std::wstring&) override { return S_OK; }
    HRESULT write(const recording::Pixels& p, recording::Tick pts, recording::Tick end) override {
        CHECK(!p.empty() && pts == last && end > pts);
        if (!pts) Sleep(400);
        last = end;
        return S_OK;
    }
    HRESULT finish() override { return E_FAIL; }
};

static void test_recording() {
    using namespace recording;
    auto ini = g_app.ini_path;
    Config cfg = default_config();
    cfg.recording.keys[0] = {MOD_CONTROL,'G'};
    cfg.recording.keys[1] = cfg.shortcuts[0].key;
    CHECK(recording_conflict(cfg) == 1);
    cfg.recording.keys[1] = {};
    cfg.recording.cursor = false;
    cfg.recording.reveal_file = false;
    cfg.recording.gif_fps = 15;
    cfg.recording.mp4_width = 1280;
    cfg.recording.folder = exe_dir();
    cfg.recording.filename = L"测试录制";
    CHECK(save_config(cfg,ini));
    load_config(cfg,ini);
    CHECK(!cfg.recording.reveal_file);
    CHECK(cfg.recording.keys[0].vk == 'G' && !cfg.recording.cursor && cfg.recording.gif_fps == 15);
    CHECK(cfg.recording.mp4_width == 1280 && cfg.recording.filename == L"测试录制");
    CHECK(key_for_id(cfg,kRecordKeyId+4).empty());
    CHECK(DeleteFileW(ini.c_str()));
    CHECK(WritePrivateProfileStringW(L"Shortcuts",L"Count",L"1",ini.c_str()));
    CHECK(WritePrivateProfileStringW(L"Shortcut1",L"Key",L"F9",ini.c_str()));
    Config upgraded;
    load_config(upgraded,ini);
    CHECK(upgraded.recording.cursor && upgraded.recording.reveal_file && upgraded.recording.keys[2].empty());
    CHECK(upgraded.shortcuts[0].key.vk == VK_F9);
    CHECK(DeleteFileW(ini.c_str()));
    recording::Clock clock;
    clock.begin(123);
    clock.pause(123 + 10*second);
    clock.resume(123 + 15*second);
    CHECK(clock.time(123 + 25*second) == 20*second);

    Options opt{cfg.recording,{0,0,321,241},false};
    CHECK(opt.spec().width == 320 && opt.spec().height == 240);
    opt.area = {-620,0,-300,240};
    opt.gif = true;
    auto start = [&](Session& session) {
        CHECK(session.start(std::make_unique<Frames>()));
        CHECK(!session.start());
        for (int i=0; i<300 && session.state()==State::Starting; ++i) Sleep(10);
        CHECK(session.state()==State::Recording);
    };
    std::wstring first;
    for (int n=0; n<2; ++n) {
        Session session(opt);
        start(session);
        Sleep(150);
        session.pause(true);
        Tick a=0,b=0;
        CHECK(session.state(&a)==State::Paused);
        Sleep(80);
        CHECK(session.state(&b)==State::Paused && a==b);
        if (n) { session.pause(false); Sleep(100); }
        session.stop();
        session.stop(true);
        auto res=session.join();
        CHECK(res.error==S_OK && !res.file.empty() && res.partial.empty());
        Bitmap result(res.file.c_str());
        CHECK(result.GetWidth()==320 && result.GetHeight()==240);
        if (!n) first=res.file;
        else CHECK(res.file!=first);
    }
    CHECK(DeleteFileW(first.c_str()));
    for (int i=0;i<30;++i) {
        Session session(opt);
        start(session);
        session.stop(true);
        auto res=session.join();
        CHECK(res.file.empty() && res.partial.empty());
    }
    CHECK(!media_available([](LPCWSTR, HANDLE, DWORD) -> HMODULE { return nullptr; }));
    if (media_available()) {
        opt.gif = false;
        for (bool discard : {false, true}) {
            Session session(opt);
            start(session);
            Sleep(350);
            session.stop(discard);
            auto res = session.join();
            CHECK(SUCCEEDED(res.error) && res.file.empty() == discard && res.partial.empty());
            if (!discard) {
                WIN32_FILE_ATTRIBUTE_DATA data{};
                CHECK(GetFileAttributesExW(res.file.c_str(), GetFileExInfoStandard, &data));
                CHECK(data.nFileSizeLow > 500 && DeleteFileW(res.file.c_str()));
            }
        }
        opt.gif = true;
        std::puts("PASS dynamic MP4 session save and discard");
    }
    opt.gif = false;
    opt.config.mp4_fps = 60;
    Session slow(opt);
    CHECK(slow.start(std::make_unique<Frames>(), std::make_unique<SlowWriter>()));
    for (int i = 0; i < 300 && slow.state() == State::Starting; ++i) Sleep(10);
    CHECK(slow.state() == State::Recording);
    Sleep(560);
    slow.stop();
    auto rejected = slow.join();
    CHECK(rejected.peak_queue == 3 && rejected.dropped > 0 && rejected.written >= 2);
    CHECK(rejected.file.empty() && rejected.error == E_FAIL);
    opt.gif = true;
    Session failure(opt);
    CHECK(failure.start(std::make_unique<Frames>(),std::make_unique<FullDisk>()));
    CHECK(failure.join().error==HRESULT_FROM_WIN32(ERROR_DISK_FULL));
    WIN32_FIND_DATAW fd{};
    CHECK(FindFirstFileW((exe_dir()+L"\\.ScreenSnap-*.part.*").c_str(),&fd)==INVALID_HANDLE_VALUE);
    std::puts("PASS recording config, paused clock, files, cancellation x30, disk error");
}

static void CALLBACK close_settings(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr,id);
    HWND dlg=GetLastActivePopup(g_app.main_hwnd);
    CHECK(dlg && GetDlgItem(dlg,IDC_REC_CURSOR));
    CHECK(IsDlgButtonChecked(dlg,IDC_REC_CURSOR)==BST_CHECKED);
    if (GetEnvironmentVariableW(L"SCREENSNAP_TEST_RENDER", nullptr, 0)) {
        auto image = capture_window(dlg, false);
        CHECK(image && save_bitmap(image.get(), exe_dir() + L"\\rs.png", L"png"));
    }
    CHECK(IsDlgButtonChecked(dlg, IDC_REC_REVEAL) == BST_CHECKED);
    CHECK(!GetDlgItem(dlg, IDM_REC_GIF) && !GetDlgItem(dlg, IDM_REC_MP4));
    SendDlgItemMessageW(dlg, IDC_REC_REVEAL, BM_CLICK, 0, 0);
    SendDlgItemMessageW(dlg,IDC_REC_CURSOR,BM_CLICK,0,0);
    SendDlgItemMessageW(dlg,IDOK,BM_CLICK,0,0);
}

static std::vector<std::wstring> revealed;
static bool observe_reveal(const std::wstring& path) {
    CHECK(!recording::busy() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES);
    CHECK(path.find(L".part.") == std::wstring::npos);
    revealed.push_back(path);
    return true;
}

template<int answer>
static void CALLBACK answer_dialog(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND dialog = nullptr;
    do {
        dialog = FindWindowExW(nullptr, dialog, L"#32770", nullptr);
    } while (dialog && !GetDlgItem(dialog, answer));
    if (!dialog) std::printf("Expected dialog button %d\n", answer);
    CHECK(dialog);
    SendDlgItemMessageW(dialog, answer, BM_CLICK, 0, 0);
}

static void test_recording_ui() {
    auto saved = g_app.cfg;
    auto& cfg = g_app.cfg.recording;
    cfg.folder = exe_dir();
    cfg.filename = L"录制-UI";
    cfg.cursor = true;
    for (auto& key : cfg.keys) key = {};
    static int selections = 0;
    auto select = [](recording::Options& opt) {
        ++selections;
        CHECK(opt.config.cursor == (selections == 1));
        opt.area = {10, 10, 330, 250};
        return true;
    };
    auto pump = [](auto complete) {
        ULONGLONG limit = GetTickCount64() + 5000;
        do {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (complete()) return;
            Sleep(10);
        } while (GetTickCount64() < limit);
        CHECK(false);
    };
    auto previous = g_app.cfg.last_region;
    for (int mode : {0, 1, 2, 3, 4}) {
        const bool gif = mode != 4;
        if (!gif && !recording::media_available()) continue;
        selections = 0;
        cfg.countdown = mode == 3 ? 1 : mode == 0 || mode == 2 ? 10 : 0;
        cfg.reveal_file = mode != 3;
        auto before = revealed.size();
        recording::launch(gif, select, observe_reveal, std::make_unique<Frames>());
        CHECK(recording::busy() && cfg.cursor && EqualRect(&previous, &g_app.cfg.last_region));
        HWND bar = FindWindowW(L"#32770", nullptr);
        CHECK(bar && GetDlgItem(bar, IDM_REC_STOP) && IsWindowVisible(bar));
        RECT pos{}, area{10, 10, 330, 250}, common{};
        GetWindowRect(bar, &pos);
        CHECK(!IntersectRect(&common, &pos, &area));
        auto click = [bar](int id) { SendDlgItemMessageW(bar, id, BM_CLICK, 0, 0); };
        auto preview = [bar](LPCWSTR file) {
            if (!GetEnvironmentVariableW(L"SCREENSNAP_TEST_RENDER", nullptr, 0)) return;
            RedrawWindow(bar, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            auto image = capture_window(bar, false);
            CHECK(image && save_bitmap(image.get(), exe_dir() + file, L"png"));
        };
        if (cfg.countdown) {
            CHECK(IsWindowVisible(GetDlgItem(bar, IDC_REC_NOW)) && !IsWindowVisible(GetDlgItem(bar, IDM_REC_STOP)));
            CHECK(IsDlgButtonChecked(bar, IDC_REC_CURSOR) == BST_CHECKED);
        }
        if (!mode) {
            preview(L"\\cd.png");
            click(IDM_REC_DISCARD);
        } else {
            if (mode == 2) {
                click(IDC_REC_CURSOR);
                click(IDC_REC_AGAIN);
                CHECK(selections == 2 && !IsDlgButtonChecked(bar, IDC_REC_CURSOR) && cfg.cursor);
                click(IDC_REC_NOW);
            }
            pump([&] { return IsWindowVisible(GetDlgItem(bar, IDM_REC_PAUSE)) &&
                              IsWindowEnabled(GetDlgItem(bar, IDM_REC_PAUSE)); });
            CHECK(IsWindowEnabled(GetDlgItem(bar, IDM_REC_STOP)));
            CHECK(!IsWindowVisible(GetDlgItem(bar, IDC_REC_CURSOR)) && !IsWindowVisible(GetDlgItem(bar, IDC_REC_NOW)));
            if (mode == 1) {
                preview(L"\\rb.png");
                CHECK(SetTimer(nullptr, 0, 100, answer_dialog<IDCANCEL>));
                CHECK(recording::request_exit() && recording::busy());
                CHECK(SetTimer(nullptr, 0, 100, answer_dialog<IDYES>));
                click(IDM_REC_DISCARD);
            } else {
                if (mode == 2) click(IDM_REC_PAUSE);
                click(IDM_REC_STOP);
                recording::control(IDM_REC_DISCARD);
            }
        }
        pump([] { return !recording::busy(); });
        CHECK(!IsWindow(bar));
        CHECK(revealed.size() == before + (mode >= 2 && cfg.reveal_file ? 1 : 0));
        auto items = history_load();
        CHECK(items.size() == (mode >= 2 ? size_t(mode - 1) : 0));
        if (mode >= 2) {
            auto& item = items.front();
            CHECK(item.width == 320 && item.height == 240 && item.format == (gif ? L"gif" : L"mp4"));
            if (cfg.reveal_file) CHECK(revealed.back() == item.path);
        }
    }
    for (const auto& item : history_load()) CHECK(DeleteFileW(item.path.c_str()));
    CHECK(DeleteFileW(history_file_path().c_str()));
    g_app.cfg = saved;
    std::puts("PASS recording UI automatic countdown, start now, reselect, pointer, discard, reveal on/off and final paths");
}

static void test_dib() {
    Bitmap bmp(3, 2, PixelFormat32bppARGB);
    bmp.SetPixel(0, 0, Color(255, 0, 0));
    bmp.SetPixel(0, 1, Color(0, 0, 255));
    HGLOBAL mem = make_clipboard_dib(&bmp);
    CHECK(mem);
    auto header = static_cast<BITMAPINFOHEADER*>(GlobalLock(mem));
    CHECK(header && header->biWidth == 3 && header->biHeight == 2);
    CHECK(header->biBitCount == 24 && header->biSizeImage == 24);
    BYTE* px = reinterpret_cast<BYTE*>(header + 1);
    CHECK(px[0] == 255 && px[2] == 0 && px[12] == 0 && px[14] == 255);
    GlobalUnlock(mem);
    GlobalFree(mem);
}

template<int answer>
static void CALLBACK answer_empty_rule(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND prompt = GetLastActivePopup(g_app.main_hwnd);
    CHECK(prompt && prompt != g_app.main_hwnd && GetDlgItem(prompt, answer));
    SendDlgItemMessageW(prompt, answer, BM_CLICK, 0, 0);
}

static void test_main(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOW);
    auto row = [&](int index) {
        SendDlgItemMessageW(hwnd, IDC_RULES, LB_SETCURSEL, index, 0);
        SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_RULES, LBN_SELCHANGE), 0);
    };
    CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCURSEL, 0, 0) == 0);
    for (int dpi : {144, 96})
        for (Lang lang : {Lang::ZhCN, Lang::EnUS})
          for (int index : {1, 6, 7, 0}) {
            row(index);
            RECT bounds{};
            GetWindowRect(hwnd, &bounds);
            SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&bounds);
            app_set_language(lang);
            RECT client{};
            GetClientRect(hwnd, &client);
            MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&client), 2);
            std::vector<RECT> rects;
            for (HWND c = GetWindow(hwnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
                if (!IsWindowVisible(c)) continue;
                RECT r{}, hit{};
                GetWindowRect(c, &r);
                CHECK(IntersectRect(&hit, &client, &r) && EqualRect(&hit, &r));
                for (auto& other : rects)
                    CHECK(!IntersectRect(&hit, &r, &other));
                rects.push_back(r);
            }
            if (index >= 6) {
                for (int id : {IDC_RULE_KEY, IDC_REC_PAUSE_KEY, IDC_REC_STOP_KEY, IDC_REC_OPTIONS, IDC_RUN})
                    CHECK(IsWindowVisible(GetDlgItem(hwnd, id)));
            } else {
                CHECK(rects.size() >= (index == 1 ? 20 : 16));
            }
            RECT last{}, boundsList{};
            auto list = GetDlgItem(hwnd, IDC_RULES);
            GetClientRect(list, &boundsList);
            CHECK(SendMessageW(list, LB_GETITEMRECT, 7, (LPARAM)&last) != LB_ERR);
            CHECK(last.bottom <= boundsList.bottom && SendMessageW(list, LB_GETTOPINDEX, 0, 0) == 0);
            CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCOUNT, 0, 0) == 8);
            CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCURSEL, 0, 0) == index);
            if (!index && GetEnvironmentVariableW(L"SCREENSNAP_TEST_RENDER", nullptr, 0)) {
                Bitmap image(client.right - client.left, client.bottom - client.top, PixelFormat24bppRGB);
                {
                    Gdiplus::Graphics g(&image);
                    HDC dc = g.GetHDC();
                    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
                    CHECK(PrintWindow(hwnd, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT));
                    g.ReleaseHDC(dc);
                }
                auto filename = dpi == 144 ? (lang == Lang::ZhCN ? L"\\cn.png" : L"\\us.png")
                                           : (lang == Lang::ZhCN ? L"\\zh.png" : L"\\en.png");
                CHECK(save_bitmap(&image, exe_dir() + filename, L"png"));
            }
        }
    auto click = [&](int id) { SendDlgItemMessageW(hwnd, id, BM_CLICK, 0, 0); };
    auto choose = [&](int id, int index) {
        SendDlgItemMessageW(hwnd, id, CB_SETCURSEL, index, 0);
        SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), 0);
    };
    auto visible = [&](int id) { return IsWindowVisible(GetDlgItem(hwnd, id)); };
    CHECK(!visible(IDC_SAVE_EDIT));
    row(1);
    CHECK(visible(IDC_SAVE_EDIT));
    // An unrelated empty destination previously blocked saving Ctrl+W.
    // Global registrations can also belong to the user's running ScreenSnap.
    bool available = RegisterHotKey(hwnd, 989, MOD_CONTROL, 'W') != FALSE;
    if (available) CHECK(UnregisterHotKey(hwnd, 989));
    row(2);
    click(IDC_TASK_FIRST + 1);
    row(0);
    click(IDC_RULE_KEY);
    BYTE state[256]{};
    CHECK(GetKeyboardState(state));
    BYTE original = state[VK_CONTROL];
    state[VK_CONTROL] = 0x80;
    CHECK(SetKeyboardState(state));
    SendDlgItemMessageW(hwnd, IDC_RULE_KEY, WM_KEYDOWN, 'W', 0);
    state[VK_CONTROL] = original;
    CHECK(SetKeyboardState(state));
    CHECK(SetTimer(nullptr, 0, 100, answer_empty_rule<IDNO>));
    click(IDC_HK_APPLY);
    CHECK(visible(IDC_REVERT) && g_app.cfg.shortcuts[0].key.vk == VK_SNAPSHOT);
    CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCURSEL, 0, 0) == 2);
    click(IDC_TASK_FIRST);
    click(IDC_HK_APPLY);
    Config applied;
    load_config(applied, g_app.ini_path);
    CHECK(!visible(IDC_REVERT) && applied.shortcuts.size() == 6);
    CHECK(hotkey_to_string(applied.shortcuts[0].key) == L"Ctrl+W");
    CHECK(applied.shortcuts[2].enabled && applied.shortcuts[2].tasks == TaskClipboard);
    const auto& failed = g_app.failed_keys;
    CHECK((std::find(failed.begin(), failed.end(), 1) == failed.end()) == available);
    CHECK(!RegisterHotKey(hwnd, 989, MOD_CONTROL, 'W'));
    click(IDC_TASK_FIRST);
    CHECK(SetTimer(nullptr, 0, 100, answer_empty_rule<IDYES>));
    click(IDC_HK_APPLY);
    load_config(applied, g_app.ini_path);
    CHECK(!applied.shortcuts[2].enabled && !shortcut_for_id(g_app.cfg, 3));
    CHECK(applied.shortcuts[0].enabled && applied.shortcuts[0].key.vk == 'W');
    click(IDC_TASK_FIRST + 1);
    click(IDC_ENABLED);
    row(0);
    click(IDC_RULE_KEY);
    SendDlgItemMessageW(hwnd, IDC_RULE_KEY, WM_KEYUP, VK_SNAPSHOT, 0);
    click(IDC_HK_APPLY);
    CHECK((RegisterHotKey(hwnd, 989, MOD_CONTROL, 'W') != FALSE) == available);
    if (available) CHECK(UnregisterHotKey(hwnd, 989));
    row(0);
    CHECK(!visible(IDC_SAVE_EDIT) && !visible(IDC_COPY_PATH) && !visible(IDC_ASK_ANNOTATE));
    click(IDC_TASK_FIRST + 1);
    CHECK(visible(IDC_ASK_ANNOTATE));
    click(IDC_TASK_FIRST);
    CHECK(!visible(IDC_ASK_ANNOTATE));
    click(IDC_HK_APPLY);
    load_config(applied, g_app.ini_path);
    CHECK(applied.shortcuts[0].enabled && applied.shortcuts[0].editor_only());
    CHECK(shortcut_summary(applied.shortcuts[0]).find(tr(S::TaskAnnotate)) != std::wstring::npos);
    click(IDC_TASK_FIRST + 3);
    CHECK(visible(IDC_SAVE_EDIT) && visible(IDC_COPY_PATH));
    SetDlgItemTextW(hwnd, IDC_SAVE_EDIT, exe_dir().c_str());
    SetDlgItemTextW(hwnd, IDC_FMT_EDIT, L"Rule One");
    choose(IDC_FORMAT_COMBO, 2);
    click(IDC_TASK_FIRST);
    click(IDC_COPY_PATH);
    click(IDC_ASK_ANNOTATE);
    click(IDC_DUPLICATE);
    SendDlgItemMessageW(hwnd, IDC_RULE_KEY, WM_KEYDOWN, VK_F22, 0);
    choose(IDC_MODE, (int)CaptureType::ActiveWindow);
    CHECK(visible(IDC_INCLUDE_FRAME));
    click(IDC_INCLUDE_FRAME);
    click(IDC_TASK_FIRST + 3);
    click(IDC_TASK_FIRST + 2);
    CHECK(!visible(IDC_SAVE_EDIT));
    CHECK(g_app.cfg.shortcuts.size() == 6);
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.shortcuts.size() == 7);
    Config got;
    load_config(got, g_app.ini_path);
    CHECK(got.shortcuts.size() == 7);
    CHECK(got.shortcuts[0].tasks == (TaskSaveFile | TaskCopyPath | TaskAnnotate));
    CHECK(got.shortcuts[0].image_format == L"bmp" && got.shortcuts[0].ask_annotate);
    CHECK(got.shortcuts[0].save_folder == exe_dir());
    CHECK(got.shortcuts[1].type == CaptureType::ActiveWindow && !got.shortcuts[1].include_frame);
    CHECK(got.shortcuts[1].tasks == (TaskPin | TaskAnnotate) && got.shortcuts[1].key.vk == VK_F22);
    CHECK(got.shortcuts[2].tasks == kDefaultTasks && got.shortcuts[2].image_format == L"png");
    click(IDC_ADD);
    SendMessageW(hwnd, WM_HOTKEY, 3, MAKELPARAM(MOD_CONTROL, VK_SNAPSHOT));
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.shortcuts.size() == 7);
    click(IDC_RULE_KEY);
    SendDlgItemMessageW(hwnd, IDC_RULE_KEY, WM_KEYDOWN, VK_F23, 0);
    choose(IDC_MODE, (int)CaptureType::Monitor);
    CHECK(visible(IDC_MONITOR_COMBO));
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.shortcuts.size() == 8 && g_app.cfg.shortcuts.back().key.vk == VK_F23);
    CHECK(!RegisterHotKey(hwnd, 988, 0, VK_F23));
    click(IDC_REMOVE);
    row(1);
    click(IDC_ENABLED);
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.shortcuts.size() == 7 && !shortcut_for_id(g_app.cfg, 2));
    CHECK(RegisterHotKey(hwnd, 987, 0, VK_F22));
    CHECK(UnregisterHotKey(hwnd, 987));
    CHECK(RegisterHotKey(hwnd, 988, 0, VK_F23));
    CHECK(UnregisterHotKey(hwnd, 988));
    // Reindexing when a rule is removed must release the old ID as well.
    row(1);
    click(IDC_REMOVE);
    click(IDC_HK_APPLY);
    load_config(got, g_app.ini_path);
    CHECK(got.shortcuts.size() == 6 && got.shortcuts[1].key.modifiers == MOD_CONTROL);
    CHECK(GetPrivateProfileIntW(L"Shortcut7", L"Enabled", -1, g_app.ini_path.c_str()) == UINT(-1));
    click(IDC_DUPLICATE);
    SendDlgItemMessageW(hwnd, IDC_RULE_KEY, WM_KEYDOWN, VK_F21, 0);
    click(IDC_HK_APPLY);
    row(0);
    click(IDC_REMOVE);
    click(IDC_REVERT);
    CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCOUNT, 0, 0) == 9);
    click(IDC_SETTINGS);
    CHECK(visible(IDC_MAIN_KEY) && !visible(IDC_MODE));
    CHECK(visible(IDC_AUTOSTART));
    auto initialStartup = IsDlgButtonChecked(hwnd, IDC_AUTOSTART);
    click(IDC_AUTOSTART);
    CHECK(IsDlgButtonChecked(hwnd, IDC_AUTOSTART) != initialStartup && visible(IDC_REVERT));
    click(IDC_REVERT);
    CHECK(IsDlgButtonChecked(hwnd, IDC_AUTOSTART) == initialStartup);
    // Redirect HKCU so saving never changes the user's startup entries.
    std::wstring sandbox = L"Software\\ScreenSnapTest-" + std::to_wstring(GetCurrentProcessId());
    HKEY root;
    DWORD disposition;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, sandbox.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                          nullptr, &root, &disposition) == ERROR_SUCCESS);
    CHECK(disposition == REG_CREATED_NEW_KEY);
    CHECK(RegOverridePredefKey(HKEY_CURRENT_USER, root) == ERROR_SUCCESS);
    click(IDC_AUTOSTART);
    click(IDC_REVERT);
    CHECK(!IsDlgButtonChecked(hwnd, IDC_AUTOSTART));
    click(IDC_AUTOSTART);
    click(IDC_HK_APPLY);
    constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    wchar_t command[MAX_PATH + 2], exe[MAX_PATH];
    DWORD bytes = sizeof(command);
    CHECK(RegGetValueW(root, runKey, L"ScreenSnap", RRF_RT_REG_SZ, nullptr, command, &bytes) == ERROR_SUCCESS);
    CHECK(GetModuleFileNameW(nullptr, exe, MAX_PATH));
    CHECK(command == L"\"" + std::wstring(exe) + L"\"");
    click(IDC_AUTOSTART);
    click(IDC_HK_APPLY);
    CHECK(RegGetValueW(root, runKey, L"ScreenSnap", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND);
    CHECK(RegOverridePredefKey(HKEY_CURRENT_USER, nullptr) == ERROR_SUCCESS);
    RegCloseKey(root);
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, sandbox.c_str()) == ERROR_SUCCESS);
    click(IDC_START_HIDDEN);
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.start_hidden);
    click(IDC_SETTINGS);
    CHECK(visible(IDC_MODE) && !visible(IDC_MAIN_KEY));
    click(IDC_SETTINGS);
    click(IDC_SHORTCUT_DEFAULTS);
    CHECK(visible(IDC_REVERT) && SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCOUNT, 0, 0) == 8);
    click(IDC_REVERT);
    CHECK(SendDlgItemMessageW(hwnd, IDC_RULES, LB_GETCOUNT, 0, 0) == 9);
    click(IDC_SETTINGS);
    click(IDC_SHORTCUT_DEFAULTS);
    click(IDC_HK_APPLY);
    CHECK(g_app.cfg.start_hidden && g_app.cfg.shortcuts.size() == 6);
    row(6);
    CHECK(visible(IDC_RULE_KEY) && visible(IDC_RUN) && visible(IDC_REC_OPTIONS));
    CHECK(visible(IDC_REC_PAUSE_KEY) && visible(IDC_REC_STOP_KEY));
    CHECK(!visible(IDC_MODE) && !visible(IDC_REMOVE) && !visible(IDC_DUPLICATE) && !visible(IDC_TASK_FIRST));
    auto change_key = [&](int field, UINT key) {
        click(field);
        SendDlgItemMessageW(hwnd, field, WM_KEYDOWN, key, 0);
    };
    change_key(IDC_RULE_KEY, VK_F9);
    click(IDC_HK_APPLY);
    CHECK(visible(IDC_REVERT) && g_app.cfg.recording.keys[0].vk == 'G');
    click(IDC_REVERT);
    change_key(IDC_RULE_KEY, VK_F20);
    change_key(IDC_REC_PAUSE_KEY, VK_F18);
    row(7);
    change_key(IDC_REC_STOP_KEY, VK_F19);
    change_key(IDC_RULE_KEY, VK_BACK);
    click(IDC_HK_APPLY);
    load_config(got, g_app.ini_path);
    CHECK(got.recording.keys[0].vk == VK_F20 && got.recording.keys[1].empty());
    CHECK(got.recording.keys[2].vk == VK_F18 && got.recording.keys[3].vk == VK_F19);
    CHECK(!visible(IDC_REVERT));
    click(IDC_SETTINGS);
    click(IDC_SHORTCUT_DEFAULTS);
    click(IDC_HK_APPLY);
    row(7);
    CHECK(visible(IDC_REC_PAUSE_KEY) && !visible(IDC_MODE));
    if (GetEnvironmentVariableW(L"SCREENSNAP_TEST_RENDER", nullptr, 0)) {
        app_set_language(Lang::ZhCN);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        auto preview = capture_window(hwnd, false);
        CHECK(preview && save_bitmap(preview.get(), exe_dir() + L"\\rk.png", L"png"));
    }
    std::puts("PASS eight default actions, recording key edits, conflicts, unbind, save and revert");
    hotkeys_release(hwnd);
    CHECK(RegisterHotKey(hwnd, 988, 0, VK_F23));
    CHECK(UnregisterHotKey(hwnd, 988));
}

static void CALLBACK exercise_overlay(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND overlay = FindWindowW(L"ScreenSnap.RegionOverlay", nullptr);
    CHECK(overlay);
    SendMessageW(overlay, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(138, 97));
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(60, 38));
    SendMessageW(overlay, WM_LBUTTONUP, 0, MAKELPARAM(10, 7));
}

static void CALLBACK toggle_pointer_and_select(HWND, UINT, UINT_PTR timer, DWORD) {
    HWND overlay = FindWindowW(L"ScreenSnap.RegionOverlay", nullptr);
    CHECK(overlay);
    SendMessageW(overlay, WM_KEYDOWN, 'C', 0);
    SendMessageW(overlay, WM_KEYDOWN, 'C', 1L << 30); // Holding C must not toggle repeatedly.
    exercise_overlay(nullptr, 0, timer, 0);
}

static void CALLBACK cancel_overlay(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND overlay = FindWindowW(L"ScreenSnap.RegionOverlay", nullptr);
    CHECK(overlay);
    SendMessageW(overlay, WM_KEYDOWN, VK_ESCAPE, 0);
}

using Stopwatch = std::chrono::steady_clock;
static double milliseconds_since(Stopwatch::time_point start) {
    return std::chrono::duration<double, std::milli>(Stopwatch::now() - start).count();
}

static void CALLBACK benchmark_overlay(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    auto hwnd = FindWindowW(L"ScreenSnap.RegionOverlay", nullptr);
    CHECK(hwnd);
    RECT bounds{};
    GetClientRect(hwnd, &bounds);
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 40));
    auto move = [&](int i) {
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(500 + i * 10, 400 + i * 5));
        UpdateWindow(hwnd);
        GdiFlush();
    };
    move(0);
    auto start = Stopwatch::now();
    for (int i = 1; i <= 25; ++i) move(i);
    std::printf("Overlay %ldx%ld, 25 updates %.3f ms/update\n", bounds.right, bounds.bottom,
                milliseconds_since(start) / 25);
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
}

static unsigned history_warnings = 0;
static void CALLBACK check_history_warning(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND dialog = FindWindowW(L"#32770", tr(S::AppTitle));
    CHECK(dialog && FindWindowExW(dialog, nullptr, L"Static", tr(S::HistoryWriteError)));
    ++history_warnings;
    SendMessageW(dialog, WM_CLOSE, 0, 0);
}

static void CALLBACK confirm_clear(HWND, UINT, UINT_PTR timer, DWORD) {
    CHECK(SetTimer(nullptr, 0, 300, check_history_warning));
    answer_dialog<IDYES>(nullptr, 0, timer, 0);
}

static void test_history() {
    auto path = history_file_path();
    for (int count : {200, 2000, 5000}) {
        std::vector<HistoryItem> items;
        for (int i = 0; i < count; ++i)
            items.push_back({L"2026-12-26 12:34:56", exe_dir() + L"\\截图 Ω" + std::to_wstring(i) + L".png",
                             1920, 1080, L"png"});
        for (int round = 0; round < 2; ++round) {
            CHECK(history_save_all(items));
            // Force the first read through the parser, bypassing the in-process cache.
            HANDLE handle = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            FILETIME stamp{0, 30000000};
            CHECK(handle != INVALID_HANDLE_VALUE && SetFileTime(handle, nullptr, nullptr, &stamp));
            CloseHandle(handle);
            auto start = Stopwatch::now();
            auto loaded = history_load();
            auto elapsed = milliseconds_since(start);
            CHECK(loaded.size() == items.size() && loaded.back().path == items.back().path);
            start = Stopwatch::now();
            for (int i = 0; i < 5; ++i)
                CHECK(history_add(L"新" + std::to_wstring(i), 320, 240, L"mp4", count));
            std::printf("History %d, read %.3f ms, add %.3f ms/op\n", count, elapsed, milliseconds_since(start)/5);
            auto result = history_load();
            CHECK(result.size() == items.size() && result.front().path == L"新4" && result[5].path == items[0].path);
        }
    }
    CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(!history_save_all({}) && !history_add(L"new", 10, 10, L"gif", 5000));
    history_show_window(g_app.main_hwnd);
    auto history = history_get_hwnd();
    auto list = GetDlgItem(history, IDC_HIST_LIST);
    CHECK(list && ListView_GetItemCount(list) == 5000);
    ListView_SetItemState(list, 0, LVIS_SELECTED, LVIS_SELECTED);
    CHECK(ListView_GetNextItem(list, -1, LVNI_SELECTED) == 0);
    CHECK(SetTimer(nullptr, 0, 200, check_history_warning));
    SendMessageW(history, WM_COMMAND, IDC_HIST_DELETE, 0);
    CHECK(ListView_GetItemCount(list) == 5000 && history_warnings == 1);
    CHECK(SetTimer(nullptr, 0, 100, confirm_clear));
    SendMessageW(history, WM_COMMAND, IDC_HIST_CLEAR, 0);
    CHECK(ListView_GetItemCount(list) == 5000 && history_warnings == 2);
    history_close_window();
    CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(locked != INVALID_HANDLE_VALUE);
    CHECK(!history_save_all({}) && !history_add(L"new", 10, 10, L"gif", 5000));
    CloseHandle(locked);
    CHECK(history_load().size() == 5000 && history_load().front().path == L"新4");
    CHECK(DeleteFileW(path.c_str()));
    std::puts("PASS history Unicode, limits, order, read-only and locked writes");
}

static void CALLBACK reject_fallback(HWND, UINT, UINT_PTR, DWORD) {
    if (auto prompt = FindWindowW(L"#32770", nullptr)) SendMessageW(prompt, WM_COMMAND, IDNO, 0);
}

static void test_capture() {
    MonitorInfo a, b;
    a.device_id = L"DISPLAY#1";
    b.device_id = L"DISPLAY#2";
    CHECK(monitor_index({b, a}, L"display#1") == 1);
    CHECK(monitor_index({a, a}, a.device_id) == -1);
    CHECK(monitor_index({b}, a.device_id) == -1 && monitor_index({b}, L"") == -1);
    WNDCLASSW window{};
    window.hInstance = GetModuleHandleW(nullptr);
    window.lpszClassName = L"ScreenSnap.PrintFixture";
    window.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    window.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        if (msg == WM_PAINT) {
            PAINTSTRUCT paint{};
            auto dc = BeginPaint(hwnd, &paint);
            FillRect(dc, &paint.rcPaint, (HBRUSH)GetStockObject(WHITE_BRUSH));
            EndPaint(hwnd, &paint);
            return 0;
        }
        if (msg == WM_PRINT || msg == WM_PRINTCLIENT) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect((HDC)wp, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    };
    CHECK(RegisterClassW(&window));
    auto target = CreateWindowW(window.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
                                100, 100, 300, 200, nullptr, nullptr, nullptr, nullptr);
    auto cover = CreateWindowW(L"STATIC", L"", WS_POPUP | WS_VISIBLE | SS_BLACKRECT,
                               150, 100, 200, 150, nullptr, nullptr, nullptr, nullptr);
    CHECK(target && cover);
    auto timer = SetTimer(nullptr, 0, 500, reject_fallback);
    CHECK(timer);
    for (int x : {100, -50}) {
        SetWindowPos(target, cover, x, 100, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        for (bool frame : {true, false}) {
            MSG msg{};
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
            UpdateWindow(target);
            CHECK(!IsHungAppWindow(target));
            auto result = capture_window(target, frame);
            if (!result || result->GetWidth() != 300 || result->GetHeight() != 200) {
                auto bounds = window_frame_rect(target);
                std::printf("window %ld,%ld,%ld,%ld frame %d result %ux%u hung %d\n",
                    bounds.left, bounds.top, bounds.right, bounds.bottom, frame,
                    result ? result->GetWidth() : 0, result ? result->GetHeight() : 0, IsHungAppWindow(target));
            }
            CHECK(result && result->GetWidth() == 300 && result->GetHeight() == 200);
            Color color;
            CHECK(result->GetPixel(175-x, 40, &color) == Gdiplus::Ok && color.GetR() == 255);
        }
    }
    KillTimer(nullptr, timer);
    DestroyWindow(cover);
    DestroyWindow(target);
    std::puts("PASS monitor resolution, covered and offscreen windows, full and client capture");
}

static void test_overlay_pin() {
    if (GetEnvironmentVariableW(L"SCREENSNAP_BENCH_OVERLAY", nullptr, 0)) {
        for (int factor : {1, 1, 2, 2}) {
            int w = factor * 1920, h = factor * 1080;
            auto bmp = std::make_unique<Bitmap>(w, h, PixelFormat32bppARGB);
            Gdiplus::Graphics(bmp.get()).Clear(Color(255, 255, 255));
            CHECK(SetTimer(nullptr, 0, 100, benchmark_overlay));
            CHECK(!select_from_snapshot(OverlayMode::Region, nullptr, true, {0,0,w,h}, std::move(bmp)));
        }
    }
    RECT area{};
    CHECK(SetTimer(nullptr, 0, 100, exercise_overlay));
    RECT vr{-250, -40, 150, 260};
    auto frozen = std::make_unique<Bitmap>(400, 300, PixelFormat32bppARGB);
    frozen->SetPixel(10, 7, Color(255, 15, 30));
    auto image = select_from_snapshot(OverlayMode::Region, &area, true, vr, std::move(frozen));
    CHECK(image && image->GetWidth() == 128 && image->GetHeight() == 90);
    Color first;
    CHECK(image->GetPixel(0, 0, &first) == Gdiplus::Ok && first.GetG() == 15);
    CHECK(area.left == vr.left + 10 && area.top == vr.top + 7);
    recording::Options session{};
    session.config.cursor = true;
    session.config.countdown = 0;
    CHECK(SetTimer(nullptr, 0, 100, toggle_pointer_and_select));
    CHECK(select_recording_from_snapshot(session, vr, std::make_unique<Bitmap>(400, 300, PixelFormat32bppARGB)));
    CHECK(!session.config.cursor && EqualRect(&session.area, &area));
    CHECK(SetTimer(nullptr, 0, 100, cancel_overlay));
    CHECK(!select_recording_from_snapshot(session, vr, std::make_unique<Bitmap>(400, 300, PixelFormat32bppARGB)));
    CHECK(IsRectEmpty(&session.area));
    CHECK(SetTimer(nullptr, 0, 100, cancel_overlay));
    CHECK(!select_from_snapshot(OverlayMode::PickWindow, nullptr, false, vr,
                                std::make_unique<Bitmap>(400, 300, PixelFormat32bppARGB)));
    create_pin_window(image.get(), 0);
    HWND pin = FindWindowW(L"ScreenSnap.Pin", nullptr);
    CHECK(pin);
    SendMessageW(pin, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    GetWindowRect(pin, &area);
    CHECK(area.right - area.left > 128);
    SendMessageW(pin, WM_RBUTTONDOWN, 0, 0);
    CHECK(!IsWindow(pin));
}

static void test_independent_outputs(HWND hwnd) {
    auto cfg = default_config();
    cfg.shortcuts.resize(2);
    cfg.show_balloon = false;
    auto folder = exe_dir() + L"\\outputs";
    for (auto& r : cfg.shortcuts) {
        r.tasks = TaskSaveFile;
        r.filename_format = L"SameRegion";
    }
    cfg.shortcuts[0].save_folder = exe_dir();
    cfg.shortcuts[1].save_folder = folder;
    cfg.shortcuts[1].image_format = L"jpg";
    CHECK(save_config(cfg, g_app.ini_path));
    load_config(g_app.cfg, g_app.ini_path);
    for (int id : {1, 2}) {
        auto* rule = shortcut_for_id(g_app.cfg, id);
        CHECK(rule && rule->type == CaptureType::Region);
        run_after_capture(std::make_unique<Bitmap>(40, 30, PixelFormat32bppARGB), hwnd, *rule);
    }
    auto history = history_load();
    CHECK(history.size() == 2);
    CHECK(history[0].path == folder + L"\\SameRegion.jpg");
    CHECK(history[1].path == exe_dir() + L"\\SameRegion.png");
    for (auto& item : history)
        CHECK(DeleteFileW(item.path.c_str()));
    CHECK(RemoveDirectoryW(folder.c_str()));
    history_save_all({});
}

static void test_tasks(HWND hwnd) {
    Shortcut cfg;
    cfg.tasks = TaskSaveFile;
    g_app.cfg.show_balloon = false;
    g_app.cfg.max_history = 3;
    cfg.save_folder = exe_dir();
    cfg.filename_format = L"合成图片-Ω";
    std::vector<std::wstring> files;
    history_show_window(hwnd);
    HWND list = GetDlgItem(history_get_hwnd(), IDC_HIST_LIST);
    CHECK(list);
    for (auto fmt : {L"png", L"jpg", L"bmp", L"png"}) {
        cfg.image_format = fmt;
        auto image = std::make_unique<Bitmap>(31, 22, PixelFormat32bppARGB);
        run_after_capture(std::move(image), hwnd, cfg);
        auto items = history_load();
        CHECK(!items.empty() && items.size() <= 3);
        CHECK(ListView_GetItemCount(list) == (int)items.size());
        const auto& item = items.front();
        CHECK(item.format == fmt && item.width == 31 && item.height == 22);
        CHECK(item.path.find(cfg.filename_format) != std::wstring::npos);
        Bitmap saved(item.path.c_str());
        GUID raw{};
        CHECK(saved.GetRawFormat(&raw) == Gdiplus::Ok);
        CHECK(raw == (cfg.image_format == L"png"   ? Gdiplus::ImageFormatPNG
                      : cfg.image_format == L"jpg" ? Gdiplus::ImageFormatJPEG
                                                   : Gdiplus::ImageFormatBMP));
        files.push_back(item.path);
    }
    CHECK(files.back() != files.front() && history_load().size() == 3);
    SendMessageW(history_get_hwnd(), WM_COMMAND, IDC_HIST_DELETE, 0);
    CHECK(history_load().size() == 2);
    history_close_window();
    history_save_all({});
    CHECK(history_load().empty());
    CHECK(DeleteFileW(history_file_path().c_str()));
    for (auto& file : files)
        CHECK(DeleteFileW(file.c_str()));
}

static void CALLBACK exercise_editor(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    auto command = [editor](int id) { SendMessageW(editor, WM_COMMAND, id, 0); };
    RECT rc{};
    GetClientRect(editor, &rc);
    int x = rc.right / 2, y = rc.bottom / 2;
    auto pixel = [editor](int x, int y) {
        UpdateWindow(editor);
        HDC dc = GetDC(editor);
        COLORREF color = GetPixel(dc, x, y);
        ReleaseDC(editor, dc);
        return color;
    };
    auto base = pixel(x + 120, y + 25);
    CHECK(base == RGB(255, 255, 255));
    SendMessageW(editor, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x, 12));
    CHECK(GetCursor() == LoadCursorW(nullptr, IDC_ARROW));
    SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + 120, y + 50));
    CHECK(GetCursor() == LoadCursorW(nullptr, IDC_CROSS));
    CHECK(pixel(x + 120, y + 25) != base);
    SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + 60, y + 50));
    CHECK(pixel(x + 120, y + 25) == base);
    SendMessageW(editor, WM_LBUTTONUP, 0, MAKELPARAM(x + 60, y + 50));
    CHECK(pixel(x + 60, y + 25) != base);
    SendMessageW(editor, WM_SETCURSOR, (WPARAM)GetDlgItem(editor, 4101), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    CHECK(GetCursor() == LoadCursorW(nullptr, IDC_ARROW));
    command(4120);
    CHECK(pixel(x + 60, y + 25) == base);
    command(4121);
    CHECK(pixel(x + 60, y + 25) != base);
    command(4100);
    SendMessageW(editor, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x + 60, y + 25));
    SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + 160, y + 25));
    CHECK(pixel(x + 60, y + 25) == base);
    CHECK(pixel(x + 160, y + 25) != base);
    SendMessageW(editor, WM_LBUTTONUP, 0, MAKELPARAM(x + 160, y + 25));
    command(4120);
    CHECK(pixel(x + 160, y + 25) == base);
    CHECK(pixel(x + 60, y + 25) != base);
    command(4120);
    CHECK(pixel(x + 60, y + 25) == base);
    auto drag = [=](int tool, int dx, int dy) {
        command(4100 + tool);
        SendMessageW(editor, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + dx / 2, y + dy / 2));
        SendMessageW(editor, WM_LBUTTONUP, 0, MAKELPARAM(x + dx, y + dy));
    };
    for (int tool = 1; tool <= 7; ++tool)
        drag(tool, -90, -45);
    drag(0, 20, 20);
    command(4123); // delete
    command(4122); // clear
    for (int i = 0; i < 10; ++i)
        command(4120);
    CHECK(!IsWindowEnabled(GetDlgItem(editor, 4120)));
    for (int i = 0; i < 9; ++i)
        command(4121);
    CHECK(IsWindowEnabled(GetDlgItem(editor, 4122)));
    SendMessageW(editor, WM_KEYDOWN, VK_RETURN, 0);
}

static void CALLBACK exercise_drawing(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    wchar_t text[90]{};
    GetDlgItemTextW(editor, 4124, text, _countof(text));
    CHECK(wcscmp(text, tr(S::CopyDone)) == 0);
    RECT rc{};
    GetClientRect(editor, &rc);
    int x = rc.right / 2, y = rc.bottom / 2;
    SendMessageW(editor, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    SendMessageW(editor, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + 60, y + 35));
    SendMessageW(editor, WM_LBUTTONUP, 0, MAKELPARAM(x + 60, y + 35));
    BYTE keys[256]{};
    CHECK(GetKeyboardState(keys));
    keys[VK_CONTROL] = 0x80;
    CHECK(SetKeyboardState(keys));
    SendMessageW(editor, WM_KEYDOWN, 'C', 0);
    keys[VK_CONTROL] = 0;
    CHECK(SetKeyboardState(keys));
    CHECK(IsWindow(editor) && IsClipboardFormatAvailable(CF_DIB));
    auto sequence = GetClipboardSequenceNumber();
    SendMessageW(editor, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(!IsWindow(editor) && GetClipboardSequenceNumber() != sequence);
}

static void CALLBACK cancel_drawing(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    SendMessageW(editor, WM_KEYDOWN, VK_ESCAPE, 0);
}

static int drawing_case = 0;
static std::vector<BYTE> dib_bytes(HWND hwnd) {
    CHECK(OpenClipboard(hwnd));
    HANDLE dib = GetClipboardData(CF_DIB);
    auto hdr = static_cast<BITMAPINFOHEADER*>(GlobalLock(dib));
    CHECK(hdr && hdr->biSizeImage == 600 * 500 * 3);
    auto p = reinterpret_cast<BYTE*>(hdr + 1);
    std::vector<BYTE> result(p, p + hdr->biSizeImage);
    GlobalUnlock(dib);
    CloseClipboard();
    return result;
}

static std::vector<BYTE> mosaic;
static void CALLBACK export_drawing(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    auto editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    auto command = [editor](int id){ SendMessageW(editor,WM_COMMAND,id,0); };
    RECT r{};
    GetClientRect(editor,&r);
    int x = r.right/2, y = r.bottom/2;
    if (drawing_case == 4) {
        command(4126);
        return;
    }
    if (drawing_case == 5) {
        command(4108);
        for (int key : {VK_ESCAPE,VK_RETURN}) {
            SendMessageW(editor,WM_LBUTTONDOWN,0,MAKELPARAM(x,y));
            HWND edit = GetDlgItem(editor,4160);
            CHECK(edit);
            SetWindowTextW(edit,L"文字");
            for (int id : {4131,4152}) {
                SendDlgItemMessageW(editor,id,BM_CLICK,0,0);
                CHECK(GetFocus()==edit);
            }
            SendMessageW(edit, WM_IME_STARTCOMPOSITION, 0, 0);
            SendMessageW(edit, WM_KEYDOWN, key, 0);
            CHECK(IsWindow(edit));
            SendMessageW(edit, WM_IME_ENDCOMPOSITION, 0, 0);
            SendMessageW(edit,WM_KEYDOWN,key,0);
            CHECK(!IsWindow(edit) && GetFocus()==editor);
        }
        SendMessageW(editor,WM_CLOSE,0,0);
        return;
    }
    command(4107);
    SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x-90,y-60));
    SendMessageW(editor,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x+90,y+60));
    if (!drawing_case) SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(x+90,y+60));
    if (drawing_case==2 || drawing_case==3) {
        SendMessageW(editor,WM_KEYDOWN,VK_RETURN,0);
        return;
    }
    BYTE keys[256]{};
    CHECK(GetKeyboardState(keys));
    keys[VK_CONTROL] = 0x80;
    CHECK(SetKeyboardState(keys));
    SendMessageW(editor,WM_KEYDOWN,'C',0);
    keys[VK_CONTROL] = 0;
    CHECK(SetKeyboardState(keys));
    if (!drawing_case) mosaic = dib_bytes(editor);
    else {
        CHECK(mosaic==dib_bytes(editor));
        SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(x+90,y+60));
        command(4120);
        CHECK(!IsWindowEnabled(GetDlgItem(editor,4120)));
    }
    SendMessageW(editor,WM_KEYDOWN,VK_ESCAPE,0);
}

static void test_exports(HWND owner) {
    for (drawing_case=0;drawing_case<=5;++drawing_case) {
        Shortcut rule;
        rule.tasks = TaskAnnotate | TaskSaveFile | TaskClipboard;
        if (drawing_case==3) rule.tasks = TaskAnnotate;
        rule.save_folder = exe_dir();
        rule.filename_format = L"export";
        auto image = std::make_unique<Bitmap>(600,500,PixelFormat32bppARGB);
        {
            Gdiplus::Graphics g(image.get());
            g.Clear(Color(255,255,255));
            Gdiplus::SolidBrush black(Color(0,0,0));
            for (int x=0;x<600;x+=4) g.FillRectangle(&black,x,0,2,500);
        }
        auto seq=GetClipboardSequenceNumber();
        CHECK(SetTimer(nullptr,0,100,export_drawing));
        run_after_capture(std::move(image),owner,rule);
        auto path=exe_dir()+L"\\export.png";
        if (drawing_case==2 || drawing_case==4) {
            {
                Bitmap file(path.c_str());
                CHECK(file.GetWidth()==600);
                auto clipboard = dib_bytes(owner);
                CHECK((mosaic == clipboard) == (drawing_case == 2));
                HGLOBAL dib = make_clipboard_dib(&file);
                auto header = static_cast<BITMAPINFOHEADER*>(GlobalLock(dib));
                CHECK(header && header->biSizeImage == clipboard.size());
                CHECK(!memcmp(header + 1, clipboard.data(), clipboard.size()));
                GlobalUnlock(dib);
                GlobalFree(dib);
            }
            CHECK(DeleteFileW(path.c_str()));
        } else {
            CHECK(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES);
            if (drawing_case==5) CHECK(seq==GetClipboardSequenceNumber());
            else CHECK(mosaic==dib_bytes(owner));
        }
        if (!drawing_case) {
            int diff=0;
            for(int i=0;i<600*500;++i) if(mosaic[i*3]!=(i%4<2 ? 0:255)) ++diff;
            CHECK(diff>500);
            CHECK(history_load().empty());
        }
    }
    CHECK(history_load().size()==2);
    std::puts("PASS mosaic drag C/Enter, undo, cancel, original, text focus");
}

static void test_drawing(HWND owner, bool privateClipboard) {
    Shortcut rule;
    rule.tasks = TaskAnnotate;
    rule.ask_annotate = true; // Standalone drawing goes straight to the editor.
    DWORD sequence = GetClipboardSequenceNumber();
    CHECK(SetTimer(nullptr, 0, 100, cancel_drawing));
    run_after_capture(std::make_unique<Bitmap>(600, 500), owner, rule);
    CHECK(!FindWindowW(L"ScreenSnap.Editor", nullptr));
    if (!privateClipboard) return;
    CHECK(GetClipboardSequenceNumber() == sequence);
    auto image = std::make_unique<Bitmap>(600, 500);
    {
        Gdiplus::Graphics g(image.get());
        g.Clear(Color(255, 255, 255));
    }
    CHECK(SetTimer(nullptr, 0, 100, exercise_drawing));
    run_after_capture(std::move(image), owner, rule);
    CHECK(OpenClipboard(owner));
    HANDLE dib = GetClipboardData(CF_DIB);
    auto header = static_cast<BITMAPINFOHEADER*>(GlobalLock(dib));
    CHECK(header && header->biWidth == 600 && header->biHeight == 500 && header->biBitCount == 24);
    auto pixels = reinterpret_cast<const BYTE*>(header + 1);
    bool red = false;
    for (int i = 0; i < 600 * 500; ++i)
        if (pixels[i * 3 + 2] > 180 && pixels[i * 3 + 1] < 130) red = true;
    CHECK(red);
    GlobalUnlock(dib);
    CloseClipboard();
}

static void CALLBACK benchmark_drawing(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    SetWindowPos(editor, nullptr, 0, 0, 1600, 960, SWP_NOZORDER | SWP_NOACTIVATE);
    auto mouse = [&](UINT msg, int x, int y) {
        SendMessageW(editor, msg, msg == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(x, y));
    };
    for (int i = 0; i < 40; ++i) {
        int x = 200 + (i % 10) * 95, y = 210 + (i / 10) * 80;
        mouse(WM_LBUTTONDOWN, x, y);
        mouse(WM_LBUTTONUP, x + 65, y + 45);
    }
    using Clock = std::chrono::steady_clock;
    for (int tool : {5, 1, 0, 7}) {
        SendMessageW(editor, WM_COMMAND, 4100 + tool, 0);
        UpdateWindow(editor);
        int x = tool ? 320 : 228, y = tool ? 545 : 224;
        mouse(WM_LBUTTONDOWN, x, y);
        UpdateWindow(editor);
        constexpr int frames = 120;
        auto start = Clock::now();
        for (int i = 1; i <= frames; ++i) {
            mouse(WM_MOUSEMOVE, x + i * 6, y + 2 * (i % 80));
            UpdateWindow(editor);
        }
        GdiFlush();
        double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        std::printf("4K source, 1600x960 window, tool %d: %.3f ms/update\n", tool, ms / frames);
        mouse(WM_LBUTTONUP, x + 720, y + 80);
    }
    SendMessageW(editor, WM_KEYDOWN, VK_ESCAPE, 0);
}

static void CALLBACK preview_editor(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    HWND editor = FindWindowW(L"ScreenSnap.Editor", nullptr);
    CHECK(editor);
    auto capture = [&](int w, int h, int dpi, const wchar_t* file) {
        SetWindowPos(editor, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        RECT bounds{};
        GetWindowRect(editor, &bounds);
        SendMessageW(editor, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&bounds);
        RedrawWindow(editor, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        RECT rc{};
        GetClientRect(editor, &rc);
        MapWindowPoints(editor, nullptr, (POINT*)&rc, 2);
        std::vector<RECT> buttons;
        for (HWND c = GetWindow(editor, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            if (!IsWindowVisible(c)) continue;
            RECT r{}, hit{};
            GetWindowRect(c, &r);
            CHECK(IntersectRect(&hit, &rc, &r) && EqualRect(&hit, &r));
            for (auto& other : buttons) CHECK(!IntersectRect(&hit, &other, &r));
            buttons.push_back(r);
        }
        CHECK(buttons.size() >= 33);
        GetClientRect(editor, &rc);
        Bitmap image(rc.right, rc.bottom, PixelFormat24bppRGB);
        {
            Gdiplus::Graphics g(&image);
            HDC dc = g.GetHDC();
            CHECK(PrintWindow(editor, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT));
            g.ReleaseHDC(dc);
        }
        CHECK(save_bitmap(&image, exe_dir() + file, L"png"));
    };
    if (i18n_is_zh()) {
        SetWindowPos(editor, nullptr, 0, 0, 1080, 812, SWP_NOZORDER | SWP_NOACTIVATE);
        auto mark = [editor](int tool, int x, int y, int x2, int y2) {
            SendDlgItemMessageW(editor, 4100 + tool, BM_CLICK, 0, 0);
            SendMessageW(editor, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
            SendMessageW(editor, WM_LBUTTONUP, 0, MAKELPARAM(x2, y2));
        };
        mark(1, 603, 382, 804, 438);
        mark(4, 844, 300, 755, 375);
        capture(1080, 812, 96, L"\\ed.png");
        capture(750, 540, 96, L"\\sm.png");
    } else {
        SendDlgItemMessageW(editor, 4134, BM_CLICK, 0, 0);
        SendDlgItemMessageW(editor, 4153, BM_CLICK, 0, 0);
        capture(1580, 940, 144, L"\\eh.png");
    }
    SendMessageW(editor, WM_KEYDOWN, VK_ESCAPE, 0);
}

static void test_editor(HWND owner) {
    Bitmap source(600, 500, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&source);
        g.Clear(Color(255, 255, 255));
    }
    CHECK(SetTimer(nullptr, 0, 100, exercise_editor));
    bool applied = false;
    auto edited = run_editor(&source, owner, &applied);
    CHECK(applied && edited && edited->GetWidth() == 600 && edited->GetHeight() == 500);
    int changed = 0;
    for (int x = 0; x < 600; x += 2)
        for (int y = 0; y < 500; y += 2) {
            Color color;
            edited->GetPixel(x, y, &color);
            if (color.GetG() < 200) ++changed;
        }
    CHECK(changed > 10);
    if (GetEnvironmentVariableW(L"SCREENSNAP_TEST_RENDER", nullptr, 0)) {
        Bitmap demo((exe_dir() + L"\\zh.png").c_str());
        i18n_set(Lang::ZhCN);
        CHECK(SetTimer(nullptr, 0, 100, preview_editor));
        run_editor(&demo, owner, &applied, true);
        i18n_set(Lang::EnUS);
        CHECK(SetTimer(nullptr, 0, 100, preview_editor));
        run_editor(&demo, owner, &applied, true);
    }
    if (GetEnvironmentVariableW(L"SCREENSNAP_BENCH_EDITOR", nullptr, 0)) {
        Bitmap large(3840, 2160, PixelFormat32bppARGB);
        CHECK(SetTimer(nullptr, 0, 100, benchmark_drawing));
        run_editor(&large, owner, &applied);
    }
}

int wmain(int argc, wchar_t** argv) {
    // Keep the test windows off the interactive desktop.
    HWINSTA originalStation = GetProcessWindowStation();
    HWINSTA station = nullptr;
    if (argc == 2 && wcscmp(argv[1], L"--private-clipboard") == 0) {
        auto name = L"ScreenSnapClipboard" + std::to_wstring(GetCurrentProcessId());
        station = CreateWindowStationW(name.c_str(), 0, GENERIC_ALL, nullptr);
        CHECK(station && station != originalStation && SetProcessWindowStation(station));
    }
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    HDESK desktop = CreateDesktopW((L"ScreenSnapTest" + std::to_wstring(GetCurrentProcessId())).c_str(), nullptr,
                                   nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(desktop && SetThreadDesktop(desktop));
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES};
    CHECK(InitCommonControlsEx(&icc));
    ULONG_PTR token{};
    Gdiplus::GdiplusStartupInput input;
    CHECK(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
    g_app.ini_path = config_file_path();
    CHECK(GetFileAttributesW(g_app.ini_path.c_str()) == INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesW(history_file_path().c_str()) == INVALID_FILE_ATTRIBUTES);
    test_config(g_app.ini_path);
    test_dib();
    g_app.cfg = default_config();
    CHECK(main_window_create(GetModuleHandleW(nullptr)));
    if (!station) {
        test_recording();
        test_main(g_app.main_hwnd);
        CHECK(SetTimer(nullptr,0,100,close_settings));
        CHECK(!GetDlgItem(g_app.main_hwnd, IDM_REC_GIF));
        CHECK(!GetDlgItem(g_app.main_hwnd, IDM_REC_MP4));
        CHECK(IsWindowVisible(GetDlgItem(g_app.main_hwnd, IDC_ADD)));
        CHECK(IsWindowVisible(GetDlgItem(g_app.main_hwnd, IDC_REC_OPTIONS)));
        SendDlgItemMessageW(g_app.main_hwnd,IDC_REC_OPTIONS,BM_CLICK,0,0);
        CHECK(!g_app.cfg.recording.reveal_file);
        CHECK(!g_app.cfg.recording.cursor && g_app.cfg.recording.keys[0].vk=='G');
        hotkeys_release(g_app.main_hwnd);
        test_independent_outputs(g_app.main_hwnd);
        test_tasks(g_app.main_hwnd);
        test_editor(g_app.main_hwnd);
        test_overlay_pin();
        test_history();
        test_capture();
        test_recording_ui();
    }
    test_drawing(g_app.main_hwnd, station != nullptr);
    if (station) test_exports(g_app.main_hwnd);
    DestroyWindow(g_app.main_hwnd);
    if (!station) CHECK(DeleteFileW(g_app.ini_path.c_str()));
    Gdiplus::GdiplusShutdown(token);
    CoUninitialize();
    SetThreadDesktop(original);
    CloseDesktop(desktop);
    if (station) {
        SetProcessWindowStation(originalStation);
        CloseWindowStation(station);
    }
    if (station) std::puts("PASS drawing to isolated clipboard, Ctrl+C, Enter and Esc");
    else std::puts("PASS independent rules, shortcut editor, hotkeys, clipboard DIB, bilingual layout (96/144 DPI), "
              "history, image encoders, editor, overlay, pin");
    return 0;
}
