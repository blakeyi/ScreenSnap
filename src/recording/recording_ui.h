#pragma once
#include "recorder.h"
#include "resource.h"

namespace recording {
bool busy();
using RevealFile = bool (*)(const std::wstring&);
void launch(bool gif, bool (*select_area)(Options&), RevealFile reveal,
            std::unique_ptr<FrameSource> source = nullptr);
bool control(int id);
bool handle_key(int id, LPARAM keys);
void interrupt();
void check_controls();
void check_recovery();
std::wstring tray_status();
void add_menu(HMENU menu);
void settings(HWND owner, Config& draft);
bool request_exit();
void shutdown();
} // namespace recording
