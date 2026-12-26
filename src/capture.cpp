#include "capture.h"
#include "util.h"
#include <dwmapi.h>
#include <cstdint>

static BOOL CALLBACK monitor_cb(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hmon, &mi)) {
        MonitorInfo m;
        m.handle = hmon;
        m.rect = mi.rcMonitor;
        m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        m.device_name = mi.szDevice;
        list->push_back(m);
    }
    return TRUE;
}

RECT virtual_screen_rect() {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return { x, y, x + w, y + h };
}

std::vector<MonitorInfo> enum_monitors() {
    std::vector<MonitorInfo> list;
    EnumDisplayMonitors(nullptr, nullptr, monitor_cb, reinterpret_cast<LPARAM>(&list));
    return list;
}

std::unique_ptr<Gdiplus::Bitmap> capture_screen_rect(const RECT& rc) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return nullptr;

    HDC hdcScreen = GetDC(nullptr);
    if (!hdcScreen) return nullptr;
    HDC hdcMem = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmp || !bits) {
        if (hbmp) DeleteObject(hbmp);
        DeleteDC(hdcMem);
        ReleaseDC(nullptr, hdcScreen);
        return nullptr;
    }
    HGDIOBJ old = SelectObject(hdcMem, hbmp);
    BitBlt(hdcMem, 0, 0, w, h, hdcScreen, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();

    auto result = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    Gdiplus::BitmapData bd{};
    Gdiplus::Rect r(0, 0, w, h);
    if (result->LockBits(&r, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int row = 0; row < h; ++row) {
            const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(static_cast<BYTE*>(bits) + (size_t)row * (w * 4));
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(static_cast<BYTE*>(bd.Scan0) + (size_t)row * bd.Stride);
            for (int col = 0; col < w; ++col) {
                dstRow[col] = srcRow[col] | 0xFF000000u;
            }
        }
        result->UnlockBits(&bd);
    }

    SelectObject(hdcMem, old);
    DeleteObject(hbmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
    if (result->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return result;
}

static std::unique_ptr<Gdiplus::Bitmap> capture_window_printwindow(HWND hwnd, const RECT& rc) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return nullptr;
    auto bmp = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(bmp.get());
        g.Clear(Gdiplus::Color(255, 255, 255, 255));
        HDC hdc = g.GetHDC();
        BOOL ok = PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT);
        g.ReleaseHDC(hdc);
        if (!ok) return nullptr;
    }
    return bmp;
}

std::unique_ptr<Gdiplus::Bitmap> capture_window(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return nullptr;
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        Sleep(150);
    }
    RECT rc = window_frame_rect(hwnd);
    if (rc.right - rc.left < 4 || rc.bottom - rc.top < 4) return nullptr;
    // If window is partly outside virtual screen, PrintWindow captures its full client content.
    RECT vr = virtual_screen_rect();
    if (rc.left < vr.left || rc.top < vr.top || rc.right > vr.right || rc.bottom > vr.bottom) {
        auto p = capture_window_printwindow(hwnd, rc);
        if (p) return p;
    }
    return capture_screen_rect(rc);
}

static bool is_own_process_window(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

static bool is_cloaked(HWND hwnd) {
    BOOL cloaked = FALSE;
    if (DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)) == S_OK) return cloaked != FALSE;
    return false;
}

HWND foreground_capture_window() {
    HWND fg = GetForegroundWindow();
    if (fg && !is_own_process_window(fg) && IsWindowVisible(fg)) return fg;
    return nullptr;
}

struct EnumWinCtx {
    POINT pt;
    HWND exclude;
    HWND found;
};

static BOOL CALLBACK enum_window_proc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lp);
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || hwnd == ctx->exclude) return TRUE;
    if (is_own_process_window(hwnd) || is_cloaked(hwnd)) return TRUE;
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return TRUE;
    if (GetWindowLongW(hwnd, GWL_STYLE) & WS_CHILD) return TRUE;
    // Skip tiny invisible shell helper windows.
    RECT rc = window_frame_rect(hwnd);
    if (rc.right - rc.left < 20 || rc.bottom - rc.top < 20) return TRUE;
    if (PtInRect(&rc, ctx->pt)) {
        ctx->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

RECT window_under_point(POINT screen_pt, HWND exclude_hwnd) {
    EnumWinCtx ctx{ screen_pt, exclude_hwnd, nullptr };
    EnumWindows(enum_window_proc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.found) return window_frame_rect(ctx.found);
    return {0, 0, 0, 0};
}
