#pragma once
#include <windows.h>
#include <gdiplus.h>

namespace drawing {
enum EdTool { TSelect = 0, TRect, TEllipse, TLine, TArrow, TPen, THighlight, TMosaic, TText, TCount };
constexpr int kToolbarH = 112;
constexpr int kColorCount = 8;

#define IDC_ED_TOOLS     4100
#define IDC_ED_UNDO      4120
#define IDC_ED_REDO      4121
#define IDC_ED_CLEAR     4122
#define IDC_ED_DELSEL    4123
#define IDC_ED_OK        4124
#define IDC_ED_CANCEL    4125
#define IDC_ED_ORIGINAL  4126
#define IDC_ED_COLORS    4130
#define IDC_ED_WIDTH     4150
#define IDC_ED_TEXTEDIT  4160

inline const Gdiplus::Color kPalette[kColorCount] = {
    Gdiplus::Color(255, 235, 59, 59),   // red
    Gdiplus::Color(255, 255, 145, 0),   // orange
    Gdiplus::Color(255, 255, 205, 0),   // yellow
    Gdiplus::Color(255, 34, 197, 94),   // green
    Gdiplus::Color(255, 0, 145, 255),   // blue
    Gdiplus::Color(255, 140, 82, 255),  // purple
    Gdiplus::Color(255, 255, 255, 255), // white
    Gdiplus::Color(255, 20, 20, 20)     // black
};
inline constexpr float kWidths[] = { 2, 3, 5, 8, 12, 16, 24 };
constexpr int kWidthCount = (int)(sizeof(kWidths) / sizeof(kWidths[0]));

struct Toolbar {
    HWND hint = nullptr;
    HFONT font = nullptr;
    int dpi = 96;
    int height = kToolbarH;
    bool compact = false;
    EdTool tool = TRect;
    Gdiplus::Color color = kPalette[0];
    float width = 3;
    int px(int value) const { return MulDiv(value, dpi, 96); }
    void create(HWND hwnd, bool copyOnDone);
    void layout(HWND hwnd, int clientWidth, int deviceDpi);
    void refresh(HWND hwnd, bool undo, bool redo, bool haveShapes, bool selected);
    void draw(const DRAWITEMSTRUCT& item) const;
    void background(Gdiplus::Graphics& g, int clientWidth) const;
    ~Toolbar();
};
} // namespace drawing
