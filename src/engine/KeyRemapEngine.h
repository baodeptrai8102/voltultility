#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

struct KeyCatalogItem {
    uint16_t scancode = 0;       // 0x0000 = disabled (only valid for target); extended uses 0xE0xx
    const wchar_t* label = L"";
    bool isLoginCritical = false;
};

struct KeyRemapRule {
    uint16_t sourceScan = 0;
    uint16_t targetScan = 0;     // 0x0000 = disable key
};

struct KeyRemapPreset {
    const wchar_t* title = L"";
    const wchar_t* subtitle = L"";
    uint16_t sourceScan = 0;
    uint16_t targetScan = 0;
};

struct KeyRemapResult {
    bool ok = false;
    bool needsAdmin = false;
    std::wstring message;
};

class KeyRemapEngine final {
public:
    static const std::vector<KeyCatalogItem>& SourceKeyCatalog();
    static const std::vector<KeyCatalogItem>& TargetKeyCatalog();
    static const std::vector<KeyRemapPreset>& CommonPresets();

    static std::wstring FormatKeyLabel(uint16_t scancode, bool asTarget = false);
    static std::wstring FormatScanHex(uint16_t scancode);
    static uint16_t ScancodeFromWin32LParam(int64_t lParam) noexcept;
    static bool IsLoginCriticalKey(uint16_t scancode) noexcept;

    // Pure binary codec matching Microsoft Scancode Map specification.
    static std::vector<uint8_t> EncodeScancodeMap(const std::vector<KeyRemapRule>& rules);
    static bool DecodeScancodeMap(const std::vector<uint8_t>& bytes, std::vector<KeyRemapRule>& outRules);

    // Safety validation (duplicate source, login-critical lock guard).
    static KeyRemapResult ValidateRules(const std::vector<KeyRemapRule>& rules, std::wstring* outWarning = nullptr);

    // Real HKLM\SYSTEM\CurrentControlSet\Control\Keyboard Layout\Scancode Map I/O.
    static bool ReadCurrentRules(std::vector<KeyRemapRule>& outRules, bool* outExisted = nullptr, std::wstring* outError = nullptr);
    static KeyRemapResult ApplyRulesToWindows(const std::vector<KeyRemapRule>& rules);
    static KeyRemapResult RestoreOriginalFromBackup();
};

} // namespace volt
