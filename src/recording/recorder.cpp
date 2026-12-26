#include "recorder.h"
#include "util.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <shlwapi.h>

namespace recording {
namespace {
Tick now() {
    using namespace std::chrono;
    return duration_cast<duration<Tick, std::ratio<1, second>>>(steady_clock::now().time_since_epoch()).count();
}

struct Apartment {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

struct Output {
    std::wstring temp, stem, ext;
    HRESULT reserve(const Options& opt) {
        auto hr = check_folder(opt.config);
        if (FAILED(hr))
            return hr;
        auto dir = expand_env(trim_copy(opt.config.folder));
        if (dir.back() != L'\\')
            dir += L'\\';
        ext = opt.gif ? L".gif" : L".mp4";
        stem = dir + expand_filename_template(opt.config.filename);
        GUID id{};
        if (FAILED(CoCreateGuid(&id)))
            return E_FAIL;
        wchar_t text[40]{};
        StringFromGUID2(id, text, 40);
        auto path = dir + L".ScreenSnap-" + text + L".part" + ext;
        HANDLE h =
            CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(h);
        temp = std::move(path);
        return S_OK;
    }
    HRESULT publish(std::wstring& out) {
        for (int i = 0; i < 10000; ++i) {
            auto file = stem + (i ? L" (" + std::to_wstring(i) + L")" : L"") + ext;
            if (MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH)) {
                out = std::move(file);
                temp.clear();
                return S_OK;
            }
            auto error = GetLastError();
            if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
                return HRESULT_FROM_WIN32(error);
        }
        return HRESULT_FROM_WIN32(ERROR_FILE_EXISTS);
    }
};
struct Frame {
    Pixels pixels;
    Tick pts = 0;
};
} // namespace

HRESULT check_folder(const RecordingConfig& config) {
    auto dir = expand_env(trim_copy(config.folder));
    if (dir.empty() || PathIsRelativeW(dir.c_str()) || trim_copy(config.filename).empty())
        return E_INVALIDARG;
    if (!ensure_directory(dir))
        return HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExW(dir.c_str(), &free, nullptr, nullptr))
        return HRESULT_FROM_WIN32(GetLastError());
    if (free.QuadPart < 1024 * 1024)
        return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        return E_FAIL;
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    auto path = dir + L"\\.ScreenSnap-" + text + L".tmp";
    HANDLE probe = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                               FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (probe == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(probe);
    return S_OK;
}

VideoSpec Options::spec() const {
    int w = area.right - area.left, h = area.bottom - area.top;
    double scale = gif ? std::min(1., config.gif_width / double(std::max(1, w)))
                       : std::min({1., config.mp4_width / double(std::max(1, w)),
                                   config.mp4_height / double(std::max(1, h))});
    int x = int(w * scale + 0.5), y = int(h * scale + 0.5);
    return {gif ? x : x & ~1, gif ? y : y & ~1, gif ? config.gif_fps : config.mp4_fps, config.bitrate, gif,
            config.hardware};
}

struct Session::Impl {
    Options options;
    VideoSpec spec;
    std::mutex mutex;
    std::condition_variable wake;
    State state = State::Starting;
    Clock clock;
    std::deque<Frame> queue;
    std::thread worker;
    Result result;
    unsigned generation = 0;
    HRESULT capture_error = S_OK;

    explicit Impl(Options o) : options(std::move(o)), spec(options.spec()) {}
    bool ending() const { return state == State::Saving || state == State::Discarding || state == State::Done; }
    void end(bool discard, bool interrupted) {
        if (ending())
            return;
        clock.pause(now());
        result.interrupted = interrupted;
        state = discard ? State::Discarding : State::Saving;
        wake.notify_all();
    }

    void acquire(std::unique_ptr<FrameSource> injected) {
        Apartment com;
        auto source = injected ? std::move(injected) : desktop_source(options.area, spec, options.config.cursor);
        std::unique_lock lock(mutex);
        Tick next = 0, deadline = now() + 5 * second;
        while (!ending()) {
            if (state == State::Paused) {
                wake.wait(lock, [&] { return state != State::Paused; });
                continue;
            }
            Tick wait = next - clock.time(now());
            if (wait > 0) {
                wake.wait_for(lock, std::chrono::microseconds((wait + 9) / 10));
                continue;
            }
            unsigned epoch = generation;
            lock.unlock();
            Frame frame;
            HRESULT hr = source ? source->read(frame.pixels) : E_FAIL;
            lock.lock();
            if (epoch != generation || ending())
                continue;
            Tick t = now();
            if (FAILED(hr) || (state == State::Starting && hr == S_FALSE && t >= deadline)) {
                capture_error = FAILED(hr) ? hr : HRESULT_FROM_WIN32(ERROR_TIMEOUT);
                end(false, true);
                break;
            }
            if (state == State::Starting) {
                if (hr == S_FALSE) {
                    wake.wait_for(lock, std::chrono::milliseconds(5));
                    continue;
                }
                clock.begin(t);
                state = State::Recording;
            }
            frame.pts = clock.time(t);
            next = (frame.pts * spec.fps / second + 1) * second / spec.fps + 1;
            if (hr == S_FALSE && spec.gif)
                continue;
            ++result.acquired;
            if (queue.size() == 3) {
                // Repeat samples depend on the last real frame, even when the queue overflows.
                if (queue[1].pixels.empty())
                    queue[1].pixels = std::move(queue[0].pixels);
                queue.pop_front();
                ++result.dropped;
            }
            queue.push_back(std::move(frame));
            result.peak_queue = std::max(result.peak_queue, unsigned(queue.size()));
            wake.notify_all();
        }
    }

    HRESULT drain(Writer& writer) {
        Frame last;
        for (;;) {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return !queue.empty() || ending(); });
            if (state == State::Discarding)
                return S_FALSE;
            if (queue.empty()) {
                if (last.pixels.empty())
                    return FAILED(capture_error) ? capture_error : S_FALSE;
                Tick stop = std::max(last.pts + 1, clock.time(now()));
                lock.unlock();
                auto hr = writer.write(last.pixels, last.pts, stop);
                if (SUCCEEDED(hr))
                    ++result.written;
                return hr;
            }
            Frame frame = std::move(queue.front());
            queue.pop_front();
            lock.unlock();
            if (last.pixels.empty()) {
                if (!frame.pixels.empty())
                    last.pixels = std::move(frame.pixels);
                continue;
            }
            if (spec.gif && frame.pixels == last.pixels)
                continue;
            auto hr = writer.write(last.pixels, last.pts, frame.pts);
            if (FAILED(hr))
                return hr;
            ++result.written;
            last.pts = frame.pts;
            if (!frame.pixels.empty())
                last.pixels = std::move(frame.pixels);
        }
    }

    void run(std::unique_ptr<FrameSource> source, std::unique_ptr<Writer> writer) {
        Apartment com;
        Output output;
        HRESULT hr = com.hr;
        std::thread producer;
        try {
            if (SUCCEEDED(hr))
                hr = output.reserve(options);
            if (!writer)
                writer = make_writer(spec);
            if (SUCCEEDED(hr))
                hr = writer->open(output.temp);
            if (SUCCEEDED(hr)) {
                producer = std::thread([this, src = std::move(source)]() mutable {
                    try {
                        acquire(std::move(src));
                    } catch (...) {
                        std::lock_guard lock(mutex);
                        capture_error = E_OUTOFMEMORY;
                        end(false, true);
                    }
                });
                hr = drain(*writer);
            }
        } catch (...) {
            hr = E_OUTOFMEMORY;
        }
        {
            std::lock_guard lock(mutex);
            if (!ending())
                end(true, false);
        }
        if (producer.joinable())
            producer.join();
        try {
            if (hr == S_OK)
                hr = writer->finish();
        } catch (...) {
            hr = E_OUTOFMEMORY;
        }
        writer.reset();
        if (hr == S_OK) {
            hr = output.publish(result.file);
            if (FAILED(hr))
                result.partial = output.temp;
        } else if (!output.temp.empty() && !DeleteFileW(output.temp.c_str()) &&
                   GetLastError() != ERROR_FILE_NOT_FOUND) {
            result.partial = output.temp;
            if (SUCCEEDED(hr))
                hr = HRESULT_FROM_WIN32(GetLastError());
        }
        result.error = FAILED(hr) ? hr : capture_error;
        std::lock_guard lock(mutex);
        state = State::Done;
    }
};

Session::Session(Options options) : impl(new Impl(std::move(options))) {}
Session::~Session() {
    stop(true);
    if (impl->worker.joinable())
        impl->worker.join();
}
bool Session::start(std::unique_ptr<FrameSource> source, std::unique_ptr<Writer> writer) {
    auto& s = *impl;
    if (s.worker.joinable() || s.state != State::Starting || s.spec.width < 2 || s.spec.height < 2 ||
        s.spec.fps <= 0 || s.spec.width > 8192 || s.spec.height > 8192)
        return false;
    try {
        s.worker = std::thread(&Impl::run, &s, std::move(source), std::move(writer));
    } catch (...) {
        return false;
    }
    return true;
}
State Session::state(Tick* elapsed) {
    std::lock_guard lock(impl->mutex);
    if (elapsed)
        *elapsed = impl->clock.time(now());
    return impl->state;
}
void Session::pause(bool paused) {
    auto& s = *impl;
    std::lock_guard lock(s.mutex);
    if (paused && s.state == State::Recording) {
        s.clock.pause(now());
        s.state = State::Paused;
    } else if (!paused && s.state == State::Paused) {
        s.clock.resume(now());
        s.state = State::Recording;
    } else
        return;
    ++s.generation;
    s.wake.notify_all();
}
void Session::stop(bool discard, bool interrupted) {
    std::lock_guard lock(impl->mutex);
    impl->end(discard, interrupted);
}
Result Session::join() {
    if (impl->worker.joinable())
        impl->worker.join();
    return impl->result;
}
} // namespace recording
