#include "engine/KeyRemapEngine.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <unordered_set>

#include "core/BackupManager.h"

namespace volt {
namespace {

constexpr const wchar_t* kKeyLayoutSubKey = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layout";
constexpr const wchar_t* kScancodeValueName = L"Scancode Map";
constexpr const char* kBackupRegKey = "HKLM\\SYSTEM\\CurrentControlSet\\Control\\Keyboard Layout\\Scancode Map";

const std::vector<KeyCatalogItem>& BuildSourceCatalog() {
    static const std::vector<KeyCatalogItem> kItems = {
        {0x003A, L"Caps Lock", false},
        {0x0001, L"Esc", true},
        {0x000F, L"Tab", false},
        {0x000E, L"Backspace", true},
        {0x001C, L"Enter", true},
        {0x0039, L"Space", false},
        {0x001D, L"Left Ctrl", true},
        {0xE01D, L"Right Ctrl", true},
        {0x002A, L"Left Shift", false},
        {0x0036, L"Right Shift", false},
        {0x0038, L"Left Alt", true},
        {0xE038, L"Right Alt", true},
        {0xE05B, L"Windows trái", true},
        {0xE05C, L"Windows phải", false},
        {0xE05D, L"Menu (Apps)", false},
        {0xE052, L"Insert", false},
        {0xE053, L"Delete", true},
        {0xE047, L"Home", false},
        {0xE04F, L"End", false},
        {0xE049, L"Page Up", false},
        {0xE051, L"Page Down", false},
        {0x0046, L"Scroll Lock", false},
        {0x0045, L"Num Lock", false},
        {0xE048, L"Mũi tên Lên", false},
        {0xE050, L"Mũi tên Xuống", false},
        {0xE04B, L"Mũi tên Trái", false},
        {0xE04D, L"Mũi tên Phải", false},
        {0x003B, L"F1", false},
        {0x003C, L"F2", false},
        {0x003D, L"F3", false},
        {0x003E, L"F4", false},
        {0x003F, L"F5", false},
        {0x0040, L"F6", false},
        {0x0041, L"F7", false},
        {0x0042, L"F8", false},
        {0x0043, L"F9", false},
        {0x0044, L"F10", false},
        {0x0057, L"F11", false},
        {0x0058, L"F12", false},
        {0x0029, L"` (Tilde)", false},
        {0x000C, L"-", false},
        {0x000D, L"=", false},
        {0x001A, L"[", false},
        {0x001B, L"]", false},
        {0x002B, L"\\", false},
        {0x0027, L";", false},
        {0x0028, L"'", false},
        {0x0033, L",", false},
        {0x0034, L".", false},
        {0x0035, L"/", false},
        // Letters A-Z
        {0x001E, L"A", false}, {0x0030, L"B", false}, {0x002E, L"C", false}, {0x0020, L"D", false},
        {0x0012, L"E", false}, {0x0021, L"F", false}, {0x0022, L"G", false}, {0x0023, L"H", false},
        {0x0017, L"I", false}, {0x0024, L"J", false}, {0x0025, L"K", false}, {0x0026, L"L", false},
        {0x0032, L"M", false}, {0x0031, L"N", false}, {0x0018, L"O", false}, {0x0019, L"P", false},
        {0x0010, L"Q", false}, {0x0013, L"R", false}, {0x001F, L"S", false}, {0x0014, L"T", false},
        {0x0016, L"U", false}, {0x002F, L"V", false}, {0x0011, L"W", false}, {0x002D, L"X", false},
        {0x0015, L"Y", false}, {0x002C, L"Z", false},
        // Digits 0-9
        {0x0002, L"1", false}, {0x0003, L"2", false}, {0x0004, L"3", false}, {0x0005, L"4", false},
        {0x0006, L"5", false}, {0x0007, L"6", false}, {0x0008, L"7", false}, {0x0009, L"8", false},
        {0x000A, L"9", false}, {0x000B, L"0", false},
        // Numpad
        {0x0052, L"Numpad 0", false}, {0x004F, L"Numpad 1", false}, {0x0050, L"Numpad 2", false},
        {0x0051, L"Numpad 3", false}, {0x004B, L"Numpad 4", false}, {0x004C, L"Numpad 5", false},
        {0x004D, L"Numpad 6", false}, {0x0047, L"Numpad 7", false}, {0x0048, L"Numpad 8", false},
        {0x0049, L"Numpad 9", false}, {0x0053, L"Numpad .", false}, {0x004E, L"Numpad +", false},
        {0x004A, L"Numpad -", false}, {0x0037, L"Numpad *", false}, {0xE035, L"Numpad /", false},
        {0xE01C, L"Numpad Enter", false}
    };
    return kItems;
}

const std::vector<KeyCatalogItem>& BuildTargetCatalog() {
    static std::vector<KeyCatalogItem> sItems;
    if (sItems.empty()) {
        sItems.push_back({0x0000, L"Vô hiệu hóa (Khóa phím)", false});
        const auto& src = BuildSourceCatalog();
        sItems.insert(sItems.end(), src.begin(), src.end());
    }
    return sItems;
}

void WriteU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

uint32_t ReadU32LE(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool ReadRawScancodeMap(bool& outExisted, DWORD& outType, std::vector<uint8_t>& outBytes, DWORD& outErr) {
    outExisted = false;
    outType = 0;
    outBytes.clear();
    outErr = ERROR_SUCCESS;

    HKEY hKey = nullptr;
    const LONG openRes = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKeyLayoutSubKey, 0, KEY_QUERY_VALUE, &hKey);
    if (openRes != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(openRes);
        return false;
    }

    DWORD cb = 0;
    LONG qRes = ::RegQueryValueExW(hKey, kScancodeValueName, nullptr, &outType, nullptr, &cb);
    if (qRes == ERROR_FILE_NOT_FOUND) {
        ::RegCloseKey(hKey);
        return true;
    }
    if (qRes != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(qRes);
        ::RegCloseKey(hKey);
        return false;
    }

    outExisted = true;
    if (cb > 0 && cb <= 16384) {
        outBytes.resize(cb);
        qRes = ::RegQueryValueExW(hKey, kScancodeValueName, nullptr, &outType, outBytes.data(), &cb);
        if (qRes != ERROR_SUCCESS) {
            outErr = static_cast<DWORD>(qRes);
            outBytes.clear();
            ::RegCloseKey(hKey);
            return false;
        }
        outBytes.resize(cb);
    }
    ::RegCloseKey(hKey);
    return true;
}

std::wstring FormatWin32Err(DWORD code) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"mã lỗi Windows %lu", static_cast<unsigned long>(code));
    return buf;
}

} // namespace

const std::vector<KeyCatalogItem>& KeyRemapEngine::SourceKeyCatalog() {
    return BuildSourceCatalog();
}

const std::vector<KeyCatalogItem>& KeyRemapEngine::TargetKeyCatalog() {
    return BuildTargetCatalog();
}

const std::vector<KeyRemapPreset>& KeyRemapEngine::CommonPresets() {
    static const std::vector<KeyRemapPreset> kPresets = {
        {L"Caps Lock → Left Ctrl", L"Tiện bấm tổ hợp phím công việc", 0x003A, 0x001D},
        {L"Caps Lock → Esc", L"Thoát hộp thoại cực nhanh", 0x003A, 0x0001},
        {L"Caps Lock → Backspace", L"Xóa chữ thuận tay trái", 0x003A, 0x000E},
        {L"Khóa nút Insert", L"Tránh bấm nhầm đè ký tự", 0xE052, 0x0000},
        {L"Khóa nút Scroll Lock", L"Bỏ phím thừa ít dùng", 0x0046, 0x0000},
        {L"Khóa Windows trái", L"Chống văng khi đang chơi game", 0xE05B, 0x0000},
        {L"Khóa nút F1", L"Tránh mở nhầm trang trợ giúp", 0x003B, 0x0000}
    };
    return kPresets;
}

std::wstring KeyRemapEngine::FormatScanHex(uint16_t scancode) {
    wchar_t buf[16]{};
    std::swprintf(buf, 16, L"0x%04X", static_cast<unsigned int>(scancode));
    return buf;
}

std::wstring KeyRemapEngine::FormatKeyLabel(uint16_t scancode, bool asTarget) {
    if (asTarget && scancode == 0x0000) {
        return L"Vô hiệu hóa (Khóa phím)";
    }
    const auto& cat = BuildSourceCatalog();
    for (const auto& item : cat) {
        if (item.scancode == scancode) {
            return item.label;
        }
    }
    return L"Phím " + FormatScanHex(scancode);
}

uint16_t KeyRemapEngine::ScancodeFromWin32LParam(int64_t lParam) noexcept {
    const uint32_t rawScan = static_cast<uint32_t>((lParam >> 16) & 0xFF);
    const bool extended = ((lParam & (1LL << 24)) != 0);
    if (rawScan == 0) {
        return 0;
    }
    return static_cast<uint16_t>(extended ? (0xE000u | rawScan) : rawScan);
}

bool KeyRemapEngine::IsLoginCriticalKey(uint16_t scancode) noexcept {
    const auto& cat = BuildSourceCatalog();
    for (const auto& item : cat) {
        if (item.scancode == scancode) {
            return item.isLoginCritical;
        }
    }
    return false;
}

std::vector<uint8_t> KeyRemapEngine::EncodeScancodeMap(const std::vector<KeyRemapRule>& rules) {
    std::vector<uint8_t> out;
    out.reserve(16 + rules.size() * 4);
    // Header: 8 zero bytes (version 0, flags 0)
    WriteU32LE(out, 0u);
    WriteU32LE(out, 0u);
    // Entry count includes the trailing null entry
    WriteU32LE(out, static_cast<uint32_t>(rules.size() + 1));
    for (const auto& r : rules) {
        const uint32_t entry = static_cast<uint32_t>(r.targetScan) |
                               (static_cast<uint32_t>(r.sourceScan) << 16);
        WriteU32LE(out, entry);
    }
    // Null terminator
    WriteU32LE(out, 0u);
    return out;
}

bool KeyRemapEngine::DecodeScancodeMap(const std::vector<uint8_t>& bytes, std::vector<KeyRemapRule>& outRules) {
    outRules.clear();
    if (bytes.size() < 16 || (bytes.size() % 4) != 0) {
        return false;
    }
    const uint32_t version = ReadU32LE(bytes.data());
    const uint32_t flags = ReadU32LE(bytes.data() + 4);
    if (version != 0u || flags != 0u) {
        return false;
    }
    const uint32_t countWithNull = ReadU32LE(bytes.data() + 8);
    if (countWithNull < 1 || bytes.size() < 12u + static_cast<size_t>(countWithNull) * 4u) {
        return false;
    }
    const uint32_t mappingCount = countWithNull - 1;
    outRules.reserve(mappingCount);
    for (uint32_t i = 0; i < mappingCount; ++i) {
        const uint32_t entry = ReadU32LE(bytes.data() + 12 + static_cast<size_t>(i) * 4);
        if (entry == 0u) {
            break;
        }
        KeyRemapRule rule{};
        rule.targetScan = static_cast<uint16_t>(entry & 0xFFFFu);
        rule.sourceScan = static_cast<uint16_t>((entry >> 16) & 0xFFFFu);
        if (rule.sourceScan != 0) {
            outRules.push_back(rule);
        }
    }
    return true;
}

KeyRemapResult KeyRemapEngine::ValidateRules(const std::vector<KeyRemapRule>& rules, std::wstring* outWarning) {
    if (outWarning) {
        outWarning->clear();
    }
    KeyRemapResult res{};
    std::unordered_set<uint16_t> seenSources;
    int disabledCriticalCount = 0;
    bool disablesLeftCtrl = false;
    bool disablesRightCtrl = false;
    bool disablesLeftAlt = false;
    bool disablesRightAlt = false;
    bool disablesDelete = false;
    bool disablesEnter = false;
    bool disablesBackspace = false;
    bool disablesEsc = false;

    for (const auto& r : rules) {
        if (r.sourceScan == 0) {
            res.message = L"Phím nguồn không hợp lệ (0x0000).";
            return res;
        }
        if (!seenSources.insert(r.sourceScan).second) {
            res.message = L"Phím nguồn \"" + FormatKeyLabel(r.sourceScan) + L"\" đang bị gán trùng lặp.";
            return res;
        }
        if (r.targetScan == 0) {
            if (IsLoginCriticalKey(r.sourceScan)) {
                ++disabledCriticalCount;
            }
            if (r.sourceScan == 0x001D) disablesLeftCtrl = true;
            if (r.sourceScan == 0xE01D) disablesRightCtrl = true;
            if (r.sourceScan == 0x0038) disablesLeftAlt = true;
            if (r.sourceScan == 0xE038) disablesRightAlt = true;
            if (r.sourceScan == 0xE053) disablesDelete = true;
            if (r.sourceScan == 0x001C) disablesEnter = true;
            if (r.sourceScan == 0x000E) disablesBackspace = true;
            if (r.sourceScan == 0x0001) disablesEsc = true;
        }
    }

    if ((disablesLeftCtrl && disablesRightCtrl) ||
        (disablesLeftAlt && disablesRightAlt) ||
        (disablesDelete && disablesEnter) ||
        disabledCriticalCount >= 3) {
        res.message = L"Đã chặn để tránh tự khóa bàn phím: không thể vô hiệu hóa đồng loạt các phím cốt lõi đăng nhập (Ctrl/Alt/Delete/Enter/Backspace/Esc).";
        return res;
    }

    if (outWarning && (disabledCriticalCount > 0 || disablesBackspace || disablesEsc)) {
        *outWarning = L"Lưu ý an toàn: bạn đang vô hiệu hóa phím quan trọng — hãy đảm bảo vẫn đăng nhập Windows bình thường.";
    }

    res.ok = true;
    return res;
}

bool KeyRemapEngine::ReadCurrentRules(std::vector<KeyRemapRule>& outRules, bool* outExisted, std::wstring* outError) {
    outRules.clear();
    if (outExisted) *outExisted = false;
    if (outError) outError->clear();

    bool existed = false;
    DWORD type = 0;
    std::vector<uint8_t> bytes;
    DWORD err = ERROR_SUCCESS;
    if (!ReadRawScancodeMap(existed, type, bytes, err)) {
        if (outError) *outError = L"Không đọc được Scancode Map (" + FormatWin32Err(err) + L").";
        return false;
    }
    if (outExisted) *outExisted = existed;
    if (!existed || bytes.empty()) {
        return true;
    }
    if (type != REG_BINARY) {
        if (outError) *outError = L"Giá trị Scancode Map hiện tại không phải kiểu REG_BINARY chuẩn.";
        return false;
    }
    if (!DecodeScancodeMap(bytes, outRules)) {
        if (outError) *outError = L"Cấu trúc nhị phân Scancode Map hiện tại không hợp lệ.";
        return false;
    }
    return true;
}

KeyRemapResult KeyRemapEngine::ApplyRulesToWindows(const std::vector<KeyRemapRule>& rules) {
    std::wstring warn;
    KeyRemapResult val = ValidateRules(rules, &warn);
    if (!val.ok) {
        return val;
    }

    KeyRemapResult res{};
    bool origExisted = false;
    DWORD origType = 0;
    std::vector<uint8_t> origBytes;
    DWORD readErr = ERROR_SUCCESS;
    if (!ReadRawScancodeMap(origExisted, origType, origBytes, readErr)) {
        res.needsAdmin = (readErr == ERROR_ACCESS_DENIED);
        res.message = L"Không thể đọc Scancode Map hiện tại (" + FormatWin32Err(readErr) + L").";
        return res;
    }

    // Record original value once before the first write.
    RegOrigRecord origRec{};
    origRec.existed = origExisted;
    origRec.regType = origType;
    origRec.rawBytes = origBytes;
    BackupManager::Instance().RecordRegOriginalOnce(kBackupRegKey, origRec);

    HKEY hKey = nullptr;
    const LONG openRes = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKeyLayoutSubKey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hKey);
    if (openRes != ERROR_SUCCESS) {
        res.needsAdmin = (openRes == ERROR_ACCESS_DENIED);
        res.message = res.needsAdmin
            ? L"Cần quyền Quản trị viên (Admin) để ghi đổi phím vào Windows."
            : (L"Không mở được khóa Keyboard Layout (" + FormatWin32Err(static_cast<DWORD>(openRes)) + L").");
        return res;
    }

    if (rules.empty()) {
        const LONG delRes = ::RegDeleteValueW(hKey, kScancodeValueName);
        ::RegCloseKey(hKey);
        if (delRes != ERROR_SUCCESS && delRes != ERROR_FILE_NOT_FOUND) {
            res.needsAdmin = (delRes == ERROR_ACCESS_DENIED);
            res.message = L"Không xóa được Scancode Map (" + FormatWin32Err(static_cast<DWORD>(delRes)) + L").";
            return res;
        }
        res.ok = true;
        res.message = L"Đã gỡ toàn bộ quy tắc đổi phím. Đăng xuất hoặc khởi động lại máy để áp dụng.";
        return res;
    }

    const std::vector<uint8_t> encoded = EncodeScancodeMap(rules);
    const LONG setRes = ::RegSetValueExW(
        hKey, kScancodeValueName, 0, REG_BINARY,
        encoded.data(), static_cast<DWORD>(encoded.size()));
    ::RegCloseKey(hKey);
    if (setRes != ERROR_SUCCESS) {
        res.needsAdmin = (setRes == ERROR_ACCESS_DENIED);
        res.message = res.needsAdmin
            ? L"Cần quyền Quản trị viên (Admin) để ghi Scancode Map."
            : (L"Ghi Scancode Map thất bại (" + FormatWin32Err(static_cast<DWORD>(setRes)) + L").");
        return res;
    }

    // Read-back verification (exact byte match)
    bool verifyExisted = false;
    DWORD verifyType = 0;
    std::vector<uint8_t> verifyBytes;
    DWORD verifyErr = ERROR_SUCCESS;
    if (!ReadRawScancodeMap(verifyExisted, verifyType, verifyBytes, verifyErr) ||
        !verifyExisted || verifyType != REG_BINARY || verifyBytes != encoded) {
        res.message = L"Ghi xong nhưng kiểm chứng đọc ngược Scancode Map không khớp byte.";
        return res;
    }

    res.ok = true;
    res.message = L"Đã áp dụng " + std::to_wstring(rules.size()) +
                  L" quy tắc đổi phím (0.0% CPU nền). Đăng xuất hoặc khởi động lại máy để có hiệu lực.";
    if (!warn.empty()) {
        res.message += L" " + warn;
    }
    return res;
}

KeyRemapResult KeyRemapEngine::RestoreOriginalFromBackup() {
    KeyRemapResult res{};
    const auto orig = BackupManager::Instance().GetRegOriginal(kBackupRegKey);

    HKEY hKey = nullptr;
    const LONG openRes = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKeyLayoutSubKey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hKey);
    if (openRes != ERROR_SUCCESS) {
        res.needsAdmin = (openRes == ERROR_ACCESS_DENIED);
        res.message = res.needsAdmin
            ? L"Cần quyền Quản trị viên (Admin) để khôi phục bàn phím mặc định."
            : (L"Không mở được khóa Keyboard Layout (" + FormatWin32Err(static_cast<DWORD>(openRes)) + L").");
        return res;
    }

    if (!orig.has_value() || !orig->existed) {
        const LONG delRes = ::RegDeleteValueW(hKey, kScancodeValueName);
        ::RegCloseKey(hKey);
        if (delRes != ERROR_SUCCESS && delRes != ERROR_FILE_NOT_FOUND) {
            res.needsAdmin = (delRes == ERROR_ACCESS_DENIED);
            res.message = L"Không xóa được Scancode Map (" + FormatWin32Err(static_cast<DWORD>(delRes)) + L").";
            return res;
        }
        res.ok = true;
        res.message = L"Đã khôi phục bàn phím về mặc định của Windows. Đăng xuất hoặc khởi động lại máy để áp dụng.";
        return res;
    }

    const LONG setRes = ::RegSetValueExW(
        hKey, kScancodeValueName, 0, orig->regType,
        orig->rawBytes.empty() ? nullptr : orig->rawBytes.data(),
        static_cast<DWORD>(orig->rawBytes.size()));
    ::RegCloseKey(hKey);
    if (setRes != ERROR_SUCCESS) {
        res.needsAdmin = (setRes == ERROR_ACCESS_DENIED);
        res.message = L"Khôi phục bản gốc thất bại (" + FormatWin32Err(static_cast<DWORD>(setRes)) + L").";
        return res;
    }

    res.ok = true;
    res.message = L"Đã trả lại Scancode Map gốc từ bản sao lưu. Đăng xuất hoặc khởi động lại máy để áp dụng.";
    return res;
}

} // namespace volt
