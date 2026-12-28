#pragma once
#include "config.h"
#include "resource.h"
#include <gdiplus.h>
#include <memory>

namespace shortcuts {
constexpr int width = 980, height = 610, rail = 342, rowHeight = 58;
constexpr COLORREF sidebar = RGB(246, 248, 251);
struct Output {
    uint32_t task;
    S label;
    int icon;
};
constexpr Output outputs[] = {
    {TaskClipboard, S::TaskClipboard, IDR_PNG_CLIPBOARD}, {TaskAnnotate, S::TaskAnnotate, IDR_PNG_EDIT},
    {TaskPin, S::TaskPin, IDR_PNG_PIN}, {TaskSaveFile, S::TaskSave, IDR_PNG_SAVE},
    {TaskSaveDialog, S::TaskSaveAs, IDR_PNG_SAVEAS}, {TaskPrint, S::TaskPrint, IDR_PNG_PRINT}
};
constexpr int outputCount = (int)_countof(outputs);
static_assert(IDC_TASK_FIRST + outputCount <= IDC_EXPLORE);

struct View {
    Config draft;
    int selected = 0;
    bool settings = false;
    bool dirty = false;
    bool auto_start = false;
    bool saved_auto_start = false;
    bool syncing = false;
    HWND recording = nullptr;
    std::wstring feedback;
    bool warning = false;
    int dpi = 96;
    HFONT regular = nullptr, small = nullptr, bold = nullptr, title = nullptr;
    HBRUSH background = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> icons[IDR_PNG_CAMERA - IDR_PNG_REGION + 1];

    // The two recording actions always follow the editable screenshot rules.
    int row_count() const { return (int)draft.shortcuts.size() + 2; }
    int recording_index() const {
        int index = selected - (int)draft.shortcuts.size();
        return index == 0 || index == 1 ? index : -1;
    }
    Shortcut* current() {
        return selected >= 0 && selected < (int)draft.shortcuts.size() ? &draft.shortcuts[selected] : nullptr;
    }
    int px(int v) const { return MulDiv(v, dpi, 96); }
    void fonts(int newDpi);
    void release();
    void paint(HDC dc);
    void draw_combo(HWND field, HDC dc);
    void draw_item(const DRAWITEMSTRUCT& item);
};
} // namespace shortcuts
