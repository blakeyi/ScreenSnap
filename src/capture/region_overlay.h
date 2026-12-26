#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>

enum class OverlayMode { Region, PickWindow };
namespace recording { struct Options; }
bool select_recording_area(recording::Options& options);
bool select_recording_from_snapshot(recording::Options& options, const RECT& vr,
                                    std::unique_ptr<Gdiplus::Bitmap> frozen);

// Shows a full virtual-screen overlay over a frozen screenshot.
// Returns the cropped bitmap (or nullptr if cancelled), optionally returning screen coordinates.
std::unique_ptr<Gdiplus::Bitmap> run_region_overlay(OverlayMode mode, RECT* out_screen_rect = nullptr, bool include_frame = true);

std::unique_ptr<Gdiplus::Bitmap> select_from_snapshot(
    OverlayMode mode, RECT* out_screen_rect, bool include_frame,
    const RECT& vr, std::unique_ptr<Gdiplus::Bitmap> frozen);
