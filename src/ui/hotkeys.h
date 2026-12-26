#pragma once
#include <windows.h>
#include <vector>
#include "config.h"

void hotkeys_apply(HWND hwnd, const Config& cfg, std::vector<int>& failed_indices);
void hotkeys_release(HWND hwnd);

constexpr int kMainKeyId = kMaxShortcuts + 1;
constexpr int kRecordKeyId = kMainKeyId + 1;
HotkeyDef key_for_id(const Config& cfg, int id);
int recording_conflict(const Config& cfg);
const Shortcut* shortcut_for_id(const Config& cfg, int id);
int duplicate_key(const Config& cfg);
