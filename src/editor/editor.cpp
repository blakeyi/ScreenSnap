#include "editor.h"
#include "editor_toolbar.h"
#include "app.h"
#include "resource.h"
#include "i18n.h"
#include "util.h"
#include <commctrl.h>
#include <vector>
#include <deque>
#include <string>
#include <cmath>
#include <algorithm>

namespace {

using namespace drawing;

struct Shape {
    EdTool tool = TRect;
    std::vector<Gdiplus::PointF> pts;
    Gdiplus::Color color = Gdiplus::Color(255, 235, 59, 59);
    float width = 3.0f;
    std::wstring text;
    Gdiplus::SizeF textSize{};
};

struct PaintBuffer {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;

    PaintBuffer() = default;
    PaintBuffer(const PaintBuffer&) = delete;
    PaintBuffer& operator=(const PaintBuffer&) = delete;
    ~PaintBuffer() { reset(); }
    void reset() {
        if (original) SelectObject(dc, original);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        dc = nullptr;
        bitmap = nullptr;
        original = nullptr;
    }
    bool create(HDC target, int w, int h) {
        reset();
        dc = CreateCompatibleDC(target);
        bitmap = CreateCompatibleBitmap(target, w, h);
        if (dc && bitmap) original = SelectObject(dc, bitmap);
        return original != nullptr;
    }
};

struct EditorState {
    Gdiplus::Bitmap* source = nullptr;
    std::vector<Shape> shapes;
    // Store vector data only, never a copy of the source bitmap.
    std::deque<std::vector<Shape>> undo, redo;
    PaintBuffer background, committed, preview;
    int cachedWidth = 0, cachedHeight = 0;
    int cachedShapes = -1;
    void checkpoint(bool appending = false) {
        if (!appending) cachedShapes = -1;
        if (undo.size() == 50) undo.pop_front();
        undo.push_back(shapes);
        redo.clear();
    }
    Toolbar bar;
    bool moveRecorded = false;
    Shape draft{};
    bool hasDraft = false;
    int selected = -1;
    bool dragging = false;
    bool moving = false;
    Gdiplus::PointF moveLast{0, 0};
    float originX = 0, originY = 0, scale = 1.0f;
    bool done = false;
    bool applied = false;
    bool use_original = false;
    bool copy_on_done = false;
    HWND hEdit = nullptr;
    bool composing = false;
    Gdiplus::PointF textPos{0, 0};
    std::unique_ptr<Gdiplus::Bitmap> result;
};

const wchar_t* kEditorClass = L"ScreenSnap.Editor";

void compute_view(EditorState* st, HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    float cw = (float)(rc.right - rc.left);
    float ch = (float)(rc.bottom - rc.top) - st->bar.height;
    float iw = (float)st->source->GetWidth(), ih = (float)st->source->GetHeight();
    float margin = float(st->bar.px(20));
    float availW = std::max(20.0f, cw - 2 * margin);
    float availH = std::max(20.0f, ch - 2 * margin);
    st->scale = std::min(availW / iw, availH / ih);
    if (st->scale > 1.5f) st->scale = 1.5f;
    // Keep text in near-native screenshots aligned with the pixel grid.
    if (st->scale >= 1 && st->scale < 1.1f) st->scale = 1;
    st->originX = std::round(margin + (availW - iw * st->scale) * 0.5f);
    st->originY = std::round(st->bar.height + margin + (availH - ih * st->scale) * 0.5f);
}

Gdiplus::PointF to_image(EditorState* st, int mx, int my) {
    return Gdiplus::PointF(((float)mx - st->originX) / st->scale, ((float)my - st->originY) / st->scale);
}

void measure_text(Shape& s) {
    Gdiplus::Bitmap measure(1, 1);
    Gdiplus::Graphics g(&measure);
    Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
    Gdiplus::Font font(&ff, s.width * 6.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF box;
    g.MeasureString(s.text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &box);
    s.textSize = {box.Width, box.Height};
}

void shape_bounds(const Shape& s, Gdiplus::RectF& out) {
    if (s.pts.empty()) { out = {0, 0, 0, 0}; return; }
    float minX = s.pts[0].X, minY = s.pts[0].Y, maxX = minX, maxY = minY;
    for (auto& p : s.pts) {
        minX = std::min(minX, p.X); maxX = std::max(maxX, p.X);
        minY = std::min(minY, p.Y); maxY = std::max(maxY, p.Y);
    }
    if (s.tool == TText) {
        maxX = minX + s.textSize.Width;
        maxY = minY + s.textSize.Height;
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

void draw_shape(Gdiplus::Graphics& g, Gdiplus::Bitmap* source, const Shape& s) {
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
        auto state = g.Save();
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(&small, Gdiplus::RectF(rx, ry, rw, rh), 0.0f, 0.0f, (float)sw, (float)sh, Gdiplus::UnitPixel);
        g.Restore(state);
    }

    Gdiplus::Pen pen(s.color, s.width);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    switch (s.tool) {
    case TRect:
    case TEllipse:
        if (s.pts.size() >= 2) {
            auto a = s.pts[0], b = s.pts[1];
            Gdiplus::RectF box(std::min(a.X, b.X), std::min(a.Y, b.Y),
                               std::fabs(a.X - b.X), std::fabs(a.Y - b.Y));
            if (s.tool == TRect) g.DrawRectangle(&pen, box);
            else g.DrawEllipse(&pen, box);
        }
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
        hp.SetLineJoin(Gdiplus::LineJoinRound);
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
}

RECT damage_rect(const EditorState& st, const Shape& shape) {
    Gdiplus::RectF bounds;
    shape_bounds(shape, bounds);
    float left = st.originX + bounds.X * st.scale;
    float top = st.originY + bounds.Y * st.scale;
    float pad = 3 + st.scale * 2;
    if (shape.tool == TArrow) pad += st.scale * std::max(12.0f, shape.width * 4.5f);
    return {LONG(std::floor(left - pad)), LONG(std::floor(top - pad)),
            LONG(std::ceil(left + bounds.Width * st.scale + pad)),
            LONG(std::ceil(top + bounds.Height * st.scale + pad))};
}

void set_canvas(Gdiplus::Graphics& g, const EditorState& st, const RECT& clip) {
    g.SetClip(Gdiplus::Rect(clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top));
    g.SetClip(Gdiplus::RectF(st.originX, st.originY, st.source->GetWidth() * st.scale,
                             st.source->GetHeight() * st.scale), Gdiplus::CombineModeIntersect);
    g.TranslateTransform(st.originX, st.originY);
    g.ScaleTransform(st.scale, st.scale);
}

void paint_background(HDC dc, EditorState& st, int w, int h) {
    Gdiplus::Graphics g(dc);
    g.Clear(Gdiplus::Color(255, 229, 235, 243));
    st.bar.background(g, w);
    float iw = st.source->GetWidth() * st.scale, ih = st.source->GetHeight() * st.scale;
    for (int radius = st.bar.px(7); radius > 0; --radius) {
        Gdiplus::SolidBrush shadow(Gdiplus::Color(5, 30, 47, 78));
        g.FillRectangle(&shadow, st.originX - radius, st.originY - radius + 2,
                        iw + 2 * radius, ih + 2 * radius);
    }
    Gdiplus::Pen border(Gdiplus::Color(255, 193, 203, 216), 1);
    g.DrawRectangle(&border, st.originX - 1, st.originY - 1, iw + 1, ih + 1);
    g.DrawImage(st.source, st.originX, st.originY, iw, ih);
}

void draw_overlay(HDC dc, EditorState& st, const RECT& clip, int first) {
    Gdiplus::Graphics g(dc);
    set_canvas(g, st, clip);
    for (int i = first; i < (int)st.shapes.size(); ++i) {
        RECT area = damage_rect(st, st.shapes[i]), overlap{};
        if (IntersectRect(&overlap, &area, &clip)) draw_shape(g, st.source, st.shapes[i]);
    }
    if (st.selected >= 0 && st.selected < (int)st.shapes.size()) {
        Gdiplus::RectF b;
        shape_bounds(st.shapes[st.selected], b);
        Gdiplus::Pen pen(Gdiplus::Color(255, 0, 150, 255), 1.5f);
        pen.SetDashStyle(Gdiplus::DashStyleDash);
        g.DrawRectangle(&pen, b);
    }
    if (st.hasDraft) draw_shape(g, st.source, st.draft);
}

void editor_paint(HWND hwnd, EditorState* st) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    const RECT& dirty = ps.rcPaint;
    if (w <= 0 || h <= 0 || IsRectEmpty(&dirty)) { EndPaint(hwnd, &ps); return; }
    if (st->cachedWidth != w || st->cachedHeight != h) {
        compute_view(st, hwnd);
        st->cachedWidth = st->cachedHeight = 0;
        st->cachedShapes = -1;
        if (!st->background.create(dc, w, h) || !st->committed.create(dc, w, h) ||
            !st->preview.create(dc, w, h)) {
            // Low-memory fallback still allows editing without persistent buffers.
            st->background.reset();
            st->committed.reset();
            st->preview.reset();
            paint_background(dc, *st, w, h);
            draw_overlay(dc, *st, dirty, 0);
            EndPaint(hwnd, &ps);
            return;
        }
        paint_background(st->background.dc, *st, w, h);
        st->cachedWidth = w;
        st->cachedHeight = h;
    }

    // While moving a shape, keep only the layers beneath it cached to preserve z-order.
    int count = st->moving && st->selected >= 0 ? st->selected : (int)st->shapes.size();
    HDC layer = st->committed.dc;
    if (st->cachedShapes < 0 || st->cachedShapes > count) {
        BitBlt(layer, 0, 0, w, h, st->background.dc, 0, 0, SRCCOPY);
        st->cachedShapes = 0;
    }
    if (st->cachedShapes < count) {
        Gdiplus::Graphics g(layer);
        set_canvas(g, *st, rc);
        while (st->cachedShapes < count)
            draw_shape(g, st->source, st->shapes[st->cachedShapes++]);
    }

    int x = dirty.left, y = dirty.top, dw = dirty.right - x, dh = dirty.bottom - y;
    if (st->hasDraft || st->selected >= 0) {
        BitBlt(st->preview.dc, x, y, dw, dh, layer, x, y, SRCCOPY);
        layer = st->preview.dc;
        draw_overlay(layer, *st, dirty, count);
    }
    BitBlt(dc, x, y, dw, dh, layer, x, y, SRCCOPY);
    EndPaint(hwnd, &ps);
}

void refresh_toolbar(EditorState* st) {
    st->bar.refresh(GetParent(st->bar.hint), !st->undo.empty(), !st->redo.empty(),
                    !st->shapes.empty(), st->selected >= 0 && st->selected < (int)st->shapes.size());
}

void layout_toolbar(HWND hwnd, EditorState* st, UINT dpi = 0) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    st->bar.layout(hwnd, rc.right, dpi ? dpi : GetDpiForWindow(hwnd));
    st->cachedWidth = 0;
    compute_view(st, hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

bool hit_test_shape(EditorState* st, const Gdiplus::PointF& p, int& idx) {
    for (int i = (int)st->shapes.size() - 1; i >= 0; --i) {
        Gdiplus::RectF b;
        shape_bounds(st->shapes[i], b);
        Gdiplus::RectF hit(b.X - 6.0f / st->scale, b.Y - 6.0f / st->scale,
                           b.Width + 12.0f / st->scale, b.Height + 12.0f / st->scale);
        if (hit.Contains(p)) { idx = i; return true; }
    }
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
            s.color = st->bar.color;
            s.width = st->bar.width;
            s.text = text;
            measure_text(s);
            st->checkpoint(true);
            st->shapes.push_back(std::move(s));
            st->selected = -1;
            refresh_toolbar(st);
        }
    }
    DestroyWindow(edit);
    SetFocus(parent);
    InvalidateRect(parent, nullptr, FALSE);
}

void step_history(EditorState* st, HWND hwnd, bool undo) {
    if (st->dragging || st->moving) return;
    commit_text_edit(st, hwnd);
    auto& from = undo ? st->undo : st->redo;
    auto& to = undo ? st->redo : st->undo;
    if (from.empty()) return;
    to.push_back(std::move(st->shapes));
    st->cachedShapes = -1;
    st->shapes = std::move(from.back());
    from.pop_back();
    st->selected = -1;
    refresh_toolbar(st);
    SetFocus(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void delete_selected(EditorState* st, HWND hwnd) {
    if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
        st->checkpoint();
        st->shapes.erase(st->shapes.begin() + st->selected);
        st->selected = -1;
        refresh_toolbar(st);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

// End capture before releasing the mouse. WM_CAPTURECHANGED can be synchronous.
void commit_drag(EditorState* st, HWND hwnd) {
    if (!st->dragging && !st->moving) return;
    st->dragging = st->moving = false;
    if (GetCapture() == hwnd) ReleaseCapture();
    if (st->hasDraft) {
        auto& d = st->draft;
        RECT dirty = damage_rect(*st, d);
        bool valid = d.pts.size() >= 2;
        if (valid && d.tool != TPen && d.tool != THighlight) {
            float dx = std::fabs(d.pts[1].X - d.pts[0].X);
            float dy = std::fabs(d.pts[1].Y - d.pts[0].Y);
            valid = d.tool == TMosaic ? (dx >= 2 && dy >= 2) : (dx >= 3 || dy >= 3);
        }
        if (valid) {
            st->checkpoint(true);
            st->shapes.push_back(std::move(d));
        }
        st->hasDraft = false;
        InvalidateRect(hwnd, &dirty, FALSE);
    }
    refresh_toolbar(st);
}

void finish_done(EditorState* st, HWND hwnd, bool keep_open = false) {
    commit_drag(st, hwnd);
    if (st->hEdit) commit_text_edit(st, hwnd);
    auto out = std::make_unique<Gdiplus::Bitmap>((INT)st->source->GetWidth(), (INT)st->source->GetHeight(), PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(out.get());
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(st->source, 0, 0, (INT)st->source->GetWidth(), (INT)st->source->GetHeight());
        for (const auto& s : st->shapes) draw_shape(g, st->source, s);
    }
    if (keep_open || st->copy_on_done) {
        if (!copy_image_to_clipboard(hwnd, out.get())) {
            MessageBoxW(hwnd, tr(S::ErrorClipboardBody), tr(S::AppTitle), MB_OK | MB_ICONWARNING);
            return;
        }
        if (keep_open) {
            SetWindowTextW(st->bar.hint, tr(S::BalloonCopiedBody));
            SetTimer(hwnd, 1, 1600, nullptr);
            return;
        }
    }
    st->result = std::move(out);
    st->applied = true;
    st->done = true;
    DestroyWindow(hwnd);
}

WNDPROC g_oldEditProc = nullptr;
LRESULT CALLBACK text_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    HWND parent = GetParent(hwnd);
    auto* st = reinterpret_cast<EditorState*>(GetWindowLongPtrW(parent, GWLP_USERDATA));
    if (st && (msg == WM_IME_STARTCOMPOSITION || msg == WM_IME_ENDCOMPOSITION))
        st->composing = msg == WM_IME_STARTCOMPOSITION;
    if (st && !st->composing && msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) {
            commit_text_edit(st, parent);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            st->hEdit = nullptr;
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
    RECT client{};
    GetClientRect(hwnd, &client);
    mx = std::min(mx, int(client.right) - 300);
    my = std::min(my, int(client.bottom) - 34);
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                mx, my, 300, 30, hwnd, (HMENU)IDC_ED_TEXTEDIT,
                                GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)st->bar.font, TRUE);
    g_oldEditProc = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)text_edit_proc);
    st->composing = false;
    st->hEdit = edit;
    SetFocus(edit);
}

bool on_image(const EditorState& st, int x, int y) {
    return x >= st.originX && y >= st.originY && x < st.originX + st.source->GetWidth() * st.scale &&
           y < st.originY + st.source->GetHeight() * st.scale;
}

void editor_cursor(const EditorState& st, int x, int y) {
    auto cursor = IDC_ARROW;
    if (on_image(st, x, y) && st.bar.tool != TSelect)
        cursor = st.bar.tool == TText ? IDC_IBEAM : IDC_CROSS;
    SetCursor(LoadCursorW(nullptr, cursor));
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
        st->bar.create(hwnd, st->copy_on_done);
        layout_toolbar(hwnd, st);
        refresh_toolbar(st);
        return 0;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {740, 320};
        return 0;
    case WM_DPICHANGED: {
        RECT r = *reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout_toolbar(hwnd, st, HIWORD(wp));
        return 0;
    }
    case WM_SIZE:
        if (st) layout_toolbar(hwnd, st);
        return 0;
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(lp)->code == TTN_GETDISPINFOW) {
            auto* tip = reinterpret_cast<NMTTDISPINFOW*>(lp);
            GetWindowTextW((HWND)tip->hdr.idFrom, tip->szText, _countof(tip->szText));
            return 0;
        }
        break;
    case WM_DRAWITEM:
        if (st) st->bar.draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, RGB(89, 104, 124));
        SetBkColor((HDC)wp, RGB(247, 249, 252));
        SetDCBrushColor((HDC)wp, RGB(247, 249, 252));
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_PAINT:
        if (st) editor_paint(hwnd, st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        if (st && LOWORD(lp) == HTCLIENT && (HWND)wp != st->hEdit) {
            POINT p{};
            if ((HWND)wp == hwnd && GetCursorPos(&p) && ScreenToClient(hwnd, &p))
                editor_cursor(*st, p.x, p.y);
            else
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        if (!st) break;
        int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
        if (st->dragging || st->moving) editor_cursor(*st, mx, my);
        if (st->dragging) {
            Gdiplus::PointF p = to_image(st, mx, my);
            auto& draft = st->draft;
            if (draft.pts.back().Equals(p)) return 0;
            RECT dirty{};
            if (draft.tool == TPen || draft.tool == THighlight) {
                // Only the last joint and the new segment can change.
                auto prev = draft.pts.back();
                float pad = 4 + st->scale * draft.width * (draft.tool == THighlight ? 2.5f : 1.5f);
                float x = st->originX + prev.X * st->scale, y = st->originY + prev.Y * st->scale;
                dirty = {LONG(std::floor(std::min(x, float(mx)) - pad)), LONG(std::floor(std::min(y, float(my)) - pad)),
                         LONG(std::ceil(std::max(x, float(mx)) + pad)), LONG(std::ceil(std::max(y, float(my)) + pad))};
                draft.pts.push_back(p);
            } else {
                RECT old = damage_rect(*st, draft);
                draft.pts[1] = p;
                RECT next = damage_rect(*st, draft);
                UnionRect(&dirty, &old, &next);
            }
            InvalidateRect(hwnd, &dirty, FALSE);
        } else if (st->moving && st->selected >= 0 && st->selected < (int)st->shapes.size()) {
            Gdiplus::PointF p = to_image(st, mx, my);
            float dx = p.X - st->moveLast.X, dy = p.Y - st->moveLast.Y;
            if (dx == 0 && dy == 0) return 0;
            if (!st->moveRecorded) {
                st->checkpoint();
                st->moveRecorded = true;
            }
            auto& shape = st->shapes[st->selected];
            RECT old = damage_rect(*st, shape);
            for (auto& pt : shape.pts) { pt.X += dx; pt.Y += dy; }
            RECT next = damage_rect(*st, shape), dirty{};
            UnionRect(&dirty, &old, &next);
            st->moveLast = p;
            InvalidateRect(hwnd, &dirty, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        SetFocus(hwnd);
        int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
        Gdiplus::PointF p = to_image(st, mx, my);
        if (!on_image(*st, mx, my)) {
            if (st->hEdit) SetFocus(st->hEdit);
            return 0;
        }
        if (st->bar.tool == TSelect) {
            int idx = -1;
            if (hit_test_shape(st, p, idx)) {
                st->selected = idx;
                st->bar.color = st->shapes[idx].color;
                st->bar.width = st->shapes[idx].width;
                st->moving = true;
                st->moveRecorded = false;
                st->moveLast = p;
                SetCapture(hwnd);
            } else {
                st->selected = -1;
            }
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (st->bar.tool == TText) {
            start_text_edit(st, hwnd, mx, my, p);
            return 0;
        }
        st->draft = Shape{};
        st->draft.tool = st->bar.tool;
        st->draft.color = st->bar.color;
        st->draft.width = st->bar.width;
        st->draft.pts = { p, p };
        if (st->bar.tool == TPen || st->bar.tool == THighlight) st->draft.pts = { p };
        st->hasDraft = true;
        st->dragging = true;
        SetCapture(hwnd);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (st && (st->dragging || st->moving)) {
            st->dragging = st->moving = st->hasDraft = false;
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: {
        if (st && (st->dragging || st->moving)) {
            SendMessageW(hwnd, WM_MOUSEMOVE, 0, lp);
            commit_drag(st, hwnd);
        }
        return 0;
    }
    case WM_TIMER:
        if (st && wp == 1) {
            KillTimer(hwnd, 1);
            SetWindowTextW(st->bar.hint, tr(S::EdHint));
        }
        return 0;
    case WM_KEYDOWN: {
        if (!st || st->hEdit) break;
        if (wp == VK_ESCAPE) {
            st->applied = false; st->done = true; DestroyWindow(hwnd);
        } else if (wp == VK_RETURN) {
            finish_done(st, hwnd);
        } else if (wp == 'C' && GetKeyState(VK_CONTROL) < 0 && !(lp & (1L << 30))) {
            finish_done(st, hwnd, true);
        } else if (wp == VK_DELETE) {
            delete_selected(st, hwnd);
        }
        return 0;
    }
    case WM_CHAR: {
        // Also support Ctrl+Z/Ctrl+Y arriving as WM_CHAR.
        if (st && !st->hEdit) {
            if (wp == 0x1A) { step_history(st, hwnd, true); return 0; }
            if (wp == 0x19) { step_history(st, hwnd, false); return 0; }
        }
        break;
    }
    case WM_COMMAND: {
        if (!st) break;
        int id = LOWORD(wp);
        if (id >= IDC_ED_TOOLS && id < IDC_ED_TOOLS + TCount) {
            commit_text_edit(st, hwnd);
            st->bar.tool = (EdTool)(id - IDC_ED_TOOLS);
            st->selected = -1;
            refresh_toolbar(st);
            InvalidateRect(hwnd, nullptr, FALSE);
            SetFocus(hwnd);
            return 0;
        }
        switch (id) {
        case IDC_ED_UNDO: step_history(st, hwnd, true); return 0;
        case IDC_ED_REDO: step_history(st, hwnd, false); return 0;
        case IDC_ED_CLEAR:
            commit_text_edit(st, hwnd);
            if (!st->shapes.empty()) st->checkpoint();
            st->shapes.clear(); st->selected = -1;
            refresh_toolbar(st); InvalidateRect(hwnd, nullptr, FALSE);
            SetFocus(hwnd);
            return 0;
        case IDC_ED_DELSEL:
            delete_selected(st, hwnd);
            SetFocus(hwnd);
            return 0;
        case IDC_ED_OK: finish_done(st, hwnd); return 0;
        case IDC_ED_ORIGINAL:
            if (st->copy_on_done) return 0;
            st->use_original = true;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case IDC_ED_CANCEL:
            st->applied = false; st->done = true; DestroyWindow(hwnd);
            return 0;
        default:
            if (id >= IDC_ED_WIDTH && id < IDC_ED_WIDTH + kWidthCount) {
                st->bar.width = kWidths[id - IDC_ED_WIDTH];
                if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
                    st->checkpoint();
                    auto& shape = st->shapes[st->selected];
                    shape.width = st->bar.width;
                    if (shape.tool == TText) measure_text(shape);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                refresh_toolbar(st);
                SetFocus(st->hEdit ? st->hEdit : hwnd);
                return 0;
            }
            if (id >= IDC_ED_COLORS && id < IDC_ED_COLORS + kColorCount) {
                int ci = id - IDC_ED_COLORS;
                st->bar.color = kPalette[ci];
                if (st->selected >= 0 && st->selected < (int)st->shapes.size()) {
                    st->checkpoint();
                    st->shapes[st->selected].color = st->bar.color;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                refresh_toolbar(st);
                SetFocus(st->hEdit ? st->hEdit : hwnd);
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
            st->done = true;
            if (st->hEdit && IsWindow(st->hEdit)) DestroyWindow(st->hEdit);
            st->hEdit = nullptr;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

std::unique_ptr<Gdiplus::Bitmap> run_editor(Gdiplus::Bitmap* source, HWND owner, bool* out_applied, bool copy_on_done, bool* use_original) {
    if (use_original) *use_original = false;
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
        wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON));
        wc.hIconSm = g_app.hIcon;
        RegisterClassExW(&wc);
        reg = true;
    }

    HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    RECT work = mi.rcWork;
    int workW = work.right - work.left, workH = work.bottom - work.top;
    const UINT dpi = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
    auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
    int winW = std::min(std::max(px(1080), (int)source->GetWidth() + px(120)), (int)(workW * 0.94));
    int winH = std::min(std::max(px(700), (int)source->GetHeight() + px(kToolbarH + 90)), (int)(workH * 0.92));
    int wx = work.left + (workW - winW) / 2, wy = work.top + (workH - winH) / 2;

    EditorState st;
    st.source = source;
    st.copy_on_done = copy_on_done;

    HWND hwnd = CreateWindowExW(0, kEditorClass, tr(copy_on_done ? S::DrawingTitle : S::EditorTitle),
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
        if (msg.message == WM_KEYDOWN && IsChild(hwnd, msg.hwnd) && !st.hEdit) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN || msg.wParam == VK_DELETE ||
                (ctrl && (msg.wParam == 'C' || msg.wParam == 'Z' || msg.wParam == 'Y'))) msg.hwnd = hwnd;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    if (owner && IsWindow(owner)) EnableWindow(owner, TRUE);
    if (out_applied) *out_applied = st.applied;
    if (use_original) *use_original = st.use_original;
    return std::move(st.result);
}
