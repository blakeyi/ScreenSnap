#include "util.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <ctime>
#include <cwctype>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "shlwapi.lib")
#endif

std::wstring exe_dir() {
    wchar_t buf[MAX_PATH * 2] = {0};
    GetModuleFileNameW(nullptr, buf, _countof(buf));
    std::wstring p(buf);
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

std::wstring config_file_path() { return exe_dir() + L"\\config.ini"; }
std::wstring history_file_path() { return exe_dir() + L"\\history.ini"; }

bool write_snapshot(const std::wstring& path, const std::wstring& text) {
    auto temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD bytes = (DWORD)(text.size() * sizeof(wchar_t)), written = 0;
    bool ok = WriteFile(file, text.data(), bytes, &written, nullptr) && bytes == written;
    CloseHandle(file);
    if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}

std::wstring expand_env(const std::wstring& in) {
    DWORD n = ExpandEnvironmentStringsW(in.c_str(), nullptr, 0);
    if (!n || n > 32768) return in;
    std::vector<wchar_t> buf(n);
    DWORD count = ExpandEnvironmentStringsW(in.c_str(), buf.data(), n);
    return count && count <= n ? std::wstring(buf.data()) : in;
}

bool ensure_directory(const std::wstring& path) {
    if (path.empty()) return false;
    if (PathIsDirectoryW(path.c_str())) return true;
    int r = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    return r == ERROR_SUCCESS || PathIsDirectoryW(path.c_str());
}

std::wstring sanitize_filename(const std::wstring& name) {
    std::wstring out = name;
    const wchar_t* bad = L"\\/:*?\"<>|";
    for (auto& c : out) {
        if (wcschr(bad, c) || (c >= 1 && c < 32)) c = L'_';
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.empty()) out = L"Screenshot";
    if (out.size() > 180) out = out.substr(0, 180);
    return out;
}

std::wstring expand_filename_template(const std::wstring& fmt) {
    time_t now = time(nullptr);
    struct tm lt{};
    localtime_s(&lt, &now);
    wchar_t y4[8], mo[4], d[4], h[4], mi[4], s[4];
    swprintf_s(y4, L"%04d", lt.tm_year + 1900);
    swprintf_s(mo, L"%02d", lt.tm_mon + 1);
    swprintf_s(d, L"%02d", lt.tm_mday);
    swprintf_s(h, L"%02d", lt.tm_hour);
    swprintf_s(mi, L"%02d", lt.tm_min);
    swprintf_s(s, L"%02d", lt.tm_sec);

    std::wstring out;
    for (size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] == L'%' && i + 1 < fmt.size()) {
            const wchar_t* rest = fmt.c_str() + i;
            if (wcsncmp(rest, L"%mo", 3) == 0) { out += mo; i += 2; continue; }
            if (wcsncmp(rest, L"%mi", 3) == 0) { out += mi; i += 2; continue; }
            if (wcsncmp(rest, L"%y", 2) == 0)  { out += y4; i += 1; continue; }
            if (wcsncmp(rest, L"%Y", 2) == 0)  { out += y4; i += 1; continue; }
            if (wcsncmp(rest, L"%d", 2) == 0)  { out += d; i += 1; continue; }
            if (wcsncmp(rest, L"%h", 2) == 0)  { out += h; i += 1; continue; }
            if (wcsncmp(rest, L"%s", 2) == 0)  { out += s; i += 1; continue; }
            if (wcsncmp(rest, L"%%", 2) == 0)  { out += L"%"; i += 1; continue; }
        }
        out += fmt[i];
    }
    return sanitize_filename(expand_env(out));
}

std::wstring make_unique_path(const std::wstring& dir, const std::wstring& base, const std::wstring& ext) {
    std::wstring cleanDir = dir;
    while (!cleanDir.empty() && (cleanDir.back() == L'\\' || cleanDir.back() == L'/')) cleanDir.pop_back();
    for (int i = 0; i < 10000; ++i) {
        std::wstring suffix = i == 0 ? L"" : (L" (" + std::to_wstring(i) + L")");
        std::wstring full = cleanDir + L"\\" + base + suffix + L"." + ext;
        if (!PathFileExistsW(full.c_str())) return full;
    }
    return cleanDir + L"\\" + base + L"_" + std::to_wstring(GetTickCount()) + L"." + ext;
}

static bool get_encoder_clsid(const wchar_t* mime, CLSID& clsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return false;
    std::vector<BYTE> buf(size);
    auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; ++i) {
        if (_wcsicmp(info[i].MimeType, mime) == 0) {
            clsid = info[i].Clsid;
            return true;
        }
    }
    return false;
}

bool save_bitmap(Gdiplus::Bitmap* bmp, const std::wstring& path, const std::wstring& fmt) {
    if (!bmp) return false;
    std::wstring f = fmt;
    for (auto& c : f) c = (wchar_t)towlower(c);
    CLSID clsid{};
    const wchar_t* mime = L"image/png";
    if (f == L"jpg" || f == L"jpeg") mime = L"image/jpeg";
    else if (f == L"bmp") mime = L"image/bmp";
    else if (f != L"png") return false;
    if (!get_encoder_clsid(mime, clsid)) return false;

    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) ensure_directory(path.substr(0, slash));

    if (f == L"jpg" || f == L"jpeg") {
        Gdiplus::EncoderParameters ep;
        ep.Count = 1;
        ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
        ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1;
        ULONG quality = 92;
        ep.Parameter[0].Value = &quality;
        return bmp->Save(path.c_str(), &clsid, &ep) == Gdiplus::Ok;
    }
    return bmp->Save(path.c_str(), &clsid, nullptr) == Gdiplus::Ok;
}

HBITMAP bitmap_to_hbitmap(Gdiplus::Bitmap* bmp, COLORREF bg) {
    if (!bmp) return nullptr;
    HBITMAP out = nullptr;
    bmp->GetHBITMAP(Gdiplus::Color(GetRValue(bg), GetGValue(bg), GetBValue(bg)), &out);
    return out;
}

HGLOBAL make_clipboard_dib(Gdiplus::Bitmap* src) {
    if (!src) return nullptr;
    int w = (int)src->GetWidth(), h = (int)src->GetHeight();
    if (w <= 0 || h <= 0) return nullptr;

    // Flatten onto white 24bpp so viewers ignoring alpha never render a black image.
    Gdiplus::Bitmap flat(w, h, PixelFormat24bppRGB);
    {
        Gdiplus::Graphics g(&flat);
        g.Clear(Gdiplus::Color(255, 255, 255));
        if (g.DrawImage(src, 0, 0, w, h) != Gdiplus::Ok) return nullptr;
    }
    Gdiplus::BitmapData data{};
    Gdiplus::Rect rc(0, 0, w, h);
    if (flat.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat24bppRGB, &data) != Gdiplus::Ok) return nullptr;

    const size_t stride = (size_t(w) * 3 + 3) & ~size_t(3);
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = w;
    header.biHeight = h; // Positive height means bottom-up in CF_DIB.
    header.biPlanes = 1;
    header.biBitCount = 24;
    header.biCompression = BI_RGB;
    header.biSizeImage = DWORD(stride * h);
    HGLOBAL mem = GlobalAlloc(GHND, sizeof(header) + stride * h);
    auto dst = mem ? static_cast<BYTE*>(GlobalLock(mem)) : nullptr;
    if (dst) {
        memcpy(dst, &header, sizeof(header));
        for (int y = 0; y < h; ++y) {
            memcpy(dst + sizeof(header) + (h - 1 - y) * stride,
                   static_cast<BYTE*>(data.Scan0) + ptrdiff_t(y) * data.Stride, size_t(w) * 3);
        }
        GlobalUnlock(mem);
    } else if (mem) {
        GlobalFree(mem);
        mem = nullptr;
    }
    flat.UnlockBits(&data);
    return mem;
}

bool copy_image_to_clipboard(HWND owner, Gdiplus::Bitmap* src) {
    HGLOBAL hMem = make_clipboard_dib(src);
    if (!hMem) return false;
    if (!OpenClipboard(owner)) {
        GlobalFree(hMem);
        return false;
    }
    EmptyClipboard();
    HANDLE r = SetClipboardData(CF_DIB, hMem);
    CloseClipboard();
    if (!r) {
        GlobalFree(hMem);
        return false;
    }
    return true;
}

bool copy_text_to_clipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (hMem) {
        void* p = GlobalLock(hMem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(hMem);
            ok = SetClipboardData(CF_UNICODETEXT, hMem) != nullptr;
        }
        if (!ok) GlobalFree(hMem);
    }
    CloseClipboard();
    return ok;
}

std::unique_ptr<Gdiplus::Bitmap> load_png_resource(int res_id) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(res_id), RT_RCDATA);
    if (!hRes) return nullptr;
    HGLOBAL hData = LoadResource(nullptr, hRes);
    if (!hData) return nullptr;
    DWORD size = SizeofResource(nullptr, hRes);
    void* ptr = LockResource(hData);
    if (!ptr || !size) return nullptr;

    IStream* stream = SHCreateMemStream(static_cast<const BYTE*>(ptr), size);
    if (!stream) return nullptr;
    std::unique_ptr<Gdiplus::Bitmap> result;
    {
        Gdiplus::Bitmap image(stream);
        if (image.GetLastStatus() == Gdiplus::Ok)
            result.reset(image.Clone(0, 0, (INT)image.GetWidth(), (INT)image.GetHeight(), PixelFormat32bppPARGB));
    }
    stream->Release();
    return result;
}

std::unique_ptr<Gdiplus::Bitmap> hbitmap_to_bitmap(HBITMAP hbmp) {
    if (!hbmp) return nullptr;
    return std::unique_ptr<Gdiplus::Bitmap>(Gdiplus::Bitmap::FromHBITMAP(hbmp, nullptr));
}

HICON create_icon_from_bitmap32(Gdiplus::Bitmap* bmp) {
    if (!bmp) return nullptr;
    HICON hIcon = nullptr;
    bmp->GetHICON(&hIcon);
    return hIcon;
}

RECT window_frame_rect(HWND hwnd) {
    RECT rc{0, 0, 0, 0};
    if (!hwnd) return rc;
    if (DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)) == S_OK) return rc;
    GetWindowRect(hwnd, &rc);
    return rc;
}

bool open_in_explorer(const std::wstring& file_path) {
    if (file_path.empty()) return false;
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(file_path.c_str(), nullptr, &item, 0, nullptr))) return false;
    HRESULT result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    CoTaskMemFree(item);
    return SUCCEEDED(result);
}

void open_file(const std::wstring& file_path) {
    if (file_path.empty()) return;
    ShellExecuteW(nullptr, L"open", file_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::wstring trim_copy(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}
