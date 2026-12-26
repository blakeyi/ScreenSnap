#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>

// Modal annotation editor. When user clicks Done/Enter, returns the annotated bitmap
// and sets *out_applied = true. On Cancel/Esc returns nullptr and sets *out_applied = false.
// Standalone drawing copies on Done and stays open if the clipboard is busy.
std::unique_ptr<Gdiplus::Bitmap> run_editor(Gdiplus::Bitmap* source, HWND owner, bool* out_applied,
                                           bool copy_on_done = false, bool* use_original = nullptr);
