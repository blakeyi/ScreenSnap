#include "main_window.h"
#include "app.h"
#include "config.h"
#include "i18n.h"
#include "resource.h"
#include "util.h"
#include "history.h"
#include "capture.h"
#include "hotkeys.h"
#include "tray.h"
#include <commctrl.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <memory>
#include <vector>

const wchar_t* const kMainWindowClass = L"ScreenSnap.MainWindow";

namespace {

HFONT g_uiFont = nullptr;
std::vector<std::unique_ptr<Gdiplus::Bitmap>> g_btnIcons;
std::vector<MonitorInfo> g_monitors;

const int kCapBtnIds[6] = { IDC_BTN_REGION, IDC_BTN_FULLSCREEN, IDC_BTN_ACTIVEWIN, IDC_BTN_MONITOR, IDC_BTN_LASTREGION, IDC_BTN_PICKWIN };
const int kCapBtnPng[6] = { IDR_PNG_REGION, IDR_PNG_FULLSCREEN, IDR_PNG_WINDOW, IDR_PNG_MONITOR, IDR_PNG_LASTREGION, IDR_PNG_CAMERA };
const S kCapBtnStr[6] = { S::CaptureRegion, S::CaptureFullscreen, S::CaptureActiveWindow, S::CaptureMonitor, S::CaptureLastRegion, S::CaptureWindow };

const S kTaskStr[8] = {
    S::TaskAnnotate, S::TaskClipboard, S::TaskSave, S::TaskSaveAs,
    S::TaskCopyPath, S::TaskExplorer, S::TaskPin, S::TaskPrint
};

HWND mk(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0) {
    HWND hwnd = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (hwnd && g_uiFont) SendMessageW(hwnd, WM_SETFONT, (WPARAM)g_uiFont, TRUE);
    return hwnd;
}

void populate_monitors(HWND hwnd) {
    HWND combo = GetDlgItem(hwnd, IDC_MONITOR_COMBO);
    if (!combo) return;
    g_monitors = enum_monitors();
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g_monitors.size(); ++i) {
        std::wstring s = std::wstring(tr(S::MonitorPrefix)) + std::to_wstring(i + 1) + L" (" +
                         std::to_wstring(g_monitors[i].rect.right - g_monitors[i].rect.left) + L"x" +
                         std::to_wstring(g_monitors[i].rect.bottom - g_monitors[i].rect.top) + L")";
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    int sel = g_app.cfg.selected_monitor;
    if (sel < 0 || sel >= (int)g_monitors.size()) sel = 0;
    SendMessageW(combo, CB_SETCURSEL, sel, 0);
}

std::wstring browse_folder(HWND owner, const std::wstring& initial) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return L"";
    std::wstring result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(tr(S::FolderDialogTitle));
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

void draw_icon_button(DRAWITEMSTRUCT* dis) {
    int id = dis->CtlID;
    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    COLORREF bg = pressed ? RGB(220, 234, 255) : RGB(250, 251, 252);
    COLORREF border = pressed ? RGB(0, 120, 215) : RGB(204, 209, 216);

    HDC mem = CreateCompatibleDC(dc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    HBITMAP hb = CreateCompatibleBitmap(dc, w, h);
    HGDIOBJ old = SelectObject(mem, hb);
    HBRUSH br = CreateSolidBrush(bg);
    RECT local{ 0, 0, w, h };
    FillRect(mem, &local, br);
    DeleteObject(br);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ op = SelectObject(mem, pen);
    HGDIOBJ ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
    Rectangle(mem, 0, 0, w, h);
    SelectObject(mem, op);
    SelectObject(mem, ob);
    DeleteObject(pen);

    // Icon via GDI+
    Gdiplus::Graphics g(mem);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    int iconIdx = -1;
    for (int i = 0; i < 6; ++i) if (kCapBtnIds[i] == id) iconIdx = i;
    if (iconIdx >= 0 && iconIdx < (int)g_btnIcons.size() && g_btnIcons[iconIdx]) {
        g.DrawImage(g_btnIcons[iconIdx].get(), 10.0f, (h - 20.0f) / 2, 20.0f, 20.0f);
    }

    wchar_t text[256] = {0};
    GetWindowTextW(dis->hwndItem, text, 256);
    RECT trc{ 38, 0, w - 8, h };
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, RGB(25, 28, 32));
    if (g_uiFont) SelectObject(mem, g_uiFont);
    DrawTextW(mem, text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
}

LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_uiFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        for (int i = 0; i < 6; ++i) g_btnIcons.push_back(load_png_resource(kCapBtnPng[i]));

        // Column 1: Capture
        mk(hwnd, L"BUTTON", L"", BS_GROUPBOX, 14, 10, 280, 366, IDC_GRP_CAPTURE);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 28, 36, 252, 40, IDC_BTN_REGION);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 28, 84, 252, 40, IDC_BTN_FULLSCREEN);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 28, 132, 252, 40, IDC_BTN_ACTIVEWIN);
        mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 28, 182, 158, 240, IDC_MONITOR_COMBO);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 192, 180, 88, 40, IDC_BTN_MONITOR);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 28, 228, 252, 40, IDC_BTN_LASTREGION);
        mk(hwnd, L"BUTTON", L"", BS_OWNERDRAW, 28, 276, 252, 40, IDC_BTN_PICKWIN);
        mk(hwnd, L"BUTTON", L"", BS_PUSHBUTTON, 28, 326, 252, 34, IDC_BTN_HISTORY);

        // Left column bottom buttons (outside group)
        mk(hwnd, L"BUTTON", L"", BS_PUSHBUTTON, 14, 392, 280, 38, IDC_BTN_HIDE);
        mk(hwnd, L"BUTTON", L"", BS_PUSHBUTTON, 14, 440, 280, 38, IDC_BTN_EXIT);

        // Column 2: After capture tasks
        mk(hwnd, L"BUTTON", L"", BS_GROUPBOX, 306, 10, 262, 284, IDC_GRP_TASKS);
        for (int i = 0; i < 8; ++i) {
            mk(hwnd, L"BUTTON", L"", BS_AUTOCHECKBOX, 322, 34 + i * 30, 234, 24, IDC_TASK_FIRST + i);
        }

        // Hotkeys group
        mk(hwnd, L"BUTTON", L"", BS_GROUPBOX, 306, 306, 262, 324, IDC_GRP_HOTKEYS);
        for (int i = 0; i < 5; ++i) {
            mk(hwnd, L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 320, 34 + i * 33, 102, 24, IDC_HK_LBL_BASE + i);
            mk(hwnd, HOTKEY_CLASSW, L"", WS_BORDER, 424, 33 + i * 33, 130, 26, IDC_HK_BASE + i);
        }
        mk(hwnd, L"BUTTON", L"", BS_PUSHBUTTON, 320, 206, 234, 30, IDC_HK_APPLY);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 320, 244, 234, 76, IDC_LBL_HOTKEY_HINT);

        // Column 3: Settings
        mk(hwnd, L"BUTTON", L"", BS_GROUPBOX, 580, 10, 288, 434, IDC_GRP_SETTINGS);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 594, 34, 260, 20, IDC_LBL_LANG);
        mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 594, 56, 260, 200, IDC_LANG_COMBO);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 594, 96, 260, 20, IDC_LBL_FOLDER);
        mk(hwnd, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 594, 118, 178, 26, IDC_SAVE_EDIT);
        mk(hwnd, L"BUTTON", L"", BS_PUSHBUTTON, 778, 117, 76, 28, IDC_BROWSE_BTN);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 594, 156, 260, 20, IDC_LBL_NAME);
        mk(hwnd, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 594, 178, 260, 26, IDC_FMT_EDIT);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 594, 216, 260, 20, IDC_LBL_FORMAT);
        mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 594, 238, 150, 200, IDC_FORMAT_COMBO);
        HWND fmt = GetDlgItem(hwnd, IDC_FORMAT_COMBO);
        SendMessageW(fmt, CB_ADDSTRING, 0, (LPARAM)L"PNG");
        SendMessageW(fmt, CB_ADDSTRING, 0, (LPARAM)L"JPG");
        SendMessageW(fmt, CB_ADDSTRING, 0, (LPARAM)L"BMP");
        SendMessageW(fmt, CB_SETCURSEL, 0, 0);
        mk(hwnd, L"BUTTON", L"", BS_AUTOCHECKBOX, 594, 284, 260, 24, IDC_LBL_BALLOON);
        mk(hwnd, L"STATIC", L"", SS_LEFT, 594, 324, 260, 112, IDC_LBL_INFO);

        // Bottom-left small template hint label reuse IDC_LBL_INFO (in settings).
        main_window_refresh_texts(hwnd);
        main_window_sync_from_config(hwnd);
        return 0;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        for (int i = 0; i < 6; ++i) {
            if (dis->CtlID == (UINT)kCapBtnIds[i]) { draw_icon_button(dis); return TRUE; }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        // Tray popup menu commands.
        if (id >= IDM_TRAY_MONITOR_FIRST && id <= IDM_TRAY_MONITOR_LAST) {
            app_start_capture(CaptureType::Monitor, id - IDM_TRAY_MONITOR_FIRST);
            return 0;
        }
        if (id >= IDM_TASK_FIRST && id <= IDM_TASK_LAST) {
            uint32_t bit = 1u << (id - IDM_TASK_FIRST);
            app_toggle_task(bit, (g_app.cfg.tasks & bit) == 0);
            return 0;
        }
        switch (id) {
        case IDM_TRAY_REGION: app_start_capture(CaptureType::Region); return 0;
        case IDM_TRAY_FULLSCREEN: app_start_capture(CaptureType::Fullscreen); return 0;
        case IDM_TRAY_ACTIVEWIN: app_start_capture(CaptureType::ActiveWindow); return 0;
        case IDM_TRAY_LASTREGION: app_start_capture(CaptureType::LastRegion); return 0;
        case IDM_TRAY_PICKWIN: app_start_capture(CaptureType::Window); return 0;
        case IDM_LANG_AUTO: app_set_language(Lang::Auto); return 0;
        case IDM_LANG_ZH: app_set_language(Lang::ZhCN); return 0;
        case IDM_LANG_EN: app_set_language(Lang::EnUS); return 0;
        case IDM_TRAY_HISTORY: history_show_window(hwnd); return 0;
        case IDM_TRAY_MAIN: app_show_main_window(); return 0;
        case IDM_TRAY_EXIT: app_exit(); return 0;
        default: break;
        }

        if (id >= IDC_TASK_FIRST && id < IDC_TASK_FIRST + 8 && code == BN_CLICKED) {
            int idx = id - IDC_TASK_FIRST;
            bool checked = SendMessageW(GetDlgItem(hwnd, id), BM_GETCHECK, 0, 0) == BST_CHECKED;
            app_toggle_task(1u << idx, checked);
            return 0;
        }
        if (id == IDC_LBL_BALLOON && code == BN_CLICKED) {
            bool checked = SendMessageW(GetDlgItem(hwnd, id), BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_app.cfg.show_balloon = checked;
            save_config(g_app.cfg, g_app.ini_path);
            return 0;
        }
        switch (id) {
        case IDC_BTN_REGION: main_window_flush_edits(hwnd); app_start_capture(CaptureType::Region); return 0;
        case IDC_BTN_FULLSCREEN: main_window_flush_edits(hwnd); app_start_capture(CaptureType::Fullscreen); return 0;
        case IDC_BTN_ACTIVEWIN: main_window_flush_edits(hwnd); app_start_capture(CaptureType::ActiveWindow); return 0;
        case IDC_BTN_LASTREGION: main_window_flush_edits(hwnd); app_start_capture(CaptureType::LastRegion); return 0;
        case IDC_BTN_PICKWIN: main_window_flush_edits(hwnd); app_start_capture(CaptureType::Window); return 0;
        case IDC_BTN_MONITOR: {
            main_window_flush_edits(hwnd);
            int sel = (int)SendMessageW(GetDlgItem(hwnd, IDC_MONITOR_COMBO), CB_GETCURSEL, 0, 0);
            app_start_capture(CaptureType::Monitor, sel < 0 ? 0 : sel);
            return 0;
        }
        case IDC_MONITOR_COMBO:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(GetDlgItem(hwnd, id), CB_GETCURSEL, 0, 0);
                if (sel >= 0) {
                    g_app.cfg.selected_monitor = sel;
                    save_config(g_app.cfg, g_app.ini_path);
                }
            }
            return 0;
        case IDC_LANG_COMBO:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(GetDlgItem(hwnd, id), CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel <= 2) app_set_language((Lang)sel);
            }
            return 0;
        case IDC_FORMAT_COMBO:
            if (code == CBN_SELCHANGE) main_window_flush_edits(hwnd);
            return 0;
        case IDC_SAVE_EDIT:
        case IDC_FMT_EDIT:
            if (code == EN_KILLFOCUS) main_window_flush_edits(hwnd);
            return 0;
        case IDC_BROWSE_BTN: {
            std::wstring dir = browse_folder(hwnd, g_app.cfg.save_folder);
            if (!dir.empty()) {
                g_app.cfg.save_folder = dir;
                SetWindowTextW(GetDlgItem(hwnd, IDC_SAVE_EDIT), dir.c_str());
                save_config(g_app.cfg, g_app.ini_path);
            }
            return 0;
        }
        case IDC_HK_APPLY: {
            main_window_flush_edits(hwnd);
            for (int i = 0; i < kHotkeyCount; ++i) {
                DWORD v = SendMessageW(GetDlgItem(hwnd, IDC_HK_BASE + i), HKM_GETHOTKEY, 0, 0);
                g_app.cfg.hotkeys[i] = hotkey_from_control(v);
            }
            save_config(g_app.cfg, g_app.ini_path);
            app_apply_hotkeys(true);
            return 0;
        }
        case IDC_BTN_HISTORY:
            history_show_window(hwnd);
            return 0;
        case IDC_BTN_HIDE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case IDC_BTN_EXIT:
            app_exit();
            return 0;
        }
        break;
    }
    case WM_HOTKEY: {
        int id = (int)wp;
        switch (id) {
        case HK_Region + 1: app_start_capture(CaptureType::Region); break;
        case HK_Fullscreen + 1: app_start_capture(CaptureType::Fullscreen); break;
        case HK_ActiveWindow + 1: app_start_capture(CaptureType::ActiveWindow); break;
        case HK_LastRegion + 1: app_start_capture(CaptureType::LastRegion); break;
        case HK_MainWindow + 1: app_show_main_window(); break;
        }
        return 0;
    }
    case WM_APP_TRAY: {
        int ev = (int)LOWORD(lp);
        if (ev == WM_LBUTTONUP || ev == NIN_SELECT) {
            app_show_main_window();
        } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            tray_show_menu(hwnd);
        } else if (ev == WM_LBUTTONDBLCLK) {
            app_show_main_window();
        }
        return 0;
    }
    case WM_CLOSE:
        main_window_flush_edits(hwnd);
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_DESTROY:
        hotkeys_release(hwnd);
        if (g_uiFont) { DeleteObject(g_uiFont); g_uiFont = nullptr; }
        g_btnIcons.clear();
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
    wc.hIconSm = wc.hIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kMainWindowClass;
    if (!RegisterClassExW(&wc)) return false;

    HWND hwnd = CreateWindowExW(0, kMainWindowClass, L"ScreenSnap",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 898, 686,
        nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;
    g_app.main_hwnd = hwnd;
    return true;
}

void main_window_refresh_texts(HWND hwnd) {
    if (!hwnd) return;
    SetWindowTextW(hwnd, tr(S::AppTitle));
    SetWindowTextW(GetDlgItem(hwnd, IDC_GRP_CAPTURE), tr(S::CaptureGroup));
    SetWindowTextW(GetDlgItem(hwnd, IDC_GRP_TASKS), tr(S::TasksGroup));
    SetWindowTextW(GetDlgItem(hwnd, IDC_GRP_SETTINGS), tr(S::SettingsGroup));
    SetWindowTextW(GetDlgItem(hwnd, IDC_GRP_HOTKEYS), tr(S::HotkeysGroup));

    for (int i = 0; i < 6; ++i)
        SetWindowTextW(GetDlgItem(hwnd, kCapBtnIds[i]), tr(kCapBtnStr[i]));
    for (int i = 0; i < 6; ++i) InvalidateRect(GetDlgItem(hwnd, kCapBtnIds[i]), nullptr, TRUE);
    for (int i = 0; i < 8; ++i)
        SetWindowTextW(GetDlgItem(hwnd, IDC_TASK_FIRST + i), tr(kTaskStr[i]));

    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_LANG), tr(S::LblLanguage));
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_FOLDER), tr(S::LblSaveFolder));
    SetWindowTextW(GetDlgItem(hwnd, IDC_BROWSE_BTN), tr(S::BtnBrowse));
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_NAME), tr(S::LblFileName));
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_FORMAT), tr(S::LblFormat));
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_BALLOON), tr(S::LblShowBalloon));
    SetWindowTextW(GetDlgItem(hwnd, IDC_HK_APPLY), tr(S::BtnApplyHotkeys));
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_HOTKEY_HINT), tr(S::HotkeyHint));
    SetWindowTextW(GetDlgItem(hwnd, IDC_BTN_HISTORY), tr(S::HistoryTitle));
    SetWindowTextW(GetDlgItem(hwnd, IDC_BTN_HIDE), tr(S::BtnHideToTray));
    SetWindowTextW(GetDlgItem(hwnd, IDC_BTN_EXIT), tr(S::BtnExit));

    const S hkS[kHotkeyCount] = {
        S::LblHotkeyRegion, S::LblHotkeyFullscreen, S::LblHotkeyActiveWindow,
        S::LblHotkeyLastRegion, S::LblHotkeyMainWindow
    };
    for (int i = 0; i < kHotkeyCount; ++i)
        SetWindowTextW(GetDlgItem(hwnd, IDC_HK_LBL_BASE + i), tr(hkS[i]));

    HWND lang = GetDlgItem(hwnd, IDC_LANG_COMBO);
    SendMessageW(lang, CB_RESETCONTENT, 0, 0);
    SendMessageW(lang, CB_ADDSTRING, 0, (LPARAM)tr(S::LangAuto));
    SendMessageW(lang, CB_ADDSTRING, 0, (LPARAM)tr(S::LangZh));
    SendMessageW(lang, CB_ADDSTRING, 0, (LPARAM)tr(S::LangEn));
    SendMessageW(lang, CB_SETCURSEL, (WPARAM)g_app.cfg.language, 0);

    populate_monitors(hwnd);

    std::wstring info = L"ScreenSnap 1.0 (GPLv3)\r\n\r\n" + g_app.ini_path;
    SetWindowTextW(GetDlgItem(hwnd, IDC_LBL_INFO), info.c_str());
}

void main_window_sync_from_config(HWND hwnd) {
    if (!hwnd) return;
    for (int i = 0; i < 8; ++i) {
        SendMessageW(GetDlgItem(hwnd, IDC_TASK_FIRST + i), BM_SETCHECK,
                     (g_app.cfg.tasks & (1u << i)) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    SendMessageW(GetDlgItem(hwnd, IDC_LBL_BALLOON), BM_SETCHECK, g_app.cfg.show_balloon ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(GetDlgItem(hwnd, IDC_SAVE_EDIT), g_app.cfg.save_folder.c_str());
    SetWindowTextW(GetDlgItem(hwnd, IDC_FMT_EDIT), g_app.cfg.filename_format.c_str());
    int fmtIdx = 0;
    if (g_app.cfg.image_format == L"jpg") fmtIdx = 1;
    else if (g_app.cfg.image_format == L"bmp") fmtIdx = 2;
    SendMessageW(GetDlgItem(hwnd, IDC_FORMAT_COMBO), CB_SETCURSEL, fmtIdx, 0);
    SendMessageW(GetDlgItem(hwnd, IDC_LANG_COMBO), CB_SETCURSEL, (WPARAM)g_app.cfg.language, 0);

    for (int i = 0; i < kHotkeyCount; ++i) {
        SendMessageW(GetDlgItem(hwnd, IDC_HK_BASE + i), HKM_SETHOTKEY,
                     (WPARAM)hotkey_to_control(g_app.cfg.hotkeys[i]), 0);
    }
    populate_monitors(hwnd);
}

void main_window_flush_edits(HWND hwnd) {
    if (!hwnd) return;
    wchar_t buf[2048] = {0};
    GetWindowTextW(GetDlgItem(hwnd, IDC_SAVE_EDIT), buf, 2048);
    std::wstring folder = trim_copy(buf);
    if (!folder.empty()) g_app.cfg.save_folder = folder;
    GetWindowTextW(GetDlgItem(hwnd, IDC_FMT_EDIT), buf, 2048);
    std::wstring name = trim_copy(buf);
    if (!name.empty()) g_app.cfg.filename_format = name;
    int fsel = (int)SendMessageW(GetDlgItem(hwnd, IDC_FORMAT_COMBO), CB_GETCURSEL, 0, 0);
    if (fsel == 1) g_app.cfg.image_format = L"jpg";
    else if (fsel == 2) g_app.cfg.image_format = L"bmp";
    else if (fsel == 0) g_app.cfg.image_format = L"png";
    save_config(g_app.cfg, g_app.ini_path);
}
