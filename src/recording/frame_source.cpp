#include "frame_source.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstring>

namespace recording {
using Microsoft::WRL::ComPtr;

void draw_pointer(HDC dc, const RECT& area, POINT position, HCURSOR cursor, bool enabled) {
    ICONINFO icon{};
    if (!enabled || !cursor || !GetIconInfo(cursor, &icon))
        return;
    DrawIconEx(dc, position.x - area.left - int(icon.xHotspot), position.y - area.top - int(icon.yHotspot), cursor,
               0, 0, 0, nullptr, DI_NORMAL);
    if (icon.hbmColor)
        DeleteObject(icon.hbmColor);
    if (icon.hbmMask)
        DeleteObject(icon.hbmMask);
}

namespace {
struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    void* pixels = nullptr;
    bool create(int w, int h) {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!dc || !bitmap || !pixels)
            return false;
        previous = SelectObject(dc, bitmap);
        return previous != nullptr;
    }
    ~Surface() {
        if (previous)
            SelectObject(dc, previous);
        if (bitmap)
            DeleteObject(bitmap);
        if (dc)
            DeleteDC(dc);
    }
};

class Desktop final : public FrameSource {
    RECT area;
    VideoSpec spec;
    bool cursor;
    int w, h;
    Surface raw, scaled;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> duplicate;
    ComPtr<ID3D11Texture2D> staging;
    D3D11_BOX box{};
    bool separate = false, received = false;

    bool init_dxgi(HMONITOR monitor) {
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return false;
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(i, &adapter)))
                break;
            for (UINT j = 0;; ++j) {
                ComPtr<IDXGIOutput> output;
                if (FAILED(adapter->EnumOutputs(j, &output)))
                    break;
                DXGI_OUTPUT_DESC d{};
                if (FAILED(output->GetDesc(&d)) || d.Monitor != monitor)
                    continue;
                // Desktop duplication exposes unrotated surfaces. Use the physical GDI view for portrait.
                if (d.Rotation != DXGI_MODE_ROTATION_IDENTITY)
                    return false;
                UINT x = area.left - d.DesktopCoordinates.left, y = area.top - d.DesktopCoordinates.top;
                box = {x, y, 0, x + UINT(w), y + UINT(h), 1};
                if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                                             D3D11_SDK_VERSION, &device, nullptr, &context)))
                    return false;
                ComPtr<IDXGIOutput1> out;
                if (FAILED(output.As(&out)))
                    return false;
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width = w;
                desc.Height = h;
                desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
                desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                desc.Usage = D3D11_USAGE_STAGING;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging)))
                    return false;
                return SUCCEEDED(out->DuplicateOutput(device.Get(), &duplicate));
            }
        }
        return false;
    }

    HRESULT update() {
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = duplicate->AcquireNextFrame(received ? 0 : 50, &info, &resource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            return S_FALSE;
        if (FAILED(hr))
            return hr;
        if (info.LastMouseUpdateTime.QuadPart)
            separate = info.PointerPosition.Visible;
        ComPtr<ID3D11Texture2D> tex;
        hr = resource.As(&tex);
        if (SUCCEEDED(hr))
            context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, tex.Get(), 0, &box);
        HRESULT released = duplicate->ReleaseFrame();
        if (FAILED(released))
            return released;
        if (FAILED(hr))
            return hr;
        D3D11_MAPPED_SUBRESOURCE map{};
        hr = context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map);
        if (FAILED(hr))
            return hr;
        for (int i = 0; i < h; ++i)
            memcpy((BYTE*)raw.pixels + i * w * 4, (BYTE*)map.pData + i * map.RowPitch, w * 4);
        context->Unmap(staging.Get(), 0);
        received = true;
        return S_OK;
    }

  public:
    Desktop(RECT r, VideoSpec s, bool show)
        : area(r), spec(s), cursor(show), w(r.right - r.left), h(r.bottom - r.top) {}
    bool init() {
        HMONITOR monitor = MonitorFromRect(&area, MONITOR_DEFAULTTONULL);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        RECT hit{};
        if (!monitor || !GetMonitorInfoW(monitor, &mi) || !IntersectRect(&hit, &area, &mi.rcMonitor) ||
            !EqualRect(&hit, &area) || !raw.create(w, h))
            return false;
        if ((w != spec.width || h != spec.height) && !scaled.create(spec.width, spec.height))
            return false;
        // DXGI can bake a cursor into the pixels. For cursor-free recording always use
        // the GDI desktop surface, which excludes the system pointer.
        if (cursor)
            init_dxgi(monitor);
        return true;
    }
    HRESULT read(Pixels& out) override {
        // Never follow a switch to a different input desktop, including the lock screen.
        BOOL active = FALSE;
        DWORD needed = 0;
        if (!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_IO, &active, sizeof(active),
                                       &needed) ||
            !active)
            return E_ACCESSDENIED;
        if (duplicate) {
            HRESULT hr = update();
            if (hr != S_OK)
                return hr;
        } else {
            HDC screen = GetDC(nullptr);
            if (!screen)
                return E_FAIL;
            BOOL ok = BitBlt(raw.dc, 0, 0, w, h, screen, area.left, area.top, SRCCOPY | CAPTUREBLT);
            ReleaseDC(nullptr, screen);
            if (!ok)
                return E_FAIL;
        }
        if (cursor && (!duplicate || separate)) {
            CURSORINFO ci{};
            ci.cbSize = sizeof(ci);
            if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING))
                draw_pointer(raw.dc, area, ci.ptScreenPos, ci.hCursor, true);
        }
        if (scaled.dc) {
            SetStretchBltMode(scaled.dc, HALFTONE);
            SetBrushOrgEx(scaled.dc, 0, 0, nullptr);
            if (!StretchBlt(scaled.dc, 0, 0, spec.width, spec.height, raw.dc, 0, 0, w, h, SRCCOPY))
                return E_FAIL;
        }
        GdiFlush();
        auto start = static_cast<uint32_t*>(scaled.dc ? scaled.pixels : raw.pixels);
        out.assign(start, start + size_t(spec.width) * spec.height);
        return S_OK;
    }
};
} // namespace

std::unique_ptr<FrameSource> desktop_source(RECT area, VideoSpec spec, bool cursor) {
    auto source = std::make_unique<Desktop>(area, spec, cursor);
    if (!source->init())
        return nullptr;
    return source;
}
} // namespace recording
