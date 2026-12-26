#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <memory>
#include <string>
#include <vector>

std::wstring exe_dir();
std::wstring config_file_path();
std::wstring history_file_path();
bool write_snapshot(const std::wstring& path, const std::wstring& text);
std::wstring expand_env(const std::wstring& in);
HGLOBAL make_clipboard_dib(Gdiplus::Bitmap* src);
bool ensure_directory(const std::wstring& path);
std::wstring sanitize_filename(const std::wstring& name);
std::wstring expand_filename_template(const std::wstring& fmt);
std::wstring make_unique_path(const std::wstring& dir, const std::wstring& base, const std::wstring& ext);

bool save_bitmap(Gdiplus::Bitmap* bmp, const std::wstring& path, const std::wstring& fmt);
bool copy_image_to_clipboard(HWND owner, Gdiplus::Bitmap* bmp);
bool copy_text_to_clipboard(HWND owner, const std::wstring& text);
HBITMAP bitmap_to_hbitmap(Gdiplus::Bitmap* bmp, COLORREF bg = RGB(255, 255, 255));

std::unique_ptr<Gdiplus::Bitmap> load_png_resource(int res_id);
std::unique_ptr<Gdiplus::Bitmap> hbitmap_to_bitmap(HBITMAP hbmp);
HICON create_icon_from_bitmap32(Gdiplus::Bitmap* bmp);

RECT window_frame_rect(HWND hwnd);
bool open_in_explorer(const std::wstring& file_path);
void open_file(const std::wstring& file_path);
std::wstring trim_copy(const std::wstring& s);
