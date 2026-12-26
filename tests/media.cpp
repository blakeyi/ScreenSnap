#include "recording/recorder.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

using namespace recording;
using Microsoft::WRL::ComPtr;
#define VERIFY(x)                                                                                                 \
    do {                                                                                                          \
        if (!(x)) {                                                                                               \
            printf("FAIL %d: %s\n", __LINE__, #x);                                                                \
            exit(1);                                                                                              \
        }                                                                                                         \
    } while (0)
#define HR(x)                                                                                                     \
    do {                                                                                                          \
        HRESULT hr_ = (x);                                                                                        \
        if (FAILED(hr_)) {                                                                                        \
            printf("FAIL %d: %s %08lx\n", __LINE__, #x, hr_);                                                     \
            exit(1);                                                                                              \
        }                                                                                                         \
    } while (0)
constexpr int width = 320, height = 240, fps = 15, count = 20 * fps;

static int cursor_x(int i) {
    return i % 30 == 29 ? width + 80 : 24 + 7 * (i % 30);
}
// Synthetic pointer over a flat patch, including a negative screen origin.
static void put_pointer(Pixels& data, int i, bool show) {
    BITMAPINFO bmi{};
    bmi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    HDC dc = CreateCompatibleDC(nullptr);
    void* p = nullptr;
    auto bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &p, nullptr, 0);
    VERIFY(bmp && p);
    auto old = SelectObject(dc, bmp);
    memset(p, 128, width * height * 4);
    draw_pointer(dc, {-400, 0, -80, height}, {-400 + cursor_x(i), 80}, LoadCursorW(nullptr, IDC_ARROW), show);
    GdiFlush();
    memcpy(data.data(), p, width * height * 4);
    std::fill(data.begin(), data.begin() + width * 16, i % 2 ? 0xffffffff : 0xff000000);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void check_cursor(const BYTE* pixels, int stride, int step, int i, bool show) {
    int changed = 0;
    for (int y = 42; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (abs(int(pixels[y * stride + x * step]) - 128) > 60) {
                VERIFY(x >= cursor_x(i) - 10 && x <= cursor_x(i) + 90);
                ++changed;
            }
    VERIFY(show && cursor_x(i) < width ? changed > 10 : !changed);
}
static void check_gif(LPCWSTR file, bool show) {
    ComPtr<IWICImagingFactory> factory;
    HR(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    HR(factory->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder));
    UINT n;
    HR(decoder->GetFrameCount(&n));
    VERIFY(n == count);
    ComPtr<IWICMetadataQueryReader> info;
    HR(decoder->GetMetadataQueryReader(&info));
    PROPVARIANT value{};
    HR(info->GetMetadataByName(L"/appext/data", &value));
    VERIFY(value.caub.cElems >= 4 && !memcmp(value.caub.pElems, "\x03\x01\x00\x00", 4));
    PropVariantClear(&value);
    int delay = 0;
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        HR(decoder->GetFrame(i, &frame));
        ComPtr<IWICMetadataQueryReader> meta;
        HR(frame->GetMetadataQueryReader(&meta));
        HR(meta->GetMetadataByName(L"/grctlext/Delay", &value));
        delay += value.uiVal;
        PropVariantClear(&value);
        ComPtr<IWICFormatConverter> rgb;
        HR(factory->CreateFormatConverter(&rgb));
        HR(rgb->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                           WICBitmapPaletteTypeCustom));
        Pixels data(width * height);
        HR(rgb->CopyPixels(nullptr, width * 4, width * height * 4, (BYTE*)data.data()));
        VERIFY((data[0] & 255) == (i % 2 ? 255u : 0u));
        check_cursor((BYTE*)data.data(), width * 4, 4, i, show);
    }
    VERIFY(delay == 2000);
}

static void check_mp4(LPCWSTR path, bool show) {
    ComPtr<IMFSourceReader> reader;
    HR(MFCreateSourceReaderFromURL(path, nullptr, &reader));
    ComPtr<IMFMediaType> type;
    VERIFY(FAILED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &type)));
    HR(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &type));
    GUID subtype{};
    HR(type->GetGUID(MF_MT_SUBTYPE, &subtype));
    VERIFY(subtype == MFVideoFormat_H264);
    type.Reset();
    HR(MFCreateMediaType(&type));
    HR(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    HR(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    HR(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get()));
    int n = 0;
    for (;;) {
        ComPtr<IMFSample> sample;
        DWORD flags = 0;
        LONGLONG time = 0;
        HR(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &time, &sample));
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
        if (!sample)
            continue;
        VERIFY(llabs(time - second * n / fps) < 10000);
        ComPtr<IMFMediaBuffer> data;
        HR(sample->ConvertToContiguousBuffer(&data));
        BYTE* bytes;
        HR(data->Lock(&bytes, nullptr, nullptr));
        VERIFY((bytes[0] > 120) == bool(n % 2));
        check_cursor(bytes, width, 1, n, show);
        HR(data->Unlock());
        ++n;
    }
    VERIFY(n == count);
    PROPVARIANT duration{};
    HR(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration));
    VERIFY(llabs(duration.hVal.QuadPart - second * 20) < second / fps);
    PropVariantClear(&duration);
}

int wmain() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    HR(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    VERIFY(media_available());
    HR(MFStartup(MF_VERSION));
    for (bool show : {false, true})
        for (int mode : {0, 1, 2}) {
            auto writer = make_writer({width, height, fps, 1500, !mode, mode == 2});
            auto file = !mode ? L"sample.gif" : L"sample.mp4";
            VERIFY(GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES);
            HR(writer->open(file));
            Pixels data(width * height);
            recording::Clock clock;
            clock.begin(0);
            for (int i = 0; i < count; ++i) {
                if (i == count / 2) {
                    clock.pause(10 * second);
                    clock.resume(15 * second);
                }
                Tick gap = i >= count / 2 ? 5 * second : 0;
                put_pointer(data, i, show);
                HR(writer->write(data, clock.time(i * second / fps + gap),
                                 clock.time((i + 1) * second / fps + gap)));
            }
            HR(writer->finish());
            printf("Encoded %s\n", writer->backend());
            writer.reset();
            if (mode)
                check_mp4(file, show);
            else
                check_gif(file, show);
            VERIFY(DeleteFileW(file));
        }
    MFShutdown();
    CoUninitialize();
    puts("PASS decoded GIF loop, H264 no audio, cursor on/off, frame order and duration");
    return 0;
}
