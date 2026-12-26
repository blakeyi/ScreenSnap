#include "history.h"
#include "app.h"
#include "i18n.h"
#include "util.h"
#include "resource.h"
#include <commctrl.h>
#include <gdiplus.h>
#include <shlwapi.h>

static HWND g_hist = nullptr;
static HWND g_list = nullptr;
static std::vector<HistoryItem> g_items;
static std::unique_ptr<Gdiplus::Bitmap> g_preview;
static std::wstring g_preview_path;
static HFONT g_font = nullptr;
static const wchar_t* kHistClass = L"ScreenSnap.HistoryWindow";

#define IDC_H_LBL_PREVIEW 3010

static void load_preview_for_selection() {
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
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
    if (PathFileExistsW(path.c_str())) {
        auto b = std::make_unique<Gdiplus::Bitmap>(path.c_str());
        if (b->GetLastStatus() == Gdiplus::Ok) g_preview = std::move(b);
    }
    InvalidateRect(g_hist, nullptr, FALSE);
}

static void populate_list() {
    g_items = history_load();
    ListView_DeleteAllItems(g_list);
    int count = (int)g_items.size();
    for (int i = 0; i < count; ++i) {
        const auto& it = g_items[i];
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = i;
        lvi.pszText = (LPWSTR)it.time.c_str();
        ListView_InsertItem(g_list, &lvi);
        ListView_SetItemText(g_list, i, 1, (LPWSTR)it.path.c_str());
        std::wstring sizeStr = std::to_wstring(it.width) + L"x" + std::to_wstring(it.height);
        ListView_SetItemText(g_list, i, 2, (LPWSTR)sizeStr.c_str());
        std::wstring fmt = it.format;
        for (auto& c : fmt) c = (wchar_t)towupper(c);
        ListView_SetItemText(g_list, i, 3, (LPWSTR)fmt.c_str());
    }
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
    out = { rc.right - 268, 12, rc.right - 14, rc.bottom - 76 };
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
        if (g_preview) {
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
        g_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        g_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            12, 12, 800, 450, hwnd, (HMENU)IDC_HIST_LIST, GetModuleHandleW(nullptr), nullptr);
        ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
        SendMessageW(g_list, WM_SETFONT, (WPARAM)g_font, TRUE);

        wchar_t cap[128];
        struct { int w; S s; } cols[4] = { {155, S::ColTime}, {470, S::ColFile}, {95, S::ColSize}, {80, S::ColFormat} };
        for (int i = 0; i < 4; ++i) {
            LVCOLUMNW lvc{};
            lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            lvc.cx = cols[i].w;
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
    case WM_SIZE: {
        int w = LOWORD(lp), h = HIWORD(lp);
        MoveWindow(g_list, 12, 12, w - 296, h - 74, TRUE);
        RECT lblRc = { w - 262, 16, w - 18, 38 };
        // Bottom row of buttons.
        int bw = 120, gap = 12, x = 12, y = h - 50;
        int ids[6] = { IDC_HIST_OPEN, IDC_HIST_EXPLORER, IDC_HIST_COPYPATH, IDC_HIST_DELETE, IDC_HIST_CLEAR, IDC_HIST_CLOSE };
        for (int i = 0; i < 6; ++i) {
            int bwi = (i == 1) ? 140 : (i == 2 ? 110 : bw);
            MoveWindow(GetDlgItem(hwnd, ids[i]), x, y, bwi, 32, TRUE);
            x += bwi + gap;
        }
        MoveWindow(GetDlgItem(hwnd, IDC_HIST_CLOSE), w - 118, y, 106, 32, TRUE);
        (void)lblRc;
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
            if (hdr->code == LVN_ITEMCHANGED) {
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
                g_items.erase(g_items.begin() + i);
                history_save_all(g_items);
                populate_list();
            }
            return 0;
        }
        case IDC_HIST_CLEAR:
            if (!g_items.empty() && MessageBoxW(hwnd, tr(S::ConfirmClearBody), tr(S::ConfirmClearTitle),
                                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                g_items.clear();
                history_save_all(g_items);
                populate_list();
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
        wc.lpszClassName = kHistClass;
        RegisterClassExW(&wc);
        reg = true;
    }
    HWND hwnd = CreateWindowExW(0, kHistClass, tr(S::HistoryTitle),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1080, 560,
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
