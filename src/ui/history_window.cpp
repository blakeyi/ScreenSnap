#include "history.h"
#include "app.h"
#include "i18n.h"
#include "util.h"
#include "resource.h"
#include <commctrl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <algorithm>

static HWND g_hist = nullptr;
static HWND g_list = nullptr;
static std::vector<HistoryItem> g_items;
static std::unique_ptr<Gdiplus::Bitmap> g_preview;
static std::wstring g_preview_path;
static bool g_video = false;
static HFONT g_font = nullptr;
static const wchar_t* kHistClass = L"ScreenSnap.HistoryWindow";

static int history_dpi = 96;
static int px(int n) { return MulDiv(n, history_dpi, 96); }

static void set_history_dpi(HWND hwnd, int dpi) {
    history_dpi = dpi;
    HFONT old = g_font;
    g_font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageW(child, WM_SETFONT, (WPARAM)g_font, TRUE);
    if (old) DeleteObject(old);
}

static void load_preview_for_selection() {
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    g_video = sel >= 0 && sel < (int)g_items.size() && g_items[sel].format == L"mp4";
    if (sel < 0 || sel >= (int)g_items.size()) {
        g_preview.reset();
        g_preview_path.clear();
        InvalidateRect(g_hist, nullptr, FALSE);
        return;
    }
    const std::wstring& path = g_items[sel].path;
    if (path == g_preview_path) return;
    g_preview_path = path;
    g_preview.reset();
    if (!g_video && PathFileExistsW(path.c_str())) {
        auto b = std::make_unique<Gdiplus::Bitmap>(path.c_str());
        if (b->GetLastStatus() == Gdiplus::Ok && b->GetWidth() && b->GetHeight()) {
            // Render a bounded preview to release the source file before another save.
            float scale = std::min({1.f, 768.f / b->GetWidth(), 1200.f / b->GetHeight()});
            int w = std::max(1, int(b->GetWidth() * scale)), h = std::max(1, int(b->GetHeight() * scale));
            g_preview = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
            Gdiplus::Graphics graphics(g_preview.get());
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.DrawImage(b.get(), 0, 0, w, h);
        }
    }
    InvalidateRect(g_hist, nullptr, FALSE);
}

static void populate_list(const std::vector<HistoryItem>* saved = nullptr) {
    g_video = false;
    g_items = saved ? *saved : history_load();
    int count = (int)g_items.size();
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCount(g_list, count);
    InvalidateRect(g_list,nullptr,FALSE);
    g_preview.reset();
    g_preview_path.clear();
    if (count > 0) {
        ListView_SetItemState(g_list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        load_preview_for_selection();
    }
    if (g_hist) InvalidateRect(g_hist, nullptr, FALSE);
}

static void update_preview_rect(HWND hwnd, RECT& out) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    out = { rc.right - px(268), px(12), rc.right - px(14), rc.bottom - px(76) };
}

static void draw_preview(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT box;
    update_preview_rect(hwnd, box);
    int bw = box.right - box.left, bh = box.bottom - box.top;
    if (bw < 20 || bh < 20) { EndPaint(hwnd, &ps); return; }
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP hb = CreateCompatibleBitmap(hdc, bw, bh);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Gdiplus::Graphics g(mem);
        g.Clear(Gdiplus::Color(255, 245, 246, 247));
        Gdiplus::Pen border(Gdiplus::Color(255, 200, 204, 210));
        g.DrawRectangle(&border, 0, 0, bw - 1, bh - 1);
        if (g_video) {
            int cx = bw / 2, cy = bh / 2, r = px(22);
            Gdiplus::SolidBrush play(Gdiplus::Color(20,99,203));
            Gdiplus::Point pts[] = {{cx-r/2,cy-r},{cx-r/2,cy+r},{cx+r,cy}};
            g.FillPolygon(&play, pts, 3);
        } else if (g_preview) {
            float iw = g_preview->GetWidth(), ih = g_preview->GetHeight();
            float s = std::min((bw - 16.0f) / iw, (bh - 40.0f) / ih);
            if (s > 1.0f) s = 1.0f;
            int dw = (int)(iw * s), dh = (int)(ih * s);
            int dx = (bw - dw) / 2, dy = (bh - dh) / 2 - 8;
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(g_preview.get(), dx, dy, dw, dh);
        }
    }
    BitBlt(hdc, box.left, box.top, bw, bh, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static int selected_index() {
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    return (sel >= 0 && sel < (int)g_items.size()) ? sel : -1;
}

static void open_selected() {
    int i = selected_index();
    if (i >= 0) open_file(g_items[i].path);
}
static void explore_selected() {
    int i = selected_index();
    if (i >= 0) open_in_explorer(g_items[i].path);
}

static LRESULT CALLBACK hist_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        set_history_dpi(hwnd, GetDpiForWindow(hwnd));
        g_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_OWNERDATA | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            12, 12, 800, 450, hwnd, (HMENU)IDC_HIST_LIST, GetModuleHandleW(nullptr), nullptr);
        ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
        SendMessageW(g_list, WM_SETFONT, (WPARAM)g_font, TRUE);

        wchar_t cap[128];
        struct { int w; S s; } cols[4] = { {155, S::ColTime}, {470, S::ColFile}, {95, S::ColSize}, {80, S::ColFormat} };
        for (int i = 0; i < 4; ++i) {
            LVCOLUMNW lvc{};
            lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            lvc.cx = px(cols[i].w);
            lvc.iSubItem = i;
            wcsncpy_s(cap, tr(cols[i].s), _TRUNCATE);
            lvc.pszText = cap;
            ListView_InsertColumn(g_list, i, &lvc);
        }

        auto mkBtn = [&](const wchar_t* t, int id) {
            HWND b = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(b, WM_SETFONT, (WPARAM)g_font, TRUE);
            return b;
        };
        mkBtn(tr(S::BtnOpen), IDC_HIST_OPEN);
        mkBtn(tr(S::BtnExplorer), IDC_HIST_EXPLORER);
        mkBtn(tr(S::BtnCopyPath), IDC_HIST_COPYPATH);
        mkBtn(tr(S::BtnDelete), IDC_HIST_DELETE);
        mkBtn(tr(S::BtnClearAll), IDC_HIST_CLEAR);
        mkBtn(tr(S::BtnClose), IDC_HIST_CLOSE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {px(800), px(320)};
        return 0;
    case WM_DPICHANGED: {
        set_history_dpi(hwnd, HIWORD(wp));
        RECT r = *reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE: {
        if (wp == SIZE_MINIMIZED) return 0;
        int w = LOWORD(lp), h = HIWORD(lp);
        int listWidth = w - px(296);
        MoveWindow(g_list, px(12), px(12), listWidth, h - px(74), TRUE);
        ListView_SetColumnWidth(g_list, 0, px(155));
        ListView_SetColumnWidth(g_list, 1, std::max(px(140), listWidth - px(358)));
        ListView_SetColumnWidth(g_list, 2, px(95));
        ListView_SetColumnWidth(g_list, 3, px(80));
        int x = px(12), y = h - px(50);
        int ids[] = { IDC_HIST_OPEN, IDC_HIST_EXPLORER, IDC_HIST_COPYPATH, IDC_HIST_DELETE, IDC_HIST_CLEAR };
        for (int i = 0; i < 5; ++i) {
            int bw = px(i == 1 ? 132 : 110);
            MoveWindow(GetDlgItem(hwnd, ids[i]), x, y, bw, px(32), TRUE);
            x += bw + px(12);
        }
        MoveWindow(GetDlgItem(hwnd, IDC_HIST_CLOSE), w - px(118), y, px(106), px(32), TRUE);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    case WM_PAINT:
        draw_preview(hwnd);
        return 0;
    case WM_ERASEBKGND: {
        HDC hdc = (HDC)wp;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, (HBRUSH)(COLOR_BTNFACE + 1));
        return 1;
    }
    case WM_NOTIFY: {
        LPNMHDR hdr = reinterpret_cast<LPNMHDR>(lp);
        if (hdr && hdr->hwndFrom == g_list) {
            if (hdr->code == LVN_GETDISPINFOW) {
                auto& cell = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if ((cell.mask & LVIF_TEXT) && cell.iItem >= 0 && cell.iItem < (int)g_items.size()) {
                    const auto& item = g_items[cell.iItem];
                    std::wstring value;
                    if (cell.iSubItem == 0) value = item.time;
                    if (cell.iSubItem == 1) value = item.path;
                    if (cell.iSubItem == 2) value = std::to_wstring(item.width)+L"x"+std::to_wstring(item.height);
                    if (cell.iSubItem == 3) {
                        value = item.format;
                        for (auto& c : value) c = (wchar_t)towupper(c);
                    }
                    lstrcpynW(cell.pszText,value.c_str(),cell.cchTextMax);
                }
            } else if (hdr->code == LVN_ITEMCHANGED) {
                auto* lvn = reinterpret_cast<LPNMLISTVIEW>(lp);
                if ((lvn->uNewState & LVIS_SELECTED) != (lvn->uOldState & LVIS_SELECTED)) load_preview_for_selection();
            } else if (hdr->code == NM_DBLCLK) {
                open_selected();
            }
        }
        return 0;
    }
    case WM_COMMAND: {
        switch (LOWORD(wp)) {
        case IDC_HIST_OPEN: open_selected(); return 0;
        case IDC_HIST_EXPLORER: explore_selected(); return 0;
        case IDC_HIST_COPYPATH: {
            int i = selected_index();
            if (i >= 0) copy_text_to_clipboard(hwnd, g_items[i].path);
            return 0;
        }
        case IDC_HIST_DELETE: {
            int i = selected_index();
            if (i >= 0) {
                auto updated = g_items;
                updated.erase(updated.begin() + i);
                if (history_save_all(updated)) populate_list(&updated);
                else MessageBoxW(hwnd,tr(S::HistoryWriteError),tr(S::AppTitle),MB_OK|MB_ICONWARNING);
            }
            return 0;
        }
        case IDC_HIST_CLEAR:
            if (!g_items.empty() && MessageBoxW(hwnd, tr(S::ConfirmClearBody), tr(S::ConfirmClearTitle),
                                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                if (history_save_all({})) populate_list();
                else MessageBoxW(hwnd,tr(S::HistoryWriteError),tr(S::AppTitle),MB_OK|MB_ICONWARNING);
            }
            return 0;
        case IDC_HIST_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_APP_HISTORY_CHANGED:
        populate_list();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_font) { DeleteObject(g_font); g_font = nullptr; }
        g_preview.reset();
        g_preview_path.clear();
        g_hist = nullptr;
        g_list = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void history_show_window(HWND owner) {
    if (g_hist && IsWindow(g_hist)) {
        ShowWindow(g_hist, SW_RESTORE);
        SetForegroundWindow(g_hist);
        populate_list();
        return;
    }
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = hist_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON));
        wc.hIconSm = g_app.hIcon;
        wc.lpszClassName = kHistClass;
        RegisterClassExW(&wc);
        reg = true;
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT area = monitor.rcWork;
    int dpi = GetDpiForWindow(owner);
    int w = std::min<int>(MulDiv(1080, dpi, 96), area.right - area.left);
    int h = std::min<int>(MulDiv(560, dpi, 96), area.bottom - area.top);
    HWND hwnd = CreateWindowExW(0, kHistClass, tr(S::HistoryTitle),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                (area.left + area.right - w) / 2, (area.top + area.bottom - h) / 2, w, h,
                                owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) return;
    g_hist = hwnd;
    history_refresh_language();
    populate_list();
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
}

void history_refresh_language() {
    if (!g_hist || !IsWindow(g_hist)) return;
    SetWindowTextW(g_hist, tr(S::HistoryTitle));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_OPEN), tr(S::BtnOpen));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_EXPLORER), tr(S::BtnExplorer));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_COPYPATH), tr(S::BtnCopyPath));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_DELETE), tr(S::BtnDelete));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_CLEAR), tr(S::BtnClearAll));
    SetWindowTextW(GetDlgItem(g_hist, IDC_HIST_CLOSE), tr(S::BtnClose));
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW lvc{};
        lvc.mask = LVCF_TEXT;
        wchar_t t[64];
        S s = S::ColTime;
        switch (i) { case 0: s = S::ColTime; break; case 1: s = S::ColFile; break; case 2: s = S::ColSize; break; case 3: s = S::ColFormat; break; }
        wcsncpy_s(t, tr(s), _TRUNCATE);
        lvc.pszText = t;
        ListView_SetColumn(g_list, i, &lvc);
    }
}

void history_close_window() {
    if (g_hist && IsWindow(g_hist)) DestroyWindow(g_hist);
    g_hist = nullptr;
}

HWND history_get_hwnd() { return g_hist; }
