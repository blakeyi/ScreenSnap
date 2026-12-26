#include "tasks.h"
#include "util.h"
#include "i18n.h"
#include "editor/editor.h"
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

static bool show_save_dialog(HWND owner, const Shortcut& cfg, std::wstring& out_path) {
    wchar_t file[MAX_PATH * 2] = {0};
    std::wstring base = expand_filename_template(cfg.filename_format);
    std::wstring ext = cfg.image_format.empty() ? L"png" : cfg.image_format;
    std::wstring defaultName = base + L"." + ext;
    wcsncpy_s(file, defaultName.c_str(), _TRUNCATE);

    const wchar_t* filter = tr(S::SaveFilter);
    DWORD filterIndex = 1;
    if (ext == L"jpg") filterIndex = 2;
    else if (ext == L"bmp") filterIndex = 3;

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrTitle = tr(S::SaveDialogTitle);
    ofn.lpstrFilter = filter;
    ofn.lpstrDefExt = ext.c_str();
    ofn.nFilterIndex = filterIndex;
    ofn.lpstrFile = file;
    ofn.nMaxFile = _countof(file);
    ofn.lpstrInitialDir = cfg.save_folder.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return false;

    out_path = file;
    return true;
}

static std::wstring path_ext(const std::wstring& path) {
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    if (!ext || !*ext) return L"";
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
    BOOL accepted = PrintDlgW(&pd);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    HDC hdc = pd.hDC;
    if (!accepted || !hdc) return false;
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
                ok = g.DrawImage(bmp, dx, dy, dw, dh) == Gdiplus::Ok;
            }
            ok = ok && EndPage(hdc) > 0;
        }
        if (ok) ok = EndDoc(hdc) > 0;
        else AbortDoc(hdc);
    }
    DeleteDC(hdc);
    return ok;
}

void run_after_capture(std::unique_ptr<Gdiplus::Bitmap> bmp, HWND owner, const Shortcut& cfg) {
    if (!bmp) return;
    uint32_t tasks = cfg.tasks;

    if (tasks & TaskAnnotate) {
        int answer = cfg.editor_only() || !cfg.ask_annotate ? IDYES :
            MessageBoxW(owner, tr(S::AskAnnotatePrompt), tr(S::AppTitle), MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDYES) {
            bool applied = false, original = false;
            auto edited = run_editor(bmp.get(), owner, &applied, cfg.editor_only(), &original);
            if (g_app.exiting || cfg.editor_only()) return;
            if (applied && edited) bmp = std::move(edited);
            else if (!original) return;
        } else if (answer != IDNO) return;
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
                if (!history_add(full, (int)bmp->GetWidth(), (int)bmp->GetHeight(), cfg.image_format, g_app.cfg.max_history))
                    MessageBoxW(owner,tr(S::HistoryAddError),tr(S::AppTitle),MB_OK|MB_ICONWARNING);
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
                if (!history_add(chosen, (int)bmp->GetWidth(), (int)bmp->GetHeight(), fmt, g_app.cfg.max_history))
                    MessageBoxW(owner,tr(S::HistoryAddError),tr(S::AppTitle),MB_OK|MB_ICONWARNING);
            } else {
                save_error = true;
                MessageBoxW(owner, (trs(S::ErrorSaveBody) + chosen).c_str(), tr(S::ErrorSaveTitle), MB_OK | MB_ICONERROR);
            }
        }
    }

    if ((tasks & TaskCopyPath) && !saved_path.empty()) {
        if (!copy_text_to_clipboard(owner, saved_path))
            MessageBoxW(owner, tr(S::ErrorClipboardBody), tr(S::AppTitle), MB_OK | MB_ICONWARNING);
    }

    if ((tasks & TaskExplorer) && !saved_path.empty()) open_in_explorer(saved_path);

    if (tasks & TaskPin) {
        create_pin_window(bmp.get(), g_app.pin_counter++);
    }

    if (tasks & TaskPrint) {
        print_bitmap(bmp.get(), owner);
    }

    if (g_app.cfg.show_balloon && !save_error) {
        if (!saved_path.empty()) {
            app_notify(tr(S::BalloonSavedTitle), trs(S::BalloonSavedBody) + saved_path);
        } else if (copiedImage) {
            app_notify(tr(S::BalloonCopiedTitle), tr(S::BalloonCopiedBody));
        }
    }
}
