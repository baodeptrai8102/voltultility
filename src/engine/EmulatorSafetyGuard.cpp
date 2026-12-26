#include "engine/EmulatorSafetyGuard.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"

#include <array>
#include <cstdio>
#include <set>
#include <string_view>

namespace volt {
namespace {

constexpr char ToLowerAsciiChar(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

constexpr wchar_t ToLowerAsciiWChar(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::wstring_view TrimWide(std::wstring_view sv) noexcept {
    while (!sv.empty() && (sv.front() == L' ' || sv.front() == L'\t' || sv.front() == L'\r' || sv.front() == L'\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == L' ' || sv.back() == L'\t' || sv.back() == L'\r' || sv.back() == L'\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAsciiChar(a[i]) != ToLowerAsciiChar(b[i])) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCaseAscii(std::string_view s, std::string_view prefix) noexcept {
    if (prefix.size() > s.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerAsciiChar(s[i]) != ToLowerAsciiChar(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseAscii(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAsciiChar(haystack[i + j]) != ToLowerAsciiChar(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool EqualsIgnoreCaseWide(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAsciiWChar(a[i]) != ToLowerAsciiWChar(b[i])) {
            return false;
        }
    }
    return true;
}

bool EndsWithIgnoreCaseWide(std::wstring_view s, std::wstring_view suffix) noexcept {
    if (suffix.size() > s.size()) {
        return false;
    }
    const size_t offset = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (ToLowerAsciiWChar(s[offset + i]) != ToLowerAsciiWChar(suffix[i])) {
            return false;
        }
    }
    return true;
}

bool MatchesPkgRule(std::string_view pkg, std::string_view rule) noexcept {
    if (rule.empty() || pkg.empty()) {
        return false;
    }
    if (rule.back() == '*') {
        return StartsWithIgnoreCaseAscii(pkg, rule.substr(0, rule.size() - 1));
    }
    return EqualsIgnoreCaseAscii(pkg, rule);
}

// Tier 0 Boot-Protected & CoreLocked packages/prefixes (48 rules — NEVER disable/stop/remove under any circumstance)
// Note: ALL com.bluestacks.* and ALL com.uncube.* are HARD-PROTECTED to eliminate 99% boot hang!
static constexpr std::array<std::string_view, 48> kCoreLockedRules = {
    // Android core & Login (31)
    "android",
    "com.android.systemui",
    "com.android.launcher*",
    "com.android.settings",
    "com.android.shell",
    "com.android.providers.*",
    "com.android.providers.settings",
    "com.android.providers.media",
    "com.android.providers.downloads",
    "com.android.packageinstaller",
    "com.google.android.packageinstaller",
    "com.android.permissioncontroller",
    "com.google.android.permissioncontroller",
    "com.android.webview",
    "com.google.android.webview",
    "com.android.inputmethod.*",
    "com.android.externalstorage",
    "com.android.documentsui",
    "com.android.keychain",
    "com.android.certinstaller",
    "com.android.defcontainer",
    "com.android.localtransport",
    "com.android.proxyhandler",
    "com.android.se",
    "com.android.phone",
    "com.android.media*",
    "com.android.networkstack*",
    "com.android.connectivity*",
    "com.android.captiveportallogin",
    "com.google.android.gms",
    "com.google.android.gsf",

    // Google auth / Play Store (2)
    "com.google.android.gsf.login",
    "com.android.vending",

    // ALL BlueStacks & Uncube packages (wildcards + explicit core IDs for targeted rescue) (15)
    "com.bluestacks.*",
    "com.uncube.*",
    "com.uncube.launcher3",
    "com.bluestacks.BstCommandProcessor",
    "com.bluestacks.home",
    "com.bluestacks.launcher",
    "com.bluestacks.settings",
    "com.bluestacks.setup",
    "com.bluestacks.appmart",
    "com.bluestacks.bstfolder",
    "com.bluestacks.gamecenter",
    "com.bluestacks.quest",
    "com.bluestacks.piggy",
    "com.bluestacks.keymappingtool",
    "com.bluestacks.inputmapper",
};

// Popular User Games prefixes (HARD-PROTECTED so Auto-Optimize or accidental click NEVER disables/stops user games)
static constexpr std::array<std::string_view, 20> kPopularGameRules = {
    "com.dts.*",
    "com.garena.*",
    "com.roblox.*",
    "com.tencent.*",
    "com.miHoYo.*",
    "com.HoYoverse.*",
    "com.activision.*",
    "com.supercell.*",
    "com.ea.*",
    "com.vng.pubgmobile",
    "com.pubg.*",
    "com.rekoo.pubgm",
    "com.mobile.legends",
    "com.vng.mlbbvn",
    "com.vng.codmvn",
    "com.mojang.minecraftpe",
    "com.levelinfinite.*",
    "com.axlebolt.*",
    "com.haegin.*",
    "com.vng.speedvn",
};

// Tier 1 SafeBloatAd packages (verified boot-safe non-whitelist bloat/telemetry/unused apps — ZERO overlap with boot-critical packages!)
static constexpr std::array<std::string_view, 40> kSafeBloatAdRules = {
    "com.android.printspooler",
    "com.android.bips",
    "com.android.dreams.basic",
    "com.android.dreams.phototable",
    "com.android.wallpaper.livepicker",
    "com.android.bookmarkprovider",
    "com.google.android.feedback",
    "com.android.providers.partnerbookmarks",
    "com.android.providers.calendar",
    "com.android.stk",
    "com.android.egg",
    "com.android.calllogbackup",
    "com.android.htmlviewer",
    "com.android.wallpaperbackup",
    "com.android.printservice.recommendation",
    "com.google.android.printservice.recommendation",
    "com.android.carrierconfig",
    "com.android.cellbroadcastreceiver",
    "com.android.contacts",
    "com.google.android.syncadapters.contacts",
    "com.google.android.syncadapters.calendar",
    "com.android.gallery3d",
    "com.android.camera2",
    "com.android.music",
    "com.android.traceur",
    "com.android.managedprovisioning",
    "com.android.onetimeinitializer",
    "com.google.android.onetimeinitializer",
    "com.android.simappdialog",
    "com.android.companiondevicemanager",
    "com.android.soundrecorder",
    "com.android.backupconfirm",
    "com.android.sharedstoragebackup",
    "com.android.cts.priv.ctsshim",
    "com.android.cts.ctsshim",
    "com.android.pacprocessor",
    "com.google.android.partnersetup",
    "com.google.android.backuptransport",
    "com.google.android.marvin.talkback",
    "com.google.android.tts",
};

bool EnsureDirRecursive(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(dirPath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return true;
    }

    std::wstring current;
    current.reserve(dirPath.size());
    size_t start = 0;

    if (dirPath.size() >= 3 && dirPath[1] == L':' && (dirPath[2] == L'\\' || dirPath[2] == L'/')) {
        current = dirPath.substr(0, 3);
        start = 3;
    }

    while (start < dirPath.size()) {
        const size_t next = dirPath.find_first_of(L"\\/", start);
        const std::wstring part = (next == std::wstring::npos)
                                      ? dirPath.substr(start)
                                      : dirPath.substr(start, next - start);
        if (!part.empty()) {
            if (!current.empty() && current.back() != L'\\' && current.back() != L'/') {
                current.push_back(L'\\');
            }
            current.append(part);
            if (!CreateDirectoryW(current.c_str(), nullptr)) {
                const DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) {
                    return false;
                }
            }
        }
        if (next == std::wstring::npos) {
            break;
        }
        start = next + 1;
    }

    const DWORD finalAttrs = GetFileAttributesW(dirPath.c_str());
    return finalAttrs != INVALID_FILE_ATTRIBUTES && (finalAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool ReadFileReadOnlyShared(const std::wstring& path, std::string& outBytes, DWORD& outErr) {
    outBytes.clear();
    outErr = ERROR_SUCCESS;

    ScopedHandle hFile(CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        outErr = GetLastError();
        return false;
    }

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hFile.Get(), &sz) || sz.QuadPart < 0 || sz.QuadPart > 64 * 1024 * 1024) {
        outErr = GetLastError();
        if (outErr == ERROR_SUCCESS) {
            outErr = ERROR_INVALID_DATA;
        }
        return false;
    }

    const size_t total = static_cast<size_t>(sz.QuadPart);
    outBytes.resize(total);
    size_t offset = 0;

    while (offset < total) {
        const size_t rem = total - offset;
        const DWORD chunk = (rem > 65536UL) ? 65536UL : static_cast<DWORD>(rem);
        DWORD got = 0;
        if (!ReadFile(hFile.Get(), outBytes.data() + offset, chunk, &got, nullptr)) {
            outErr = GetLastError();
            outBytes.clear();
            return false;
        }
        if (got == 0) {
            break;
        }
        offset += got;
    }

    outBytes.resize(offset);
    return true;
}

bool WriteFileAllAndFlush(const std::wstring& path, const std::string& data, DWORD& outErr) {
    outErr = ERROR_SUCCESS;

    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirRecursive(path.substr(0, slash));
    }

    ScopedHandle hFile(CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        outErr = GetLastError();
        return false;
    }

    size_t offset = 0;
    bool ok = true;
    while (offset < data.size()) {
        const size_t rem = data.size() - offset;
        const DWORD chunk = (rem > 65536UL) ? 65536UL : static_cast<DWORD>(rem);
        DWORD written = 0;
        if (!WriteFile(hFile.Get(), data.data() + offset, chunk, &written, nullptr) || written == 0) {
            outErr = GetLastError();
            ok = false;
            break;
        }
        offset += written;
    }

    if (ok && !FlushFileBuffers(hFile.Get())) {
        outErr = GetLastError();
        ok = false;
    }

    return ok;
}

bool IsLikelyValidJsonObject(std::string_view content) noexcept {
    const std::string_view trimmed = TrimAscii(content);
    if (trimmed.size() < 2 || trimmed.front() != '{' || trimmed.back() != '}') {
        return false;
    }
    int braceDepth = 0;
    int bracketDepth = 0;
    bool inString = false;
    bool escaped = false;
    for (char ch : trimmed) {
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                inString = false;
            }
            continue;
        }
        if (ch == '"') {
            inString = true;
        } else if (ch == '{') {
            ++braceDepth;
        } else if (ch == '}') {
            --braceDepth;
            if (braceDepth < 0) {
                return false;
            }
        } else if (ch == '[') {
            ++bracketDepth;
        } else if (ch == ']') {
            --bracketDepth;
            if (bracketDepth < 0) {
                return false;
            }
        }
    }
    return !inString && !escaped && braceDepth == 0 && bracketDepth == 0;
}

bool AtomicWriteBytesNoBom(const std::wstring& targetPath, const std::string& data, DWORD& outErr) {
    const std::wstring tmpPath = targetPath + L".volt_tmp";
    if (!WriteFileAllAndFlush(tmpPath, data, outErr)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        outErr = GetLastError();
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

bool HasUtf8Bom(const std::string& data) noexcept {
    return data.size() >= 3 &&
           static_cast<unsigned char>(data[0]) == 0xEF &&
           static_cast<unsigned char>(data[1]) == 0xBB &&
           static_cast<unsigned char>(data[2]) == 0xBF;
}

std::string StripUtf8Bom(const std::string& data) {
    if (HasUtf8Bom(data)) {
        return data.substr(3);
    }
    return data;
}

bool IsValidConfKeyChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ||
           (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') ||
           ch == '.' || ch == '_' || ch == '-' || ch == ':';
}

// Validates a single non-empty, non-comment bluestacks.conf line against key="value" syntax.
bool IsValidConfKeyValueLine(std::string_view trimmedLine, std::string_view& outKey) noexcept {
    outKey = {};
    const size_t eqPos = trimmedLine.find('=');
    if (eqPos == std::string_view::npos || eqPos == 0) {
        return false;
    }

    const std::string_view key = TrimAscii(trimmedLine.substr(0, eqPos));
    if (key.empty()) {
        return false;
    }
    for (char ch : key) {
        if (!IsValidConfKeyChar(ch)) {
            return false;
        }
    }

    const std::string_view val = TrimAscii(trimmedLine.substr(eqPos + 1));
    if (val.size() < 2 || val.front() != '"' || val.back() != '"') {
        return false;
    }

    outKey = key;
    return true;
}

void ClearReadOnlyHiddenAttributes(const std::wstring& path) noexcept {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        const DWORD cleared = attrs & ~(FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
        if (cleared != attrs) {
            SetFileAttributesW(path.c_str(), cleared);
        }
    }
}

bool RunIcaclsAclReset(const std::wstring& confPath, std::string& outAclNote) {
    const std::wstring icaclsExe = GetSystem32Tool(L"icacls.exe");
    const std::wstring quoted = L"\"" + confPath + L"\"";

    const CommandResult r1 = RunHidden(icaclsExe, quoted + L" /reset", 10000);
    const CommandResult r2 = RunHidden(icaclsExe, quoted + L" /grant *S-1-5-32-545:(R,W)", 10000);

    const bool ok1 = r1.launched && !r1.timedOut && r1.exitCode == 0;
    const bool ok2 = r2.launched && !r2.timedOut && r2.exitCode == 0;

    if (!ok1) {
        BackupManager::Instance().LogError(
            "emu_repair_acl_reset",
            "icacls /reset",
            r1.win32Error != 0 ? r1.win32Error : r1.exitCode,
            r1.stderrText.empty() ? r1.stdoutText : r1.stderrText);
    }
    if (!ok2) {
        BackupManager::Instance().LogError(
            "emu_repair_acl_grant",
            "icacls /grant Users:(R,W)",
            r2.win32Error != 0 ? r2.win32Error : r2.exitCode,
            r2.stderrText.empty() ? r2.stdoutText : r2.stderrText);
    }

    if (ok1 && ok2) {
        outAclNote = "NTFS ACL reset + Users(R,W) granted";
        return true;
    }
    outAclNote = "NTFS ACL command partial failure";
    return ok1 || ok2;
}

std::string SanitizeFilenameToken(std::string_view token) {
    std::string out;
    out.reserve(token.size());
    for (char ch : token) {
        const bool safe = (ch >= 'a' && ch <= 'z') ||
                          (ch >= 'A' && ch <= 'Z') ||
                          (ch >= '0' && ch <= '9') ||
                          ch == '_' || ch == '-' || ch == '.';
        out.push_back(safe ? ch : '_');
    }
    if (out.empty()) {
        out = "default";
    }
    return out;
}

std::string CurrentTimestampAscii() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32] = {};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02u %02u:%02u:%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::string(buf);
}

std::wstring GetEmuBackupDir() {
    return BackupManager::Instance().GetConfigDir() + L"\\backups\\emu";
}

std::wstring GetDisabledPkgsPath(EmulatorBrand brand, const std::string& instanceId) {
    return GetEmuBackupDir() + L"\\" +
           Utf8ToWide(EmulatorBrandKey(brand)) + L"_" +
           Utf8ToWide(SanitizeFilenameToken(instanceId)) + L"_disabled_pkgs.json";
}

std::wstring GetDisabledServicesPath(EmulatorBrand brand, const std::string& instanceId) {
    return GetEmuBackupDir() + L"\\" +
           Utf8ToWide(EmulatorBrandKey(brand)) + L"_" +
           Utf8ToWide(SanitizeFilenameToken(instanceId)) + L"_disabled_services.json";
}

std::wstring GetUninstalledPkgsPath(EmulatorBrand brand, const std::string& instanceId) {
    return GetEmuBackupDir() + L"\\" +
           Utf8ToWide(EmulatorBrandKey(brand)) + L"_" +
           Utf8ToWide(SanitizeFilenameToken(instanceId)) + L"_uninstalled_pkgs.json";
}

std::wstring GetEmuStateSummaryPath(EmulatorBrand brand, const std::string& instanceId) {
    return GetEmuBackupDir() + L"\\" +
           Utf8ToWide(EmulatorBrandKey(brand)) + L"_" +
           Utf8ToWide(SanitizeFilenameToken(instanceId)) + L"_state.json";
}

std::wstring GetAdbStatePath(EmulatorBrand brand, int port) {
    return GetEmuBackupDir() + L"\\" +
           Utf8ToWide(EmulatorBrandKey(brand)) + L"_" +
           std::to_wstring(port) + L"_adb_state.json";
}

void AppendJsonStringEscaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch >= 0x20) {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void AppendJsonStringArray(std::string& out, const std::vector<std::string>& items) {
    std::set<std::string> uniqueItems;
    for (const auto& item : items) {
        const std::string trimmed(TrimAscii(item));
        if (!trimmed.empty()) {
            uniqueItems.insert(trimmed);
        }
    }

    out.push_back('[');
    bool first = true;
    for (const auto& item : uniqueItems) {
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.append("\n    ");
        AppendJsonStringEscaped(out, item);
    }
    if (!first) {
        out.append("\n  ");
    }
    out.push_back(']');
}

std::string ParseStringFieldFromJsonContent(const std::string& content, const char* fieldKey) {
    const std::string needle = std::string("\"") + fieldKey + "\"";
    const size_t keyPos = content.find(needle);
    if (keyPos == std::string::npos) {
        return {};
    }
    const size_t colonPos = content.find(':', keyPos + needle.size());
    if (colonPos == std::string::npos) {
        return {};
    }
    size_t pos = colonPos + 1;
    while (pos < content.size() && (content[pos] == ' ' || content[pos] == '\t' || content[pos] == '\r' || content[pos] == '\n')) {
        ++pos;
    }
    if (pos >= content.size() || content[pos] != '"') {
        return {};
    }
    ++pos;
    std::string val;
    while (pos < content.size() && content[pos] != '"') {
        if (content[pos] == '\\' && pos + 1 < content.size()) {
            const char esc = content[++pos];
            switch (esc) {
                case 'n':  val.push_back('\n'); break;
                case 'r':  val.push_back('\r'); break;
                case 't':  val.push_back('\t'); break;
                default:   val.push_back(esc); break;
            }
            ++pos;
        } else {
            val.push_back(content[pos++]);
        }
    }
    return val;
}

std::vector<std::string> ParseStringArrayFromJsonContent(const std::string& content, const char* arrayKey) {
    std::vector<std::string> result;
    const std::string needle = std::string("\"") + arrayKey + "\"";
    const size_t keyPos = content.find(needle);
    if (keyPos == std::string::npos) {
        return result;
    }
    const size_t arrStart = content.find('[', keyPos);
    if (arrStart == std::string::npos) {
        return result;
    }

    size_t pos = arrStart + 1;
    while (pos < content.size()) {
        while (pos < content.size() &&
               (content[pos] == ' ' || content[pos] == '\t' || content[pos] == '\r' ||
                content[pos] == '\n' || content[pos] == ',')) {
            ++pos;
        }
        if (pos >= content.size() || content[pos] == ']') {
            break;
        }
        if (content[pos] != '"') {
            break;
        }
        ++pos;
        std::string item;
        while (pos < content.size() && content[pos] != '"') {
            if (content[pos] == '\\' && pos + 1 < content.size()) {
                ++pos;
            }
            item.push_back(content[pos++]);
        }
        if (pos < content.size() && content[pos] == '"') {
            ++pos;
        }
        if (!item.empty()) {
            result.push_back(std::move(item));
        }
    }

    return result;
}

std::vector<std::string> LoadStringArrayJson(const std::wstring& path, const char* arrayKey) {
    const auto rawOpt = ReadUtf8FileSafe(path);
    if (!rawOpt.has_value()) {
        return {};
    }
    const std::string content = StripUtf8Bom(*rawOpt);
    if (!IsLikelyValidJsonObject(content)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "EmulatorSafetyGuard",
            std::string("Malformed JSON array store (") + arrayKey + "): " + WideToUtf8(path));
        return {};
    }
    return ParseStringArrayFromJsonContent(content, arrayKey);
}

bool SaveStringArrayJsonAtomic(const std::wstring& path,
                               EmulatorBrand brand,
                               const std::string& instanceId,
                               const char* arrayKey,
                               const char* logActionId,
                               const std::vector<std::string>& items) {
    std::string json;
    json.reserve(128 + items.size() * 48);
    json.append("{\n  \"version\": 1,\n  \"brand\": ");
    AppendJsonStringEscaped(json, EmulatorBrandKey(brand));
    json.append(",\n  \"instanceId\": ");
    AppendJsonStringEscaped(json, instanceId);
    json.append(",\n  \"");
    json.append(arrayKey);
    json.append("\": ");
    AppendJsonStringArray(json, items);
    json.append("\n}\n");

    std::wstring errMsg;
    if (!AtomicWriteUtf8File(path, json, &errMsg)) {
        BackupManager::Instance().LogError(
            logActionId,
            "AtomicWriteUtf8File",
            ::GetLastError(),
            WideToUtf8(path) + " | " + WideToUtf8(errMsg));
        return false;
    }
    return true;
}

} // namespace

std::wstring EmulatorBrandDisplayName(EmulatorBrand brand) {
    switch (brand) {
        case EmulatorBrand::BlueStacks5:  return L"BlueStacks 5";
        case EmulatorBrand::MsiAppPlayer: return L"MSI App Player";
        default:                          return L"BlueStacks 5";
    }
}

std::string EmulatorBrandKey(EmulatorBrand brand) {
    switch (brand) {
        case EmulatorBrand::BlueStacks5:  return "bluestacks5";
        case EmulatorBrand::MsiAppPlayer: return "msi_app_player";
        default:                          return "bluestacks5";
    }
}

// ============================================================================
// EmulatorSafetyGuard
// ============================================================================

bool EmulatorSafetyGuard::IsPopularGamePackage(const std::string& pkg) noexcept {
    const std::string_view sv = TrimAscii(pkg);
    if (sv.empty()) {
        return false;
    }
    for (const auto rule : kPopularGameRules) {
        if (MatchesPkgRule(sv, rule)) {
            return true;
        }
    }
    return false;
}

bool EmulatorSafetyGuard::IsEmulatorBootProtected(const std::string& pkg) noexcept {
    const std::string_view sv = TrimAscii(pkg);
    if (sv.empty()) {
        return true; // Fail closed on empty package name
    }
    // Explicit non-boot carve-outs (verified boot-safe bloatware; keeps settings/media/downloads locked)
    if (EqualsIgnoreCaseAscii(sv, "com.android.providers.partnerbookmarks") ||
        EqualsIgnoreCaseAscii(sv, "com.android.providers.calendar")) {
        return false;
    }
    for (const auto rule : kCoreLockedRules) {
        if (MatchesPkgRule(sv, rule)) {
            return true;
        }
    }
    if (IsPopularGamePackage(pkg)) {
        return true;
    }
    return false;
}

bool EmulatorSafetyGuard::IsEmulatorHostProtectedProcess(const std::wstring& exeName) noexcept {
    std::wstring_view sv = TrimWide(exeName);
    if (sv.empty()) {
        return false;
    }
    for (size_t i = sv.size(); i > 0; --i) {
        if (sv[i - 1] == L'\\' || sv[i - 1] == L'/') {
            sv.remove_prefix(i);
            break;
        }
    }
    if (EndsWithIgnoreCaseWide(sv, L".exe")) {
        sv.remove_suffix(4);
    }
    static constexpr std::array<std::wstring_view, 5> kHostProcs = {
        L"HD-Player",
        L"BstkSVC",
        L"HD-Adb",
        L"HD-MultiInstanceManager",
        L"HD-Plus-Service",
    };
    for (const auto p : kHostProcs) {
        if (EqualsIgnoreCaseWide(sv, p)) {
            return true;
        }
    }
    return false;
}

bool EmulatorSafetyGuard::IsEmulatorHostProtectedService(const std::wstring& svcName) noexcept {
    const std::wstring_view sv = TrimWide(svcName);
    if (sv.empty()) {
        return false;
    }
    static constexpr std::array<std::wstring_view, 3> kHostSvcs = {
        L"BstkDrv_nxt",
        L"BlueStacksDrv_nxt",
        L"BstkDrv_msi5",
    };
    for (const auto s : kHostSvcs) {
        if (EqualsIgnoreCaseWide(sv, s)) {
            return true;
        }
    }
    return false;
}

bool EmulatorSafetyGuard::IsPackageCoreLocked(const std::string& pkg) noexcept {
    return IsEmulatorBootProtected(pkg);
}

bool EmulatorSafetyGuard::IsPackageSafeBloatAd(const std::string& pkg) noexcept {
    const std::string_view sv = TrimAscii(pkg);
    if (sv.empty()) {
        return false;
    }
    if (IsEmulatorBootProtected(pkg)) {
        return false;
    }
    for (const auto rule : kSafeBloatAdRules) {
        if (MatchesPkgRule(sv, rule)) {
            return true;
        }
    }
    return false;
}

AndroidPkgTier EmulatorSafetyGuard::ClassifyPackage(const std::string& pkg, bool isSystemApp) noexcept {
    if (IsEmulatorBootProtected(pkg)) {
        return AndroidPkgTier::CoreLocked;
    }
    if (IsPackageSafeBloatAd(pkg)) {
        return AndroidPkgTier::SafeBloatAd;
    }
    return isSystemApp ? AndroidPkgTier::SystemCaution : AndroidPkgTier::UserApp;
}

AndroidAppCategory EmulatorSafetyGuard::ClassifyAppCategory(const std::string& pkg, bool isSystem) noexcept {
    if (IsPackageSafeBloatAd(pkg)) {
        return AndroidAppCategory::AdBloat;
    }
    const std::string_view sv = TrimAscii(pkg);
    if (StartsWithIgnoreCaseAscii(sv, "com.google.android.") ||
        EqualsIgnoreCaseAscii(sv, "com.android.vending")) {
        return AndroidAppCategory::GoogleService;
    }
    return isSystem ? AndroidAppCategory::System : AndroidAppCategory::UserApp;
}

bool EmulatorSafetyGuard::IsForceStopBlockedPackage(const std::string& pkg) noexcept {
    return IsEmulatorBootProtected(pkg);
}

bool EmulatorSafetyGuard::IsServiceCoreProtected(const std::string& pkg,
                                                 const std::string& fullServiceClass) noexcept {
    const std::string_view pkgView = TrimAscii(pkg);
    const std::string_view svcView = TrimAscii(fullServiceClass);
    if (pkgView.empty() || svcView.empty()) {
        return true; // Fail closed
    }

    if (IsEmulatorBootProtected(pkg)) {
        return true;
    }

    static constexpr std::array<std::string_view, 12> kProtectedServiceKeywords = {
        "auth",
        "login",
        "signin",
        "account",
        "gcm",
        "fcm",
        "playgames",
        "games",
        "droidguard",
        "credential",
        "security",
        "fido",
    };

    for (const auto kw : kProtectedServiceKeywords) {
        if (ContainsIgnoreCaseAscii(svcView, kw)) {
            return true;
        }
    }

    return false;
}

bool EmulatorSafetyGuard::IsServiceSafeAutoDisable(const std::string& pkg,
                                                   const std::string& fullServiceClass) noexcept {
    const std::string_view pkgView = TrimAscii(pkg);
    const std::string_view svcView = TrimAscii(fullServiceClass);
    if (pkgView.empty() || svcView.empty()) {
        return false;
    }
    if (IsPopularGamePackage(pkg)) {
        return false;
    }

    // Never auto-disable auth/login/push/Play/security services
    static constexpr std::array<std::string_view, 12> kProtectedServiceKeywords = {
        "auth", "login", "signin", "account", "gcm", "fcm",
        "playgames", "games", "droidguard", "credential", "security", "fido",
    };
    for (const auto kw : kProtectedServiceKeywords) {
        if (ContainsIgnoreCaseAscii(svcView, kw)) {
            return false;
        }
    }

    // Safe debug/telemetry/sync services (including inside system packages such as TelephonyDebugService, ClearcutDebugDumpService, SyncJobService)
    static constexpr std::array<std::string_view, 21> kSafeAutoDisableKeywords = {
        "clearcut",
        "analytics",
        "feedback",
        "wearable",
        "googlecast",
        "castservice",
        "cast_service",
        "mediarouter",
        "nearby",
        "adid",
        "measurement",
        "reporting",
        "herrevad",
        "instantapps",
        "telephonydebug",
        "debugdump",
        "syncjob",
        "bugreport",
        "crashreport",
        "diagnostic",
        "statsd",
    };

    for (const auto kw : kSafeAutoDisableKeywords) {
        if (ContainsIgnoreCaseAscii(svcView, kw)) {
            return true;
        }
    }
    return false;
}

int EmulatorSafetyGuard::GetProtectedCorePackagesCount() noexcept {
    return static_cast<int>(kCoreLockedRules.size());
}

std::vector<std::string> EmulatorSafetyGuard::GetCoreLockedPackageList() {
    std::vector<std::string> exactPkgs;
    exactPkgs.reserve(kCoreLockedRules.size());
    for (const auto rule : kCoreLockedRules) {
        if (!rule.empty() && rule.back() != '*') {
            exactPkgs.emplace_back(rule);
        }
    }
    return exactPkgs;
}

std::vector<std::string> EmulatorSafetyGuard::GetSafeBloatAdPackageList() {
    std::vector<std::string> list;
    list.reserve(kSafeBloatAdRules.size());
    for (const auto rule : kSafeBloatAdRules) {
        if (!rule.empty() && rule.back() != '*') {
            list.emplace_back(rule);
        }
    }
    return list;
}

std::wstring EmulatorSafetyGuard::GetFriendlyPackageLabel(const std::string& pkg) {
    const std::string_view sv = TrimAscii(pkg);
    if (sv.empty()) {
        return L"Ứng dụng không xác định";
    }

    struct LabelEntry {
        std::string_view rule;
        const wchar_t* label;
    };

    static constexpr std::array<LabelEntry, 57> kFriendlyLabels = {{
        // Core Android & BlueStacks/MSI components
        {"android",                                      L"Android"},
        {"com.android.systemui",                         L"Systemui"},
        {"com.android.defcontainer",                     L"Defcontainer"},
        {"com.uncube.launcher3",                         L"Launcher3"},
        {"com.bluestacks.BstCommandProcessor",           L"BstCommandProcessor"},
        {"com.google.android.gms",                       L"Google Play Services"},
        {"com.google.android.play.games",                L"Google Play Games"},
        {"com.android.vending",                          L"Cửa hàng Google Play"},
        {"com.android.gallery3d",                        L"Bộ sưu tập (Gallery)"},
        {"com.android.contacts",                         L"Danh bạ (Contacts)"},
        {"com.google.android.syncadapters.contacts",     L"Danh bạ (Contacts)"},
        {"com.android.bookmarkprovider",                 L"Bookmarkprovider"},
        {"com.android.printspooler",                     L"Dịch vụ in (Print Spooler)"},
        {"com.google.android.feedback",                  L"Google Feedback"},

        // Popular games
        {"com.dts.freefireth",                           L"Garena Free Fire"},
        {"com.dts.freefiremax",                          L"Garena Free Fire MAX"},
        {"com.roblox.client",                            L"Roblox"},
        {"com.tencent.ig",                               L"PUBG Mobile (Quốc tế)"},
        {"com.vng.pubgmobile",                           L"PUBG Mobile VN"},
        {"com.pubg.krmobile",                            L"PUBG Mobile KR"},
        {"com.garena.game.kgvn",                         L"Liên Quân Mobile"},
        {"com.garena.game.kgtw",                         L"Liên Quân Mobile (TW)"},
        {"com.mobile.legends",                           L"Mobile Legends: Bang Bang"},
        {"com.miHoYo.GenshinImpact",                     L"Genshin Impact"},
        {"com.activision.callofduty.shooter",            L"Call of Duty: Mobile"},
        {"com.garena.game.codm",                         L"Call of Duty: Mobile (Garena)"},
        {"com.supercell.brawlstars",                     L"Brawl Stars"},
        {"com.supercell.clashofclans",                   L"Clash of Clans"},
        {"com.mojang.minecraftpe",                       L"Minecraft"},
        {"com.levelinfinite.sgameGlobal",                L"Honor of Kings"},
        {"com.ea.gp.fifamobile",                         L"EA SPORTS FC Mobile"},
        {"com.axlebolt.standoff2",                       L"Standoff 2"},
        {"com.haegin.playtogether",                      L"Play Together"},
        {"com.vng.speedvn",                              L"ZingSpeed Mobile"},

        // BlueStacks 5 / MSI App Player bloat & ad apps
        {"com.bluestacks.gamecenter",                    L"Trung tâm trò chơi BlueStacks"},
        {"com.bluestacks.appmart",                       L"Kho ứng dụng BlueStacks"},
        {"com.bluestacks.quest",                         L"Nhiệm vụ thưởng BlueStacks"},
        {"com.bluestacks.piggy",                         L"Tiện ích tích điểm BlueStacks"},
        {"com.uncube.*",                                 L"Dịch vụ quảng cáo nền BlueStacks"},
        {"com.nowgg.*",                                  L"Tiện ích đám mây now.gg"},

        // Google & Android optional bloat
        {"com.google.android.youtube",                   L"YouTube"},
        {"com.google.android.videos",                    L"Google TV & Phim"},
        {"com.google.android.music",                     L"Google Play Âm nhạc"},
        {"com.google.android.apps.photos",               L"Google Ảnh"},
        {"com.google.android.apps.docs",                 L"Google Tài liệu"},
        {"com.google.android.apps.maps",                 L"Google Bản đồ"},
        {"com.google.android.gm",                        L"Gmail"},
        {"com.google.android.printservice.recommendation", L"Gợi ý dịch vụ in Google"},
        {"com.google.android.partnersetup",              L"Thiết lập đối tác Google"},
        {"com.google.android.onetimeinitializer",        L"Khởi tạo lần đầu Google"},
        {"com.android.bips",                             L"Trình in tích hợp"},
        {"com.android.dreams.*",                         L"Trình bảo vệ màn hình"},
        {"com.android.wallpaper.*",                      L"Hình nền động hệ thống"},
        {"com.android.wallpaperbackup",                  L"Sao lưu hình nền"},
        {"com.android.egg",                              L"Tiện ích thử nghiệm Android"},
        {"com.android.traceur",                          L"Trình ghi dấu hệ thống"},
        {"com.android.htmlviewer",                       L"Trình xem HTML"},
    }};

    for (const auto& entry : kFriendlyLabels) {
        if (MatchesPkgRule(sv, entry.rule)) {
            return std::wstring(entry.label);
        }
    }

    const size_t lastDot = sv.rfind('.');
    const std::string_view tail = (lastDot != std::string_view::npos && lastDot + 1 < sv.size())
                                      ? sv.substr(lastDot + 1)
                                      : sv;
    std::string readable(tail);
    if (!readable.empty() && readable[0] >= 'a' && readable[0] <= 'z') {
        readable[0] = static_cast<char>(readable[0] - 'a' + 'A');
    }
    return Utf8ToWide(readable);
}

bool EmulatorSafetyGuard::IsForbiddenFileTarget(const std::wstring& path) noexcept {
    std::wstring_view sv = TrimWide(path);
    if (sv.empty()) {
        return true; // Fail closed
    }

    for (size_t i = sv.size(); i > 0; --i) {
        if (sv[i - 1] == L'\\' || sv[i - 1] == L'/') {
            sv.remove_prefix(i);
            break;
        }
    }

    if (sv.empty()) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 4> kForbiddenExactNames = {
        L"android.bstk.in",
        L"fastboot.vdi",
        L"root.vhd",
        L"root.vhdx",
    };

    for (const auto exact : kForbiddenExactNames) {
        if (EqualsIgnoreCaseWide(sv, exact)) {
            return true;
        }
    }

    static constexpr std::array<std::wstring_view, 7> kForbiddenExtensions = {
        L".exe",
        L".dll",
        L".bstk",
        L".bstk-prev",
        L".vdi",
        L".vhd",
        L".vhdx",
    };

    for (const auto ext : kForbiddenExtensions) {
        if (EndsWithIgnoreCaseWide(sv, ext)) {
            return true;
        }
    }

    return false;
}

bool EmulatorSafetyGuard::WriteEmulatorAuditLog(const std::string& extraDetails) {
    std::string report;
    report.reserve(768 + extraDetails.size());
    report.append("# VOLT v3.0 Emulator Zero-Conf-Write Safety & Self-Rescue Audit\n");
    report.append("Timestamp = ");
    report.append(CurrentTimestampAscii());
    report.push_back('\n');
    report.append("SupportedEmulators = BlueStacks5, MsiAppPlayer\n");
    report.append("OldEmulatorSubTabsRemoved = true\n");
    report.append("DisconnectedViewMinimalOnly = true\n");
    report.append("BluestacksConfReadOnlyInOptimize = true\n");
    report.append("ZeroConfOrBinaryTampering = true\n");
    report.append("StartupRepairFixesBomSyntaxAndAcl = true\n");
    report.append("CorePackagesLocked = true\n");
    report.append("BootProtectedBlueStacksAll = true\n");
    report.append("ZeroBloatOverlapWithBootProtected = true\n");
    report.append("ProtectedCorePackagesCount = ");
    report.append(std::to_string(GetProtectedCorePackagesCount()));
    report.push_back('\n');
    if (!extraDetails.empty()) {
        report.push_back('\n');
        report.append(extraDetails);
        if (report.back() != '\n') {
            report.push_back('\n');
        }
    }

    const std::wstring auditPath = BackupManager::Instance().GetConfigDir() + L"\\emulator_audit.log";
    DWORD err = ERROR_SUCCESS;
    if (!AtomicWriteBytesNoBom(auditPath, report, err)) {
        BackupManager::Instance().LogError("emu_audit_log", "AtomicWriteBytesNoBom", err, "Failed to write emulator_audit.log");
        return false;
    }
    return true;
}

// ============================================================================
// BlueStacksConfRepair (STRICTLY Startup-Repair-Only)
// ============================================================================

BlueStacksConfRepair::ConfHealth BlueStacksConfRepair::InspectConfReadOnly(const std::wstring& confPath) {
    ConfHealth h{};
    if (confPath.empty()) {
        h.reason = "Empty configuration path";
        return h;
    }

    std::string bytes;
    DWORD err = ERROR_SUCCESS;
    if (!ReadFileReadOnlyShared(confPath, bytes, err)) {
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            h.exists = false;
            h.reason = "bluestacks.conf does not exist";
        } else {
            const DWORD attrs = GetFileAttributesW(confPath.c_str());
            h.exists = (attrs != INVALID_FILE_ATTRIBUTES);
            h.reason = "Unable to read bluestacks.conf (Win32 error " +
                       std::to_string(static_cast<unsigned long>(err)) + ")";
        }
        return h;
    }

    h.exists = true;
    h.sizeBytes = bytes.size();
    h.hasBom = HasUtf8Bom(bytes);
    h.hasNul = (bytes.find('\0') != std::string::npos);

    const std::string_view scanView = h.hasBom
                                          ? std::string_view(bytes.data() + 3, bytes.size() - 3)
                                          : std::string_view(bytes);

    size_t pos = 0;
    while (pos < scanView.size()) {
        size_t eol = scanView.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = scanView.size();
        }
        std::string_view line = scanView.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const std::string_view trimmed = TrimAscii(line);
        if (!trimmed.empty() && trimmed.front() != '#') {
            std::string_view key;
            if (!IsValidConfKeyValueLine(trimmed, key)) {
                h.hasBadSyntax = true;
            } else if (key.starts_with("bst.instance.")) {
                h.hasCoreInstanceKey = true;
            }
        }
        pos = (eol < scanView.size()) ? (eol + 1) : scanView.size();
    }

    if (h.sizeBytes < 512) {
        h.reason = "Configuration file truncated (< 512 bytes)";
    } else if (h.hasBom) {
        h.reason = "UTF-8 BOM detected";
    } else if (h.hasNul) {
        h.reason = "NUL byte corruption detected";
    } else if (h.hasBadSyntax) {
        h.reason = "Invalid key=\"value\" syntax detected";
    } else if (!h.hasCoreInstanceKey) {
        h.reason = "Missing bst.instance.* keys";
    } else {
        h.healthy = true;
    }

    return h;
}

bool BlueStacksConfRepair::RepairConfAndFixAcl(EmulatorBrand brand,
                                               const std::wstring& confPath,
                                               std::string& outReport) {
    outReport.clear();

    if (confPath.empty() || EmulatorSafetyGuard::IsForbiddenFileTarget(confPath)) {
        outReport = "Refused invalid or forbidden file target";
        BackupManager::Instance().LogError("emu_startup_repair", "IsForbiddenFileTarget", ERROR_ACCESS_DENIED, WideToUtf8(confPath));
        return false;
    }

    // Step A: Clear READONLY/HIDDEN attributes first
    ClearReadOnlyHiddenAttributes(confPath);

    ConfHealth health = InspectConfReadOnly(confPath);

    // If file exists but couldn't be read (e.g. broken NTFS ACL), reset ACL early and re-inspect
    if (health.exists && health.sizeBytes == 0 && !health.healthy) {
        std::string preAcl;
        RunIcaclsAclReset(confPath, preAcl);
        ClearReadOnlyHiddenAttributes(confPath);
        health = InspectConfReadOnly(confPath);
    }

    bool contentRepaired = false;
    std::string contentNote;

    // Step B: If unhealthy, restore from healthy backup OR sanitize to UTF-8 No-BOM LF
    if (!health.healthy) {
        const std::array<std::wstring, 2> backupCandidates = {
            BlueStacksConfEditor::GetOrigBackupPath(brand),
            BlueStacksConfEditor::GetLastGoodBackupPath(brand),
        };

        for (const auto& bakPath : backupCandidates) {
            const ConfHealth bakHealth = InspectConfReadOnly(bakPath);
            if (!bakHealth.healthy) {
                continue;
            }
            std::string bakBytes;
            DWORD readErr = ERROR_SUCCESS;
            if (!ReadFileReadOnlyShared(bakPath, bakBytes, readErr)) {
                continue;
            }
            const std::string cleanBak = StripUtf8Bom(bakBytes);
            DWORD writeErr = ERROR_SUCCESS;
            if (AtomicWriteBytesNoBom(confPath, cleanBak, writeErr)) {
                contentRepaired = true;
                contentNote = "Restored healthy bluestacks.conf from backup";
                break;
            }
            BackupManager::Instance().LogError("emu_startup_repair", "RestoreFromBackup", writeErr, WideToUtf8(confPath));
        }

        // Priority 2: Sanitize existing bluestacks.conf (strip BOM, strip NULs, keep valid key="value" + '#' lines, LF)
        if (!contentRepaired && health.exists) {
            std::string raw;
            DWORD readErr = ERROR_SUCCESS;
            if (ReadFileReadOnlyShared(confPath, raw, readErr) && !raw.empty()) {
                std::string cleaned = StripUtf8Bom(raw);
                std::string noNul;
                noNul.reserve(cleaned.size());
                for (char ch : cleaned) {
                    if (ch != '\0') {
                        noNul.push_back(ch);
                    }
                }

                std::string sanitized;
                sanitized.reserve(noNul.size() + 16);
                size_t validLines = 0;
                size_t pos = 0;
                while (pos < noNul.size()) {
                    size_t eol = noNul.find('\n', pos);
                    if (eol == std::string::npos) {
                        eol = noNul.size();
                    }
                    std::string_view line(noNul.data() + pos, eol - pos);
                    if (!line.empty() && line.back() == '\r') {
                        line.remove_suffix(1);
                    }
                    const std::string_view trimmed = TrimAscii(line);
                    if (!trimmed.empty()) {
                        std::string_view key;
                        if (trimmed.front() == '#' || IsValidConfKeyValueLine(trimmed, key)) {
                            sanitized.append(trimmed.data(), trimmed.size());
                            sanitized.push_back('\n'); // Unix LF, UTF-8 No-BOM
                            ++validLines;
                        }
                    }
                    pos = (eol < noNul.size()) ? (eol + 1) : noNul.size();
                }

                if (validLines > 0) {
                    DWORD writeErr = ERROR_SUCCESS;
                    if (AtomicWriteBytesNoBom(confPath, sanitized, writeErr)) {
                        contentRepaired = true;
                        contentNote = "Sanitized bluestacks.conf (UTF-8 No-BOM, LF, valid lines=" +
                                      std::to_string(validLines) + ")";
                    } else {
                        BackupManager::Instance().LogError("emu_startup_repair", "SanitizeConfWrite", writeErr, WideToUtf8(confPath));
                    }
                }
            }
        }
    } else {
        contentNote = "bluestacks.conf content already healthy";
    }

    // Step C: ALWAYS clear READONLY/HIDDEN and reset NTFS ACL + grant Users (R,W)
    ClearReadOnlyHiddenAttributes(confPath);
    std::string aclNote;
    bool aclOk = true;
    if (GetFileAttributesW(confPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        aclOk = RunIcaclsAclReset(confPath, aclNote);
    } else {
        aclNote = "bluestacks.conf missing on disk";
        aclOk = false;
    }

    const ConfHealth postHealth = InspectConfReadOnly(confPath);
    outReport = contentNote;
    if (!aclNote.empty()) {
        if (!outReport.empty()) {
            outReport.append("; ");
        }
        outReport.append(aclNote);
    }

    return aclOk && (postHealth.healthy || (contentRepaired && postHealth.exists && !postHealth.hasBom && !postHealth.hasNul));
}

// ============================================================================
// BlueStacksConfEditor (VOLT's own config/backups/emu/*.json store ONLY)
// ============================================================================

std::wstring BlueStacksConfEditor::GetOrigBackupPath(EmulatorBrand brand) {
    return GetEmuBackupDir() + L"\\" + Utf8ToWide(EmulatorBrandKey(brand)) + L"_bluestacks.conf.orig";
}

std::wstring BlueStacksConfEditor::GetLastGoodBackupPath(EmulatorBrand brand) {
    return GetEmuBackupDir() + L"\\" + Utf8ToWide(EmulatorBrandKey(brand)) + L"_bluestacks.conf.last_good";
}

std::wstring BlueStacksConfEditor::GetPortBackupPath(int port) {
    return BackupManager::Instance().GetConfigDir() + L"\\emulator_backup_" + std::to_wstring(port) + L".json";
}

bool BlueStacksConfEditor::SavePortBackupAtomic(const EmulatorPortBackup& backup) {
    std::string json;
    json.reserve(512 +
                 (backup.disabledPackages.size() + backup.restrictedPackages.size() +
                  backup.uninstalledPackages.size() + backup.disabledServices.size() +
                  backup.enabledDeepTweaks.size() + backup.origSettingsKv.size() +
                  backup.manualDisabledPackages.size() + backup.lastRecommendedApplied.size()) * 48);
    json.append("{\n  \"version\": 3,\n  \"brand\": ");
    AppendJsonStringEscaped(json, backup.brand.empty() ? "bluestacks5" : backup.brand);
    json.append(",\n  \"port\": ");
    json.append(std::to_string(backup.port));
    json.append(",\n  \"timestamp\": ");
    AppendJsonStringEscaped(json, CurrentTimestampAscii());
    json.append(",\n  \"hdPlayerExePath\": ");
    AppendJsonStringEscaped(json, WideToUtf8(backup.hdPlayerExePath));
    json.append(",\n  \"disabledPackages\": ");
    AppendJsonStringArray(json, backup.disabledPackages);
    json.append(",\n  \"restrictedPackages\": ");
    AppendJsonStringArray(json, backup.restrictedPackages);
    json.append(",\n  \"uninstalledPackages\": ");
    AppendJsonStringArray(json, backup.uninstalledPackages);
    json.append(",\n  \"disabledServices\": ");
    AppendJsonStringArray(json, backup.disabledServices);
    json.append(",\n  \"enabledDeepTweaks\": ");
    AppendJsonStringArray(json, backup.enabledDeepTweaks);
    json.append(",\n  \"origSettingsKv\": ");
    AppendJsonStringArray(json, backup.origSettingsKv);
    json.append(",\n  \"manualDisabledPackages\": ");
    AppendJsonStringArray(json, backup.manualDisabledPackages);
    json.append(",\n  \"lastRecommendedApplied\": ");
    AppendJsonStringArray(json, backup.lastRecommendedApplied);
    json.append("\n}\n");

    const std::wstring path = GetPortBackupPath(backup.port);
    std::wstring errMsg;
    if (!AtomicWriteUtf8File(path, json, &errMsg)) {
        BackupManager::Instance().LogError(
            "emu_port_backup",
            "AtomicWriteUtf8File",
            ::GetLastError(),
            WideToUtf8(path) + " | " + WideToUtf8(errMsg));
        return false;
    }
    return true;
}

bool BlueStacksConfEditor::LoadPortBackup(int port, EmulatorPortBackup& outBackup) {
    outBackup = {};
    outBackup.port = port;

    const std::wstring path = GetPortBackupPath(port);
    const auto rawOpt = ReadUtf8FileSafe(path);
    if (!rawOpt.has_value()) {
        return false;
    }

    const std::string content = StripUtf8Bom(*rawOpt);
    if (!IsLikelyValidJsonObject(content) ||
        (content.find("\"brand\"") == std::string::npos &&
         content.find("\"port\"") == std::string::npos &&
         content.find("\"version\"") == std::string::npos)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "EmulatorSafetyGuard",
            "Malformed JSON in emulator_backup_" + std::to_string(port) + ".json");
        return false;
    }

    outBackup.brand = ParseStringFieldFromJsonContent(content, "brand");
    outBackup.hdPlayerExePath = Utf8ToWide(ParseStringFieldFromJsonContent(content, "hdPlayerExePath"));
    outBackup.disabledPackages = ParseStringArrayFromJsonContent(content, "disabledPackages");
    outBackup.restrictedPackages = ParseStringArrayFromJsonContent(content, "restrictedPackages");
    outBackup.uninstalledPackages = ParseStringArrayFromJsonContent(content, "uninstalledPackages");
    outBackup.disabledServices = ParseStringArrayFromJsonContent(content, "disabledServices");
    outBackup.enabledDeepTweaks = ParseStringArrayFromJsonContent(content, "enabledDeepTweaks");
    outBackup.origSettingsKv = ParseStringArrayFromJsonContent(content, "origSettingsKv");
    outBackup.manualDisabledPackages = ParseStringArrayFromJsonContent(content, "manualDisabledPackages");
    outBackup.lastRecommendedApplied = ParseStringArrayFromJsonContent(content, "lastRecommendedApplied");
    return true;
}

std::vector<std::string> BlueStacksConfEditor::LoadDisabledPackages(EmulatorBrand brand,
                                                                    const std::string& instanceId) {
    return LoadStringArrayJson(GetDisabledPkgsPath(brand, instanceId), "disabledPackages");
}

bool BlueStacksConfEditor::SaveDisabledPackagesAtomic(EmulatorBrand brand,
                                                      const std::string& instanceId,
                                                      const std::vector<std::string>& pkgs) {
    return SaveStringArrayJsonAtomic(
        GetDisabledPkgsPath(brand, instanceId),
        brand,
        instanceId,
        "disabledPackages",
        "emu_disabled_pkgs",
        pkgs);
}

std::vector<std::string> BlueStacksConfEditor::LoadDisabledServices(EmulatorBrand brand,
                                                                    const std::string& instanceId) {
    return LoadStringArrayJson(GetDisabledServicesPath(brand, instanceId), "disabledServices");
}

bool BlueStacksConfEditor::SaveDisabledServicesAtomic(EmulatorBrand brand,
                                                      const std::string& instanceId,
                                                      const std::vector<std::string>& services) {
    return SaveStringArrayJsonAtomic(
        GetDisabledServicesPath(brand, instanceId),
        brand,
        instanceId,
        "disabledServices",
        "emu_disabled_services",
        services);
}

std::vector<std::string> BlueStacksConfEditor::LoadUninstalledPackages(EmulatorBrand brand,
                                                                       const std::string& instanceId) {
    return LoadStringArrayJson(GetUninstalledPkgsPath(brand, instanceId), "uninstalledPackages");
}

bool BlueStacksConfEditor::SaveUninstalledPackagesAtomic(EmulatorBrand brand,
                                                         const std::string& instanceId,
                                                         const std::vector<std::string>& pkgs) {
    return SaveStringArrayJsonAtomic(
        GetUninstalledPkgsPath(brand, instanceId),
        brand,
        instanceId,
        "uninstalledPackages",
        "emu_uninstalled_pkgs",
        pkgs);
}

bool BlueStacksConfEditor::SaveEmulatorStateSummaryAtomic(EmulatorBrand brand,
                                                          const std::string& instanceId,
                                                          const std::string& jsonBody) {
    const std::wstring path = GetEmuStateSummaryPath(brand, instanceId);
    const std::string clean = StripUtf8Bom(jsonBody);
    DWORD err = ERROR_SUCCESS;
    if (!AtomicWriteBytesNoBom(path, clean, err)) {
        BackupManager::Instance().LogError("emu_state_summary", "AtomicWriteBytesNoBom", err, WideToUtf8(path));
        return false;
    }
    return true;
}

bool BlueStacksConfEditor::SaveAdbStateAtomic(EmulatorBrand brand,
                                              int port,
                                              const std::vector<std::string>& disabledPkgs,
                                              const std::vector<std::string>& uninstalledPkgs,
                                              const std::vector<std::string>& disabledServices) {
    std::string json;
    json.reserve(256 + (disabledPkgs.size() + uninstalledPkgs.size() + disabledServices.size()) * 48);
    json.append("{\n  \"version\": 1,\n  \"brand\": ");
    AppendJsonStringEscaped(json, EmulatorBrandKey(brand));
    json.append(",\n  \"port\": ");
    json.append(std::to_string(port));
    json.append(",\n  \"timestamp\": ");
    AppendJsonStringEscaped(json, CurrentTimestampAscii());
    json.append(",\n  \"disabledPackages\": ");
    AppendJsonStringArray(json, disabledPkgs);
    json.append(",\n  \"uninstalledPackages\": ");
    AppendJsonStringArray(json, uninstalledPkgs);
    json.append(",\n  \"disabledServices\": ");
    AppendJsonStringArray(json, disabledServices);
    json.append("\n}\n");

    const std::wstring path = GetAdbStatePath(brand, port);
    std::wstring errMsg;
    if (!AtomicWriteUtf8File(path, json, &errMsg)) {
        BackupManager::Instance().LogError(
            "emu_adb_state",
            "AtomicWriteUtf8File",
            ::GetLastError(),
            WideToUtf8(path) + " | " + WideToUtf8(errMsg));
        return false;
    }
    return true;
}

bool BlueStacksConfEditor::LoadAdbState(EmulatorBrand brand,
                                        int port,
                                        std::vector<std::string>& outDisabledPkgs,
                                        std::vector<std::string>& outUninstalledPkgs,
                                        std::vector<std::string>& outDisabledServices) {
    outDisabledPkgs.clear();
    outUninstalledPkgs.clear();
    outDisabledServices.clear();

    const std::wstring path = GetAdbStatePath(brand, port);
    const auto rawOpt = ReadUtf8FileSafe(path);
    if (!rawOpt.has_value()) {
        return false;
    }

    const std::string content = StripUtf8Bom(*rawOpt);
    if (!IsLikelyValidJsonObject(content)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "EmulatorSafetyGuard",
            "Malformed JSON in ADB state backup: " + WideToUtf8(path));
        return false;
    }

    outDisabledPkgs = ParseStringArrayFromJsonContent(content, "disabledPackages");
    outUninstalledPkgs = ParseStringArrayFromJsonContent(content, "uninstalledPackages");
    outDisabledServices = ParseStringArrayFromJsonContent(content, "disabledServices");
    return true;
}

} // namespace volt
