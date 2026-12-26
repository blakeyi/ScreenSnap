#include "i18n.h"
#include <windows.h>

struct Entry { const wchar_t* zh; const wchar_t* en; };

static Lang g_mode = Lang::Auto;

static const Entry kTable[(int)S::Count] = {
    /* AppTitle */ { L"ScreenSnap 截图", L"ScreenSnap" },
    /* CaptureGroup */ { L"屏幕捕获", L"Capture" },
    /* TasksGroup */ { L"捕获后任务（按顺序执行）", L"After Capture Tasks (in order)" },
    /* SettingsGroup */ { L"常规设置", L"General Settings" },
    /* HotkeysGroup */ { L"全局热键", L"Global Hotkeys" },
    /* CaptureRegion */ { L"矩形区域截图", L"Capture Region" },
    /* CaptureFullscreen */ { L"全屏截图", L"Capture Fullscreen" },
    /* CaptureActiveWindow */ { L"活动窗口截图", L"Capture Active Window" },
    /* CaptureMonitor */ { L"显示器截图", L"Capture Monitor" },
    /* CaptureLastRegion */ { L"上次区域截图", L"Capture Last Region" },
    /* CaptureWindow */ { L"点击选择窗口", L"Capture Window (Click)" },
    /* CaptureLastRegionDisabled */ { L"尚无上次区域", L"No Last Region Yet" },
    /* TaskAnnotate */ { L"打开标注编辑器", L"Annotate image" },
    /* TaskClipboard */ { L"复制图像到剪贴板", L"Copy image to clipboard" },
    /* TaskSave */ { L"自动保存到文件", L"Save image to file" },
    /* TaskSaveAs */ { L"另存为（弹出对话框）", L"Save to file with dialog" },
    /* TaskCopyPath */ { L"复制文件路径到剪贴板", L"Copy file path to clipboard" },
    /* TaskExplorer */ { L"在资源管理器中显示", L"Show in Windows Explorer" },
    /* TaskPin */ { L"固定到屏幕（置顶贴图）", L"Pin image to screen" },
    /* TaskPrint */ { L"发送到打印机打印", L"Send image to printer" },
    /* LblLanguage */ { L"界面语言", L"Language" },
    /* LblSaveFolder */ { L"保存目录", L"Save folder" },
    /* BtnBrowse */ { L"浏览...", L"Browse..." },
    /* LblFileName */ { L"文件名模板", L"File name format" },
    /* LblFormat */ { L"图像格式", L"Image format" },
    /* LblHotkeyRegion */ { L"区域截图", L"Capture region" },
    /* LblHotkeyFullscreen */ { L"全屏截图", L"Capture fullscreen" },
    /* LblHotkeyActiveWindow */ { L"活动窗口截图", L"Active window" },
    /* LblHotkeyLastRegion */ { L"上次区域", L"Last region" },
    /* LblHotkeyMainWindow */ { L"打开主窗口", L"Open main window" },
    /* BtnApplyHotkeys */ { L"应用热键", L"Apply Hotkeys" },
    /* HotkeyHint */ { L"提示：直接点击热键框并按下组合键（含 PrintScreen），再点击“应用热键”。模板变量：%y %mo %d %h %mi %s。",
                     L"Tip: click a hotkey box, press keys, then click Apply. Template vars: %y %mo %d %h %mi %s." },
    /* BtnHistory */ { L"历史记录", L"History" },
    /* BtnHideToTray */ { L"最小化到托盘", L"Hide to Tray" },
    /* BtnExit */ { L"退出程序", L"Exit" },
    /* MenuCapture */ { L"屏幕捕获", L"Capture" },
    /* MenuTasks */ { L"捕获后任务", L"After Capture Tasks" },
    /* MenuLanguage */ { L"语言 / Language", L"Language / 语言" },
    /* MenuOpenMain */ { L"打开主窗口", L"Open Main Window" },
    /* MenuExit */ { L"退出 ScreenSnap", L"Exit ScreenSnap" },
    /* LangAuto */ { L"跟随系统（自动）", L"Auto (System Default)" },
    /* LangZh */ { L"简体中文", L"Simplified Chinese" },
    /* LangEn */ { L"English", L"English" },
    /* MonitorPrefix */ { L"显示器 ", L"Monitor " },
    /* HotkeyConflictTitle */ { L"热键冲突", L"Hotkey Conflict" },
    /* HotkeyConflictMsg */ { L"部分全局热键注册失败（可能被系统或其他软件占用）。请更换组合键后重试。", L"Some global hotkeys could not be registered (used by Windows or another app). Please choose different combinations." },
    /* HotkeyApplied */ { L"全局热键已应用。", L"Global hotkeys have been applied." },
    /* HotkeyParseFailed */ { L"无法识别的热键，请重新输入。", L"Unrecognized hotkey, please try again." },
    /* BalloonSavedTitle */ { L"截图已保存", L"Screenshot saved" },
    /* BalloonSavedBody */ { L"文件已保存到：", L"Saved to: " },
    /* BalloonCopiedTitle */ { L"已复制到剪贴板", L"Copied to clipboard" },
    /* BalloonCopiedBody */ { L"截图图像已复制，可直接粘贴。", L"The screenshot is ready to paste." },
    /* BalloonCaptureCancelled */ { L"已取消截图", L"Capture cancelled" },
    /* ErrorSaveTitle */ { L"保存失败", L"Save Failed" },
    /* ErrorSaveBody */ { L"无法将截图写入目标路径，请检查目录权限或磁盘空间：\n", L"Could not write the screenshot to the target path:\n" },
    /* ErrorClipboardBody */ { L"写入剪贴板失败，请重试。", L"Failed to write image to clipboard." },
    /* SaveDialogTitle */ { L"另存截图", L"Save Screenshot As" },
    /* SaveFilter */ { L"PNG 图像 (*.png)\0*.png\0JPEG 图像 (*.jpg)\0*.jpg\0BMP 位图 (*.bmp)\0*.bmp\0", L"PNG Image (*.png)\0*.png\0JPEG Image (*.jpg)\0*.jpg\0Bitmap (*.bmp)\0*.bmp\0" },
    /* HistoryTitle */ { L"截图历史记录", L"Screenshot History" },
    /* ColTime */ { L"时间", L"Time" },
    /* ColFile */ { L"文件路径", L"File Path" },
    /* ColSize */ { L"尺寸", L"Size" },
    /* ColFormat */ { L"格式", L"Format" },
    /* BtnOpen */ { L"打开文件", L"Open" },
    /* BtnExplorer */ { L"在目录中显示", L"Show in Folder" },
    /* BtnCopyPath */ { L"复制路径", L"Copy Path" },
    /* BtnDelete */ { L"删除记录", L"Delete Entry" },
    /* BtnClearAll */ { L"清空历史", L"Clear All" },
    /* BtnClose */ { L"关闭", L"Close" },
    /* ConfirmClearTitle */ { L"清空历史记录", L"Clear History" },
    /* ConfirmClearBody */ { L"确定清空所有历史记录吗？（不会删除磁盘上的图片文件）", L"Clear all history entries? (Image files on disk are not deleted.)" },
    /* HistoryEmpty */ { L"暂无历史记录", L"No history yet" },
    /* EditorTitle */ { L"标注编辑器 - Enter 完成，Esc 取消标注", L"Image Editor - Enter Apply, Esc Cancel" },
    /* EdSelect */ { L"选择", L"Select" },
    /* EdRect */ { L"矩形", L"Rect" },
    /* EdEllipse */ { L"椭圆", L"Ellipse" },
    /* EdLine */ { L"直线", L"Line" },
    /* EdArrow */ { L"箭头", L"Arrow" },
    /* EdPen */ { L"画笔", L"Pen" },
    /* EdHighlight */ { L"高亮", L"Highlight" },
    /* EdMosaic */ { L"马赛克", L"Mosaic" },
    /* EdText */ { L"文字", L"Text" },
    /* EdUndo */ { L"撤销", L"Undo" },
    /* EdRedo */ { L"重做", L"Redo" },
    /* EdClear */ { L"清空", L"Clear" },
    /* EdOk */ { L"完成", L"Done" },
    /* EdCancel */ { L"取消", L"Cancel" },
    /* EdColor */ { L"颜色", L"Color" },
    /* EdWidth */ { L"粗细", L"Size" },
    /* EdHint */ { L"工具：选择后可拖动/Delete删除图形；滚轮微调；Ctrl+Z 撤销，Ctrl+Y 重做", L"Select to drag/Delete shapes; Ctrl+Z Undo, Ctrl+Y Redo" },
    /* EdTextPrompt */ { L"请输入标注文字：", L"Enter annotation text:" },
    /* EdTextTitle */ { L"文字标注", L"Text Annotation" },
    /* EdDelete */ { L"删除所选", L"Delete" },
    /* PinHint */ { L"贴图：左键拖动，滚轮缩放，双击或右键关闭", L"Pin: drag to move, wheel to zoom, double-click or right-click to close" },
    /* FolderDialogTitle */ { L"选择截图保存目录", L"Choose Screenshot Folder" },
    /* LblShowBalloon */ { L"完成后显示托盘气泡通知", L"Show tray notification after capture" },
};

void i18n_init(Lang mode) { g_mode = mode; }
void i18n_set(Lang mode) { g_mode = mode; }
Lang i18n_mode() { return g_mode; }

Lang i18n_effective() {
    if (g_mode != Lang::Auto) return g_mode;
    LANGID lid = GetUserDefaultUILanguage();
    WORD primary = PRIMARYLANGID(lid);
    if (primary == LANG_CHINESE) return Lang::ZhCN;
    return Lang::EnUS;
}

bool i18n_is_zh() { return i18n_effective() == Lang::ZhCN; }

const wchar_t* tr(S id) {
    int idx = (int)id;
    if (idx < 0 || idx >= (int)S::Count) return L"";
    return i18n_is_zh() ? kTable[idx].zh : kTable[idx].en;
}

std::wstring trs(S id) { return std::wstring(tr(id)); }
