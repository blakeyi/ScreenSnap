#include "tray.h"
#include "recording/recording_ui.h"
#include "app.h"
#include "util.h"
#include "i18n.h"
#include "capture/capture.h"
#include "resource.h"
#include <vector>

static HMENU build_popup_menu(std::vector<HBITMAP>& icons) {
    HMENU root = CreatePopupMenu();
    HMENU lang = CreatePopupMenu();
    if (!root || !lang) {
        if (root) DestroyMenu(root);
        if (lang) DestroyMenu(lang);
        return nullptr;
    }

    const auto& rules = g_app.cfg.shortcuts;
    recording::add_menu(root);
    for (size_t i = 0; i < rules.size(); ++i) {
        const auto& rule = rules[i];
        if (!rule.enabled) continue;
        std::wstring label = shortcut_summary(rule) + L"\t" + hotkey_to_string(rule.key);
        AppendMenuW(root, MF_STRING, IDM_RUN_FIRST + i, label.c_str());
    }
    if (GetMenuItemCount(root)) AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::Auto ? MF_CHECKED : 0), IDM_LANG_AUTO, tr(S::LangAuto));
    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::ZhCN ? MF_CHECKED : 0), IDM_LANG_ZH, tr(S::LangZh));
    AppendMenuW(lang, MF_STRING | (g_app.cfg.language == Lang::EnUS ? MF_CHECKED : 0), IDM_LANG_EN, tr(S::LangEn));
    AppendMenuW(root, MF_POPUP, (UINT_PTR)lang, tr(S::MenuLanguage));

    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(root, MF_STRING, IDM_TRAY_HISTORY, tr(S::HistoryTitle));
    AppendMenuW(root, MF_STRING, IDM_TRAY_MAIN, tr(S::MenuOpenMain));
    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(root, MF_STRING, IDM_TRAY_EXIT, tr(S::MenuExit));

    auto icon = [&](HMENU menu, UINT id, int resource) {
        auto bmp = load_png_resource(resource);
        if (!bmp) return;
        HBITMAP image = nullptr;
        if (bmp->GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &image) != Gdiplus::Ok) return;
        icons.push_back(image);
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_BITMAP;
        item.hbmpItem = image;
        SetMenuItemInfoW(menu, id, FALSE, &item);
    };
    const int ids[] = { IDR_PNG_REGION, IDR_PNG_FULLSCREEN, IDR_PNG_WINDOW, IDR_PNG_MONITOR,
                        IDR_PNG_LASTREGION, IDR_PNG_CAMERA };
    for (size_t i = 0; i < rules.size(); ++i)
        if (rules[i].enabled) icon(root, IDM_RUN_FIRST + (UINT)i, ids[(int)rules[i].type]);
    icon(root, IDM_TRAY_HISTORY, IDR_PNG_HISTORY);
    icon(root, IDM_TRAY_MAIN, IDR_PNG_SETTINGS);
    icon(root, IDM_TRAY_EXIT, IDR_PNG_EXIT);
    return root;
}

void tray_add(HWND hwnd) {
    if (g_app.tray_added) return;
    NOTIFYICONDATAW& nid = g_app.nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_app.hIcon;
    wcsncpy_s(nid.szTip, tr(S::AppTitle), _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_ADD, &nid)) return;
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    g_app.tray_added = true;
    tray_update_tip();
}

void tray_remove() {
    if (!g_app.tray_added) return;
    Shell_NotifyIconW(NIM_DELETE, &g_app.nid);
    g_app.tray_added = false;
}

void tray_update_tip() {
    if (!g_app.tray_added) return;
    g_app.nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    auto text = trs(S::AppTitle);
    auto recording_status = recording::tray_status();
    if (!recording_status.empty()) text += L" · " + recording_status;
    wcsncpy_s(g_app.nid.szTip, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
}

void tray_show_menu(HWND hwnd) {
    std::vector<HBITMAP> icons;
    HMENU menu = build_popup_menu(icons);
    if (!menu) return;
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);

    DestroyMenu(menu);
    for (HBITMAP image : icons) DeleteObject(image);

    if (cmd) SendMessageW(hwnd, WM_COMMAND, cmd, 0);
}
