#pragma once
#include <windows.h>
#include <gdiplus.h>

void create_pin_window(Gdiplus::Bitmap* src, int index);
void close_all_pins();
