#include "tasks.h"
#include "util.h"
#include "i18n.h"
#include "editor.h"
#include "pin.h"
#include "history.h"
#include "app.h"
#include <commdlg.h>
#include <shlwapi.h>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shlwapi.lib")
#endif

static bool show_save_dialog(HWND owner, const Config& cfg, std::wstring& out_path) {
    wchar_t file[MAX_PATH * 2] = {0};
    std::wstring base = expand_filename_template(cfg.filename_format);
    std::wstring ext = cfg.image_format.empty() ? L"png" : cfg.image_format;
    std::wstring defaultName = base + L"." + ext;
    wcsncpy_s(file, defaultName.c_str(), _TRUNCATE);

    const wchar_t* filter = i18n_is_zh()
        ? L"PNG 图像 (*.png)\0*.png\0JPEG 图像 (*.jpg)\0*.jpg\0BMP 位图 (*.bmp)\0*.bmp\0"
        : L"PNG Image (*.png)\0*.png\0JPEG Image (*.jpg)\0*.jpg\0Bitmap (*.bmp)\0*.bmp\0";
    DWORD filterIndex = 1;
    if (ext == L"jpg") filterIndex = 2;
    else if (ext == L"bmp") filterIndex = 3;

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrTitle = tr(S::SaveDialogTitle);
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = filterIndex;
    ofn.lpstrFile = file;
    ofn.nMaxFile = _countof(file);
    ofn.lpstrInitialDir = cfg.save_folder.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&ofn)) return false;

    std::wstring result = file;
    if (PathFindExtensionW(result.c_str())[0] == 0) {
        const wchar_t* addExt = filterIndex == 2 ? L".jpg" : (filterIndex == 3 ? L".bmp" : L".png");
        result += addExt;
    }
    out_path = result;
    return true;
}

static bool format_from_path(const std::wstring& path) {
    std::wstring fmt = L"png";
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    if (ext && *ext) {
        fmt = ext + 1;
        for (auto& c : fmt) c = (wchar_t)towlower(c);
    }
    if (fmt == L"jpeg") fmt = L"jpg";
    return fmt == L"jpg" || fmt == L"bmp" || fmt == L"png";
}

static std::wstring path_ext(const std::wstring& path) {
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    if (!ext || !*ext) return L"png";
    std::wstring s = ext + 1;
    for (auto& c : s) c = (wchar_t)towlower(c);
    if (s == L"jpeg") s = L"jpg";
    return s;
}

static bool print_bitmap(Gdiplus::Bitmap* bmp, HWND owner) {
    if (!bmp) return false;
    PRINTDLGW pd{};
    pd.lStructSize = sizeof(pd);
    pd.hwndOwner = owner;
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS | PD_HIDEPRINTTOFILE;
    pd.nFromPage = 1;
    pd.nToPage = 1;
    pd.nMinPage = 1;
    pd.nMaxPage = 1;
    pd.nCopies = 1;
    if (!PrintDlgW(&pd)) return false;

    HDC hdc = pd.hDC;
    if (!hdc) return false;
    bool ok = false;
    DOCINFOW di{};
    di.cbSize = sizeof(di);
    di.lpszDocName = L"ScreenSnap Screenshot";
    if (StartDocW(hdc, &di) > 0) {
        if (StartPage(hdc) > 0) {
            int pw = GetDeviceCaps(hdc, HORZRES);
            int ph = GetDeviceCaps(hdc, VERTRES);
            float marginX = pw * 0.05f, marginY = ph * 0.05f;
            float availW = pw - marginX * 2, availH = ph - marginY * 2;
            float iw = (float)bmp->GetWidth(), ih = (float)bmp->GetHeight();
            float scale = std::min(availW / iw, availH / ih);
            int dw = (int)(iw * scale), dh = (int)(ih * scale);
            int dx = (int)(marginX + (availW - dw) * 0.5f);
            int dy = (int)(marginY + (availH - dh) * 0.5f);
            {
                Gdiplus::Graphics g(hdc);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(bmp, dx, dy, dw, dh);
            }
            EndPage(hdc);
            EndDoc(hdc);
            ok = true;
        }
    }
    DeleteDC(hdc);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    return ok;
}

void run_after_capture(std::unique_ptr<Gdiplus::Bitmap> bmp, HWND owner, Config& cfg) {
    if (!bmp) return;
    uint32_t tasks = cfg.tasks;

    if (tasks & TaskAnnotate) {
        bool applied = false;
        auto edited = run_editor(bmp.get(), owner, &applied);
        if (applied && edited) bmp = std::move(edited);
    }

    bool copiedImage = false;
    if (tasks & TaskClipboard) {
        copiedImage = copy_image_to_clipboard(owner, bmp.get());
        if (!copiedImage) {
            MessageBoxW(owner, tr(S::ErrorClipboardBody), tr(S::AppTitle), MB_OK | MB_ICONWARNING);
        }
    }

    std::wstring saved_path;
    bool save_error = false;

    if (tasks & TaskSaveFile) {
        if (!ensure_directory(cfg.save_folder)) {
            MessageBoxW(owner, (trs(S::ErrorSaveBody) + cfg.save_folder).c_str(), tr(S::ErrorSaveTitle), MB_OK | MB_ICONERROR);
            save_error = true;
        } else {
            std::wstring base = expand_filename_template(cfg.filename_format);
            std::wstring full = make_unique_path(cfg.save_folder, base, cfg.image_format);
            if (save_bitmap(bmp.get(), full, cfg.image_format)) {
                saved_path = full;
                history_add(full, (int)bmp->GetWidth(), (int)bmp->GetHeight(), cfg.image_format, cfg.max_history);
            } else {
                save_error = true;
                MessageBoxW(owner, (trs(S::ErrorSaveBody) + full).c_str(), tr(S::ErrorSaveTitle), MB_OK | MB_ICONERROR);
            }
        }
    }

    if (tasks & TaskSaveDialog) {
        std::wstring chosen;
        if (show_save_dialog(owner, cfg, chosen)) {
            std::wstring fmt = path_ext(chosen);
            if (save_bitmap(bmp.get(), chosen, fmt)) {
                saved_path = chosen;
                history_add(chosen, (int)bmp->GetWidth(), (int)bmp->GetHeight(), fmt, cfg.max_history);
            } else {
                save_error = true;
                MessageBoxW(owner, (trs(S::ErrorSaveBody) + chosen).c_str(), tr(S::ErrorSaveTitle), MB_OK | MB_ICONERROR);
            }
        }
    }
    (void)format_from_path;

    if ((tasks & TaskCopyPath) && !saved_path.empty()) {
        copy_text_to_clipboard(owner, saved_path);
    }

    if (tasks & TaskExplorer) {
        if (!saved_path.empty()) open_in_explorer(saved_path);
        else if (!cfg.save_folder.empty() && PathIsDirectoryW(cfg.save_folder.c_str()))
            ShellExecuteW(owner, L"open", cfg.save_folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    if (tasks & TaskPin) {
        create_pin_window(bmp.get(), g_app.pin_counter++);
    }

    if (tasks & TaskPrint) {
        print_bitmap(bmp.get(), owner);
    }

    if (cfg.show_balloon && !save_error) {
        if (!saved_path.empty()) {
            app_notify(tr(S::BalloonSavedTitle), trs(S::BalloonSavedBody) + saved_path);
        } else if (copiedImage) {
            app_notify(tr(S::BalloonCopiedTitle), tr(S::BalloonCopiedBody));
        }
    }
}
