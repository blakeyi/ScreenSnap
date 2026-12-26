#include "pin.h"
#include "i18n.h"
#include <memory>

static const wchar_t* kPinClass = L"ScreenSnap.Pin";

struct PinState {
    std::unique_ptr<Gdiplus::Bitmap> bmp;
    float scale = 1.0f;
    bool dragging = false;
    POINT dragOffset{0, 0};
    DWORD created_tick = 0;
};

static void pin_paint(HWND hwnd, PinState* st) {
    if (!st || !st->bmp) return;
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Gdiplus::Graphics g(mem);
        g.Clear(Gdiplus::Color(255, 255, 255));
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(st->bmp.get(), 0, 0, w, h);
        Gdiplus::Pen border(Gdiplus::Color(255, 80, 80, 80), 2);
        g.DrawRectangle(&border, 0, 0, w - 1, h - 1);

        bool showHint = (GetTickCount() - st->created_tick) < 3500;
        if (showHint || st->dragging) {
            std::wstring hint = tr(S::PinHint);
            Gdiplus::FontFamily ff(L"Segoe UI");
            Gdiplus::Font font(&ff, 9, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::RectF layout(0, 0, 2000, 200);
            Gdiplus::RectF tb;
            Gdiplus::StringFormat sf;
            g.MeasureString(hint.c_str(), -1, &font, layout, &sf, &tb);
            Gdiplus::SolidBrush bg(Gdiplus::Color(190, 20, 20, 20));
            Gdiplus::SolidBrush fg(Gdiplus::Color(255, 255, 255, 255));
            g.FillRectangle(&bg, 6, 6, (int)tb.Width + 12, (int)tb.Height + 6);
            g.DrawString(hint.c_str(), -1, &font, Gdiplus::PointF(12, 9), &sf, &fg);
        }
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK pin_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PinState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_TIMER:
        KillTimer(hwnd, 1);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_PAINT:
        pin_paint(hwnd, st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
        if (st) {
            SetCapture(hwnd);
            SetForegroundWindow(hwnd);
            st->dragging = true;
            st->dragOffset = { (short)LOWORD(lp), (short)HIWORD(lp) };
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (st && st->dragging) {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            ClientToScreen(hwnd, &pt);
            SetWindowPos(hwnd, HWND_TOPMOST, pt.x - st->dragOffset.x, pt.y - st->dragOffset.y, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (st) { st->dragging = false; ReleaseCapture(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDBLCLK:
        DestroyWindow(hwnd);
        return 0;
    case WM_RBUTTONDOWN:
        DestroyWindow(hwnd);
        return 0;
    case WM_MOUSEWHEEL: {
        if (!st) break;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        st->scale *= (delta > 0) ? 1.12f : (1.0f / 1.12f);
        if (st->scale < 0.1f) st->scale = 0.1f;
        if (st->scale > 5.0f) st->scale = 5.0f;
        RECT rc{};
        GetWindowRect(hwnd, &rc);
        int nw = (int)(st->bmp->GetWidth() * st->scale);
        int nh = (int)(st->bmp->GetHeight() * st->scale);
        int cx = (rc.left + rc.right) / 2, cy = (rc.top + rc.bottom) / 2;
        SetWindowPos(hwnd, HWND_TOPMOST, cx - nw / 2, cy - nh / 2, nw, nh, SWP_NOACTIVATE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;
    case WM_NCDESTROY:
        if (st) {
            delete st;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ensure_pin_class() {
    static bool reg = false;
    if (reg) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = pin_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kPinClass;
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);
    reg = true;
}

void create_pin_window(Gdiplus::Bitmap* src, int index) {
    if (!src) return;
    ensure_pin_class();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    float maxW = (work.right - work.left) * 0.45f;
    float maxH = (work.bottom - work.top) * 0.45f;
    float s = 1.0f;
    if (src->GetWidth() > maxW) s = maxW / (float)src->GetWidth();
    if (src->GetHeight() > maxH) {
        float sh = maxH / (float)src->GetHeight();
        if (sh < s) s = sh;
    }
    auto* st = new PinState();
    st->bmp = std::make_unique<Gdiplus::Bitmap>((INT)src->GetWidth(), (INT)src->GetHeight(), PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(st->bmp.get());
        g.DrawImage(src, 0, 0, (INT)src->GetWidth(), (INT)src->GetHeight());
    }
    st->scale = s;
    st->created_tick = GetTickCount();
    int w = (int)(src->GetWidth() * s), h = (int)(src->GetHeight() * s);
    int off = (index % 6) * 28;
    int x = work.left + 120 + off, y = work.top + 90 + off;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kPinClass, L"ScreenSnap Pin",
                                WS_POPUP, x, y, w, h, nullptr, nullptr,
                                GetModuleHandleW(nullptr), st);
    if (hwnd) {
        SetTimer(hwnd, 1, 3500, nullptr);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
    } else {
        delete st;
    }
}

static BOOL CALLBACK close_pin_enum(HWND hwnd, LPARAM) {
    wchar_t cls[128] = {0};
    GetClassNameW(hwnd, cls, 128);
    if (wcscmp(cls, kPinClass) == 0) DestroyWindow(hwnd);
    return TRUE;
}

void close_all_pins() {
    EnumWindows(close_pin_enum, 0);
}
