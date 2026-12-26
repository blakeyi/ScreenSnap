#include "editor.h"
#include "i18n.h"
#include <commctrl.h>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

namespace {

enum EdTool { TSelect = 0, TRect, TEllipse, TLine, TArrow, TPen, THighlight, TMosaic, TText, TCount };
constexpr int kToolbarH = 82;
constexpr int kColorCount = 8;

#define IDC_ED_TOOLS     4100
#define IDC_ED_UNDO      4120
#define IDC_ED_REDO      4121
#define IDC_ED_CLEAR     4122
#define IDC_ED_DELSEL    4123
#define IDC_ED_OK        4124
#define IDC_ED_CANCEL    4125
#define IDC_ED_COLORS    4130
#define IDC_ED_WIDTH     4150
#define IDC_ED_TEXTEDIT  4160

const Gdiplus::Color kPalette[kColorCount] = {
    Gdiplus::Color(255, 235, 59, 59),   // red
    Gdiplus::Color(255, 255, 145, 0),   // orange
    Gdiplus::Color(255, 255, 205, 0),   // yellow
    Gdiplus::Color(255, 34, 197, 94),   // green
    Gdiplus::Color(255, 0, 145, 255),   // blue
    Gdiplus::Color(255, 140, 82, 255),  // purple
    Gdiplus::Color(255, 255, 255, 255), // white
    Gdiplus::Color(255, 20, 20, 20)     // black
};
const float kWidths[] = { 2, 3, 5, 8, 12, 16, 24 };
const int kWidthCount = (int)(sizeof(kWidths) / sizeof(kWidths[0]));

struct Shape {
    EdTool tool = TRect;
    std::vector<Gdiplus::PointF> pts;
    Gdiplus::Color color = Gdiplus::Color(255, 235, 59, 59);
    float width = 3.0f;
    std::wstring text;
};

struct EditorState {
    Gdiplus::Bitmap* source = nullptr;
    std::vector<Shape> shapes;
    std::vector<Shape> redo;
    Shape draft{};
    bool hasDraft = false;
    EdTool tool = TRect;
    Gdiplus::Color color = kPalette[0];
    float width = 3.0f;
    int selected = -1;
    bool dragging = false;
    bool moving = false;
    Gdiplus::PointF moveLast{0, 0};
    float originX = 0, originY = 0, scale = 1.0f;
    bool done = false;
    bool applied = false;
    HWND toolBtns[TCount]{};
    HWND undoBtn = nullptr, redoBtn = nullptr, clearBtn = nullptr, delBtn = nullptr, okBtn = nullptr, cancelBtn = nullptr;
    HWND colorBtns[kColorCount]{};
    HWND widthCombo = nullptr, widthLbl = nullptr, hintLbl = nullptr;
    HWND hEdit = nullptr;
    Gdiplus::PointF textPos{0, 0};
    HFONT font = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> result;
};

const wchar_t* kEditorClass = L"ScreenSnap.Editor";

void compute_view(EditorState* st, HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    float cw = (float)(rc.right - rc.left);
    float ch = (float)(rc.bottom - rc.top) - kToolbarH;
    float iw = (float)st->source->GetWidth(), ih = (float)st->source->GetHeight();
    float availW = std::max(20.0f, cw - 24);
    float availH = std::max(20.0f, ch - 24);
    st->scale = std::min(availW / iw, availH / ih);
    if (st->scale > 1.5f) st->scale = 1.5f;
    st->originX = 12 + (availW - iw * st->scale) * 0.5f;
    st->originY = kToolbarH + 12 + (availH - ih * st->scale) * 0.5f;
}

Gdiplus::PointF to_image(EditorState* st, int mx, int my) {
    return Gdiplus::PointF(((float)mx - st->originX) / st->scale, ((float)my - st->originY) / st->scale);
}

void shape_bounds(Gdiplus::Graphics& g, const Shape& s, Gdiplus::RectF& out) {
    if (s.pts.empty()) { out = {0, 0, 0, 0}; return; }
    float minX = s.pts[0].X, minY = s.pts[0].Y, maxX = minX, maxY = minY;
    for (auto& p : s.pts) {
        minX = std::min(minX, p.X); maxX = std::max(maxX, p.X);
        minY = std::min(minY, p.Y); maxY = std::max(maxY, p.Y);
    }
    if (s.tool == TText) {
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font font(&ff, s.width * 6.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::RectF layout(0, 0, 5000, 5000), box;
        Gdiplus::StringFormat sf;
        g.MeasureString(s.text.c_str(), -1, &font, layout, &sf, &box);
        maxX = minX + box.Width;
        maxY = minY + box.Height;
    }
    float pad = (s.tool == THighlight ? s.width * 2.2f : s.width) + 2.0f;
    out = Gdiplus::RectF(minX - pad, minY - pad, (maxX - minX) + pad * 2, (maxY - minY) + pad * 2);
}

void draw_arrow_head(Gdiplus::Graphics& g, Gdiplus::Pen& pen, Gdiplus::PointF a, Gdiplus::PointF b, float width) {
    float dx = b.X - a.X, dy = b.Y - a.Y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) return;
    float ang = std::atan2(dy, dx);
    float head = std::max(12.0f, width * 4.5f);
    if (head > len * 0.8f) head = len * 0.8f;
    Gdiplus::PointF p1(b.X - head * std::cos(ang - 0.45f), b.Y - head * std::sin(ang - 0.45f));
    Gdiplus::PointF p2(b.X - head * std::cos(ang + 0.45f), b.Y - head * std::sin(ang + 0.45f));
    g.DrawLine(&pen, b, p1);
    g.DrawLine(&pen, b, p2);
}

void draw_shape(Gdiplus::Graphics& g, Gdiplus::Bitmap* source, const Shape& s, bool selected) {
    if (s.pts.empty()) return;
    g.SetSmoothingMode(s.tool == TMosaic ? Gdiplus::SmoothingModeNone : Gdiplus::SmoothingModeAntiAlias);

    if (s.tool == TMosaic) {
        float x0 = s.pts[0].X, y0 = s.pts[0].Y;
        float x1 = s.pts.size() > 1 ? s.pts[1].X : x0;
        float y1 = s.pts.size() > 1 ? s.pts[1].Y : y0;
        float rx = std::min(x0, x1), ry = std::min(y0, y1);
        float rw = std::fabs(x1 - x0), rh = std::fabs(y1 - y0);
        if (rw < 2 || rh < 2) return;
        float block = std::max(6.0f, s.width * 2.5f);
        int sw = std::max(1, (int)(rw / block));
        int sh = std::max(1, (int)(rh / block));
        Gdiplus::Bitmap small(sw, sh, PixelFormat32bppARGB);
        {
            Gdiplus::Graphics sg(&small);
            sg.SetInterpolationMode(Gdiplus::InterpolationModeBilinear);
            sg.DrawImage(source, Gdiplus::RectF(0, 0, (float)sw, (float)sh), rx, ry, rw, rh, Gdiplus::UnitPixel);
        }
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(&small, Gdiplus::RectF(rx, ry, rw, rh), 0.0f, 0.0f, (float)sw, (float)sh, Gdiplus::UnitPixel);
        return;
    }

    Gdiplus::Pen pen(s.color, s.width);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    switch (s.tool) {
    case TRect:
        if (s.pts.size() >= 2)
            g.DrawRectangle(&pen, s.pts[0].X, s.pts[0].Y, s.pts[1].X - s.pts[0].X, s.pts[1].Y - s.pts[0].Y);
        break;
    case TEllipse:
        if (s.pts.size() >= 2)
            g.DrawEllipse(&pen, s.pts[0].X, s.pts[0].Y, s.pts[1].X - s.pts[0].X, s.pts[1].Y - s.pts[0].Y);
        break;
    case TLine:
        if (s.pts.size() >= 2) g.DrawLine(&pen, s.pts[0], s.pts[1]);
        break;
    case TArrow:
        if (s.pts.size() >= 2) {
            g.DrawLine(&pen, s.pts[0], s.pts[1]);
            draw_arrow_head(g, pen, s.pts[0], s.pts[1], s.width);
        }
        break;
    case TPen:
        if (s.pts.size() >= 2) g.DrawLines(&pen, s.pts.data(), (INT)s.pts.size());
        break;
    case THighlight: {
        Gdiplus::Pen hp(Gdiplus::Color(85, s.color.GetR(), s.color.GetG(), s.color.GetB()), s.width * 4.5f);
        hp.SetStartCap(Gdiplus::LineCapFlat);
        hp.SetEndCap(Gdiplus::LineCapFlat);
        if (s.pts.size() >= 2) g.DrawLines(&hp, s.pts.data(), (INT)s.pts.size());
        break;
    }
    case TText: {
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font font(&ff, s.width * 6.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush brush(s.color);
        g.DrawString(s.text.c_str(), -1, &font, Gdiplus::PointF(s.pts[0].X, s.pts[0].Y), &brush);
        break;
    }
    default: break;
    }

    if (selected) {
        Gdiplus::RectF b;
        shape_bounds(g, s, b);
        Gdiplus::Pen selPen(Gdiplus::Color(255, 0, 150, 255), 1.5f);
        selPen.SetDashStyle(Gdiplus::DashStyleDash);
        g.DrawRectangle(&selPen, b.X, b.Y, b.Width, b.Height);
    }
}

void editor_paint(HWND hwnd, EditorState* st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    if (w <= 0 || h <= 0) { EndPaint(hwnd, &ps); return; }

    compute_view(st, hwnd);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Gdiplus::Graphics g(mem);
        g.Clear(Gdiplus::Color(255, 43, 45, 48));
        Gdiplus::SolidBrush barBg(Gdiplus::Color(255, 242, 242, 242));
        g.FillRectangle(&barBg, 0, 0, w, kToolbarH);
        Gdiplus::Pen sep(Gdiplus::Color(255, 205, 205, 205));
        g.DrawLine(&sep, 0, kToolbarH, w, kToolbarH);

        float iw = st->source->GetWidth() * st->scale, ih = st->source->GetHeight() * st->scale;
        g.DrawImage(st->source, st->originX, st->originY, iw, ih);
        Gdiplus::Pen imgBorder(Gdiplus::Color(255, 120, 120, 120), 1);
        g.DrawRectangle(&imgBorder, (int)(st->originX - 1), (int)(st->originY - 1), (int)(iw + 2), (int)(ih + 2));

        Gdiplus::GraphicsState state = g.Save();
        g.TranslateTransform(st->originX, st->originY);
        g.ScaleTransform(st->scale, st->scale);
        for (size_t i = 0; i < st->shapes.size(); ++i) {
            draw_shape(g, st->source, st->shapes[i], (int)i == st->selected);
        }
        if (st->hasDraft) draw_shape(g, st->source, st->draft, false);
        g.Restore(state);
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

void refresh_toolbar(EditorState* st) {
    for (int i = 0; i < TCount; ++i) {
        if (st->toolBtns[i])
            SendMessageW(st->toolBtns[i], BM_SETCHECK, st->tool == (EdTool)i ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    EnableWindow(st->undoBtn, !st->shapes.empty());
    EnableWindow(st->redoBtn, !st->redo.empty());
    EnableWindow(st->delBtn, st->selected >= 0 && st->selected < (int)st->shapes.size());
}

void layout_toolbar(HWND hwnd, EditorState* st) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right;
    int x = 8;
    for (int i = 0; i < TCount; ++i) {
        int bw = 58;
        if (i == TSelect) bw = 54;
        if (i == TMosaic) bw = 68;
        MoveWindow(st->toolBtns[i], x, 7, bw, 27, TRUE);
        x += bw + 5;
    }
    x += 6;
    HWND topBtns[] = { st->undoBtn, st->redoBtn, st->delBtn, st->clearBtn };
    int widths[] = { 62, 62, 78, 62 };
    for (int i = 0; i < 4; ++i) {
        MoveWindow(topBtns[i], x, 7, widths[i], 27, TRUE);
        x += widths[i] + 5;
    }

    x = 8;
    for (int i = 0; i < kColorCount; ++i) {
        MoveWindow(st->colorBtns[i], x, 42, 24, 24, TRUE);
        x += 28;
    }
    x += 8;
    MoveWindow(st->widthLbl, x, 44, 46, 22, TRUE);
    x += 48;
    MoveWindow(st->widthCombo, x, 42, 74, 220, TRUE);
    x += 84;
    MoveWindow(st->hintLbl, x, 44, std::max(120, w - x - 190), 22, TRUE);

    MoveWindow(st->cancelBtn, w - 84, 40, 76, 28, TRUE);
    MoveWindow(st->okBtn, w - 170, 40, 80, 28, TRUE);
}

bool hit_test_shape(EditorState* st, const Gdiplus::PointF& p, int& idx) {
    HDC hdc = CreateCompatibleDC(nullptr);
    Gdiplus::Graphics g(hdc);
    for (int i = (int)st->shapes.size() - 1; i >= 0; --i) {
        Gdiplus::RectF b;
        shape_bounds(g, st->shapes[i], b);
        Gdiplus::RectF hit(b.X - 6.0f / st->scale, b.Y - 6.0f / st->scale,
                           b.Width + 12.0f / st->scale, b.Height + 12.0f / st->scale);
        if (hit.Contains(p)) { idx = i; DeleteDC(hdc); return true; }
    }
    DeleteDC(hdc);
    return false;
}

void commit_text_edit(EditorState* st, HWND parent) {
    if (!st->hEdit || !IsWindow(st->hEdit)) { st->hEdit = nullptr; return; }
    HWND edit = st->hEdit;
    st->hEdit = nullptr;
    int n = GetWindowTextLengthW(edit);
    if (n > 0) {
        std::wstring text((size_t)n + 1, L'\0');
        GetWindowTextW(edit, text.data(), n + 1);
        text.resize(n);
        if (!text.empty()) {
            Shape s;
            s.tool = TText;
            s.pts = { st->textPos };
            s.color = st->color;
            s.width = st->width;
            s.text = text;
            st->shapes.push_back(s);
            st->redo.clear();
            st->selected = -1;
            refresh_toolbar(st);
        }
    }
    DestroyWindow(edit);
    SetFocus(parent);
    InvalidateRect(parent, nullptr, FALSE);
}

void undo_shape(EditorState* st, HWND hwnd) {
    if (st->hEdit) { commit_text_edit(st, hwnd); return; }
    if (!st->shapes.empty()) {
        st->redo.push_back(st->shapes.back());
        st->shapes.pop_back();
        st->selected = -1;
        refresh_toolbar(st);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void redo_shape(EditorState* st, HWND hwnd) {
    if (!st->redo.empty()) {
        st->shapes.push_back(st->redo.back());
        st->redo.pop_back();
        st->selected = (int)st->shapes.size() - 1;
        refresh_toolbar(st);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void delete_selected(EditorState* st, HWND hwnd) {
    if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
        st->shapes.erase(st->shapes.begin() + st->selected);
        st->selected = -1;
        refresh_toolbar(st);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void finish_done(EditorState* st, HWND hwnd) {
    if (st->hEdit) commit_text_edit(st, hwnd);
    auto out = std::make_unique<Gdiplus::Bitmap>((INT)st->source->GetWidth(), (INT)st->source->GetHeight(), PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(out.get());
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(st->source, 0, 0, (INT)st->source->GetWidth(), (INT)st->source->GetHeight());
        for (const auto& s : st->shapes) draw_shape(g, st->source, s, false);
    }
    st->result = std::move(out);
    st->applied = true;
    st->done = true;
    DestroyWindow(hwnd);
}

WNDPROC g_oldEditProc = nullptr;
LRESULT CALLBACK text_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        HWND parent = GetParent(hwnd);
        EditorState* st = reinterpret_cast<EditorState*>(GetWindowLongPtrW(parent, GWLP_USERDATA));
        if (wp == VK_RETURN) { if (st) commit_text_edit(st, parent); return 0; }
        if (wp == VK_ESCAPE) {
            if (st) st->hEdit = nullptr;
            DestroyWindow(hwnd);
            SetFocus(parent);
            return 0;
        }
    }
    return CallWindowProcW(g_oldEditProc, hwnd, msg, wp, lp);
}

void start_text_edit(EditorState* st, HWND hwnd, int mx, int my, Gdiplus::PointF imgPt) {
    if (st->hEdit) commit_text_edit(st, hwnd);
    st->textPos = imgPt;
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                mx, my, 300, 30, hwnd, (HMENU)IDC_ED_TEXTEDIT,
                                GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)st->font, TRUE);
    g_oldEditProc = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)text_edit_proc);
    st->hEdit = edit;
    SetFocus(edit);
}

HWND make_btn(HWND parent, const wchar_t* text, DWORD style, int id, HFONT font) {
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | style,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
    return h;
}

LRESULT CALLBACK editor_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<EditorState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_CREATE: {
        st->font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        const wchar_t* labels[TCount] = {
            tr(S::EdSelect), tr(S::EdRect), tr(S::EdEllipse), tr(S::EdLine), tr(S::EdArrow),
            tr(S::EdPen), tr(S::EdHighlight), tr(S::EdMosaic), tr(S::EdText)
        };
        for (int i = 0; i < TCount; ++i)
            st->toolBtns[i] = make_btn(hwnd, labels[i], BS_AUTOCHECKBOX | BS_PUSHLIKE, IDC_ED_TOOLS + i, st->font);
        st->undoBtn = make_btn(hwnd, tr(S::EdUndo), BS_PUSHBUTTON, IDC_ED_UNDO, st->font);
        st->redoBtn = make_btn(hwnd, tr(S::EdRedo), BS_PUSHBUTTON, IDC_ED_REDO, st->font);
        st->delBtn = make_btn(hwnd, tr(S::EdDelete), BS_PUSHBUTTON, IDC_ED_DELSEL, st->font);
        st->clearBtn = make_btn(hwnd, tr(S::EdClear), BS_PUSHBUTTON, IDC_ED_CLEAR, st->font);
        st->okBtn = make_btn(hwnd, tr(S::EdOk), BS_DEFPUSHBUTTON, IDC_ED_OK, st->font);
        st->cancelBtn = make_btn(hwnd, tr(S::EdCancel), BS_PUSHBUTTON, IDC_ED_CANCEL, st->font);
        for (int i = 0; i < kColorCount; ++i)
            st->colorBtns[i] = make_btn(hwnd, L"", BS_OWNERDRAW, IDC_ED_COLORS + i, st->font);
        st->widthLbl = CreateWindowExW(0, L"STATIC", tr(S::EdWidth), WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                       0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)(IDC_ED_WIDTH + 1), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(st->widthLbl, WM_SETFONT, (WPARAM)st->font, TRUE);
        st->widthCombo = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                         0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)IDC_ED_WIDTH, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(st->widthCombo, WM_SETFONT, (WPARAM)st->font, TRUE);
        for (int i = 0; i < kWidthCount; ++i) {
            int v = (int)kWidths[i];
            int idx = (int)SendMessageW(st->widthCombo, CB_ADDSTRING, 0, (LPARAM)(std::to_wstring(v) + L" px").c_str());
            SendMessageW(st->widthCombo, CB_SETITEMDATA, idx, (LPARAM)v);
            if (std::fabs(kWidths[i] - st->width) < 0.1f) SendMessageW(st->widthCombo, CB_SETCURSEL, idx, 0);
        }
        st->hintLbl = CreateWindowExW(0, L"STATIC", tr(S::EdHint), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS,
                                      0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)(IDC_ED_WIDTH + 2), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(st->hintLbl, WM_SETFONT, (WPARAM)st->font, TRUE);
        layout_toolbar(hwnd, st);
        refresh_toolbar(st);
        return 0;
    }
    case WM_SIZE:
        if (st) layout_toolbar(hwnd, st);
        return 0;
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis->CtlID >= IDC_ED_COLORS && dis->CtlID < IDC_ED_COLORS + kColorCount) {
            int idx = dis->CtlID - IDC_ED_COLORS;
            Gdiplus::Graphics g(dis->hDC);
            Gdiplus::SolidBrush br(kPalette[idx]);
            g.FillRectangle(&br, (float)dis->rcItem.left + 2, (float)dis->rcItem.top + 2,
                            (float)(dis->rcItem.right - dis->rcItem.left - 4), (float)(dis->rcItem.bottom - dis->rcItem.top - 4));
            bool cur = st && (st->color.GetValue() == kPalette[idx].GetValue());
            Gdiplus::Pen pen(cur ? Gdiplus::Color(255, 0, 120, 255) : Gdiplus::Color(255, 120, 120, 120), cur ? 2.5f : 1.0f);
            g.DrawRectangle(&pen, 1, 1, dis->rcItem.right - dis->rcItem.left - 3, dis->rcItem.bottom - dis->rcItem.top - 3);
            return TRUE;
        }
        break;
    }
    case WM_PAINT:
        if (st) editor_paint(hwnd, st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        if (!st) break;
        int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
        SetCursor(LoadCursor(nullptr, st->tool == TText ? IDC_IBEAM : (st->tool == TSelect ? IDC_ARROW : IDC_CROSS)));
        if (st->dragging) {
            Gdiplus::PointF p = to_image(st, mx, my);
            st->draft.pts[1] = p;
            if (st->tool == TPen || st->tool == THighlight) st->draft.pts.push_back(p);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (st->moving && st->selected >= 0 && st->selected < (int)st->shapes.size()) {
            Gdiplus::PointF p = to_image(st, mx, my);
            float dx = p.X - st->moveLast.X, dy = p.Y - st->moveLast.Y;
            for (auto& pt : st->shapes[st->selected].pts) { pt.X += dx; pt.Y += dy; }
            st->moveLast = p;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        SetFocus(hwnd);
        int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
        Gdiplus::PointF p = to_image(st, mx, my);
        if (st->tool == TSelect) {
            int idx = -1;
            if (hit_test_shape(st, p, idx)) {
                st->selected = idx;
                st->moving = true;
                st->moveLast = p;
                SetCapture(hwnd);
            } else {
                st->selected = -1;
            }
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (st->tool == TText) {
            start_text_edit(st, hwnd, mx, my, p);
            return 0;
        }
        st->draft = Shape{};
        st->draft.tool = st->tool;
        st->draft.color = st->color;
        st->draft.width = st->width;
        st->draft.pts = { p, p };
        if (st->tool == TPen || st->tool == THighlight) st->draft.pts = { p };
        st->hasDraft = true;
        st->dragging = true;
        SetCapture(hwnd);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (!st) break;
        if (st->dragging) {
            st->dragging = false;
            ReleaseCapture();
            if (st->hasDraft) {
                bool valid = true;
                if (st->tool != TPen && st->tool != THighlight && st->draft.pts.size() >= 2) {
                    float dx = std::fabs(st->draft.pts[1].X - st->draft.pts[0].X);
                    float dy = std::fabs(st->draft.pts[1].Y - st->draft.pts[0].Y);
                    if (dx < 3 && dy < 3) valid = false;
                }
                if (valid) {
                    st->shapes.push_back(st->draft);
                    st->redo.clear();
                }
                st->hasDraft = false;
            }
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (st->moving) {
            st->moving = false;
            ReleaseCapture();
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (!st || st->hEdit) break;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (wp == VK_ESCAPE) {
            st->applied = false; st->done = true; DestroyWindow(hwnd);
        } else if (wp == VK_RETURN) {
            finish_done(st, hwnd);
        } else if (!ctrl && wp == VK_DELETE) {
            delete_selected(st, hwnd);
        } else if (wp == VK_DELETE) {
            delete_selected(st, hwnd);
        }
        return 0;
    }
    case WM_CHAR: {
        // Also support Ctrl+Z/Ctrl+Y arriving as WM_CHAR.
        if (st && !st->hEdit) {
            if (wp == 0x1A) { undo_shape(st, hwnd); return 0; }
            if (wp == 0x19) { redo_shape(st, hwnd); return 0; }
        }
        break;
    }
    case WM_COMMAND: {
        if (!st) break;
        int id = LOWORD(wp);
        if (id >= IDC_ED_TOOLS && id < IDC_ED_TOOLS + TCount) {
            commit_text_edit(st, hwnd);
            st->tool = (EdTool)(id - IDC_ED_TOOLS);
            st->selected = -1;
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
            SetFocus(hwnd);
            return 0;
        }
        switch (id) {
        case IDC_ED_UNDO: undo_shape(st, hwnd); return 0;
        case IDC_ED_REDO: redo_shape(st, hwnd); return 0;
        case IDC_ED_CLEAR:
            commit_text_edit(st, hwnd);
            st->shapes.clear(); st->redo.clear(); st->selected = -1;
            refresh_toolbar(st); InvalidateRect(hwnd, nullptr, FALSE);
            SetFocus(hwnd);
            return 0;
        case IDC_ED_DELSEL:
            delete_selected(st, hwnd);
            SetFocus(hwnd);
            return 0;
        case IDC_ED_OK: finish_done(st, hwnd); return 0;
        case IDC_ED_CANCEL:
            st->applied = false; st->done = true; DestroyWindow(hwnd);
            return 0;
        case IDC_ED_WIDTH:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(st->widthCombo, CB_GETCURSEL, 0, 0);
                if (sel >= 0) {
                    float w = (float)SendMessageW(st->widthCombo, CB_GETITEMDATA, sel, 0);
                    st->width = w;
                    if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
                        st->shapes[st->selected].width = w;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
            return 0;
        default:
            if (id >= IDC_ED_COLORS && id < IDC_ED_COLORS + kColorCount) {
                int ci = id - IDC_ED_COLORS;
                st->color = kPalette[ci];
                if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
                    st->shapes[st->selected].color = st->color;
                }
                InvalidateRect(hwnd, nullptr, TRUE);
                SetFocus(hwnd);
                return 0;
            }
            break;
        }
        break;
    }
    case WM_CLOSE:
        if (st) { st->applied = false; st->done = true; }
        DestroyWindow(hwnd);
        return 0;
    case WM_NCDESTROY:
        if (st) {
            if (st->hEdit && IsWindow(st->hEdit)) DestroyWindow(st->hEdit);
            st->hEdit = nullptr;
            if (st->font) { DeleteObject(st->font); st->font = nullptr; }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

std::unique_ptr<Gdiplus::Bitmap> run_editor(Gdiplus::Bitmap* source, HWND owner, bool* out_applied) {
    if (out_applied) *out_applied = false;
    if (!source) return nullptr;

    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = editor_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = kEditorClass;
        wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        RegisterClassExW(&wc);
        reg = true;
    }

    HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    RECT work = mi.rcWork;
    int workW = work.right - work.left, workH = work.bottom - work.top;
    int winW = std::min(std::max(1080, (int)source->GetWidth() + 120), (int)(workW * 0.94));
    int winH = std::min(std::max(700, (int)source->GetHeight() + kToolbarH + 60), (int)(workH * 0.92));
    int wx = work.left + (workW - winW) / 2, wy = work.top + (workH - winH) / 2;

    EditorState st;
    st.source = source;

    HWND hwnd = CreateWindowExW(0, kEditorClass, tr(S::EditorTitle),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wx, wy, winW, winH,
                                owner, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd) return nullptr;

    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    MSG msg{};
    while (!st.done) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) {
            if (r == 0) PostQuitMessage((int)msg.wParam);
            st.applied = false;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    if (owner && IsWindow(owner)) EnableWindow(owner, TRUE);
    if (out_applied) *out_applied = st.applied;
    return std::move(st.result);
}
