#pragma once
#include <windows.h>
#include <vector>
#include "config.h"

void hotkeys_apply(HWND hwnd, const Config& cfg, std::vector<int>& failed_indices);
void hotkeys_release(HWND hwnd);
