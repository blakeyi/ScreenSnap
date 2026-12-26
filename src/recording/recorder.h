#pragma once
#include "frame_source.h"
#include "config.h"

namespace recording {
struct Options {
    RecordingConfig config;
    RECT area{};
    bool gif = false;
    VideoSpec spec() const;
};

class Clock {
    Tick start = -1, hold = -1;

  public:
    void begin(Tick now) { start = now; }
    void pause(Tick now) {
        if (hold < 0)
            hold = now;
    }
    void resume(Tick now) {
        if (hold >= 0) {
            start += now - hold;
            hold = -1;
        }
    }
    Tick time(Tick now) const { return start < 0 ? 0 : (hold >= 0 ? hold : now) - start; }
};

enum class State { Starting, Recording, Paused, Saving, Discarding, Done };
struct Result {
    HRESULT error = S_OK;
    std::wstring file, partial;
    unsigned acquired = 0, written = 0, dropped = 0, peak_queue = 0;
    bool interrupted = false;
};

class Session {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Session(Options options);
    ~Session();
    bool start(std::unique_ptr<FrameSource> synthetic = nullptr, std::unique_ptr<Writer> writer = nullptr);
    State state(Tick* elapsed = nullptr);
    void pause(bool paused);
    void stop(bool discard = false, bool interrupted = false);
    Result join();
};

HRESULT check_folder(const RecordingConfig& config);
} // namespace recording
