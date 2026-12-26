#pragma once
#include <string>

enum class Lang { Auto, ZhCN, EnUS };

enum class S {
    AppTitle = 0,
    CaptureGroup, TasksGroup, SettingsGroup, HotkeysGroup,
    CaptureRegion, CaptureFullscreen, CaptureActiveWindow, CaptureMonitor,
    CaptureLastRegion, CaptureWindow, CaptureLastRegionDisabled,
    TaskAnnotate, TaskClipboard, TaskSave, TaskSaveAs,
    TaskCopyPath, TaskExplorer, TaskPin, TaskPrint,
    LblLanguage, LblSaveFolder, BtnBrowse, LblFileName, LblFormat,
    LblHotkeyRegion, LblHotkeyFullscreen, LblHotkeyActiveWindow,
    LblHotkeyLastRegion, LblHotkeyMainWindow,
    BtnApplyHotkeys, HotkeyHint, BtnHistory, BtnHideToTray, BtnExit,
    MenuCapture, MenuTasks, MenuLanguage, MenuOpenMain, MenuExit,
    LangAuto, LangZh, LangEn,
    MonitorPrefix,
    HotkeyConflictTitle, HotkeyConflictMsg, HotkeyApplied,
    HotkeyParseFailed,
    BalloonSavedTitle, BalloonSavedBody, BalloonCopiedTitle, BalloonCopiedBody,
    BalloonCaptureCancelled,
    ErrorSaveTitle, ErrorSaveBody, ErrorClipboardBody,
    SaveDialogTitle, SaveFilter,
    HistoryTitle, ColTime, ColFile, ColSize, ColFormat,
    BtnOpen, BtnExplorer, BtnCopyPath, BtnDelete, BtnClearAll, BtnClose,
    ConfirmClearTitle, ConfirmClearBody, HistoryEmpty,
    EditorTitle, EdSelect, EdRect, EdEllipse, EdLine, EdArrow, EdPen,
    EdHighlight, EdMosaic, EdText, EdUndo, EdRedo, EdClear, EdOk, EdCancel,
    EdColor, EdWidth, EdHint, EdTextPrompt, EdTextTitle, EdDelete,
    PinHint,
    FolderDialogTitle,
    LblShowBalloon,
    Count
};

void i18n_init(Lang mode);
void i18n_set(Lang mode);
Lang i18n_mode();
Lang i18n_effective();
bool i18n_is_zh();
const wchar_t* tr(S id);
std::wstring trs(S id);
