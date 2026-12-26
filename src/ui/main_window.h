#pragma once
#include <windows.h>

extern const wchar_t* const kMainWindowClass;

bool main_window_create(HINSTANCE inst);
void main_window_refresh_texts(HWND hwnd);
