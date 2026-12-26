#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>

// Modal annotation editor. When user clicks Done/Enter, returns the annotated bitmap
// and sets *out_applied = true. On Cancel/Esc returns nullptr and sets *out_applied = false.
std::unique_ptr<Gdiplus::Bitmap> run_editor(Gdiplus::Bitmap* source, HWND owner, bool* out_applied);
