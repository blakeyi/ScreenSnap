#include "region_overlay.h"
#include "capture.h"
#include "util.h"
#include "i18n.h"
#include <string>

static const wchar_t* kOverlayClass = L"ScreenSnap.RegionOverlay";

struct OverlayState {
    OverlayMode mode;
    RECT vr{0, 0, 0, 0};
    std::unique_ptr<Gdiplus::Bitmap> frozen;
    bool dragging = false;
    bool done = false;
    bool accepted = false;
    POINT start{0, 0};
    POINT cur{0, 0};
    RECT sel_screen{0, 0, 0, 0};
};

static RECT normalize_points(POINT a, POINT b) {
    RECT r{ a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y,
            a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y };
    return r;
}

static void paint_overlay(HWND hwnd, OverlayState* st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT crc{};
    GetClientRect(hwnd, &crc);
    int w = crc.right, h = crc.bottom;
    if (w <= 0 || h <= 0) { EndPaint(hwnd, &ps); return; }

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, hb);

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        if (st->frozen) g.DrawImage(st->frozen.get(), 0, 0);
        Gdiplus::SolidBrush dimBrush(Gdiplus::Color(100, 0, 0, 0));
        g.FillRectangle(&dimBrush, 0, 0, w, h);

        RECT selClient{0, 0, 0, 0};
        if (st->sel_screen.right > st->sel_screen.left && st->sel_screen.bottom > st->sel_screen.top) {
            selClient = { st->sel_screen.left - st->vr.left, st->sel_screen.top - st->vr.top,
                          st->sel_screen.right - st->vr.left, st->sel_screen.bottom - st->vr.top };
            // Bright undimmed preview inside selection.
            g.SetClip(Gdiplus::Rect(selClient.left, selClient.top,
                                   selClient.right - selClient.left, selClient.bottom - selClient.top));
            if (st->frozen) g.DrawImage(st->frozen.get(), 0, 0);
            g.ResetClip();

            Gdiplus::Pen border(Gdiplus::Color(255, 255, 70, 90), 2.0f);
            g.DrawRectangle(&border, (float)selClient.left, (float)selClient.top,
                            (float)(selClient.right - selClient.left), (float)(selClient.bottom - selClient.top));
        } else if (st->mode == OverlayMode::Region) {
            // Subtle crosshair around cursor while not dragging.
            Gdiplus::Pen cross(Gdiplus::Color(120, 255, 255, 255), 1.0f);
            float cx = (float)st->cur.x - (float)st->vr.left, cy = (float)st->cur.y - (float)st->vr.top;
            g.DrawLine(&cross, cx - 14.0f, cy, cx + 14.0f, cy);
            g.DrawLine(&cross, cx, cy - 14.0f, cx, cy + 14.0f);
        }

        // Size / position label.
        std::wstring label;
        if (selClient.right > selClient.left && selClient.bottom > selClient.top) {
            label = std::to_wstring(selClient.right - selClient.left) + L" × " +
                    std::to_wstring(selClient.bottom - selClient.top) + L"  (" +
                    std::to_wstring(st->sel_screen.left) + L", " + std::to_wstring(st->sel_screen.top) + L")";
        } else if (st->mode == OverlayMode::PickWindow) {
            label = i18n_is_zh() ? L"点击窗口进行截图，右键/Esc 取消" : L"Click a window to capture, Right-click/Esc to cancel";
        } else {
            label = i18n_is_zh() ? L"拖拽选择区域，Esc 取消" : L"Drag to select region, Esc to cancel";
        }

        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font font(&ff, 10, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
        Gdiplus::RectF layoutBox(0, 0, 2000, 200);
        Gdiplus::RectF textBounds;
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentNear);
        sf.SetLineAlignment(Gdiplus::StringAlignmentNear);
        g.MeasureString(label.c_str(), -1, &font, layoutBox, &sf, &textBounds);

        float bw = textBounds.Width + 16;
        float bh = textBounds.Height + 8;
        float bx = st->cur.x + 16, by = st->cur.y + 20;
        if (selClient.right > selClient.left) {
            bx = (float)selClient.left;
            by = (float)selClient.bottom + 8;
            if (by + bh > h - 4) by = (float)selClient.top - bh - 8;
        } else {
            if (bx + bw > w - 4) bx = w - bw - 4;
            if (by + bh > h - 4) by = h - bh - 4;
        }
        if (bx < 2) bx = 2;
        if (by < 2) by = 2;
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(220, 25, 25, 25));
        Gdiplus::SolidBrush fgBrush(Gdiplus::Color(255, 255, 255, 255));
        g.FillRectangle(&bgBrush, (int)bx, (int)by, (int)bw, (int)bh);
        Gdiplus::PointF origin(bx + 8, by + 4);
        g.DrawString(label.c_str(), -1, &font, origin, &sf, &fgBrush);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<OverlayState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_CREATE:
        SetCursor(LoadCursor(nullptr, IDC_CROSS));
        return 0;
    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, IDC_CROSS));
        return TRUE;
    case WM_PAINT:
        paint_overlay(hwnd, st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        if (!st) break;
        st->cur.x = (short)LOWORD(lp) + st->vr.left;
        st->cur.y = (short)HIWORD(lp) + st->vr.top;
        if (st->mode == OverlayMode::PickWindow) {
            if (!st->dragging) {
                st->sel_screen = window_under_point({ st->cur.x, st->cur.y }, hwnd);
            }
        } else if (st->dragging) {
            st->sel_screen = normalize_points(st->start, st->cur);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        POINT pt{ (short)LOWORD(lp) + st->vr.left, (short)HIWORD(lp) + st->vr.top };
        st->cur = pt;
        SetFocus(hwnd);
        if (st->mode == OverlayMode::PickWindow) {
            RECT r = window_under_point(pt, hwnd);
            if (r.right - r.left >= 4 && r.bottom - r.top >= 4) {
                st->sel_screen = r;
                st->accepted = true;
            }
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        st->dragging = true;
        st->start = pt;
        st->sel_screen = { pt.x, pt.y, pt.x, pt.y };
        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (!st) break;
        if (st->dragging) {
            st->dragging = false;
            ReleaseCapture();
            POINT pt{ (short)LOWORD(lp) + st->vr.left, (short)HIWORD(lp) + st->vr.top };
            st->cur = pt;
            st->sel_screen = normalize_points(st->start, pt);
            if (st->sel_screen.right - st->sel_screen.left >= 3 &&
                st->sel_screen.bottom - st->sel_screen.top >= 3) {
                st->accepted = true;
            }
            st->done = true;
            DestroyWindow(hwnd);
        }
        return 0;
    }
    case WM_RBUTTONDOWN:
        if (st) { st->accepted = false; st->done = true; DestroyWindow(hwnd); }
        return 0;
    case WM_KEYDOWN:
        if (!st) break;
        if (wp == VK_ESCAPE) {
            st->accepted = false; st->done = true; DestroyWindow(hwnd);
        } else if (wp == VK_RETURN) {
            if (st->sel_screen.right - st->sel_screen.left >= 3 &&
                st->sel_screen.bottom - st->sel_screen.top >= 3) st->accepted = true;
            st->done = true;
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_DESTROY:
        if (st) st->done = true;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::unique_ptr<Gdiplus::Bitmap> run_region_overlay(OverlayMode mode, RECT* out_screen_rect) {
    RECT vr = virtual_screen_rect();
    auto frozen = capture_screen_rect(vr);
    if (!frozen) return nullptr;

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = overlay_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
        wc.lpszClassName = kOverlayClass;
        if (!RegisterClassExW(&wc)) return nullptr;
        registered = true;
    }

    OverlayState st;
    st.mode = mode;
    st.vr = vr;
    st.frozen = std::move(frozen);
    st.cur.x = GetSystemMetrics(SM_CXSCREEN) / 2;
    st.cur.y = GetSystemMetrics(SM_CYSCREEN) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kOverlayClass, L"ScreenSnap Overlay", WS_POPUP,
        vr.left, vr.top, vr.right - vr.left, vr.bottom - vr.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd) return nullptr;

    // Remove WS_EX_NOACTIVATE so keyboard Esc/Enter reach the overlay reliably.
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    SetWindowLongW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_NOACTIVATE);

    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    SetFocus(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);

    MSG msg{};
    while (!st.done) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) {
            if (r == 0) PostQuitMessage((int)msg.wParam);
            st.accepted = false;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    ReleaseCapture();

    if (!st.accepted) return nullptr;
    RECT sel = st.sel_screen;
    int w = sel.right - sel.left, h = sel.bottom - sel.top;
    if (w < 1 || h < 1) return nullptr;
    if (out_screen_rect) *out_screen_rect = sel;

    auto out = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(out.get());
        g.DrawImage(st.frozen.get(), Gdiplus::RectF(0, 0, (float)w, (float)h),
                    (float)(sel.left - vr.left), (float)(sel.top - vr.top),
                    (float)w, (float)h, Gdiplus::UnitPixel);
    }
    if (out->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return out;
}
