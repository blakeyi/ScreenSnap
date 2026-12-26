#include "capture.h"
#include "util.h"
#include "i18n.h"
#include <dwmapi.h>
#include <cstdint>
#include <algorithm>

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
        DISPLAY_DEVICEW device{};
        device.cb = sizeof(device);
        for (DWORD i = 0; EnumDisplayDevicesW(mi.szDevice,i,&device,EDD_GET_DEVICE_INTERFACE_NAME); ++i) {
            if ((device.StateFlags & DISPLAY_DEVICE_ACTIVE) && device.DeviceID[0]) {
                m.device_id = device.DeviceID;
                break;
            }
        }
        list->push_back(m);
    }
    return TRUE;
}

int monitor_index(const std::vector<MonitorInfo>& monitors, const std::wstring& id) {
    if (id.empty()) return -1;
    int found = -1;
    for (int i=0; i<(int)monitors.size(); ++i) {
        if (_wcsicmp(monitors[i].device_id.c_str(),id.c_str())) continue;
        if (found >= 0) return -1;
        found = i;
    }
    return found;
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

    if (!hdcMem) { ReleaseDC(nullptr, hdcScreen); return nullptr; }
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
    BOOL copied = old && BitBlt(hdcMem, 0, 0, w, h, hdcScreen, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();

    auto result = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    Gdiplus::BitmapData bd{};
    Gdiplus::Rect r(0, 0, w, h);
    if (copied && result->LockBits(&r, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int row = 0; row < h; ++row) {
            const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(static_cast<BYTE*>(bits) + (size_t)row * (w * 4));
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(static_cast<BYTE*>(bd.Scan0) + (size_t)row * bd.Stride);
            for (int col = 0; col < w; ++col) {
                dstRow[col] = srcRow[col] | 0xFF000000u;
            }
        }
        copied = result->UnlockBits(&bd) == Gdiplus::Ok;
    } else copied = FALSE;

    SelectObject(hdcMem, old);
    DeleteObject(hbmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
    if (!copied || result->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return result;
}

static std::unique_ptr<Gdiplus::Bitmap> capture_window_printwindow(HWND hwnd, const RECT& rc, const RECT& crop) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return nullptr;
    if (IsHungAppWindow(hwnd)) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    auto dc = CreateCompatibleDC(nullptr);
    if (!dc) return nullptr;
    void* bits = nullptr;
    auto dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto old = dib ? SelectObject(dc, dib) : nullptr;
    std::unique_ptr<Gdiplus::Bitmap> result;
    if (old && bits) {
        auto pixels = static_cast<uint32_t*>(bits);
        const size_t size = size_t(w) * h;
        // Some composited windows return an empty surface even on success.
        // Try the target's own paint handler before offering a visible-area fallback.
        for (int attempt = 0; attempt < 2; ++attempt) {
            std::fill_n(pixels, size, 0x010203);
            bool ok = attempt == 0 ? !!PrintWindow(hwnd, dc, PW_RENDERFULLCONTENT) :
                !!SendMessageTimeoutW(hwnd, WM_PRINT, (WPARAM)dc,
                    PRF_CLIENT | PRF_NONCLIENT | PRF_CHILDREN | PRF_ERASEBKGND,
                    SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, nullptr);
            GdiFlush();
            int x = crop.left - rc.left, y = crop.top - rc.top;
            int cw = crop.right - crop.left, ch = crop.bottom - crop.top;
            bool painted = false;
            for (int i = y; ok && !painted && i < y + ch; ++i) {
                auto row = pixels + size_t(i) * w + x;
                painted = std::any_of(row, row + cw, [](uint32_t p) {
                    auto rgb = p & 0xffffff;
                    return rgb && rgb != 0x010203;
                });
            }
            if (!painted) continue;
            Gdiplus::Bitmap view(w, h, w * 4, PixelFormat32bppRGB, (BYTE*)bits);
            result.reset(view.Clone(x, y, cw, ch, PixelFormat32bppARGB));
            if (result && result->GetLastStatus() != Gdiplus::Ok) result.reset();
            break;
        }
        SelectObject(dc, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(dc);
    return result;
}

static RECT capture_bounds(HWND hwnd, bool include_frame) {
    if (include_frame) return window_frame_rect(hwnd);
    RECT rc{};
    if (GetClientRect(hwnd, &rc)) MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&rc), 2);
    return rc;
}

std::unique_ptr<Gdiplus::Bitmap> capture_window(HWND hwnd, bool include_frame) {
    if (!hwnd || !IsWindow(hwnd)) return nullptr;
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        Sleep(150);
    }
    RECT rc = capture_bounds(hwnd, include_frame);
    if (rc.right - rc.left < 4 || rc.bottom - rc.top < 4) return nullptr;
    RECT full{}, visible{}, clipped{};
    if (GetWindowRect(hwnd,&full) && IntersectRect(&clipped,&full,&rc) && EqualRect(&clipped,&rc)) {
        auto p = capture_window_printwindow(hwnd, full, rc);
        if (p) return p;
    }
    auto vr = virtual_screen_rect();
    if (!IsWindow(hwnd) || !IntersectRect(&visible,&vr,&rc)) return nullptr;
    if (MessageBoxW(nullptr,tr(S::VisibleFallback),tr(S::AppTitle),
        MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING|MB_SETFOREGROUND) != IDYES) return nullptr;
    DwmFlush();
    RECT current = capture_bounds(hwnd, include_frame);
    if (!IsWindow(hwnd) || !EqualRect(&current, &rc)) return nullptr;
    return capture_screen_rect(visible);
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

static bool is_capture_candidate(HWND hwnd) {
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || is_own_process_window(hwnd) ||
        is_cloaked(hwnd) || hwnd == GetShellWindow()) return false;
    wchar_t name[64]{};
    GetClassNameW(hwnd, name, _countof(name));
    return wcscmp(name, L"Shell_TrayWnd") && wcscmp(name, L"Shell_SecondaryTrayWnd") &&
           wcscmp(name, L"WorkerW") && wcscmp(name, L"Progman");
}

HWND foreground_capture_window() {
    HWND fg = GetForegroundWindow();
    if (fg && is_capture_candidate(fg)) return fg;
    // A tray menu or the capture button may have taken focus from the target.
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (GetWindowLongW(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) continue;
        if (is_capture_candidate(w)) return w;
    }
    return nullptr;
}

struct EnumWinCtx {
    POINT pt;
    HWND exclude;
    HWND found;
};

static BOOL CALLBACK enum_window_proc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lp);
    if (hwnd == ctx->exclude || !is_capture_candidate(hwnd)) return TRUE;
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

RECT window_under_point(POINT screen_pt, HWND exclude_hwnd, bool include_frame, HWND* target) {
    EnumWinCtx ctx{ screen_pt, exclude_hwnd, nullptr };
    EnumWindows(enum_window_proc, reinterpret_cast<LPARAM>(&ctx));
    if (target) *target = ctx.found;
    if (ctx.found) return capture_bounds(ctx.found, include_frame);
    return {0, 0, 0, 0};
}
