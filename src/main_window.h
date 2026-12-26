#pragma once
#include <windows.h>

extern const wchar_t* const kMainWindowClass;

bool main_window_create(HINSTANCE inst);
void main_window_refresh_texts(HWND hwnd);
void main_window_sync_from_config(HWND hwnd);
void main_window_flush_edits(HWND hwnd);
