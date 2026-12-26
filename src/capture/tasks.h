#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>
#include "config.h"

void run_after_capture(std::unique_ptr<Gdiplus::Bitmap> bmp, HWND owner, const Shortcut& cfg);
