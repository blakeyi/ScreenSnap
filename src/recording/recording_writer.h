#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace recording {
using Tick = int64_t; // Media Foundation units, 100 ns.
constexpr Tick second = 10000000;
using Pixels = std::vector<uint32_t>; // top-down BGRA

struct VideoSpec {
    int width, height, fps, kbps;
    bool gif, hardware;
};

class Writer {
  public:
    virtual ~Writer() = default;
    virtual HRESULT open(const std::wstring& file) = 0;
    virtual HRESULT write(const Pixels& pixels, Tick pts, Tick end) = 0;
    virtual HRESULT finish() = 0;
    virtual const char* backend() const = 0;
};

std::unique_ptr<Writer> make_writer(VideoSpec spec);
bool media_available(decltype(&LoadLibraryExW) load = LoadLibraryExW);
} // namespace recording
