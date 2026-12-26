#include "region_overlay.h"
#include "capture.h"
#include "recording/recorder.h"
#include "util.h"
#include "i18n.h"
#include <string>

static const wchar_t* kOverlayClass = L"ScreenSnap.RegionOverlay";

struct Layer {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    bool init(HDC target, HBITMAP bmp) {
        bitmap = bmp;
        dc = CreateCompatibleDC(target);
        if (dc && bitmap) old = SelectObject(dc, bitmap);
        return old != nullptr;
    }
    ~Layer() {
        if (old) SelectObject(dc,old);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
};

struct OverlayState {
    Layer bright, dim, preview;
    RECT painted{}, label_box{};
    recording::Options* recording_options = nullptr;
    HWND target = nullptr;
    OverlayMode mode;
    RECT vr{0, 0, 0, 0};
    std::unique_ptr<Gdiplus::Bitmap> frozen;
    bool include_frame = true;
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

static RECT selection(const OverlayState& st) {
    RECT r = st.sel_screen;
    OffsetRect(&r,-st.vr.left,-st.vr.top);
    return r;
}

static std::wstring overlay_label(const OverlayState& st) {
    auto r = st.sel_screen;
    if (st.recording_options) {
        auto options = *st.recording_options;
        options.area = r;
        auto size = options.spec();
        bool zh = i18n_is_zh();
        std::wstring hint = size.gif ? L"GIF   " : L"MP4   ";
        if (IsRectEmpty(&r))
            hint += zh ? L"拖动框选，选区内的窗口都会被录入" : L"Drag to record all windows in the area";
        else {
            hint += std::to_wstring(size.width) + L" × " + std::to_wstring(size.height) +
                    L"   " + std::to_wstring(size.fps) + L" fps";
            if (size.fps > 30 || size.width * size.height > 1920 * 1080)
                hint += zh ? L"（高负载）" : L" (high load)";
        }
        hint += options.config.cursor ? (zh ? L"   C 隐藏指针" : L"   C Hide pointer") :
                                        (zh ? L"   C 录制指针" : L"   C Show pointer");
        if (options.config.countdown)
            hint += zh ? L"   松开后倒计时" : L"   Release for countdown";
        else
            hint += zh ? L"   松开即录制" : L"   Release to record";
        return hint + (zh ? L"   Esc 取消" : L"   Esc Cancel");
    }
    if (!IsRectEmpty(&r))
        return std::to_wstring(r.right-r.left) + L" × " + std::to_wstring(r.bottom-r.top) + L"  (" +
               std::to_wstring(r.left) + L", " + std::to_wstring(r.top) + L")";
    if (st.mode == OverlayMode::PickWindow)
        return i18n_is_zh() ? L"点击窗口进行截图，右键/Esc 取消" : L"Click a window to capture, Right-click/Esc to cancel";
    return i18n_is_zh() ? L"拖拽选择区域，Esc 取消" : L"Drag to select region, Esc to cancel";
}

static RECT label_box(const OverlayState& st, const std::wstring& text) {
    SIZE size{};
    GetTextExtentPoint32W(st.preview.dc,text.c_str(),(int)text.size(),&size);
    LONG w = size.cx+18, h = size.cy+10;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(st.cur,MONITOR_DEFAULTTONEAREST),&mi);
    auto b = mi.rcMonitor;
    OffsetRect(&b,-st.vr.left,-st.vr.top);
    auto r = selection(st);
    LONG x = st.cur.x-st.vr.left+16, y = st.cur.y-st.vr.top+20;
    if (!IsRectEmpty(&r)) {
        x = r.left;
        y = r.bottom+8;
        if (y+h > b.bottom-4) y = r.top-h-8;
    }
    x = std::max(b.left+2,std::min(x,b.right-w-4));
    y = std::max(b.top+2,std::min(y,b.bottom-h-4));
    return {x,y,x+w,y+h};
}

static RECT content_bounds(const OverlayState& st) {
    auto r = selection(st);
    if (IsRectEmpty(&r)) {
        LONG x = st.cur.x-st.vr.left, y = st.cur.y-st.vr.top;
        return {x-16,y-16,x+17,y+17};
    }
    InflateRect(&r,2,2);
    return r;
}

static void update_overlay(HWND hwnd, OverlayState& st) {
    auto next = content_bounds(st);
    auto label = label_box(st,overlay_label(st));
    for (auto& r : {st.painted,next,st.label_box,label}) InvalidateRect(hwnd,&r,FALSE);
}

static bool init_layers(HWND hwnd, OverlayState& st) {
    auto screen = GetDC(hwnd);
    int w = st.vr.right-st.vr.left, h = st.vr.bottom-st.vr.top;
    bool ok = st.bright.init(screen,bitmap_to_hbitmap(st.frozen.get(),RGB(255,255,255))) &&
              st.dim.init(screen,CreateCompatibleBitmap(screen,w,h)) &&
              st.preview.init(screen,CreateCompatibleBitmap(screen,w,h));
    ReleaseDC(hwnd,screen);
    if (!ok) return false;
    PatBlt(st.dim.dc,0,0,w,h,BLACKNESS);
    BLENDFUNCTION blend{AC_SRC_OVER,0,155,0};
    SelectObject(st.preview.dc,GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(st.preview.dc,TRANSPARENT);
    SetTextColor(st.preview.dc,RGB(255,255,255));
    return !!AlphaBlend(st.dim.dc,0,0,w,h,st.bright.dc,0,0,w,h,blend);
}

static void paint_overlay(HWND hwnd, OverlayState* st) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd,&ps);
    RECT dirty = ps.rcPaint, r = selection(*st), hit{};
    HDC mem = st->preview.dc;
    if (!mem || IsRectEmpty(&dirty)) { EndPaint(hwnd,&ps); return; }
    auto copy = [](HDC dst, HDC src, const RECT& a) {
        BitBlt(dst,a.left,a.top,a.right-a.left,a.bottom-a.top,src,a.left,a.top,SRCCOPY);
    };
    copy(mem,st->dim.dc,dirty);
    if (!IsRectEmpty(&r)) {
        if (IntersectRect(&hit,&dirty,&r)) copy(mem,st->bright.dc,hit);
        SetDCBrushColor(mem,RGB(255,70,90));
        FrameRect(mem,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        InflateRect(&r,1,1);
        FrameRect(mem,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    } else if (st->mode == OverlayMode::Region) {
        LONG x = st->cur.x-st->vr.left, y = st->cur.y-st->vr.top;
        RECT horizontal{x-14,y,x+15,y+1}, vertical{x,y-14,x+1,y+15};
        FillRect(mem,&horizontal,(HBRUSH)GetStockObject(WHITE_BRUSH));
        FillRect(mem,&vertical,(HBRUSH)GetStockObject(WHITE_BRUSH));
    }
    auto text = overlay_label(*st);
    st->label_box = label_box(*st,text);
    st->painted = content_bounds(*st);
    SetDCBrushColor(mem,RGB(25,25,25));
    FillRect(mem,&st->label_box,(HBRUSH)GetStockObject(DC_BRUSH));
    DrawTextW(mem,text.c_str(),-1,&st->label_box,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    copy(hdc,mem,dirty);
    EndPaint(hwnd,&ps);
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
                st->sel_screen = window_under_point(st->cur, hwnd, st->include_frame, &st->target);
            }
        } else if (st->dragging) {
            st->sel_screen = normalize_points(st->start, st->cur);
        }
        update_overlay(hwnd,*st);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        POINT pt{ (short)LOWORD(lp) + st->vr.left, (short)HIWORD(lp) + st->vr.top };
        st->cur = pt;
        SetFocus(hwnd);
        if (st->mode == OverlayMode::PickWindow) {
            RECT r = window_under_point(pt, hwnd, st->include_frame, &st->target);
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
        update_overlay(hwnd,*st);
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
    case WM_DISPLAYCHANGE:
    case WM_RBUTTONDOWN:
        if (st) { st->accepted = false; st->done = true; DestroyWindow(hwnd); }
        return 0;
    case WM_KEYDOWN:
        if (!st) break;
        if (wp == 'C' && st->recording_options && !(lp & (1L << 30))) {
            auto& cursor = st->recording_options->config.cursor;
            cursor = !cursor;
            update_overlay(hwnd, *st);
        } else if (wp == VK_ESCAPE) {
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

std::unique_ptr<Gdiplus::Bitmap> run_region_overlay(OverlayMode mode, RECT* out_screen_rect, bool include_frame) {
    RECT vr = virtual_screen_rect();
    return select_from_snapshot(mode, out_screen_rect, include_frame, vr, capture_screen_rect(vr));
}

static std::unique_ptr<Gdiplus::Bitmap> select_snapshot(
    OverlayMode mode, RECT* out_screen_rect, bool include_frame,
    const RECT& vr, std::unique_ptr<Gdiplus::Bitmap> frozen, recording::Options* recording_options) {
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
    st.recording_options = recording_options;
    st.include_frame = include_frame;
    st.vr = vr;
    st.frozen = std::move(frozen);
    GetCursorPos(&st.cur);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kOverlayClass, L"ScreenSnap Overlay", WS_POPUP,
        vr.left, vr.top, vr.right - vr.left, vr.bottom - vr.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd) return nullptr;
    if (!init_layers(hwnd,st)) { DestroyWindow(hwnd); return nullptr; }
    if (recording_options) st.frozen.reset();

    if (mode == OverlayMode::PickWindow) st.sel_screen = window_under_point(st.cur, hwnd, include_frame, &st.target);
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
    if (mode == OverlayMode::PickWindow) return capture_window(st.target,include_frame);
    RECT sel{};
    if (!IntersectRect(&sel, &st.sel_screen, &vr)) return nullptr;
    int w = sel.right - sel.left, h = sel.bottom - sel.top;
    if (w < 1 || h < 1) return nullptr;
    if (out_screen_rect) *out_screen_rect = sel;
    if (recording_options) return nullptr;

    std::unique_ptr<Gdiplus::Bitmap> out(st.frozen->Clone((int)(sel.left - vr.left),
        (int)(sel.top - vr.top), w, h, PixelFormat32bppARGB));
    if (!out || out->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return out;
}

bool select_recording_area(recording::Options& options) {
    auto vr = virtual_screen_rect();
    return select_recording_from_snapshot(options, vr, capture_screen_rect(vr));
}

bool select_recording_from_snapshot(recording::Options& options, const RECT& vr,
                                    std::unique_ptr<Gdiplus::Bitmap> frozen) {
    options.area = {};
    select_snapshot(OverlayMode::Region, &options.area, true, vr, std::move(frozen), &options);
    return !IsRectEmpty(&options.area);
}

std::unique_ptr<Gdiplus::Bitmap> select_from_snapshot(
    OverlayMode mode, RECT* out_screen_rect, bool include_frame,
    const RECT& vr, std::unique_ptr<Gdiplus::Bitmap> frozen) {
    return select_snapshot(mode, out_screen_rect, include_frame, vr, std::move(frozen), nullptr);
}
