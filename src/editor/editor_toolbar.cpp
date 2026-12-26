#include "editor_toolbar.h"
#include "i18n.h"
#include <commctrl.h>
#include <algorithm>
#include <string>

namespace drawing {
namespace {
using namespace Gdiplus;
constexpr DWORD ink = 0xff34455b, blue = 0xff1665d8, tint = 0xffe6f0ff;
constexpr DWORD white = 0xffffffff, panel = 0xfff7f9fc, line = 0xffdde4ef;
constexpr int colorLabel = 4170, widthLabel = 4171, widthValue = 4172, hintId = 4173;
constexpr int actions[] = {IDC_ED_UNDO, IDC_ED_REDO, IDC_ED_DELSEL, IDC_ED_CLEAR};

LRESULT CALLBACK button_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR hot) {
    if (msg == WM_MOUSEMOVE && !hot) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        SetWindowSubclass(hwnd, button_proc, id, 1);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        SetWindowSubclass(hwnd, button_proc, id, 0);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, button_proc, id);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void pill(Graphics& g, float w, float h, float radius, DWORD fill, DWORD edge = 0) {
    float d = 2 * radius;
    GraphicsPath path;
    path.AddArc(1.f, 1.f, d, d, 180.f, 90.f);
    path.AddArc(w - d - 1, 1.f, d, d, 270.f, 90.f);
    path.AddArc(w - d - 1, h - d - 1, d, d, 0.f, 90.f);
    path.AddArc(1.f, h - d - 1, d, d, 90.f, 90.f);
    path.CloseFigure();
    SolidBrush bg{Color(fill)};
    g.FillPath(&bg, &path);
    if (edge) {
        Pen border(Color(edge), 1.f);
        g.DrawPath(&border, &path);
    }
}

// The icons share a 24-unit grid. Native buttons retain focus and accessibility.
void icon(Graphics& g, int id, DWORD color) {
    Pen pen(Color(color), 1.85f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    SolidBrush solid{Color(color)};
    auto stroke = [&](std::initializer_list<Point> points) {
        g.DrawLines(&pen, points.begin(), (INT)points.size());
    };
    switch (id) {
    case IDC_ED_TOOLS + TSelect:
        stroke({{4,3},{20,10},{13,13},{10,20},{4,3}});
        stroke({{13,13},{20,20}});
        break;
    case IDC_ED_TOOLS + TRect:
        g.DrawRectangle(&pen, 3, 5, 18, 14);
        break;
    case IDC_ED_TOOLS + TEllipse:
        g.DrawEllipse(&pen, 3, 4, 18, 16);
        break;
    case IDC_ED_TOOLS + TLine:
        stroke({{5,19},{19,5}});
        g.FillEllipse(&solid, 3, 17, 4, 4);
        g.FillEllipse(&solid, 17, 3, 4, 4);
        break;
    case IDC_ED_TOOLS + TArrow:
        stroke({{4,20},{20,4},{20,15}});
        stroke({{9,4},{20,4}});
        break;
    case IDC_ED_TOOLS + TPen:
        stroke({{3,21},{5,15},{17,3},{21,7},{9,19},{3,21}});
        stroke({{14,6},{18,10}});
        break;
    case IDC_ED_TOOLS + THighlight:
        stroke({{14,3},{5,12},{11,18},{20,9}});
        stroke({{6,13},{3,17},{7,17},{9,16}});
        stroke({{3,21},{21,21}});
        break;
    case IDC_ED_TOOLS + TMosaic:
        for (int i = 0; i < 9; ++i) {
            SolidBrush tile(Color(i % 2 ? (color & 0xffffff) | 0x63000000 : color));
            g.FillRectangle(&tile, 3 + i % 3 * 6, 3 + i / 3 * 6, 5, 5);
        }
        break;
    case IDC_ED_TOOLS + TText:
        stroke({{4,8},{4,4},{20,4},{20,8}});
        stroke({{12,4},{12,20}});
        stroke({{8,20},{16,20}});
        break;
    case IDC_ED_UNDO:
    case IDC_ED_REDO:
        if (id == IDC_ED_REDO) {
            g.TranslateTransform(24, 0);
            g.ScaleTransform(-1, 1);
        }
        stroke({{9,4},{3,10},{9,16}});
        stroke({{3,10},{14,10}});
        g.DrawBezier(&pen, 14,10, 19,10, 21,13, 21,19);
        break;
    case IDC_ED_DELSEL:
        stroke({{3,6},{21,6}});
        stroke({{9,6},{9,3},{15,3},{15,6}});
        stroke({{5,6},{6,21},{18,21},{19,6}});
        stroke({{10,10},{10,17}});
        stroke({{14,10},{14,17}});
        break;
    case IDC_ED_CLEAR:
        stroke({{8,20},{3,15},{15,3},{21,9},{10,20},{21,20}});
        stroke({{8,10},{14,16}});
        break;
    case IDC_ED_OK:
        pen.SetWidth(2.5f);
        stroke({{3,12},{9,18},{21,6}});
        break;
    }
}
} // namespace

Toolbar::~Toolbar() {
    if (font) DeleteObject(font);
}

void Toolbar::create(HWND hwnd, bool copyOnDone) {
    auto instance = GetModuleHandleW(nullptr);
    HWND tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    SendMessageW(tips, TTM_SETDELAYTIME, TTDT_INITIAL, 350);
    auto add = [&](int id, const wchar_t* text, bool label = false) {
        HWND child = CreateWindowExW(0, label ? L"STATIC" : L"BUTTON", text,
            WS_CHILD | WS_VISIBLE | (label ? SS_CENTERIMAGE | SS_ENDELLIPSIS : BS_OWNERDRAW),
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)id, instance, nullptr);
        if (!label) {
            SetWindowSubclass(child, button_proc, 1, 0);
            TOOLINFOW ti{};
            ti.cbSize = sizeof(ti);
            ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            ti.hwnd = hwnd;
            ti.uId = (UINT_PTR)child;
            ti.lpszText = LPSTR_TEXTCALLBACKW;
            SendMessageW(tips, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        }
        return child;
    };
    const S labels[] = {S::EdSelect, S::EdRect, S::EdEllipse, S::EdLine, S::EdArrow,
                        S::EdPen, S::EdHighlight, S::EdMosaic, S::EdText};
    for (int i = 0; i < TCount; ++i) add(IDC_ED_TOOLS + i, tr(labels[i]));
    add(IDC_ED_UNDO, tr(S::EdUndo));
    add(IDC_ED_REDO, tr(S::EdRedo));
    add(IDC_ED_DELSEL, tr(S::EdDelete));
    add(IDC_ED_CLEAR, tr(S::EdClear));
    add(IDC_ED_OK, tr(copyOnDone ? S::CopyDone : S::EdOk));
    add(IDC_ED_CANCEL, tr(S::EdCancel));
    if (!copyOnDone) add(IDC_ED_ORIGINAL, tr(S::UseOriginal));
    add(colorLabel, tr(S::EdColor), true);
    add(widthLabel, tr(S::EdWidth), true);
    add(widthValue, L"", true);
    hint = add(hintId, tr(S::EdHint), true);
    SetWindowLongW(hint, GWL_STYLE, GetWindowLongW(hint, GWL_STYLE) | SS_RIGHT);
    for (int i = 0; i < kColorCount; ++i) {
        wchar_t value[16]{};
        swprintf_s(value, L"#%06X", unsigned(kPalette[i].GetValue() & 0xffffff));
        add(IDC_ED_COLORS + i, value);
    }
    for (int i = 0; i < kWidthCount; ++i)
        add(IDC_ED_WIDTH + i, (std::to_wstring(int(kWidths[i])) + L" px").c_str());
}

void Toolbar::layout(HWND hwnd, int clientWidth, int deviceDpi) {
    int nextDpi = std::clamp(deviceDpi, 1, std::max(1, clientWidth * 96 / 720));
    if (!font || nextDpi != dpi) {
        dpi = nextDpi;
        HFONT next = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH, L"Microsoft YaHei UI");
        for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            SendMessageW(child, WM_SETFONT, (WPARAM)next, FALSE);
        if (font) DeleteObject(font);
        font = next;
    }
    int w = MulDiv(clientWidth, 96, dpi);
    compact = w < 1020;
    int row = compact ? 50 : 66;
    height = px(row + 46);
    auto move = [&](int id, int x, int y, int bw, int bh) {
        HWND child = GetDlgItem(hwnd, id);
        MoveWindow(child, px(x), px(y), px(x + bw) - px(x), px(y + bh) - px(y), FALSE);
        InvalidateRect(child, nullptr, FALSE);
    };
    int x = 12;
    for (int i = 0; i < TCount; ++i) {
        int step = compact ? 34 : 55;
        if (!compact && i == THighlight) step += 16;
        move(IDC_ED_TOOLS + i, x, 6, step - 2, row - 12);
        x += step;
        if (i == TSelect || i == TArrow) x += compact ? 10 : 16;
    }
    x += compact ? 12 : 18;
    for (int id : actions) {
        int step = compact ? 34 : 52;
        move(id, x, 6, step - 2, row - 12);
        x += step;
    }
    if (GetDlgItem(hwnd, IDC_ED_ORIGINAL)) {
        move(IDC_ED_ORIGINAL, w - 235, row / 2 - 18, 92, 36);
        move(IDC_ED_CANCEL, w - 143, row / 2 - 18, 61, 36);
        move(IDC_ED_OK, w - 81, row / 2 - 18, 74, 36);
    } else {
        move(IDC_ED_CANCEL, w - 215, row / 2 - 18, 70, 36);
        move(IDC_ED_OK, w - 140, row / 2 - 18, 126, 36);
    }

    move(colorLabel, 20, row + 6, 40, 34);
    for (int i = 0; i < kColorCount; ++i) move(IDC_ED_COLORS + i, 61 + 30 * i, row + 8, 30, 30);
    move(widthLabel, 337, row + 6, 40, 34);
    for (int i = 0; i < kWidthCount; ++i) move(IDC_ED_WIDTH + i, 379 + 36 * i, row + 8, 34, 30);
    move(widthValue, 641, row + 6, 60, 34);
    ShowWindow(hint, compact ? SW_HIDE : SW_SHOWNA);
    if (!compact) move(hintId, w - 294, row + 6, 280, 34);
}

void Toolbar::refresh(HWND hwnd, bool undo, bool redo, bool haveShapes, bool selected) {
    EnableWindow(GetDlgItem(hwnd, IDC_ED_UNDO), undo);
    EnableWindow(GetDlgItem(hwnd, IDC_ED_REDO), redo);
    EnableWindow(GetDlgItem(hwnd, IDC_ED_CLEAR), haveShapes);
    EnableWindow(GetDlgItem(hwnd, IDC_ED_DELSEL), selected);
    SetDlgItemTextW(hwnd, widthValue, (std::to_wstring(int(width)) + L" px").c_str());
    for (int i = 0; i < TCount; ++i) InvalidateRect(GetDlgItem(hwnd, IDC_ED_TOOLS + i), nullptr, FALSE);
    for (int i = 0; i < kColorCount; ++i) InvalidateRect(GetDlgItem(hwnd, IDC_ED_COLORS + i), nullptr, FALSE);
    for (int i = 0; i < kWidthCount; ++i) InvalidateRect(GetDlgItem(hwnd, IDC_ED_WIDTH + i), nullptr, FALSE);
}

void Toolbar::background(Graphics& g, int clientWidth) const {
    SolidBrush top{Color(white)}, bottom{Color(panel)}, divider{Color(line)};
    int row = px(compact ? 50 : 66);
    g.FillRectangle(&top, 0, 0, clientWidth, row);
    g.FillRectangle(&bottom, 0, row, clientWidth, height - row);
    g.FillRectangle(&divider, 0, row, clientWidth, 1);
    g.FillRectangle(&divider, 0, height - 1, clientWidth, 1);
    for (int x : {compact ? 50 : 74, compact ? 196 : 310, compact ? 343 : 563})
        g.FillRectangle(&divider, px(x), row / 2 - px(12), 1, px(24));
    g.FillRectangle(&divider, px(318), row + px(12), 1, px(22));
}

void Toolbar::draw(const DRAWITEMSTRUCT& item) const {
    int id = item.CtlID;
    bool swatch = id >= IDC_ED_COLORS && id < IDC_ED_COLORS + kColorCount;
    bool weight = id >= IDC_ED_WIDTH && id < IDC_ED_WIDTH + kWidthCount;
    bool primary = id == IDC_ED_OK, cancel = id == IDC_ED_CANCEL || id == IDC_ED_ORIGINAL;
    bool current = id == IDC_ED_TOOLS + tool || (weight && kWidths[id - IDC_ED_WIDTH] == width);
    bool down = item.itemState & ODS_SELECTED, disabled = item.itemState & ODS_DISABLED;
    DWORD_PTR hover = 0;
    GetWindowSubclass(item.hwndItem, button_proc, 1, &hover);
    bool hot = hover && !disabled;
    DWORD fg = disabled ? 0xffabb6c6 : primary ? white : current || hot ? blue : ink;
    if (hot && (id == IDC_ED_DELSEL || id == IDC_ED_CLEAR)) fg = 0xffc13850;
    float scale = dpi / 96.f;
    float w = item.rcItem.right / scale, h = item.rcItem.bottom / scale;
    {
        Graphics g(item.hDC);
        g.Clear(Color(swatch || weight ? panel : white));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(scale, scale);
        if (swatch) {
            const Color& c = kPalette[id - IDC_ED_COLORS];
            bool checked = c.GetValue() == color.GetValue();
            SolidBrush fill(c);
            g.FillEllipse(&fill, 5, 5, 20, 20);
            if (c.GetValue() == white) {
                Pen outline(Color(0xffc5cfdc), 1.f);
                g.DrawEllipse(&outline, 5, 5, 20, 20);
            }
            if (checked || hot) {
                Pen ring(checked ? Color(blue) : Color(0xffadbed3), 1.8f);
                g.DrawEllipse(&ring, 2, 2, 26, 26);
            }
            if (checked) {
                Pen check(Color(c.GetValue() == white || id == IDC_ED_COLORS + 2 ? ink : white), 2.f);
                check.SetStartCap(LineCapRound);
                check.SetEndCap(LineCapRound);
                Point pts[] = {{11,15},{14,18},{19,12}};
                g.DrawLines(&check, pts, 3);
            }
            return;
        }
        if (primary)
            pill(g, w, h, 7, down ? 0xff0d459f : hot ? 0xff1158c1 : blue);
        else if (current || hot || down)
            pill(g, w, h, 7, down ? 0xffd5e6ff : current ? tint : 0xffedf3fb, current ? 0xffc0d9ff : 0);
        if (weight) {
            Pen sample(Color(fg), 1.2f + (id - IDC_ED_WIDTH) * 1.45f);
            sample.SetStartCap(LineCapRound);
            sample.SetEndCap(LineCapRound);
            g.DrawLine(&sample, 10, 15, 24, 15);
            return;
        }
        if (!primary && !cancel) {
            g.TranslateTransform(w / 2 - 11, compact ? h / 2 - 11 : 5);
            g.ScaleTransform(.92f, .92f);
            icon(g, id, fg);
            if (compact) return;
        }
    }
    wchar_t label[80]{};
    GetWindowTextW(item.hwndItem, label, _countof(label));
    HDC dc = item.hDC;
    auto old = SelectObject(dc, font);
    RECT rc = item.rcItem;
    if (!primary && !cancel) rc.top += px(24);
    if (primary) {
        SIZE size{};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &size);
        if (size.cx + px(38) <= rc.right) {
            Graphics g(dc);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.TranslateTransform((rc.right - size.cx - px(23)) / 2.f, (rc.bottom - px(17)) / 2.f);
            g.ScaleTransform(scale * .72f, scale * .72f);
            icon(g, id, white);
            rc.left += px(23);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB((fg >> 16) & 255, (fg >> 8) & 255, fg & 255));
    DrawTextW(dc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}
} // namespace drawing
