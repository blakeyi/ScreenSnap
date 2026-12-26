#include "recording_writer.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>

namespace recording {
using Microsoft::WRL::ComPtr;
#define TRY(expr)                                                                                                 \
    do {                                                                                                          \
        HRESULT status_ = (expr);                                                                                 \
        if (FAILED(status_))                                                                                      \
            return status_;                                                                                       \
    } while (0)

namespace {
class GifWriter final : public Writer {
    VideoSpec spec;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICPalette> palette;
    std::vector<BYTE> indices;
    static HRESULT metadata(IWICMetadataQueryWriter* w, LPCWSTR name, BYTE* data, ULONG count) {
        PROPVARIANT value{};
        value.vt = VT_VECTOR | VT_UI1;
        value.caub = {count, data};
        return w->SetMetadataByName(name, &value);
    }

  public:
    explicit GifWriter(VideoSpec s) : spec(s) {}
    const char* backend() const override { return "WIC GIF"; }
    HRESULT open(const std::wstring& file) override {
        TRY(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        TRY(factory->CreateStream(&stream));
        TRY(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE));
        TRY(factory->CreateEncoder(GUID_ContainerFormatGif, nullptr, &encoder));
        TRY(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
        // A stable palette avoids flashing between frames. Reserve 40 levels for grey UI text.
        WICColor colors[256]{};
        for (int i = 0; i < 256; ++i)
            colors[i] = 0xff000000u | (i < 216 ? 51 * ((i / 36 << 16) + (i / 6 % 6 << 8) + i % 6)
                                               : (i - 216) * 255 / 39 * 0x010101);
        TRY(factory->CreatePalette(&palette));
        TRY(palette->InitializeCustom(colors, 256));
        TRY(encoder->SetPalette(palette.Get()));
        ComPtr<IWICMetadataQueryWriter> meta;
        TRY(encoder->GetMetadataQueryWriter(&meta));
        BYTE app[] = "NETSCAPE2.0", loop[] = {3, 1, 0, 0};
        TRY(metadata(meta.Get(), L"/appext/application", app, 11));
        TRY(metadata(meta.Get(), L"/appext/data", loop, 4));
        indices.resize(size_t(spec.width) * spec.height);
        return S_OK;
    }
    HRESULT write(const Pixels& pixels, Tick pts, Tick end) override {
        if (pixels.size() != indices.size())
            return E_INVALIDARG;
        for (size_t i = 0; i < pixels.size(); ++i) {
            unsigned p = pixels[i], b = p & 255, g = (p >> 8) & 255, r = (p >> 16) & 255;
            indices[i] = r == g && g == b ? 216 + (r * 39 + 127) / 255
                                          : (r + 25) / 51 * 36 + (g + 25) / 51 * 6 + (b + 25) / 51;
        }
        Tick delay = std::max<Tick>(1, (end + 50000) / 100000 - (pts + 50000) / 100000);
        while (delay > 0) {
            ComPtr<IWICBitmapFrameEncode> frame;
            TRY(encoder->CreateNewFrame(&frame, nullptr));
            TRY(frame->Initialize(nullptr));
            TRY(frame->SetSize(spec.width, spec.height));
            auto format = GUID_WICPixelFormat8bppIndexed;
            TRY(frame->SetPixelFormat(&format));
            if (format != GUID_WICPixelFormat8bppIndexed)
                return E_FAIL;
            ComPtr<IWICMetadataQueryWriter> meta;
            TRY(frame->GetMetadataQueryWriter(&meta));
            PROPVARIANT v{};
            v.vt = VT_UI2;
            v.uiVal = (USHORT)std::min<Tick>(delay, 65535);
            delay -= v.uiVal;
            TRY(meta->SetMetadataByName(L"/grctlext/Delay", &v));
            v.vt = VT_UI1;
            v.bVal = 1;
            TRY(meta->SetMetadataByName(L"/grctlext/Disposal", &v));
            TRY(frame->WritePixels(spec.height, spec.width, (UINT)indices.size(), indices.data()));
            TRY(frame->Commit());
        }
        return S_OK;
    }
    HRESULT finish() override { return encoder->Commit(); }
};

// Optional on Windows N editions. Keep all MF entry points out of the EXE import table.
struct Media {
    explicit Media(decltype(&LoadLibraryExW) load = LoadLibraryExW)
        : platform(load(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)),
          rw(load(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
    HMODULE platform, rw;
    template <class T> static T proc(HMODULE lib, const char* name) {
        auto address = lib ? GetProcAddress(lib, name) : nullptr;
        T out;
        static_assert(sizeof(address) == sizeof(out));
        memcpy(&out, &address, sizeof(out));
        return out;
    }
#define ENTRY(lib, name) decltype(&name) name##_ = proc<decltype(&name)>(lib, #name)
    ENTRY(platform, MFStartup);
    ENTRY(platform, MFShutdown);
    ENTRY(platform, MFCreateAttributes);
    ENTRY(platform, MFCreateMediaType);
    ENTRY(platform, MFCreateSample);
    ENTRY(platform, MFCreateMemoryBuffer);
    ENTRY(rw, MFCreateSinkWriterFromURL);
#undef ENTRY
    bool valid() const {
        return MFStartup_ && MFShutdown_ && MFCreateAttributes_ && MFCreateMediaType_ && MFCreateSample_ &&
               MFCreateMemoryBuffer_ && MFCreateSinkWriterFromURL_;
    }
    ~Media() {
        if (rw)
            FreeLibrary(rw);
        if (platform)
            FreeLibrary(platform);
    }
};

// Convert 2x2 BGRA blocks into limited-range BT.601 NV12, averaging chroma.
void nv12(const uint32_t* src, BYTE* dst, int w, int h) {
    BYTE* uv = dst + w * h;
    for (int y = 0; y < h; y += 2) {
        for (int x = 0; x < w; x += 2) {
            int r = 0, g = 0, b = 0;
            auto put = [&](int i) {
                int red = src[i] >> 16 & 255, green = src[i] >> 8 & 255, blue = src[i] & 255;
                dst[i] = 16 + ((66 * red + 129 * green + 25 * blue + 128) >> 8);
                r += red;
                g += green;
                b += blue;
            };
            put(x);
            put(x + 1);
            put(x + w);
            put(x + w + 1);
            *uv++ = 128 + ((-38 * r - 74 * g + 112 * b + 512) >> 10);
            *uv++ = 128 + ((112 * r - 94 * g - 18 * b + 512) >> 10);
        }
        src += 2 * w;
        dst += 2 * w;
    }
}

class Mp4Writer final : public Writer {
    VideoSpec spec;
    Media api;
    bool started = false;
    ComPtr<IMFSinkWriter> sink;
    DWORD index = 0;
    const char* encoder = "software";
    HRESULT type(IMFMediaType** result, const GUID& format) {
        TRY(api.MFCreateMediaType_(result));
        auto mt = *result;
        TRY(mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        TRY(mt->SetGUID(MF_MT_SUBTYPE, format));
        TRY(mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        TRY(MFSetAttributeSize(mt, MF_MT_FRAME_SIZE, spec.width, spec.height));
        TRY(MFSetAttributeRatio(mt, MF_MT_FRAME_RATE, spec.fps, 1));
        return MFSetAttributeRatio(mt, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    HRESULT setup(LPCWSTR path, bool hardware) {
        sink.Reset();
        ComPtr<IMFAttributes> attrs;
        TRY(api.MFCreateAttributes_(&attrs, 2));
        TRY(attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware));
        TRY(api.MFCreateSinkWriterFromURL_(path, nullptr, attrs.Get(), &sink));
        ComPtr<IMFMediaType> output, input;
        TRY(type(&output, MFVideoFormat_H264));
        TRY(output->SetUINT32(MF_MT_AVG_BITRATE, spec.kbps * 1000));
        TRY(sink->AddStream(output.Get(), &index));
        TRY(type(&input, MFVideoFormat_NV12));
        TRY(sink->SetInputMediaType(index, input.Get(), nullptr));
        TRY(sink->BeginWriting());
        if (hardware) {
            encoder = "auto (unverified)";
            ComPtr<IMFSinkWriterEx> ex;
            if (SUCCEEDED(sink.As(&ex))) {
                for (DWORD i = 0;; ++i) {
                    GUID category{};
                    ComPtr<IMFTransform> transform;
                    if (FAILED(ex->GetTransformForStream(index, i, &category, &transform)))
                        break;
                    ComPtr<IMFAttributes> info;
                    UINT32 length = 0;
                    if (SUCCEEDED(transform->GetAttributes(&info)) &&
                        SUCCEEDED(info->GetStringLength(MFT_ENUM_HARDWARE_URL_Attribute, &length)) && length)
                        encoder = "hardware MFT";
                }
            }
        }
        return S_OK;
    }

  public:
    explicit Mp4Writer(VideoSpec s) : spec(s) {}
    ~Mp4Writer() override {
        sink.Reset();
        if (started)
            api.MFShutdown_();
    }
    const char* backend() const override { return encoder; }
    HRESULT open(const std::wstring& path) override {
        if (!api.valid())
            return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        if ((spec.width | spec.height) & 1)
            return E_INVALIDARG;
        TRY(api.MFStartup_(MF_VERSION, MFSTARTUP_FULL));
        started = true;
        if (spec.hardware && SUCCEEDED(setup(path.c_str(), true)))
            return S_OK;
        return setup(path.c_str(), false);
    }
    HRESULT write(const Pixels& pixels, Tick pts, Tick end) override {
        if (pixels.size() != size_t(spec.width) * spec.height)
            return E_INVALIDARG;
        DWORD size = spec.width * spec.height * 3 / 2;
        ComPtr<IMFSample> sample;
        ComPtr<IMFMediaBuffer> buffer;
        TRY(api.MFCreateSample_(&sample));
        TRY(api.MFCreateMemoryBuffer_(size, &buffer));
        BYTE* data = nullptr;
        TRY(buffer->Lock(&data, nullptr, nullptr));
        nv12(pixels.data(), data, spec.width, spec.height);
        TRY(buffer->Unlock());
        TRY(buffer->SetCurrentLength(size));
        TRY(sample->AddBuffer(buffer.Get()));
        TRY(sample->SetSampleTime(pts));
        TRY(sample->SetSampleDuration(end - pts));
        return sink->WriteSample(index, sample.Get());
    }
    HRESULT finish() override { return sink->Finalize(); }
};
} // namespace

bool media_available(decltype(&LoadLibraryExW) load) {
    return Media{load}.valid();
}
std::unique_ptr<Writer> make_writer(VideoSpec spec) {
    if (spec.gif)
        return std::make_unique<GifWriter>(spec);
    return std::make_unique<Mp4Writer>(spec);
}
} // namespace recording
