#include "hotkeys.h"
#include <set>

static std::vector<int> registered;

HotkeyDef key_for_id(const Config& cfg, int id) {
    if (id == kMainKeyId) return cfg.main_key;
    if (id >= kRecordKeyId && id < kRecordKeyId + 4) return cfg.recording.keys[id - kRecordKeyId];
    auto* rule = shortcut_for_id(cfg, id);
    return rule ? rule->key : HotkeyDef{};
}

int recording_conflict(const Config& cfg) {
    for (int i = 0; i < 4; ++i) {
        auto key = cfg.recording.keys[i];
        if (key.empty()) continue;
        for (int id = 1; id < kRecordKeyId + i; ++id) {
            auto other = key_for_id(cfg, id);
            if (other.vk == key.vk && other.modifiers == key.modifiers) return i;
        }
    }
    return -1;
}

const Shortcut* shortcut_for_id(const Config& cfg, int id) {
    if (id < 1 || id > (int)cfg.shortcuts.size()) return nullptr;
    auto& shortcut = cfg.shortcuts[id - 1];
    return shortcut.enabled && !shortcut.key.empty() ? &shortcut : nullptr;
}

int duplicate_key(const Config& cfg) {
    std::set<UINT> keys;
    auto add = [&](HotkeyDef key) { return keys.insert(MAKELONG(key.vk, key.modifiers)).second; };
    if (!cfg.main_key.empty()) add(cfg.main_key);
    for (int i = 1; i <= (int)cfg.shortcuts.size(); ++i) {
        auto* rule = shortcut_for_id(cfg, i);
        if (rule && !add(rule->key)) return i;
    }
    return 0;
}

void hotkeys_release(HWND hwnd) {
    if (!hwnd) return;
    for (int id : registered)
        UnregisterHotKey(hwnd, id);
    registered.clear();
}

void hotkeys_apply(HWND hwnd, const Config& cfg, std::vector<int>& failed) {
    failed.clear();
    if (!hwnd) return;
    hotkeys_release(hwnd);
    auto bind = [&](int id, HotkeyDef hk) {
        if (RegisterHotKey(hwnd, id, hk.modifiers | MOD_NOREPEAT, hk.vk))
            registered.push_back(id);
        else
            failed.push_back(id);
    };
    if (!cfg.main_key.empty()) bind(kMainKeyId, cfg.main_key);
    for (int i = 0; i < 2; ++i)
        if (!cfg.recording.keys[i].empty()) bind(kRecordKeyId + i, cfg.recording.keys[i]);
    for (int i = 1; i <= (int)cfg.shortcuts.size(); ++i)
        if (auto* rule = shortcut_for_id(cfg, i)) bind(i, rule->key);
}
