#include "i18n.h"
#include "config.h"
#include <windows.h>

struct Entry { const wchar_t* zh; const wchar_t* en; };

static Lang g_mode = Lang::Auto;

static const Entry kTable[] = {
    /* AppTitle */ { L"ScreenSnap 截图", L"ScreenSnap" },
    /* CaptureGroup */ { L"屏幕捕获", L"Capture" },
    /* TasksGroup */ { L"捕获后任务（按顺序执行）", L"After Capture Tasks (in order)" },
    /* SettingsGroup */ { L"常规设置", L"General Settings" },
    /* HotkeysGroup */ { L"全局热键", L"Global Hotkeys" },
    /* CaptureRegion */ { L"矩形区域", L"Region" },
    /* CaptureFullscreen */ { L"全屏", L"Fullscreen" },
    /* CaptureActiveWindow */ { L"活动窗口", L"Active window" },
    /* CaptureMonitor */ { L"指定显示器", L"Monitor" },
    /* CaptureLastRegion */ { L"上次区域", L"Last region" },
    /* CaptureWindow */ { L"点击选窗", L"Pick window" },
    /* CaptureLastRegionDisabled */ { L"尚无上次区域", L"No Last Region Yet" },
    /* TaskAnnotate */ { L"绘图标注", L"Draw" },
    /* TaskClipboard */ { L"复制图片", L"Copy image" },
    /* TaskSave */ { L"保存文件", L"Save file" },
    /* TaskSaveAs */ { L"另存为", L"Save as" },
    /* TaskCopyPath */ { L"复制路径", L"Copy path" },
    /* TaskExplorer */ { L"在资源管理器中显示", L"Show in Windows Explorer" },
    /* TaskPin */ { L"贴到屏幕", L"Pin to screen" },
    /* TaskPrint */ { L"打印", L"Print" },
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
    /* HotkeyHint */ { L"按组合键后应用，退格键清除。", L"Press a shortcut or Backspace to clear." },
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
    /* ErrorClipboardBody */ { L"写入剪贴板失败，请重试。", L"Failed to write to the clipboard." },
    /* SaveDialogTitle */ { L"另存截图", L"Save Screenshot As" },
    /* SaveFilter */ { L"PNG 图像 (*.png)\0*.png\0JPEG 图像 (*.jpg)\0*.jpg\0BMP 位图 (*.bmp)\0*.bmp\0", L"PNG Image (*.png)\0*.png\0JPEG Image (*.jpg)\0*.jpg\0Bitmap (*.bmp)\0*.bmp\0" },
    /* HistoryTitle */ { L"截图与录制历史", L"Capture History" },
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
    /* ConfirmClearBody */ { L"确定清空所有历史记录吗？（不会删除磁盘上的文件）", L"Clear all history entries? (Files on disk are kept.)" },
    /* HistoryEmpty */ { L"暂无历史记录", L"No history yet" },
    /* EditorTitle */ { L"标注编辑器 - Enter 完成，Esc 取消本次截图", L"Image Editor - Enter Apply, Esc Cancel Capture" },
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
    /* EdHint */ { L"Ctrl+C 复制图片 · Ctrl+Z 撤销 · Ctrl+Y 重做", L"Ctrl+C Copy · Ctrl+Z Undo · Ctrl+Y Redo" },
    /* EdTextPrompt */ { L"请输入标注文字：", L"Enter annotation text:" },
    /* EdTextTitle */ { L"文字标注", L"Text Annotation" },
    /* EdDelete */ { L"删除", L"Delete" },
    /* PinHint */ { L"贴图：左键拖动，滚轮缩放，双击或右键关闭", L"Pin: drag to move, wheel to zoom, double-click or right-click to close" },
    /* FolderDialogTitle */ { L"选择截图保存目录", L"Choose Screenshot Folder" },
    /* LblShowBalloon */ { L"完成后显示托盘气泡通知", L"Show tray notification after capture" },
    /* Options */ { L"选项", L"Options" },
    /* AskAnnotate */ { L"标注前先询问", L"Ask before annotating" },
    /* AskAnnotatePrompt */ { L"要先标注截图吗？选“否”使用原图，选“取消”终止本次截图。", L"Annotate this capture? No uses the original. Cancel stops all outputs." },
    /* IncludeFrame */ { L"窗口截图包含标题栏和边框", L"Include window title and borders" },
    /* StartHidden */ { L"启动时隐藏到托盘", L"Start in the tray" },
    /* AutoStart */ { L"开机自启动", L"Start with Windows" },
    /* AutoStartError */ { L"其他设置已保存，无法更新开机自启动。", L"Other settings saved. Could not update Windows startup." },
    /* CaptureSelected */ { L"截图", L"Capture" },
    /* Rules */ { L"快捷键", L"Shortcuts" },
    /* Add */ { L"新增", L"Add" },
    /* EditRule */ { L"编辑快捷键", L"Edit shortcut" },
    /* Enabled */ { L"已启用", L"Enabled" },
    /* Disabled */ { L"已停用", L"Disabled" },
    /* Key */ { L"快捷键", L"Shortcut" },
    /* Mode */ { L"截图方式", L"Capture mode" },
    /* DrawingTip */ { L"勾选“绘图标注”可在截图后编辑图片", L"Select Draw to edit captures" },
    /* DrawingOnlyTip */ { L"绘图后按 Enter 复制，Esc 取消", L"After drawing, Enter copies, Esc cancels" },
    /* DrawingTitle */ { L"绘图标注 - Enter 复制并关闭，Esc 取消", L"Draw & annotate - Enter to copy and close, Esc to cancel" },
    /* CopyDone */ { L"复制并关闭", L"Copy and close" },
    /* Outputs */ { L"输出目标", L"Destinations" },
    /* Multi */ { L"可多选", L"Select one or more" },
    /* FileSettings */ { L"文件设置", L"File settings" },
    /* AfterSave */ { L"保存后", L"After save" },
    /* Filename */ { L"文件名", L"Filename" },
    /* Remove */ { L"删除", L"Delete" },
    /* Duplicate */ { L"复制为新快捷键", L"Duplicate" },
    /* Save */ { L"保存", L"Save" },
    /* Revert */ { L"撤销更改", L"Discard changes" },
    /* Record */ { L"请按下组合键…", L"Press a shortcut…" },
    /* Unbound */ { L"未绑定", L"Unassigned" },
    /* NoOutput */ { L"未选择输出", L"No output" },
    /* DisableEmptyRule */ { L"这条快捷键没有输出目标。要停用它并继续保存其他更改吗？\n\n选“否”可返回选择输出目标。", L"This shortcut has no destination. Disable it and continue saving your changes?\n\nChoose No to go back and select a destination." },
    /* MissingOutput */ { L"尚未保存。请为这条快捷键选择输出目标或停用它。", L"Not saved. Choose a destination or disable this shortcut." },
    /* InvalidRule */ { L"请设置快捷键，并至少选择一个输出目标。", L"Set a shortcut and choose at least one output." },
    /* BadFolder */ { L"请填写完整的保存目录和文件名。", L"Enter an absolute folder path and a filename." },
    /* DuplicateKey */ { L"该快捷键已被其他规则或主窗口占用。", L"Another rule or the main window already uses this shortcut." },
    /* ConfigError */ { L"无法保存配置，请检查程序目录是否可写。", L"Cannot save settings. Check write access to the app folder." },
    /* Unsaved */ { L"保存对快捷键和设置的更改吗？", L"Save changes to shortcuts and settings?" },
    /* Conflict */ { L"快捷键被占用", L"Shortcut unavailable" },
    /* MonitorMissing */ { L"指定的显示器未连接，请重新选择。", L"Monitor disconnected. Select another monitor." },
    /* Run */ { L"立即截图", L"Capture now" },
    /* Saved */ { L"已保存", L"Saved" },
    /* EmptyRules */ { L"点击“新增”创建快捷键", L"Choose Add to create a shortcut" },
    /* ShortcutTip */ { L"点击输入框后按组合键，退格键清除。", L"Click the field and press a shortcut. Backspace clears it." },
    /* Changes */ { L"更改将在保存后生效", L"Save to apply changes" },
    /* SummaryClipboard */ { L"剪贴板", L"Clipboard" },
    /* SummarySave */ { L"文件", L"File" },
    /* SummaryPin */ { L"贴图", L"Pin" },
    /* SummaryPath */ { L"路径", L"Path" },
    /* MainKey */ { L"打开主窗口", L"Show main window" },
    /* Back */ { L"返回", L"Back" },
    /* Frame */ { L"包含窗口边框", L"Include window frame" },
    /* UseOriginal */ { L"使用原图", L"Use original" },
    /* HistoryWriteError */ { L"无法更新历史记录。请检查 history.ini 的权限或占用情况。", L"Cannot update history. Check permissions or locks on history.ini." },
    /* HistoryAddError */ { L"文件已保存，但历史记录写入失败。", L"File saved, but the history entry could not be written." },
    /* VisibleFallback */ { L"无法获取窗口完整内容。是否仅截取屏幕可见区域？其他窗口可能出现在截图中。", L"Full window capture failed. Capture visible screen pixels instead? Other windows may appear." },
};
static_assert(_countof(kTable) == (int)S::Count);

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

const wchar_t* capture_name(CaptureType type) {
    static const S modes[] = {S::CaptureRegion, S::CaptureFullscreen, S::CaptureActiveWindow,
                              S::CaptureMonitor, S::CaptureLastRegion, S::CaptureWindow};
    return tr(modes[(int)type]);
}

std::wstring shortcut_summary(const Shortcut& r) {
    std::wstring text = capture_name(r.type);
    if (r.type == CaptureType::Monitor) text += L" " + std::to_wstring(r.monitor + 1);
    text += L"  →  ";
    if (!r.enabled) return text + tr(S::Disabled);
    static const struct { uint32_t bit; S label; } outputs[] = {
        {TaskAnnotate, S::TaskAnnotate}, {TaskClipboard, S::SummaryClipboard}, {TaskSaveFile, S::SummarySave},
        {TaskPin, S::SummaryPin}, {TaskSaveDialog, S::TaskSaveAs},
        {TaskPrint, S::TaskPrint}, {TaskCopyPath, S::SummaryPath}
    };
    bool first = true;
    for (auto item : outputs) {
        if (!(r.tasks & item.bit)) continue;
        if (!first) text += L" + ";
        text += tr(item.label);
        first = false;
    }
    return first ? text + tr(S::NoOutput) : text;
}
