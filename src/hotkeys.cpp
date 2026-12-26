#include "hotkeys.h"

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

void hotkeys_release(HWND hwnd) {
    if (!hwnd) return;
    for (int i = 0; i < kHotkeyCount; ++i) {
        UnregisterHotKey(hwnd, i + 1);
    }
}

void hotkeys_apply(HWND hwnd, const Config& cfg, std::vector<int>& failed_indices) {
    failed_indices.clear();
    if (!hwnd) return;
    hotkeys_release(hwnd);
    for (int i = 0; i < kHotkeyCount; ++i) {
        const auto& hk = cfg.hotkeys[i];
        if (hk.empty()) continue;
        if (!RegisterHotKey(hwnd, i + 1, hk.modifiers | MOD_NOREPEAT, hk.vk)) {
            failed_indices.push_back(i);
        }
    }
}
