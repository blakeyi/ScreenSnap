#include "tray.h"
#include "app.h"
#include "i18n.h"
#include "capture.h"
#include "resource.h"
#include <vector>

static HMENU build_popup_menu() {
    HMENU root = CreatePopupMenu();
    HMENU cap = CreatePopupMenu();
    HMENU mon = CreatePopupMenu();
    HMENU tasks = CreatePopupMenu();
    HMENU lang = CreatePopupMenu();
    if (!root || !cap || !mon || !tasks || !lang) return root;

    auto addSub = [](HMENU m, HMENU sub, const std::wstring& text) {
        AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, text.c_str());
    };

    AppendMenuW(cap, MF_STRING, IDM_TRAY_REGION, tr(S::CaptureRegion));
    AppendMenuW(cap, MF_STRING, IDM_TRAY_FULLSCREEN, tr(S::CaptureFullscreen));
    AppendMenuW(cap, MF_STRING, IDM_TRAY_ACTIVEWIN, tr(S::CaptureActiveWindow));
    AppendMenuW(cap, MF_STRING, IDM_TRAY_LASTREGION, tr(S::CaptureLastRegion));
    AppendMenuW(cap, MF_STRING, IDM_TRAY_PICKWIN, tr(S::CaptureWindow));
    AppendMenuW(cap, MF_SEPARATOR, 0, nullptr);
    addSub(cap, mon, tr(S::CaptureMonitor));

    auto monitors = enum_monitors();
    for (size_t i = 0; i < monitors.size() && i < 16; ++i) {
        std::wstring label = std::wstring(tr(S::MonitorPrefix)) + std::to_wstring(i + 1) +
            L" (" + std::to_wstring(monitors[i].rect.right - monitors[i].rect.left) + L"x" +
            std::to_wstring(monitors[i].rect.bottom - monitors[i].rect.top) + L")";
        AppendMenuW(mon, MF_STRING, IDM_TRAY_MONITOR_FIRST + (UINT)i, label.c_str());
    }

    AppendMenuW(root, MF_POPUP, (UINT_PTR)cap, tr(S::MenuCapture));

    uint32_t mask = g_app.cfg.tasks;
    for (int i = 0; i < 8; ++i) {
        S sid = S::TaskAnnotate;
        switch (i) {
        case 0: sid = S::TaskAnnotate; break;
        case 1: sid = S::TaskClipboard; break;
        case 2: sid = S::TaskSave; break;
        case 3: sid = S::TaskSaveAs; break;
        case 4: sid = S::TaskCopyPath; break;
        case 5: sid = S::TaskExplorer; break;
        case 6: sid = S::TaskPin; break;
        case 7: sid = S::TaskPrint; break;
        }
        AppendMenuW(tasks, MF_STRING | ((mask & (1u << i)) ? MF_CHECKED : MF_UNCHECKED),
                    IDM_TASK_FIRST + i, tr(sid));
    }
    AppendMenuW(root, MF_POPUP, (UINT_PTR)tasks, tr(S::MenuTasks));

    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::Auto ? MF_CHECKED : 0), IDM_LANG_AUTO, tr(S::LangAuto));
    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::ZhCN ? MF_CHECKED : 0), IDM_LANG_ZH, tr(S::LangZh));
    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::EnUS ? MF_CHECKED : 0), IDM_LANG_EN, tr(S::LangEn));
    addSub(root, lang, tr(S::MenuLanguage));

    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(root, MF_STRING, IDM_TRAY_HISTORY, tr(S::HistoryTitle));
    AppendMenuW(root, MF_STRING, IDM_TRAY_MAIN, tr(S::MenuOpenMain));
    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(root, MF_STRING, IDM_TRAY_EXIT, tr(S::MenuExit));
    return root;
}

void tray_add(HWND hwnd) {
    if (g_app.tray_added) return;
    NOTIFYICONDATAW& nid = g_app.nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_app.hIcon;
    wcsncpy_s(nid.szTip, L"ScreenSnap", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    g_app.tray_added = true;
}

void tray_remove() {
    if (!g_app.tray_added) return;
    Shell_NotifyIconW(NIM_DELETE, &g_app.nid);
    g_app.tray_added = false;
}

void tray_update_tip() {
    if (!g_app.tray_added) return;
    g_app.nid.uFlags = NIF_TIP;
    wcsncpy_s(g_app.nid.szTip, tr(S::AppTitle), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
}

void tray_show_menu(HWND hwnd) {
    HMENU menu = build_popup_menu();
    if (!menu) return;
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);

    // Destroy submenus then root cleanly.
    int n = GetMenuItemCount(menu);
    for (int i = n - 1; i >= 0; --i) {
        HMENU sub = GetSubMenu(menu, i);
        if (sub) {
            int m = GetMenuItemCount(sub);
            for (int j = m - 1; j >= 0; --j) {
                HMENU sub2 = GetSubMenu(sub, j);
                if (sub2) DestroyMenu(sub2);
            }
            DestroyMenu(sub);
        }
    }
    DestroyMenu(menu);

    if (cmd) SendMessageW(hwnd, WM_COMMAND, cmd, 0);
}
