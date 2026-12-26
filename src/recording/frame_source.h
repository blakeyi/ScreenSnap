#pragma once
#include "recording_writer.h"

namespace recording {
class FrameSource {
  public:
    virtual ~FrameSource() = default;
    // S_FALSE means no desktop update. The consumer can extend the previous sample.
    virtual HRESULT read(Pixels& out) = 0;
};
std::unique_ptr<FrameSource> desktop_source(RECT area, VideoSpec spec, bool cursor);
void draw_pointer(HDC dc, const RECT& area, POINT position, HCURSOR cursor, bool enabled);
} // namespace recording
