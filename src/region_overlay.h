#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>

enum class OverlayMode { Region, PickWindow };

// Shows a full virtual-screen overlay over a frozen screenshot.
// Returns the cropped bitmap (or nullptr if cancelled), optionally returning screen coordinates.
std::unique_ptr<Gdiplus::Bitmap> run_region_overlay(OverlayMode mode, RECT* out_screen_rect = nullptr);
