#include "shortcut_view.h"
#include "app.h"
#include "util.h"
#include "hotkeys.h"
#include <algorithm>

namespace shortcuts {
namespace {
constexpr COLORREF paper = RGB(255, 255, 255), ink = RGB(25, 37, 54), muted = RGB(89, 104, 121);
constexpr COLORREF line = RGB(220, 226, 235), edge = RGB(201, 211, 224), blue = RGB(20, 99, 203);
constexpr COLORREF wash = RGB(231, 241, 255), faint = RGB(240, 246, 255), danger = RGB(182, 46, 55);
constexpr int modes[] = {IDR_PNG_REGION,  IDR_PNG_FULLSCREEN, IDR_PNG_WINDOW,
                         IDR_PNG_MONITOR, IDR_PNG_LASTREGION, IDR_PNG_CAMERA};

void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}

void box(HDC dc, RECT rect, int radius, COLORREF bg, COLORREF border) {
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, bg);
    SetDCPenColor(dc, border);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

void text(HDC dc, RECT rect, const std::wstring& value, HFONT font, COLORREF color, UINT align = DT_LEFT) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.c_str(), -1, &rect, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | align);
    SelectObject(dc, old);
}

int length(HDC dc, const std::wstring& s, HFONT font) {
    SIZE size{};
    auto old = SelectObject(dc, font);
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &size);
    SelectObject(dc, old);
    return size.cx;
}

bool failed(int id) {
    auto& ids = g_app.failed_keys;
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

void clear_font(HFONT& f) {
    if (f) DeleteObject(f);
    f = nullptr;
}
} // namespace

void View::fonts(int newDpi) {
    dpi = newDpi;
    auto make = [&](HFONT& f, int size, int weight) {
        clear_font(f);
        f = CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    };
    make(regular, 14, FW_NORMAL);
    make(small, 13, FW_NORMAL);
    make(bold, 14, FW_SEMIBOLD);
    make(title, 18, FW_BOLD);
    if (!background) background = CreateSolidBrush(sidebar);
}

void View::release() {
    clear_font(regular);
    clear_font(small);
    clear_font(bold);
    clear_font(title);
    if (background) DeleteObject(background);
    background = nullptr;
    for (auto& icon : icons)
        icon.reset();
}

void View::paint(HDC dc) {
    auto rect = [&](int x, int y, int w, int h) { return RECT{px(x), px(y), px(x + w), px(y + h)}; };
    auto label = [&](int x, int y, int w, S id, HFONT f, COLORREF color = muted) {
        text(dc, rect(x, y, w, 24), tr(id), f, color);
    };
    auto divider = [&](int start, int end, int y) { fill(dc, {px(start), px(y), px(end), px(y) + 1}, line); };
    fill(dc, rect(0, 0, width, height), paper);
    fill(dc, rect(0, 0, rail, height), sidebar);
    fill(dc, {px(rail) - 1, 0, px(rail), px(height)}, line);
    divider(14, rail - 14, 546);
    divider(368, 954, 546);
    label(22, 21, 140, S::Rules, title, ink);
    int badge = 28 + MulDiv(length(dc, tr(S::Rules), title), 96, dpi);
    box(dc, rect(badge, 23, 34, 21), px(5), RGB(233, 237, 244), RGB(233, 237, 244));
    text(dc, rect(badge, 23, 34, 21), std::to_wstring(row_count()), small, muted, DT_CENTER);
    auto* r = current();
    if (settings) {
        label(368, 21, 375, S::SettingsGroup, title, ink);
        label(368, 83, 200, S::LblLanguage, regular);
        label(368, 143, 200, S::MainKey, regular);
        label(560, 181, 395, S::ShortcutTip, small);
        divider(368, 954, 228);
        if (failed(kMainKeyId)) label(768, 143, 186, S::Conflict, small, danger);
        text(dc, rect(368, 400, 580, 26), i18n_is_zh() ? L"载入六项截图和两项录制，保存前可撤销。" :
             L"Load six capture and two recording shortcuts. Review before saving.", small, muted);
        text(dc, rect(368, 462, 580, 28), g_app.ini_path, small, muted);
    } else if (recording_index() >= 0) {
        bool gif = recording_index() == 0;
        const auto& rec = draft.recording;
        const bool zh = i18n_is_zh();
        auto line_text = [&](int x, int y, int w, const std::wstring& name, HFONT font, COLORREF color) {
            text(dc, rect(x, y, w, 25), name, font, color);
        };
        line_text(368, 21, 250, gif ? (zh ? L"GIF 动图" : L"GIF animation") :
                                       (zh ? L"MP4 录屏" : L"MP4 recording"), title, ink);
        line_text(368, 71, 280, zh ? L"开始录制" : L"Start recording", small, muted);
        line_text(670, 71, 280, zh ? L"录制范围" : L"Capture area", small, muted);
        line_text(670, 106, 280, zh ? L"单屏框选 · 无声" : L"Region on one screen · Silent", regular, ink);
        if (!dirty && failed(kRecordKeyId + recording_index()))
            label(368, 150, 580, S::Conflict, small, danger);
        else label(368, 150, 580, S::ShortcutTip, small);
        divider(368, 954, 196);
        line_text(368, 208, 550, zh ? L"录制控制" : L"Recording controls", bold, ink);
        line_text(368, 247, 280, zh ? L"暂停 / 继续" : L"Pause / resume", small, muted);
        line_text(670, 247, 280, zh ? L"停止并保存" : L"Stop and save", small, muted);
        line_text(368, 323, 580, zh ? L"GIF 和 MP4 共用这两个按键，仅在录制期间生效。" :
                  L"Shared by GIF and MP4. Active only during a recording.", small, muted);
        divider(368, 954, 368);
        line_text(368, 389, 375, zh ? L"输出设置" : L"Output settings", bold, ink);
        auto limit = gif ? rec.gif_width : rec.mp4_width;
        auto size = limit == 8192 && (gif || rec.mp4_height == 8192) ? std::wstring(zh ? L"原尺寸" : L"Original") :
            (gif ? (zh ? L"最大宽度 " : L"Max width ") + std::to_wstring(limit) :
             std::to_wstring(limit) + L" × " + std::to_wstring(rec.mp4_height));
        auto cursor = rec.cursor ? (zh ? L"显示指针" : L"Pointer on") : (zh ? L"隐藏指针" : L"Pointer off");
        line_text(368, 430, 580, size + L"    ·    " + std::to_wstring(gif ? rec.gif_fps : rec.mp4_fps) +
                  L" fps    ·    " + cursor + (zh ? L"    ·    倒计时 " : L"    ·    Countdown ") +
                  std::to_wstring(rec.countdown) + L" s", regular, ink);
        label(368, 471, 100, S::LblSaveFolder, small);
        line_text(368, 498, 580, expand_env(rec.folder), regular, ink);
    } else if (r) {
        label(368, 21, 300, S::EditRule, title, ink);
        label(368, 71, 270, S::Key, small);
        label(670, 71, 270, S::Mode, small);
        if (!(r->tasks & TaskAnnotate))
            label(368, 157, 290, S::DrawingTip, small);
        else if (r->editor_only())
            label(368, 157, 290, S::DrawingOnlyTip, small, blue);
        divider(368, 954, 204);
        label(368, 220, 160, S::Outputs, bold, ink);
        int at = 382 + MulDiv(length(dc, tr(S::Outputs), bold), 96, dpi);
        bool missing = r->enabled && !(r->tasks & kOutputTasks);
        label(at, 220, 220, missing ? S::NoOutput : S::Multi, small, missing ? danger : muted);
        if (r->tasks & kFileTasks) {
            divider(368, 954, 367);
            label(368, 382, 180, S::FileSettings, bold, ink);
            box(dc, rect(459, 412, 443, 37), px(6), paper, edge);
            box(dc, rect(459, 460, 381, 37), px(6), paper, edge);
            label(368, 418, 92, S::LblSaveFolder, small);
            label(368, 466, 92, S::Filename, small);
            label(368, 509, 92, S::AfterSave, small);
        }
    } else {
        text(dc, rect(368, 245, 586, 44), tr(S::EmptyRules), regular, muted, DT_CENTER);
    }
    if (!feedback.empty())
        text(dc, rect(368, 548, 460, 18), feedback, small, warning ? danger : blue);
    if (dirty)
        text(dc, rect(620, 21, 180, 24), tr(S::Changes), small, blue, DT_RIGHT);
}

void View::draw_combo(HWND field, HDC dc) {
    RECT rc{};
    GetClientRect(field, &rc);
    bool active = GetFocus() == field;
    fill(dc, rc, paper);
    box(dc, rc, px(6), paper, active ? blue : edge);
    wchar_t name[256]{};
    GetWindowTextW(field, name, _countof(name));
    if (!*name && GetDlgCtrlID(field) == IDC_MONITOR_COMBO) wcsncpy_s(name, tr(S::MonitorMissing), _TRUNCATE);
    text(dc, {px(11), 0, rc.right - px(26), rc.bottom}, name, regular, ink);
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Pen pen(Gdiplus::Color(25, 37, 54), 1.6f * dpi / 96);
    int x = rc.right - px(15), y = rc.bottom / 2;
    Gdiplus::Point arrow[] = {{x - px(4), y - px(2)}, {x, y + px(2)}, {x + px(4), y - px(2)}};
    g.DrawLines(&pen, arrow, 3);
}

void View::draw_item(const DRAWITEMSTRUCT& item) {
    HDC dc = item.hDC;
    RECT rc = item.rcItem;
    const int id = (int)item.CtlID;
    auto icon = [&](int res, int x, int y, int size) {
        auto& image = icons[res - IDR_PNG_REGION];
        if (!image) image = load_png_resource(res);
        if (!image) return;
        Gdiplus::Graphics g(dc);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(image.get(), x, y, size, size);
    };
    if (item.CtlType == ODT_COMBOBOX) {
        bool active = (item.itemState & ODS_SELECTED) != 0;
        fill(dc, rc, active ? wash : paper);
        if (item.itemID != (UINT)-1) {
            int length = (int)SendMessageW(item.hwndItem, CB_GETLBTEXTLEN, item.itemID, 0);
            if (length >= 0) {
                std::wstring name(length + 1, L'\0');
                SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, (LPARAM)name.data());
                rc.left += px(10);
                text(dc, rc, name, regular, active ? blue : ink);
            }
        }
        return;
    }
    if (id == IDC_RULES) {
        fill(dc, rc, sidebar);
        if (item.itemID >= (UINT)row_count()) return;
        int media = (int)item.itemID - (int)draft.shortcuts.size();
        auto* rule = media < 0 ? &draft.shortcuts[item.itemID] : nullptr;
        auto key = rule ? rule->key : draft.recording.keys[media];
        bool active = !settings && selected == (int)item.itemID;
        bool conflict = !dirty && failed(rule ? (int)item.itemID + 1 : kRecordKeyId + media);
        rc.bottom -= px(3);
        if (active) {
            box(dc, rc, px(8), wash, RGB(183, 211, 247));
            fill(dc, {rc.left, rc.top + px(12), rc.left + px(3), rc.top + px(42)}, blue);
        }
        if (rule) {
            icon(modes[(int)rule->type], rc.left + px(14), rc.top + px(17), px(19));
        } else {
            auto color = media ? danger : RGB(105, 69, 192);
            RECT badge{rc.left + px(5), rc.top + px(16), rc.left + px(41), rc.top + px(38)};
            box(dc, badge, px(5), media ? RGB(255, 235, 235) : RGB(238, 233, 255), paper);
            text(dc, badge, media ? L"MP4" : L"GIF", small, color, DT_CENTER);
        }
        int x = rc.left + px(46), y = rc.top + px(5);
        std::wstring keys = key.empty() ? tr(S::Unbound) : hotkey_to_string(key);
        size_t start = 0;
        while (start < keys.size()) {
            auto end = keys.find(L'+', start);
            auto token = keys.substr(start, end - start);
            if (token == L"PrintScreen") token = L"PrtSc";
            int w = length(dc, token, small) + px(15);
            if (x + w > rc.right - px(4)) {
                text(dc, {x, y, rc.right, y + px(24)}, L"…", small, muted);
                break;
            }
            RECT cap{x, y, x + w, y + px(24)};
            box(dc, cap, px(5), paper, edge);
            text(dc, cap, token, small, active ? blue : ink, DT_CENTER);
            x += w;
            if (end == std::wstring::npos) break;
            text(dc, {x, y, x + px(17), y + px(24)}, L"+", small, muted, DT_CENTER);
            x += px(17);
            start = end + 1;
        }
        auto summary = rule ? shortcut_summary(*rule) :
            (media ? (i18n_is_zh() ? L"区域录屏  →  MP4 视频" : L"Record region  →  MP4 video") :
                     (i18n_is_zh() ? L"区域录制  →  GIF 动图" : L"Record region  →  Animated GIF"));
        if (conflict) summary = trs(S::Conflict) + L" · " + summary;
        bool error = conflict || (rule && rule->enabled && !(rule->tasks & kOutputTasks));
        text(dc, {rc.left + px(46), rc.top + px(30), rc.right - px(8), rc.bottom - px(2)},
             summary, small, error ? danger : muted);
        return;
    }

    wchar_t caption[256]{};
    GetWindowTextW(item.hwndItem, caption, _countof(caption));
    const bool pressed = item.itemState & ODS_SELECTED;
    const bool disabled = item.itemState & ODS_DISABLED;
    int cy = (rc.bottom + rc.top) / 2;
    bool left = id == IDC_ADD || id == IDC_SETTINGS || id == IDC_BTN_HISTORY;
    fill(dc, rc, left ? sidebar : paper);
    auto* r = current();
    if (id >= IDC_TASK_FIRST && id < IDC_TASK_FIRST + outputCount && r) {
        int i = id - IDC_TASK_FIRST;
        bool on = (r->tasks & outputs[i].task) != 0;
        box(dc, rc, px(7), on || pressed ? faint : paper, on ? RGB(116, 168, 239) : line);
        icon(outputs[i].icon, px(12), cy - px(8), px(16));
        text(dc, {px(37), 0, rc.right - px(34), rc.bottom}, caption, regular,
             disabled ? RGB(160, 167, 178)
             : on     ? blue
                      : ink);
        RECT check{rc.right - px(29), cy - px(8), rc.right - px(13), cy + px(8)};
        box(dc, check, px(3), on ? blue : paper, on ? blue : disabled ? line : muted);
        if (on) {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::Pen pen(Gdiplus::Color(255, 255, 255), float(px(2)));
            Gdiplus::Point pts[] = {
                {check.left + px(3), cy}, {check.left + px(7), cy + px(4)}, {check.left + px(13), cy - px(4)}};
            g.DrawLines(&pen, pts, 3);
        }
    } else if (id == IDC_ENABLED && r) {
        int x = px(4);
        auto color = r->enabled ? blue : muted;
        box(dc, {x, cy - px(10), x + px(36), cy + px(10)}, px(10), color, color);
        x += r->enabled ? px(19) : px(3);
        box(dc, {x, cy - px(7), x + px(14), cy + px(7)}, px(7), paper, paper);
        text(dc, {px(49), 0, rc.right, rc.bottom}, caption, small, muted);
    } else if (id == IDC_RULE_KEY || id == IDC_MAIN_KEY || id == IDC_REC_PAUSE_KEY || id == IDC_REC_STOP_KEY) {
        bool listen = recording == item.hwndItem;
        box(dc, rc, px(6), listen ? faint : paper, listen ? blue : edge);
        text(dc, {px(12), 0, rc.right - px(34), rc.bottom}, listen ? tr(S::Record) : caption, regular,
             listen ? blue : ink);
        int x = rc.right - px(30);
        box(dc, {x, cy - px(6), x + px(19), cy + px(7)}, px(2), paper, muted);
        for (int key = 0; key < 4; ++key)
            fill(dc, {x + px(3 + key * 4), cy - px(2), x + px(5 + key * 4), cy}, muted);
        fill(dc, {x + px(5), cy + px(2), x + px(14), cy + px(3)}, muted);
    } else {
        bool primary = id == IDC_HK_APPLY;
        bool outline = id == IDC_ADD || id == IDC_RUN || id == IDC_BROWSE_BTN ||
                       id == IDC_REC_OPTIONS || id == IDC_SHORTCUT_DEFAULTS;
        COLORREF bg = primary ? (pressed ? RGB(10, 73, 160) : blue) : pressed ? wash : paper;
        if (outline || primary || pressed || (id == IDC_SETTINGS && settings))
            box(dc, rc, px(6), id == IDC_SETTINGS && settings ? wash : bg, outline ? edge : bg);
        int res = id == IDC_BTN_HISTORY  ? IDR_PNG_HISTORY
                  : id == IDC_SETTINGS   ? IDR_PNG_SETTINGS
                  : id == IDC_DUPLICATE  ? IDR_PNG_COPYPATH
                  : id == IDC_BROWSE_BTN ? IDR_PNG_FOLDER
                  : id == IDC_REC_OPTIONS ? IDR_PNG_SETTINGS
                  : id == IDC_RUN && recording_index() < 0 ? IDR_PNG_CAMERA
                                         : 0;
        if (res) {
            int content = id == IDC_BROWSE_BTN ? 0 : length(dc, caption, regular) + px(8);
            icon(res, (rc.right - content - px(16)) / 2, cy - px(8), px(16));
            if (id == IDC_BROWSE_BTN) return;
            rc.left += px(24);
        }
        text(dc, rc, caption, regular,
             primary                                       ? paper
             : disabled                                    ? muted
             : id == IDC_ADD                               ? blue
             : id == IDC_REMOVE                            ? danger
             : id == IDC_BTN_HISTORY || id == IDC_SETTINGS ? muted
                                                           : ink,
             DT_CENTER);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -3, -3);
        DrawFocusRect(dc, &focus);
    }
}
} // namespace shortcuts
