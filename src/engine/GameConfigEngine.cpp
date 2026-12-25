#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include "engine/GameConfigEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/ProToolsEngine.h"
#include "engine/WinRegistry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string_view>
#include <tuple>

namespace volt {
namespace {

// ============================================================================
// String, Path, Process & File Helpers
// ============================================================================

constexpr wchar_t ToLowerCharW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

std::wstring ToLowerW(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(ToLowerCharW(ch));
    }
    return out;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerCharW(a[i]) != ToLowerCharW(b[i])) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCaseW(std::wstring_view s, std::wstring_view prefix) noexcept {
    if (prefix.size() > s.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerCharW(s[i]) != ToLowerCharW(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool EndsWithIgnoreCaseW(std::wstring_view s, std::wstring_view suffix) noexcept {
    if (suffix.size() > s.size()) {
        return false;
    }
    const size_t offset = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (ToLowerCharW(s[offset + i]) != ToLowerCharW(suffix[i])) {
            return false;
        }
    }
    return true;
}

std::string TrimAscii(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) {
        ++a;
    }
    size_t b = sv.size();
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) {
        --b;
    }
    return std::string(sv.substr(a, b - a));
}

bool EqualsIgnoreCaseA(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

bool FileExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0U;
}

bool DirectoryExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0U;
}

void ClearReadOnlyAttrIfSet(const std::wstring& path) noexcept {
    if (path.empty()) {
        return;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0U) {
        (void)::SetFileAttributesW(path.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }
}

std::wstring GetKnownFolderPathW(REFKNOWNFOLDERID fid) {
    PWSTR raw = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(fid, 0, nullptr, &raw)) && raw != nullptr) {
        std::wstring res(raw);
        ::CoTaskMemFree(raw);
        return res;
    }
    return {};
}

bool IsAnyProcessRunning(const std::vector<std::wstring>& exeNames) noexcept {
    if (exeNames.empty()) {
        return false;
    }
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return false;
    }
    do {
        const std::wstring_view cur(pe.szExeFile);
        for (const auto& target : exeNames) {
            if (EqualsIgnoreCaseW(cur, target)) {
                return true;
            }
        }
    } while (::Process32NextW(snap.Get(), &pe));
    return false;
}

int ComputeAutoFpsCap(int fpsCapOverride) {
    if (fpsCapOverride > 0) {
        return (std::max)(30, fpsCapOverride);
    }
    const RefreshSummary rs = ProToolsEngine::QueryPrimaryRefreshSummary();
    const int cap = static_cast<int>(std::floor(static_cast<double>(rs.maxHz) * 0.95));
    return (std::max)(30, cap);
}

std::string GameIdSlug(GameId id) {
    switch (id) {
        case GameId::Roblox:          return "roblox";
        case GameId::MinecraftJava:   return "minecraft_java";
        case GameId::Valorant:        return "valorant";
        case GameId::Fortnite:        return "fortnite";
        case GameId::CS2:             return "cs2";
        case GameId::GenshinImpact:   return "genshin_impact";
        case GameId::LeagueOfLegends: return "league_of_legends";
        default:                      return "unknown";
    }
}

std::wstring GameDisplayName(GameId id) {
    switch (id) {
        case GameId::Roblox:          return L"Roblox";
        case GameId::MinecraftJava:   return L"Minecraft Java";
        case GameId::Valorant:        return L"Valorant";
        case GameId::Fortnite:        return L"Fortnite";
        case GameId::CS2:             return L"Counter-Strike 2";
        case GameId::GenshinImpact:   return L"Genshin Impact";
        case GameId::LeagueOfLegends: return L"League of Legends";
        default:                      return L"Game";
    }
}

std::wstring GetGameBackupDir(const std::wstring& backupRootDir, GameId id) {
    std::wstring base = backupRootDir;
    if (!base.empty() && base.back() != L'\\') {
        base.push_back(L'\\');
    }
    return base + Utf8ToWide(GameIdSlug(id));
}

std::wstring GetDefaultGameBackupRootDir() {
    std::wstring cfg = BackupManager::Instance().GetConfigDir();
    if (!cfg.empty() && cfg.back() != L'\\') {
        cfg.push_back(L'\\');
    }
    return cfg + L"game_backups";
}

// ============================================================================
// First-Touch File Backup & Verified Atomic Write / Restore
// ============================================================================

struct BackupFileEntry {
    std::string key;
    std::wstring targetPath;
    bool existedOriginal = false;
};

std::string EscapePipeField(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\r' || ch == '\n') {
            continue;
        }
        out.push_back(ch);
    }
    return out;
}

std::vector<BackupFileEntry> LoadBackupManifest(const std::wstring& backupDir) {
    std::vector<BackupFileEntry> entries;
    const auto raw = ReadUtf8FileSafe(backupDir + L"\\manifest.tsv");
    if (!raw.has_value()) {
        return entries;
    }
    size_t pos = 0;
    while (pos < raw->size()) {
        size_t eol = raw->find('\n', pos);
        if (eol == std::string::npos) {
            eol = raw->size();
        }
        const std::string line = TrimAscii(std::string_view(raw->data() + pos, eol - pos));
        pos = (eol < raw->size()) ? (eol + 1) : raw->size();
        if (line.empty()) {
            continue;
        }
        const size_t t1 = line.find('\t');
        if (t1 == std::string::npos) {
            continue;
        }
        const size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) {
            continue;
        }
        BackupFileEntry e{};
        e.key = line.substr(0, t1);
        e.existedOriginal = (line.substr(t1 + 1, t2 - (t1 + 1)) == "1");
        e.targetPath = Utf8ToWide(line.substr(t2 + 1));
        if (!e.key.empty() && !e.targetPath.empty()) {
            entries.push_back(std::move(e));
        }
    }
    return entries;
}

bool SaveBackupManifest(const std::wstring& backupDir, const std::vector<BackupFileEntry>& entries) {
    std::string text;
    text.reserve(entries.size() * 128);
    for (const auto& e : entries) {
        text += EscapePipeField(e.key);
        text.push_back('\t');
        text.push_back(e.existedOriginal ? '1' : '0');
        text.push_back('\t');
        text += EscapePipeField(WideToUtf8(e.targetPath));
        text.push_back('\n');
    }
    return AtomicWriteUtf8File(backupDir + L"\\manifest.tsv", text);
}

bool EnsureFirstTouchBackup(const std::wstring& backupDir,
                            const std::string& fileKey,
                            const std::wstring& targetPath) {
    if (targetPath.empty()) {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(backupDir), ec);

    auto entries = LoadBackupManifest(backupDir);
    for (const auto& e : entries) {
        if (e.key == fileKey) {
            return true; // Immutable first-touch backup already recorded!
        }
    }

    BackupFileEntry rec{};
    rec.key = fileKey;
    rec.targetPath = targetPath;
    rec.existedOriginal = FileExistsW(targetPath);

    if (rec.existedOriginal) {
        const auto origBytes = ReadUtf8FileSafe(targetPath);
        if (!origBytes.has_value()) {
            return false;
        }
        const std::wstring origCopyPath = backupDir + L"\\" + Utf8ToWide(fileKey) + L".orig";
        if (!AtomicWriteUtf8File(origCopyPath, *origBytes)) {
            return false;
        }
    }

    entries.push_back(std::move(rec));
    return SaveBackupManifest(backupDir, entries);
}

bool WriteConfigFileVerified(const std::wstring& targetPath, const std::string& content) {
    if (targetPath.empty()) {
        return false;
    }
    ClearReadOnlyAttrIfSet(targetPath);
    const std::filesystem::path p(targetPath);
    if (!p.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    if (!AtomicWriteUtf8File(targetPath, content)) {
        return false;
    }
    const auto readBack = ReadUtf8FileSafe(targetPath);
    return readBack.has_value() && (*readBack == content);
}

bool RestoreFromBackupDir(const std::wstring& backupDir, std::wstring& outErr) {
    const auto entries = LoadBackupManifest(backupDir);
    if (entries.empty()) {
        outErr = L"Chưa có bản sao lưu gốc để khôi phục.";
        return false;
    }

    for (const auto& e : entries) {
        if (e.existedOriginal) {
            const std::wstring origCopyPath = backupDir + L"\\" + Utf8ToWide(e.key) + L".orig";
            const auto origBytes = ReadUtf8FileSafe(origCopyPath);
            if (!origBytes.has_value()) {
                outErr = L"Thiếu dữ liệu bản sao lưu gốc.";
                return false;
            }
            if (!WriteConfigFileVerified(e.targetPath, *origBytes)) {
                outErr = L"Không thể ghi khôi phục tệp cấu hình gốc.";
                return false;
            }
        } else {
            if (FileExistsW(e.targetPath)) {
                ClearReadOnlyAttrIfSet(e.targetPath);
                if (!::DeleteFileW(e.targetPath.c_str())) {
                    outErr = L"Không thể gỡ tệp cấu hình do Sora tạo.";
                    return false;
                }
            }
        }
    }

    return true;
}

// ============================================================================
// Format-Specific Safe Config Updaters (Zero Game Binary / Memory Access)
// ============================================================================

// ============================================================================
// Strict Flat JSON Object Parser & Lossless Key Merger (Zero External Deps)
// ============================================================================

struct JsonObjectMember {
    std::string rawKeyToken; // Including quotes, e.g. "\"FFlagCustom\""
    std::string decodedKey;  // Simple key name for exact matching
    std::string rawValue;    // Exact verbatim JSON value slice
};

void SkipJsonWs(std::string_view s, size_t& i) noexcept {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) {
        ++i;
    }
}

bool ParseJsonStringToken(std::string_view s, size_t& i, std::string& outRaw, std::string& outDecoded) {
    if (i >= s.size() || s[i] != '"') {
        return false;
    }
    const size_t start = i++;
    outDecoded.clear();
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i++]);
        if (c == '"') {
            outRaw.assign(s.substr(start, i - start));
            return true;
        }
        if (c < 0x20U) {
            return false;
        }
        if (c == '\\') {
            if (i >= s.size()) {
                return false;
            }
            const char esc = s[i++];
            switch (esc) {
                case '"':  outDecoded.push_back('"'); break;
                case '\\': outDecoded.push_back('\\'); break;
                case '/':  outDecoded.push_back('/'); break;
                case 'b':  outDecoded.push_back('\b'); break;
                case 'f':  outDecoded.push_back('\f'); break;
                case 'n':  outDecoded.push_back('\n'); break;
                case 'r':  outDecoded.push_back('\r'); break;
                case 't':  outDecoded.push_back('\t'); break;
                case 'u': {
                    if (i + 4 > s.size()) {
                        return false;
                    }
                    for (size_t k = 0; k < 4; ++k) {
                        const char h = s[i + k];
                        const bool isHex = (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F');
                        if (!isHex) {
                            return false;
                        }
                    }
                    outDecoded.append(s.substr(i - 2, 6));
                    i += 4;
                    break;
                }
                default:
                    return false;
            }
        } else {
            outDecoded.push_back(static_cast<char>(c));
        }
    }
    return false;
}

bool ValidateJsonValue(std::string_view s, size_t& i, int depth);

bool ValidateJsonObject(std::string_view s, size_t& i, int depth) {
    if (depth > 64 || i >= s.size() || s[i] != '{') {
        return false;
    }
    ++i;
    SkipJsonWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }
    for (;;) {
        SkipJsonWs(s, i);
        std::string rawK;
        std::string decK;
        if (!ParseJsonStringToken(s, i, rawK, decK)) {
            return false;
        }
        SkipJsonWs(s, i);
        if (i >= s.size() || s[i] != ':') {
            return false;
        }
        ++i;
        SkipJsonWs(s, i);
        if (!ValidateJsonValue(s, i, depth + 1)) {
            return false;
        }
        SkipJsonWs(s, i);
        if (i >= s.size()) {
            return false;
        }
        if (s[i] == '}') {
            ++i;
            return true;
        }
        if (s[i] != ',') {
            return false;
        }
        ++i;
    }
}

bool ValidateJsonArray(std::string_view s, size_t& i, int depth) {
    if (depth > 64 || i >= s.size() || s[i] != '[') {
        return false;
    }
    ++i;
    SkipJsonWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    for (;;) {
        SkipJsonWs(s, i);
        if (!ValidateJsonValue(s, i, depth + 1)) {
            return false;
        }
        SkipJsonWs(s, i);
        if (i >= s.size()) {
            return false;
        }
        if (s[i] == ']') {
            ++i;
            return true;
        }
        if (s[i] != ',') {
            return false;
        }
        ++i;
    }
}

bool ValidateJsonNumber(std::string_view s, size_t& i) noexcept {
    if (i < s.size() && s[i] == '-') {
        ++i;
    }
    if (i >= s.size()) {
        return false;
    }
    if (s[i] == '0') {
        ++i;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    } else {
        return false;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        if (i >= s.size() || s[i] < '0' || s[i] > '9') {
            return false;
        }
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            ++i;
        }
        if (i >= s.size() || s[i] < '0' || s[i] > '9') {
            return false;
        }
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            ++i;
        }
    }
    return true;
}

bool ValidateJsonValue(std::string_view s, size_t& i, int depth) {
    if (i >= s.size()) {
        return false;
    }
    const char ch = s[i];
    if (ch == '"') {
        std::string raw;
        std::string dec;
        return ParseJsonStringToken(s, i, raw, dec);
    }
    if (ch == '{') {
        return ValidateJsonObject(s, i, depth);
    }
    if (ch == '[') {
        return ValidateJsonArray(s, i, depth);
    }
    if (ch == 't') {
        if (s.substr(i, 4) == "true") {
            i += 4;
            return true;
        }
        return false;
    }
    if (ch == 'f') {
        if (s.substr(i, 5) == "false") {
            i += 5;
            return true;
        }
        return false;
    }
    if (ch == 'n') {
        if (s.substr(i, 4) == "null") {
            i += 4;
            return true;
        }
        return false;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        return ValidateJsonNumber(s, i);
    }
    return false;
}

bool ParseTopLevelJsonObject(std::string_view input, std::vector<JsonObjectMember>& outMembers) {
    outMembers.clear();
    if (input.size() >= 3 &&
        static_cast<unsigned char>(input[0]) == 0xEFU &&
        static_cast<unsigned char>(input[1]) == 0xBBU &&
        static_cast<unsigned char>(input[2]) == 0xBFU) {
        input.remove_prefix(3);
    }
    size_t i = 0;
    SkipJsonWs(input, i);
    if (i == input.size()) {
        return true; // Empty/whitespace-only file treated as empty JSON object
    }
    if (input[i] != '{') {
        return false;
    }
    ++i;
    SkipJsonWs(input, i);
    if (i < input.size() && input[i] == '}') {
        ++i;
        SkipJsonWs(input, i);
        return i == input.size();
    }
    for (;;) {
        SkipJsonWs(input, i);
        JsonObjectMember mem{};
        if (!ParseJsonStringToken(input, i, mem.rawKeyToken, mem.decodedKey)) {
            return false;
        }
        SkipJsonWs(input, i);
        if (i >= input.size() || input[i] != ':') {
            return false;
        }
        ++i;
        SkipJsonWs(input, i);
        const size_t valStart = i;
        if (!ValidateJsonValue(input, i, 1)) {
            return false;
        }
        mem.rawValue.assign(input.substr(valStart, i - valStart));
        outMembers.push_back(std::move(mem));
        SkipJsonWs(input, i);
        if (i >= input.size()) {
            return false;
        }
        if (input[i] == '}') {
            ++i;
            SkipJsonWs(input, i);
            return i == input.size();
        }
        if (input[i] != ',') {
            return false;
        }
        ++i;
    }
}

std::vector<std::pair<std::string, std::string>> BuildRobloxManagedFlags(GamePreset preset, int fpsCap) {
    const bool maxFps = (preset == GamePreset::MaxFps);
    return {
        {"DFIntTaskSchedulerTargetFps", std::to_string(fpsCap)},
        {"FIntRenderShadowIntensity", maxFps ? "0" : "50"},
        {"FFlagDisablePostFx", maxFps ? "true" : "false"},
        {"DFFlagTextureQualityOverrideEnabled", "true"},
        {"DFIntTextureQualityOverride", maxFps ? "0" : "2"},
        {"FFlagHandleAltEnterFullscreenManually", "false"},
    };
}

// Merges only Sora-managed keys into an existing JSON object, preserving 100% of custom user FastFlags.
bool MergeRobloxFastFlagsJson(const std::string& existingJson,
                              GamePreset preset,
                              int fpsCap,
                              std::string& outMergedJson) {
    std::vector<JsonObjectMember> members;
    if (!ParseTopLevelJsonObject(existingJson, members)) {
        return false;
    }

    const auto updates = BuildRobloxManagedFlags(preset, fpsCap);
    for (const auto& [k, rawVal] : updates) {
        bool updated = false;
        for (auto& m : members) {
            if (m.decodedKey == k) {
                m.rawValue = rawVal;
                updated = true;
                break;
            }
        }
        if (!updated) {
            JsonObjectMember added{};
            added.rawKeyToken = "\"" + k + "\"";
            added.decodedKey = k;
            added.rawValue = rawVal;
            members.push_back(std::move(added));
        }
    }

    std::string out;
    out.reserve(existingJson.size() + 320);
    out += "{\n";
    for (size_t idx = 0; idx < members.size(); ++idx) {
        out += "  " + members[idx].rawKeyToken + ": " + members[idx].rawValue;
        if (idx + 1u < members.size()) {
            out.push_back(',');
        }
        out.push_back('\n');
    }
    out += "}\n";
    outMergedJson = std::move(out);
    return true;
}

std::string UpdateXmlNamedTag(const std::string& xml,
                              const std::string& tagType,
                              const std::string& attrName,
                              const std::string& newVal) {
    const std::string openTag = "<" + tagType + " name=\"" + attrName + "\">";
    const std::string closeTag = "</" + tagType + ">";
    const size_t p1 = xml.find(openTag);
    if (p1 == std::string::npos) {
        return xml;
    }
    const size_t valStart = p1 + openTag.size();
    const size_t p2 = xml.find(closeTag, valStart);
    if (p2 == std::string::npos) {
        return xml;
    }
    return xml.substr(0, valStart) + newVal + xml.substr(p2);
}

std::string UpdateRobloxGlobalXml(const std::string& existingXml, GamePreset preset, int fpsCap) {
    const bool maxFps = (preset == GamePreset::MaxFps);
    std::string out = existingXml;
    out = UpdateXmlNamedTag(out, "int", "SavedQualityLevel", maxFps ? "1" : "3");
    out = UpdateXmlNamedTag(out, "int", "FramerateCap", std::to_string(fpsCap));
    out = UpdateXmlNamedTag(out, "token", "GraphicsMode", maxFps ? "2" : "1");
    return out;
}

std::string UpdateColonKeyValueFile(const std::string& existing,
                                    const std::vector<std::pair<std::string, std::string>>& updates) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < existing.size()) {
        size_t eol = existing.find('\n', pos);
        if (eol == std::string::npos) {
            eol = existing.size();
        }
        std::string line = existing.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        pos = (eol < existing.size()) ? (eol + 1) : existing.size();
    }

    std::vector<bool> updated(updates.size(), false);
    for (std::string& line : lines) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = TrimAscii(std::string_view(line.data(), colon));
        for (size_t i = 0; i < updates.size(); ++i) {
            if (key == updates[i].first) {
                line = updates[i].first + ":" + updates[i].second;
                updated[i] = true;
                break;
            }
        }
    }

    for (size_t i = 0; i < updates.size(); ++i) {
        if (!updated[i]) {
            lines.push_back(updates[i].first + ":" + updates[i].second);
        }
    }

    std::string out;
    out.reserve(existing.size() + 256);
    for (const auto& l : lines) {
        out += l;
        out.push_back('\n');
    }
    return out;
}

std::string UpdateJsonBoolKeySimple(const std::string& json, const std::string& key, bool val) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return json;
    }
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) {
        return json;
    }
    size_t vStart = colon + 1;
    while (vStart < json.size() && (json[vStart] == ' ' || json[vStart] == '\t')) {
        ++vStart;
    }
    size_t vEnd = vStart;
    while (vEnd < json.size() &&
           ((json[vEnd] >= 'a' && json[vEnd] <= 'z') || (json[vEnd] >= 'A' && json[vEnd] <= 'Z'))) {
        ++vEnd;
    }
    if (vEnd == vStart) {
        return json;
    }
    return json.substr(0, vStart) + (val ? "true" : "false") + json.substr(vEnd);
}

std::string UpdateUnrealIniFile(const std::string& existing,
                                const std::vector<std::pair<std::string, std::string>>& updates) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < existing.size()) {
        size_t eol = existing.find('\n', pos);
        if (eol == std::string::npos) {
            eol = existing.size();
        }
        std::string line = existing.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        pos = (eol < existing.size()) ? (eol + 1) : existing.size();
    }

    std::vector<bool> updated(updates.size(), false);
    for (std::string& line : lines) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = TrimAscii(std::string_view(line.data(), eq));
        for (size_t i = 0; i < updates.size(); ++i) {
            if (EqualsIgnoreCaseA(key, updates[i].first)) {
                line = updates[i].first + "=" + updates[i].second;
                updated[i] = true;
                break;
            }
        }
    }

    // Append any missing keys under their appropriate INI section
    std::vector<std::pair<std::string, std::string>> missingScalability;
    std::vector<std::pair<std::string, std::string>> missingGeneral;
    for (size_t i = 0; i < updates.size(); ++i) {
        if (!updated[i]) {
            if (updates[i].first.rfind("sg.", 0) == 0) {
                missingScalability.push_back(updates[i]);
            } else {
                missingGeneral.push_back(updates[i]);
            }
        }
    }

    if (!missingScalability.empty()) {
        size_t insertIdx = lines.size();
        bool foundSec = false;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (EqualsIgnoreCaseA(TrimAscii(lines[i]), "[ScalabilityGroups]")) {
                foundSec = true;
                insertIdx = i + 1;
                while (insertIdx < lines.size() &&
                       (lines[insertIdx].empty() || lines[insertIdx][0] != '[')) {
                    ++insertIdx;
                }
                break;
            }
        }
        if (!foundSec) {
            lines.emplace_back("[ScalabilityGroups]");
            insertIdx = lines.size();
        }
        for (const auto& kv : missingScalability) {
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertIdx++), kv.first + "=" + kv.second);
        }
    }

    if (!missingGeneral.empty()) {
        for (const auto& kv : missingGeneral) {
            lines.push_back(kv.first + "=" + kv.second);
        }
    }

    std::string out;
    out.reserve(existing.size() + 256);
    for (const auto& l : lines) {
        out += l;
        out.push_back('\n');
    }
    return out;
}

std::string UpdateValveVideoTxt(const std::string& existing,
                                const std::vector<std::pair<std::string, std::string>>& updates) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < existing.size()) {
        size_t eol = existing.find('\n', pos);
        if (eol == std::string::npos) {
            eol = existing.size();
        }
        std::string line = existing.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        pos = (eol < existing.size()) ? (eol + 1) : existing.size();
    }

    std::vector<bool> updated(updates.size(), false);
    for (std::string& line : lines) {
        const size_t q1 = line.find('"');
        if (q1 == std::string::npos) {
            continue;
        }
        const size_t q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(q1 + 1, q2 - (q1 + 1));
        for (size_t i = 0; i < updates.size(); ++i) {
            if (EqualsIgnoreCaseA(key, updates[i].first)) {
                line = "\t\"" + updates[i].first + "\"\t\t\"" + updates[i].second + "\"";
                updated[i] = true;
                break;
            }
        }
    }

    // Insert missing settings before final closing '}' if present
    size_t closeIdx = lines.size();
    for (size_t i = lines.size(); i > 0; --i) {
        if (TrimAscii(lines[i - 1]) == "}") {
            closeIdx = i - 1;
            break;
        }
    }
    for (size_t i = 0; i < updates.size(); ++i) {
        if (!updated[i]) {
            lines.insert(
                lines.begin() + static_cast<std::ptrdiff_t>(closeIdx++),
                "\t\"" + updates[i].first + "\"\t\t\"" + updates[i].second + "\"");
        }
    }

    std::string out;
    out.reserve(existing.size() + 256);
    for (const auto& l : lines) {
        out += l;
        out.push_back('\n');
    }
    return out;
}

std::string BuildCs2AutoexecCfg(const std::string& existing, int fpsCap) {
    constexpr const char* kBeginMarker = "// --- Sora Utility FPS Preset Begin ---";
    constexpr const char* kEndMarker = "// --- Sora Utility FPS Preset End ---";
    constexpr const char* kLegacyBegin = "// --- VOLT Engine FPS Preset Begin ---";
    constexpr const char* kLegacyEnd = "// --- VOLT Engine FPS Preset End ---";

    std::string base = existing;
    auto stripBlock = [&base](const char* beginMark, const char* endMark) {
        const size_t bPos = base.find(beginMark);
        if (bPos != std::string::npos) {
            const size_t ePos = base.find(endMark, bPos);
            if (ePos != std::string::npos) {
                size_t cutEnd = ePos + std::strlen(endMark);
                while (cutEnd < base.size() && (base[cutEnd] == '\r' || base[cutEnd] == '\n')) {
                    ++cutEnd;
                }
                base.erase(bPos, cutEnd - bPos);
            }
        }
    };
    stripBlock(kLegacyBegin, kLegacyEnd);
    stripBlock(kBeginMarker, kEndMarker);

    if (!base.empty() && base.back() != '\n') {
        base.push_back('\n');
    }
    base += std::string(kBeginMarker) + "\n";
    base += "fps_max " + std::to_string(fpsCap) + "\n";
    base += "cl_autohelp 0\n";
    base += "r_fullscreen_gamma 2.2\n";
    base += std::string(kEndMarker) + "\n";
    return base;
}

std::string UpdateSectionedIniFile(
    const std::string& existing,
    const std::vector<std::tuple<std::string, std::string, std::string>>& updates) {
    // updates tuple: (sectionHeader without brackets, key, value)
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < existing.size()) {
        size_t eol = existing.find('\n', pos);
        if (eol == std::string::npos) {
            eol = existing.size();
        }
        std::string line = existing.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        pos = (eol < existing.size()) ? (eol + 1) : existing.size();
    }

    std::vector<bool> updated(updates.size(), false);
    std::string curSection;
    for (std::string& line : lines) {
        const std::string t = TrimAscii(line);
        if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
            curSection = TrimAscii(std::string_view(t.data() + 1, t.size() - 2));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = TrimAscii(std::string_view(line.data(), eq));
        for (size_t i = 0; i < updates.size(); ++i) {
            const auto& [sec, k, val] = updates[i];
            if (EqualsIgnoreCaseA(curSection, sec) && EqualsIgnoreCaseA(key, k)) {
                line = k + "=" + val;
                updated[i] = true;
                break;
            }
        }
    }

    for (size_t i = 0; i < updates.size(); ++i) {
        if (updated[i]) {
            continue;
        }
        const auto& [sec, k, val] = updates[i];
        const std::string targetHdr = "[" + sec + "]";
        size_t insertIdx = lines.size();
        bool foundSec = false;
        for (size_t ln = 0; ln < lines.size(); ++ln) {
            if (EqualsIgnoreCaseA(TrimAscii(lines[ln]), targetHdr)) {
                foundSec = true;
                insertIdx = ln + 1;
                while (insertIdx < lines.size()) {
                    const std::string lt = TrimAscii(lines[insertIdx]);
                    if (lt.size() >= 2 && lt.front() == '[' && lt.back() == ']') {
                        break;
                    }
                    ++insertIdx;
                }
                while (insertIdx > ln + 1 && TrimAscii(lines[insertIdx - 1]).empty()) {
                    --insertIdx;
                }
                break;
            }
        }
        if (!foundSec) {
            if (!lines.empty() && !TrimAscii(lines.back()).empty()) {
                lines.emplace_back("");
            }
            lines.push_back(targetHdr);
            insertIdx = lines.size();
        }
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertIdx), k + "=" + val);
    }

    std::string out;
    out.reserve(existing.size() + 256);
    for (const auto& l : lines) {
        out += l;
        out.push_back('\n');
    }
    return out;
}

std::wstring FindGenshinInstallDirFromRegistry() {
    static const std::array<std::pair<HKEY, const wchar_t*>, 4> kUninstallKeys = {{
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Genshin Impact"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Genshin Impact"},
        {HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Genshin Impact"},
        {HKEY_CURRENT_USER,  L"Software\\miHoYo\\HYP\\1_1"},
    }};
    for (const auto& [root, sub] : kUninstallKeys) {
        auto inst = WinRegistry::ReadString(root, sub, L"InstallPath");
        if (!inst.has_value() || inst->empty()) {
            inst = WinRegistry::ReadString(root, sub, L"GameInstallPath");
        }
        if (inst.has_value() && !inst->empty()) {
            std::wstring p = *inst;
            while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) {
                p.pop_back();
            }
            if (FileExistsW(p + L"\\GenshinImpact.exe")) {
                return p;
            }
            if (FileExistsW(p + L"\\Genshin Impact game\\GenshinImpact.exe")) {
                return p + L"\\Genshin Impact game";
            }
            if (FileExistsW(p + L"\\games\\Genshin Impact game\\GenshinImpact.exe")) {
                return p + L"\\games\\Genshin Impact game";
            }
        }
    }

    // Check HoYoPlay HYP subkeys safely (read-only)
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        const auto subKeys = WinRegistry::EnumSubKeys(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
        for (const auto& sk : subKeys) {
            if (!StartsWithIgnoreCaseW(sk, L"HYP_") && !StartsWithIgnoreCaseW(sk, L"Genshin")) {
                continue;
            }
            const std::wstring full = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + sk;
            const auto disp = WinRegistry::ReadString(root, full, L"DisplayName").value_or(L"");
            if (disp.find(L"Genshin") == std::wstring::npos && disp.find(L"HoYoPlay") == std::wstring::npos) {
                continue;
            }
            const auto loc = WinRegistry::ReadString(root, full, L"InstallLocation").value_or(L"");
            if (loc.empty()) {
                continue;
            }
            std::wstring p = loc;
            while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) {
                p.pop_back();
            }
            if (FileExistsW(p + L"\\GenshinImpact.exe")) {
                return p;
            }
            if (FileExistsW(p + L"\\Genshin Impact game\\GenshinImpact.exe")) {
                return p + L"\\Genshin Impact game";
            }
            if (FileExistsW(p + L"\\games\\Genshin Impact game\\GenshinImpact.exe")) {
                return p + L"\\games\\Genshin Impact game";
            }
        }
    }
    return {};
}

std::wstring FindGenshinGameDir() {
    const std::wstring regDir = FindGenshinInstallDirFromRegistry();
    if (!regDir.empty()) {
        return regDir;
    }
    static constexpr std::array<const wchar_t*, 4> kDrives = {L"C:", L"D:", L"E:", L"F:"};
    static constexpr std::array<const wchar_t*, 4> kRelPaths = {
        L"\\Program Files\\Genshin Impact\\Genshin Impact game",
        L"\\Program Files\\HoYoPlay\\games\\Genshin Impact game",
        L"\\HoYoPlay\\games\\Genshin Impact game",
        L"\\Genshin Impact\\Genshin Impact game",
    };
    for (const wchar_t* drv : kDrives) {
        for (const wchar_t* rel : kRelPaths) {
            const std::wstring candidate = std::wstring(drv) + rel;
            if (FileExistsW(candidate + L"\\GenshinImpact.exe")) {
                return candidate;
            }
        }
    }
    return {};
}

std::wstring FindLeagueRootDir() {
    static const std::array<std::pair<HKEY, const wchar_t*>, 3> kKeys = {{
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Riot Game league_of_legends.live"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Riot Game league_of_legends.live"},
        {HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Riot Game league_of_legends.live"},
    }};
    for (const auto& [root, sub] : kKeys) {
        auto loc = WinRegistry::ReadString(root, sub, L"InstallLocation");
        if (!loc.has_value() || loc->empty()) {
            continue;
        }
        std::wstring p = *loc;
        for (wchar_t& ch : p) {
            if (ch == L'/') {
                ch = L'\\';
            }
        }
        while (!p.empty() && p.back() == L'\\') {
            p.pop_back();
        }
        if (FileExistsW(p + L"\\Config\\game.cfg") || FileExistsW(p + L"\\Game\\League of Legends.exe")) {
            return p;
        }
    }

    static constexpr std::array<const wchar_t*, 4> kDrives = {L"C:", L"D:", L"E:", L"F:"};
    for (const wchar_t* drv : kDrives) {
        const std::wstring candidate = std::wstring(drv) + L"\\Riot Games\\League of Legends";
        if (FileExistsW(candidate + L"\\Config\\game.cfg") || FileExistsW(candidate + L"\\Game\\League of Legends.exe")) {
            return candidate;
        }
    }
    return {};
}

std::wstring FindGenshinUnityQualityValueName() {
    ScopedRegKey key;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\miHoYo\\Genshin Impact", 0, KEY_QUERY_VALUE, key.Put()) !=
            ERROR_SUCCESS || !key) {
        return {};
    }
    for (DWORD idx = 0; idx < 256; ++idx) {
        wchar_t nameBuf[256] = {};
        DWORD nameLen = ARRAYSIZE(nameBuf);
        DWORD type = 0;
        const LSTATUS st = ::RegEnumValueW(key.Get(), idx, nameBuf, &nameLen, nullptr, &type, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_SUCCESS && type == REG_DWORD) {
            const std::wstring name(nameBuf, nameLen);
            if (StartsWithIgnoreCaseW(name, L"UnityGraphicsQuality_h")) {
                return name;
            }
        }
    }
    return {};
}

std::vector<std::wstring> FindSteamLibraryRoots(const std::wstring& steamRoot);
std::wstring FindNewestRobloxVersionDir(const std::wstring& versionsDir);

std::wstring ResolveGameExePath(GameId id) {
    const std::wstring localApp = GetKnownFolderPathW(FOLDERID_LocalAppData);
    switch (id) {
        case GameId::Roblox: {
            const std::wstring fish = FindNewestRobloxVersionDir(localApp + L"\\Fishstrap\\Versions");
            if (!fish.empty()) return fish + L"\\RobloxPlayerBeta.exe";
            const std::wstring blox = FindNewestRobloxVersionDir(localApp + L"\\Bloxstrap\\Versions");
            if (!blox.empty()) return blox + L"\\RobloxPlayerBeta.exe";
            const std::wstring off = FindNewestRobloxVersionDir(localApp + L"\\Roblox\\Versions");
            if (!off.empty()) return off + L"\\RobloxPlayerBeta.exe";
            break;
        }
        case GameId::MinecraftJava: {
            static constexpr std::array<const wchar_t*, 3> kMcPaths = {
                L"C:\\Program Files (x86)\\Minecraft Launcher\\runtime\\java-runtime-gamma\\windows-x64\\java-runtime-gamma\\bin\\javaw.exe",
                L"C:\\Program Files (x86)\\Minecraft Launcher\\runtime\\java-runtime-delta\\windows-x64\\java-runtime-delta\\bin\\javaw.exe",
                L"C:\\Program Files\\Eclipse Adoptium\\jdk-21\\bin\\javaw.exe",
            };
            for (const wchar_t* p : kMcPaths) {
                if (FileExistsW(p)) return p;
            }
            break;
        }
        case GameId::Valorant: {
            static constexpr std::array<const wchar_t*, 4> kDrives = {L"C:", L"D:", L"E:", L"F:"};
            for (const wchar_t* drv : kDrives) {
                const std::wstring p = std::wstring(drv) +
                                       L"\\Riot Games\\VALORANT\\live\\ShooterGame\\Binaries\\Win64\\VALORANT-Win64-Shipping.exe";
                if (FileExistsW(p)) return p;
            }
            break;
        }
        case GameId::Fortnite: {
            static constexpr std::array<const wchar_t*, 4> kDrives = {L"C:", L"D:", L"E:", L"F:"};
            for (const wchar_t* drv : kDrives) {
                const std::wstring p = std::wstring(drv) +
                                       L"\\Program Files\\Epic Games\\Fortnite\\FortniteGame\\Binaries\\Win64\\FortniteClient-Win64-Shipping.exe";
                if (FileExistsW(p)) return p;
            }
            break;
        }
        case GameId::CS2: {
            const auto steamOpt = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
            if (steamOpt.has_value() && !steamOpt->empty()) {
                std::wstring sp = *steamOpt;
                for (wchar_t& ch : sp) {
                    if (ch == L'/') ch = L'\\';
                }
                while (!sp.empty() && sp.back() == L'\\') sp.pop_back();
                for (const auto& lib : FindSteamLibraryRoots(sp)) {
                    const std::wstring p = lib + L"\\steamapps\\common\\Counter-Strike Global Offensive\\game\\bin\\win64\\cs2.exe";
                    if (FileExistsW(p)) return p;
                }
            }
            break;
        }
        case GameId::GenshinImpact: {
            const std::wstring dir = FindGenshinGameDir();
            if (!dir.empty()) {
                const std::wstring exe = dir + L"\\GenshinImpact.exe";
                if (FileExistsW(exe)) return exe;
            }
            break;
        }
        case GameId::LeagueOfLegends: {
            const std::wstring root = FindLeagueRootDir();
            if (!root.empty()) {
                const std::wstring exe = root + L"\\Game\\League of Legends.exe";
                if (FileExistsW(exe)) return exe;
            }
            break;
        }
    }
    return {};
}

// ============================================================================
// Steam & Game Path Detection Helpers
// ============================================================================

std::vector<std::wstring> FindSteamLibraryRoots(const std::wstring& steamRoot) {
    std::vector<std::wstring> roots;
    if (steamRoot.empty()) {
        return roots;
    }
    roots.push_back(steamRoot);

    const auto vdf = ReadUtf8FileSafe(steamRoot + L"\\steamapps\\libraryfolders.vdf");
    if (!vdf.has_value()) {
        return roots;
    }

    size_t pos = 0;
    while (pos < vdf->size()) {
        const size_t pKey = vdf->find("\"path\"", pos);
        if (pKey == std::string::npos) {
            break;
        }
        const size_t q1 = vdf->find('"', pKey + 6);
        if (q1 == std::string::npos) {
            break;
        }
        const size_t q2 = vdf->find('"', q1 + 1);
        if (q2 == std::string::npos) {
            break;
        }
        pos = q2 + 1;

        std::string rawPath = vdf->substr(q1 + 1, q2 - (q1 + 1));
        std::string unescaped;
        unescaped.reserve(rawPath.size());
        for (size_t i = 0; i < rawPath.size(); ++i) {
            if (rawPath[i] == '\\' && i + 1 < rawPath.size() && rawPath[i + 1] == '\\') {
                unescaped.push_back('\\');
                ++i;
            } else {
                unescaped.push_back(rawPath[i]);
            }
        }
        const std::wstring wRoot = Utf8ToWide(unescaped);
        if (!wRoot.empty() && DirectoryExistsW(wRoot)) {
            bool dup = false;
            for (const auto& r : roots) {
                if (EqualsIgnoreCaseW(r, wRoot)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                roots.push_back(wRoot);
            }
        }
    }
    return roots;
}

struct RobloxSettingsTarget {
    std::string backupKey;
    std::wstring path;
};

struct ResolvedGamePaths {
    std::wstring primaryConfig;
    std::wstring detectedLauncherLabel;
    std::vector<std::wstring> secondaryClientSettingsPaths;
    std::vector<RobloxSettingsTarget> robloxTargets;
    std::wstring extraConfig1;
    std::wstring extraConfig2;
    std::wstring extraModsNote;
    bool installed = false;
};

std::wstring FindNewestRobloxVersionDir(const std::wstring& versionsDir) {
    if (!DirectoryExistsW(versionsDir)) {
        return {};
    }
    std::wstring newestDir;
    std::filesystem::file_time_type newestTime{};
    bool hasNewest = false;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(versionsDir, ec)) {
        if (ec || !entry.is_directory()) {
            continue;
        }
        const std::wstring name = entry.path().filename().wstring();
        if (!StartsWithIgnoreCaseW(name, L"version-")) {
            continue;
        }
        const std::wstring exePath = (entry.path() / L"RobloxPlayerBeta.exe").wstring();
        if (!FileExistsW(exePath)) {
            continue;
        }
        const auto ft = entry.last_write_time(ec);
        if (!hasNewest || ft > newestTime) {
            hasNewest = true;
            newestTime = ft;
            newestDir = entry.path().wstring();
        }
    }
    return newestDir;
}

ResolvedGamePaths ResolveRobloxPathsFromLocalAppData(const std::wstring& localApp) {
    ResolvedGamePaths out{};
    if (localApp.empty()) {
        return out;
    }

    std::vector<std::wstring> launcherLabels;

    auto addTarget = [&](const std::string& backupKey, const std::wstring& path) {
        if (path.empty()) {
            return;
        }
        out.robloxTargets.push_back({backupKey, path});
        if (out.primaryConfig.empty()) {
            out.primaryConfig = path;
        } else {
            out.secondaryClientSettingsPaths.push_back(path);
        }
    };

    struct BootstrapperSpec {
        const wchar_t* folder;
        const wchar_t* exeName;
        const wchar_t* label;
        const char* modBackupKey;
        const char* verBackupKey;
    };

    static constexpr std::array<BootstrapperSpec, 4> kBootstrappers = {{
        {L"Fishstrap",  L"Fishstrap.exe",  L"Fishstrap",  "fishstrap_mod_settings",  "fishstrap_ver_settings"},
        {L"Bloxstrap",  L"Bloxstrap.exe",  L"Bloxstrap",  "bloxstrap_mod_settings",  "bloxstrap_ver_settings"},
        {L"Voidstrap",  L"Voidstrap.exe",  L"Voidstrap",  "voidstrap_mod_settings",  "voidstrap_ver_settings"},
        {L"Froststrap", L"Froststrap.exe", L"Froststrap", "froststrap_mod_settings", "froststrap_ver_settings"},
    }};

    for (const auto& bs : kBootstrappers) {
        const std::wstring rootDir = localApp + L"\\" + bs.folder;
        if (!DirectoryExistsW(rootDir)) {
            continue;
        }
        const std::wstring modDir = rootDir + L"\\Modifications";
        const std::wstring newestVerDir = FindNewestRobloxVersionDir(rootDir + L"\\Versions");
        const bool hasExe = FileExistsW(rootDir + L"\\" + bs.exeName);
        const bool hasMod = DirectoryExistsW(modDir);
        const bool hasVer = !newestVerDir.empty();
        if (!hasExe && !hasMod && !hasVer) {
            continue;
        }

        launcherLabels.emplace_back(bs.label);
        out.installed = true;
        // Persistent source of truth — survives Roblox updates!
        addTarget(bs.modBackupKey, modDir + L"\\ClientSettings\\ClientAppSettings.json");
        // Sync active version folder too so changes take effect immediately.
        if (hasVer) {
            addTarget(bs.verBackupKey, newestVerDir + L"\\ClientSettings\\ClientAppSettings.json");
        }
    }

    // Official Roblox installation
    const std::wstring officialNewestVer = FindNewestRobloxVersionDir(localApp + L"\\Roblox\\Versions");
    if (!officialNewestVer.empty()) {
        launcherLabels.emplace_back(L"Roblox gốc");
        out.installed = true;
        addTarget("roblox_official_settings", officialNewestVer + L"\\ClientSettings\\ClientAppSettings.json");
    }

    if (out.installed) {
        for (size_t i = 0; i < launcherLabels.size(); ++i) {
            if (i > 0u) {
                out.detectedLauncherLabel += L" + ";
            }
            out.detectedLauncherLabel += launcherLabels[i];
        }
        const std::wstring xmlPath = localApp + L"\\Roblox\\GlobalBasicSettings_13.xml";
        if (FileExistsW(xmlPath)) {
            out.extraConfig1 = xmlPath;
        }
    }

    return out;
}

ResolvedGamePaths ResolvePathsForGame(GameId id) {
    ResolvedGamePaths out{};
    const std::wstring localApp = GetKnownFolderPathW(FOLDERID_LocalAppData);
    const std::wstring roamApp = GetKnownFolderPathW(FOLDERID_RoamingAppData);

    switch (id) {
        case GameId::Roblox: {
            return ResolveRobloxPathsFromLocalAppData(localApp);
        }
        case GameId::MinecraftJava: {
            if (roamApp.empty()) {
                return out;
            }
            const std::wstring mcDir = roamApp + L"\\.minecraft";
            const std::wstring optTxt = mcDir + L"\\options.txt";
            if (FileExistsW(optTxt) || DirectoryExistsW(mcDir)) {
                out.installed = true;
                out.primaryConfig = optTxt;
                const std::wstring sodium = mcDir + L"\\config\\sodium-options.json";
                const std::wstring optifine = mcDir + L"\\optionsof.txt";
                const bool hasSodium = FileExistsW(sodium);
                const bool hasOptiFine = FileExistsW(optifine);
                if (hasSodium) {
                    out.extraConfig1 = sodium;
                }
                if (hasOptiFine) {
                    if (out.extraConfig1.empty()) {
                        out.extraConfig1 = optifine;
                    } else {
                        out.extraConfig2 = optifine;
                    }
                }
                if (hasSodium && hasOptiFine) {
                    out.extraModsNote = L"Đã phát hiện Sodium / OptiFine";
                } else if (hasSodium) {
                    out.extraModsNote = L"Đã phát hiện Sodium";
                } else if (hasOptiFine) {
                    out.extraModsNote = L"Đã phát hiện OptiFine";
                }
            }
            break;
        }
        case GameId::Valorant: {
            if (localApp.empty()) {
                return out;
            }
            const std::wstring cfgRoot = localApp + L"\\VALORANT\\Saved\\Config";
            if (DirectoryExistsW(cfgRoot)) {
                std::wstring newestIni;
                std::filesystem::file_time_type newestTime{};
                bool hasNewest = false;
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator(cfgRoot, ec)) {
                    if (ec || !entry.is_directory()) {
                        continue;
                    }
                    const std::wstring dirName = entry.path().filename().wstring();
                    if (EqualsIgnoreCaseW(dirName, L"CrashReportClient") ||
                        EqualsIgnoreCaseW(dirName, L"Windows")) {
                        continue;
                    }
                    const std::wstring iniPath = (entry.path() / L"WindowsClient" / L"GameUserSettings.ini").wstring();
                    if (!FileExistsW(iniPath)) {
                        continue;
                    }
                    const auto ft = std::filesystem::last_write_time(iniPath, ec);
                    if (!hasNewest || ft > newestTime) {
                        hasNewest = true;
                        newestTime = ft;
                        newestIni = iniPath;
                    }
                }
                if (!newestIni.empty()) {
                    out.installed = true;
                    out.primaryConfig = newestIni;
                }
            }
            break;
        }
        case GameId::Fortnite: {
            if (localApp.empty()) {
                return out;
            }
            const std::wstring iniPath =
                localApp + L"\\FortniteGame\\Saved\\Config\\WindowsClient\\GameUserSettings.ini";
            if (FileExistsW(iniPath)) {
                out.installed = true;
                out.primaryConfig = iniPath;
            }
            break;
        }
        case GameId::CS2: {
            auto steamPathOpt = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
            if (!steamPathOpt.has_value() || steamPathOpt->empty()) {
                return out;
            }
            std::wstring steamPath = *steamPathOpt;
            for (wchar_t& ch : steamPath) {
                if (ch == L'/') {
                    ch = L'\\';
                }
            }
            while (!steamPath.empty() && steamPath.back() == L'\\') {
                steamPath.pop_back();
            }

            // 1. userdata\<id>\730\local\cfg\cs2_video.txt
            const std::wstring userData = steamPath + L"\\userdata";
            if (DirectoryExistsW(userData)) {
                std::wstring newestVideo;
                std::filesystem::file_time_type newestTime{};
                bool hasNewest = false;
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator(userData, ec)) {
                    if (ec || !entry.is_directory()) {
                        continue;
                    }
                    const std::wstring vid = (entry.path() / L"730" / L"local" / L"cfg" / L"cs2_video.txt").wstring();
                    if (!FileExistsW(vid)) {
                        continue;
                    }
                    const auto ft = std::filesystem::last_write_time(vid, ec);
                    if (!hasNewest || ft > newestTime) {
                        hasNewest = true;
                        newestTime = ft;
                        newestVideo = vid;
                    }
                }
                if (!newestVideo.empty()) {
                    out.primaryConfig = newestVideo;
                    out.installed = true;
                }
            }

            // 2. <steamapps>\common\Counter-Strike Global Offensive\game\csgo\cfg\autoexec.cfg
            for (const auto& libRoot : FindSteamLibraryRoots(steamPath)) {
                const std::wstring cfgDir =
                    libRoot + L"\\steamapps\\common\\Counter-Strike Global Offensive\\game\\csgo\\cfg";
                if (DirectoryExistsW(cfgDir)) {
                    out.extraConfig1 = cfgDir + L"\\autoexec.cfg";
                    out.installed = true;
                    break;
                }
            }
            break;
        }
        case GameId::GenshinImpact: {
            const std::wstring gameDir = FindGenshinGameDir();
            if (!gameDir.empty()) {
                out.installed = true;
                const std::wstring cfgIni = gameDir + L"\\config.ini";
                out.primaryConfig = FileExistsW(cfgIni) ? cfgIni : (gameDir + L"\\GenshinImpact.exe");
                out.detectedLauncherLabel = L"HoYoPlay / PC";
                const std::wstring qVal = FindGenshinUnityQualityValueName();
                if (!qVal.empty()) {
                    out.extraModsNote = L"Sẵn sàng tinh chỉnh UnityGraphicsQuality & GPU ưu tiên";
                } else {
                    out.extraModsNote = L"Sẵn sàng bật ưu tiên GPU hiệu năng cao (an toàn anti-cheat)";
                }
            }
            break;
        }
        case GameId::LeagueOfLegends: {
            const std::wstring root = FindLeagueRootDir();
            if (!root.empty()) {
                const std::wstring cfgPath = root + L"\\Config\\game.cfg";
                if (FileExistsW(cfgPath)) {
                    out.installed = true;
                    out.primaryConfig = cfgPath;
                    out.detectedLauncherLabel = L"Riot Client";
                } else if (FileExistsW(root + L"\\Game\\League of Legends.exe")) {
                    out.installed = true;
                    out.primaryConfig = cfgPath;
                    out.detectedLauncherLabel = L"Riot Client";
                }
            }
            break;
        }
    }

    return out;
}

// Core preset applicator shared by live ApplyGamePresetSync AND Gate 6 sandbox self-test
GameConfigOpResult ApplyPresetToResolvedPaths(GameId id,
                                              GamePreset preset,
                                              int fpsCap,
                                              const ResolvedGamePaths& paths,
                                              const std::wstring& backupDir) {
    const bool maxFps = (preset == GamePreset::MaxFps);

    switch (id) {
        case GameId::Roblox: {
            std::vector<RobloxSettingsTarget> targets = paths.robloxTargets;
            if (targets.empty() && !paths.primaryConfig.empty()) {
                targets.push_back({"client_settings", paths.primaryConfig});
            }
            if (targets.empty()) {
                return {false, L"Không tìm thấy đường dẫn cấu hình Roblox hợp lệ."};
            }

            // First-touch backup & lossless JSON merge for every detected launcher target
            for (const auto& tgt : targets) {
                if (!EnsureFirstTouchBackup(backupDir, tgt.backupKey, tgt.path)) {
                    return {false, L"Không thể sao lưu tệp cấu hình Roblox."};
                }
                std::string existingJson = "{}";
                if (FileExistsW(tgt.path)) {
                    const auto readOpt = ReadUtf8FileSafe(tgt.path);
                    if (!readOpt.has_value()) {
                        return {false, L"Không thể đọc tệp ClientAppSettings.json hiện tại."};
                    }
                    existingJson = *readOpt;
                }
                std::string mergedJson;
                if (!MergeRobloxFastFlagsJson(existingJson, preset, fpsCap, mergedJson)) {
                    return {false, L"Tệp ClientAppSettings.json bị lỗi cú pháp JSON. Đã sao lưu bản gốc và dừng ghi để tránh mất dữ liệu."};
                }
                if (!WriteConfigFileVerified(tgt.path, mergedJson)) {
                    return {false, L"Ghi cấu hình Roblox thất bại."};
                }
            }

            if (!paths.extraConfig1.empty() && FileExistsW(paths.extraConfig1)) {
                if (!EnsureFirstTouchBackup(backupDir, "global_xml", paths.extraConfig1)) {
                    return {false, L"Không thể sao lưu tệp thiết lập Roblox."};
                }
                const auto xml = ReadUtf8FileSafe(paths.extraConfig1);
                if (xml.has_value()) {
                    if (!WriteConfigFileVerified(paths.extraConfig1, UpdateRobloxGlobalXml(*xml, preset, fpsCap))) {
                        return {false, L"Cập nhật thiết lập đồ họa Roblox thất bại."};
                    }
                }
            }
            const std::wstring launcherSuffix = paths.detectedLauncherLabel.empty()
                ? L"Roblox"
                : (L"Roblox (" + paths.detectedLauncherLabel + L")");
            return {true, L"Đã áp dụng cấu hình tối ưu cho " + launcherSuffix + L" (" + std::to_wstring(fpsCap) + L" FPS)."};
        }

        case GameId::MinecraftJava: {
            if (!EnsureFirstTouchBackup(backupDir, "options_txt", paths.primaryConfig)) {
                return {false, L"Không thể sao lưu tệp cấu hình Minecraft Java."};
            }
            const std::string origOpt = ReadUtf8FileSafe(paths.primaryConfig).value_or("");
            const std::vector<std::pair<std::string, std::string>> mcUpdates = {
                {"renderDistance", maxFps ? "6" : "10"},
                {"graphicsMode", maxFps ? "0" : "1"},
                {"particles", maxFps ? "2" : "1"},
                {"entityShadows", "false"},
                {"maxFps", std::to_string(fpsCap)},
                {"enableVsync", "false"},
                {"biomeBlendRadius", maxFps ? "0" : "2"},
                {"mipmapLevels", maxFps ? "0" : "2"},
            };
            if (!WriteConfigFileVerified(paths.primaryConfig, UpdateColonKeyValueFile(origOpt, mcUpdates))) {
                return {false, L"Ghi cấu hình Minecraft Java thất bại."};
            }

            auto tryUpdateExtraMod = [&](const std::wstring& modPath, const std::string& key) -> bool {
                if (modPath.empty() || !FileExistsW(modPath)) {
                    return true;
                }
                if (!EnsureFirstTouchBackup(backupDir, key, modPath)) {
                    return false;
                }
                const auto raw = ReadUtf8FileSafe(modPath);
                if (!raw.has_value()) {
                    return false;
                }
                if (EndsWithIgnoreCaseW(modPath, L"sodium-options.json")) {
                    std::string s = *raw;
                    s = UpdateJsonBoolKeySimple(s, "enable_vsync", false);
                    s = UpdateJsonBoolKeySimple(s, "use_fog_occlusion", true);
                    s = UpdateJsonBoolKeySimple(s, "use_entity_culling", true);
                    return WriteConfigFileVerified(modPath, s);
                }
                if (EndsWithIgnoreCaseW(modPath, L"optionsof.txt")) {
                    const std::vector<std::pair<std::string, std::string>> ofUpdates = {
                        {"ofFastRender", "true"},
                        {"ofSmoothFps", "false"},
                        {"ofDynamicLights", "0"},
                        {"ofTrees", "1"},
                        {"ofClouds", maxFps ? "3" : "1"},
                    };
                    return WriteConfigFileVerified(modPath, UpdateColonKeyValueFile(*raw, ofUpdates));
                }
                return true;
            };

            if (!tryUpdateExtraMod(paths.extraConfig1, "mc_mod1") ||
                !tryUpdateExtraMod(paths.extraConfig2, "mc_mod2")) {
                return {false, L"Không thể cập nhật cấu hình mod tối ưu Minecraft Java."};
            }

            return {true, L"Đã áp dụng cấu hình tối ưu cho Minecraft Java (" + std::to_wstring(fpsCap) + L" FPS)."};
        }

        case GameId::Valorant:
        case GameId::Fortnite: {
            if (!EnsureFirstTouchBackup(backupDir, "game_user_settings", paths.primaryConfig)) {
                return {false, L"Không thể sao lưu tệp cấu hình " + GameDisplayName(id) + L"."};
            }
            const std::string origIni = ReadUtf8FileSafe(paths.primaryConfig).value_or("");
            const std::vector<std::pair<std::string, std::string>> iniUpdates = {
                {"sg.ShadowQuality", maxFps ? "0" : "1"},
                {"sg.PostProcessQuality", maxFps ? "0" : "1"},
                {"sg.TextureQuality", maxFps ? "1" : "2"},
                {"sg.EffectsQuality", maxFps ? "0" : "1"},
                {"sg.FoliageQuality", maxFps ? "0" : "1"},
                {"sg.ResolutionQuality", maxFps ? "90.000000" : "95.000000"},
                {"bUseVSync", "False"},
                {"FrameRateLimit", std::to_string(fpsCap) + ".000000"},
                {"bRayTracing", "False"},
            };
            if (!WriteConfigFileVerified(paths.primaryConfig, UpdateUnrealIniFile(origIni, iniUpdates))) {
                return {false, L"Ghi cấu hình " + GameDisplayName(id) + L" thất bại."};
            }
            return {true, L"Đã áp dụng cấu hình tối ưu cho " + GameDisplayName(id) + L" (" + std::to_wstring(fpsCap) + L" FPS)."};
        }

        case GameId::CS2: {
            if (!paths.primaryConfig.empty()) {
                if (!EnsureFirstTouchBackup(backupDir, "cs2_video", paths.primaryConfig)) {
                    return {false, L"Không thể sao lưu tệp đồ họa CS2."};
                }
                const std::string origVid = ReadUtf8FileSafe(paths.primaryConfig).value_or("\"video.cfg\"\n{\n}\n");
                const std::vector<std::pair<std::string, std::string>> csUpdates = {
                    {"setting.r_csgo_csm_shadows", maxFps ? "0" : "1"},
                    {"setting.shaderquality", maxFps ? "0" : "1"},
                    {"setting.r_texturefilteringmode", maxFps ? "0" : "2"},
                    {"setting.msaa_samples", maxFps ? "0" : "2"},
                    {"setting.mat_vsync", "0"},
                };
                if (!WriteConfigFileVerified(paths.primaryConfig, UpdateValveVideoTxt(origVid, csUpdates))) {
                    return {false, L"Ghi cấu hình đồ họa CS2 thất bại."};
                }
            }
            if (!paths.extraConfig1.empty()) {
                if (!EnsureFirstTouchBackup(backupDir, "cs2_autoexec", paths.extraConfig1)) {
                    return {false, L"Không thể sao lưu tệp cấu hình tự động CS2."};
                }
                const std::string origCfg = ReadUtf8FileSafe(paths.extraConfig1).value_or("");
                if (!WriteConfigFileVerified(paths.extraConfig1, BuildCs2AutoexecCfg(origCfg, fpsCap))) {
                    return {false, L"Ghi cấu hình FPS cho CS2 thất bại."};
                }
            }
            return {true, L"Đã áp dụng cấu hình tối ưu cho Counter-Strike 2 (" + std::to_wstring(fpsCap) + L" FPS)."};
        }

        case GameId::GenshinImpact: {
            // Safe & reversible: adjust UnityGraphicsQuality_h* DWORD when present + High-Perf GPU pref.
            // Never mutates encrypted/binary anti-cheat or account files.
            bool changedAnything = false;
            const std::wstring qValName = FindGenshinUnityQualityValueName();
            if (!qValName.empty()) {
                const DWORD targetQ = maxFps ? 1U : 2U;
                const OpResult regRes = WinRegistry::WriteDword(
                    "gamecfg_genshin_quality",
                    HKEY_CURRENT_USER,
                    L"Software\\miHoYo\\Genshin Impact",
                    qValName,
                    targetQ);
                if (!regRes.ok) {
                    return {false, L"Không thể ghi cấu hình chất lượng đồ họa Genshin Impact."};
                }
                BackupManager::Instance().RecordCustomOriginalOnce("genshin_unity_q_valname", WideToUtf8(qValName));
                changedAnything = true;
            }

            // Record backup manifest entry so RestoreGameBackupSync cleanly marks restored & reverts reg.
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(backupDir), ec);
            if (!FileExistsW(backupDir + L"\\manifest.tsv")) {
                SaveBackupManifest(backupDir, {{"genshin_meta", backupDir + L"\\genshin_meta.flag", false}});
            }
            (void)AtomicWriteUtf8File(
                backupDir + L"\\genshin_meta.flag",
                std::string("preset=") + (maxFps ? "MaxFps" : "Balanced") + "\n");

            if (!paths.primaryConfig.empty() && EndsWithIgnoreCaseW(paths.primaryConfig, L"GenshinImpact.exe")) {
                const OpResult gpuRes = WinRegistry::WriteString(
                    "gamecfg_gpu_genshin_impact",
                    HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\DirectX\\UserGpuPreferences",
                    paths.primaryConfig,
                    L"GpuPreference=2;");
                if (gpuRes.ok) {
                    changedAnything = true;
                }
            } else {
                const std::wstring exePath = ResolveGameExePath(GameId::GenshinImpact);
                if (!exePath.empty()) {
                    const OpResult gpuRes = WinRegistry::WriteString(
                        "gamecfg_gpu_genshin_impact",
                        HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\DirectX\\UserGpuPreferences",
                        exePath,
                        L"GpuPreference=2;");
                    if (gpuRes.ok) {
                        changedAnything = true;
                    }
                }
            }

            if (!changedAnything) {
                return {true, L"Đã ghi nhận hồ sơ tối ưu Genshin Impact (hãy mở game 1 lần để tạo khóa đồ họa Unity)."};
            }
            return {true, L"Đã áp dụng tối ưu an toàn cho Genshin Impact (" +
                              std::wstring(maxFps ? L"FPS tối đa" : L"Cân bằng") + L")."};
        }

        case GameId::LeagueOfLegends: {
            if (paths.primaryConfig.empty()) {
                return {false, L"Không tìm thấy đường dẫn Config\\game.cfg của League of Legends."};
            }
            if (!EnsureFirstTouchBackup(backupDir, "game_cfg", paths.primaryConfig)) {
                return {false, L"Không thể sao lưu tệp Config\\game.cfg của League of Legends."};
            }
            const std::string origCfg = ReadUtf8FileSafe(paths.primaryConfig).value_or("[General]\n[Performance]\n");
            const std::vector<std::tuple<std::string, std::string, std::string>> lolUpdates =
                maxFps
                    ? std::vector<std::tuple<std::string, std::string, std::string>>{
                          {"General", "WaitForVerticalSync", "0"},
                          {"Performance", "ShadowsEnabled", "0"},
                          {"Performance", "CharacterInking", "0"},
                          {"Performance", "EnableFXAA", "0"},
                          {"Performance", "EnableGrassSwaying", "0"},
                          {"Performance", "EffectsQuality", "0"},
                          {"Performance", "EnvironmentQuality", "0"},
                          {"Performance", "ShadowQuality", "0"},
                          {"Performance", "CharacterQuality", "1"},
                      }
                    : std::vector<std::tuple<std::string, std::string, std::string>>{
                          {"General", "WaitForVerticalSync", "0"},
                          {"Performance", "ShadowsEnabled", "1"},
                          {"Performance", "CharacterInking", "0"},
                          {"Performance", "EnableFXAA", "0"},
                          {"Performance", "EffectsQuality", "2"},
                          {"Performance", "EnvironmentQuality", "2"},
                          {"Performance", "ShadowQuality", "1"},
                          {"Performance", "CharacterQuality", "2"},
                      };
            if (!WriteConfigFileVerified(paths.primaryConfig, UpdateSectionedIniFile(origCfg, lolUpdates))) {
                return {false, L"Ghi cấu hình League of Legends (game.cfg) thất bại."};
            }
            return {true, L"Đã áp dụng cấu hình tối ưu cho League of Legends (" +
                              std::wstring(maxFps ? L"FPS tối đa" : L"Cân bằng") + L")."};
        }
    }

    return {false, L"Trò chơi không được hỗ trợ."};
}

// ============================================================================
// Dynamic NvAPI DRS Definitions (ZERO Static Link — LoadLibraryW("nvapi64.dll"))
// ============================================================================

class ScopedDll {
public:
    explicit ScopedDll(HMODULE m = nullptr) noexcept : mod_(m) {}
    ~ScopedDll() noexcept {
        if (mod_ != nullptr) {
            ::FreeLibrary(mod_);
        }
    }
    ScopedDll(const ScopedDll&) = delete;
    ScopedDll& operator=(const ScopedDll&) = delete;

    HMODULE Get() const noexcept { return mod_; }
    explicit operator bool() const noexcept { return mod_ != nullptr; }

private:
    HMODULE mod_ = nullptr;
};

constexpr size_t kNvapiUnicodeMax = 2048U;

struct VoltNvDrsBinarySetting {
    uint32_t valueLength;
    uint8_t valueData[4096];
};

struct VoltNvDrsSetting {
    uint32_t version;
    uint16_t settingName[kNvapiUnicodeMax];
    uint32_t settingId;
    uint32_t settingType;
    uint32_t settingLocation;
    uint32_t isCurrentPredefined;
    uint32_t isPredefinedValid;
    union {
        uint32_t u32PredefinedValue;
        VoltNvDrsBinarySetting binaryPredefinedValue;
        uint16_t wszPredefinedValue[kNvapiUnicodeMax];
    };
    union {
        uint32_t u32CurrentValue;
        VoltNvDrsBinarySetting binaryCurrentValue;
        uint16_t wszCurrentValue[kNvapiUnicodeMax];
    };
};

constexpr uint32_t kNvDrsSettingVer1 = static_cast<uint32_t>(sizeof(VoltNvDrsSetting)) | (1U << 16);
constexpr uint32_t kNvDrsDwordType = 0U;

using NvApiQueryInterfaceFn        = void* (*)(uint32_t);
using NvApiInitializeFn            = int (*)(void);
using NvApiUnloadFn                = int (*)(void);
using NvApiDrsCreateSessionFn      = int (*)(void**);
using NvApiDrsDestroySessionFn     = int (*)(void*);
using NvApiDrsLoadSettingsFn       = int (*)(void*);
using NvApiDrsSaveSettingsFn       = int (*)(void*);
using NvApiDrsGetBaseProfileFn     = int (*)(void*, void**);
using NvApiDrsGetSettingFn         = int (*)(void*, void*, uint32_t, VoltNvDrsSetting*);
using NvApiDrsSetSettingFn         = int (*)(void*, void*, VoltNvDrsSetting*);
using NvApiDrsDeleteSettingFn      = int (*)(void*, void*, uint32_t);

struct NvDrsApiTable {
    NvApiInitializeFn init = nullptr;
    NvApiUnloadFn unload = nullptr;
    NvApiDrsCreateSessionFn createSession = nullptr;
    NvApiDrsDestroySessionFn destroySession = nullptr;
    NvApiDrsLoadSettingsFn loadSettings = nullptr;
    NvApiDrsSaveSettingsFn saveSettings = nullptr;
    NvApiDrsGetBaseProfileFn getBaseProfile = nullptr;
    NvApiDrsGetSettingFn getSetting = nullptr;
    NvApiDrsSetSettingFn setSetting = nullptr;
    NvApiDrsDeleteSettingFn deleteSetting = nullptr;

    bool Resolve(HMODULE mod) noexcept {
        auto qi = reinterpret_cast<NvApiQueryInterfaceFn>(::GetProcAddress(mod, "nvapi_QueryInterface"));
        if (qi == nullptr) {
            return false;
        }
        init           = reinterpret_cast<NvApiInitializeFn>(qi(0x0150E828U));
        unload         = reinterpret_cast<NvApiUnloadFn>(qi(0xD22BDD7EU));
        createSession  = reinterpret_cast<NvApiDrsCreateSessionFn>(qi(0x0694D52EU));
        destroySession = reinterpret_cast<NvApiDrsDestroySessionFn>(qi(0xDAD9CFF8U));
        loadSettings   = reinterpret_cast<NvApiDrsLoadSettingsFn>(qi(0x375DBD6BU));
        saveSettings   = reinterpret_cast<NvApiDrsSaveSettingsFn>(qi(0xFCBC7E14U));
        getBaseProfile = reinterpret_cast<NvApiDrsGetBaseProfileFn>(qi(0xDA8466A0U));
        getSetting     = reinterpret_cast<NvApiDrsGetSettingFn>(qi(0x73BF8338U));
        setSetting     = reinterpret_cast<NvApiDrsSetSettingFn>(qi(0x577DD202U));
        deleteSetting  = reinterpret_cast<NvApiDrsDeleteSettingFn>(qi(0xE4A26362U));
        return init && unload && createSession && destroySession && loadSettings &&
               saveSettings && getBaseProfile && getSetting && setSetting && deleteSetting;
    }
};

std::string MakeNvDrsBackupKey(uint32_t settingId) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "nvdrs:%08X", static_cast<unsigned>(settingId));
    return std::string(buf);
}

bool RegKeyIsEmpty(HKEY root, const std::wstring& subKey) noexcept {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, key.Put()) !=
        ERROR_SUCCESS || !key) {
        return false;
    }
    DWORD subKeys = 0;
    DWORD values = 0;
    if (::RegQueryInfoKeyW(
            key.Get(), nullptr, nullptr, nullptr, &subKeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    return (subKeys == 0U && values == 0U);
}

} // namespace

// ============================================================================
// 1. DetectAllGamesSync
// ============================================================================

std::vector<GameProfileInfo> GameConfigEngine::DetectAllGamesSync() {
    std::vector<GameProfileInfo> list;
    list.reserve(7);

    const std::wstring backupRoot = GetDefaultGameBackupRootDir();

    struct GameMetaSpec {
        GameId id;
        const wchar_t* name;
        const wchar_t* exe;
        std::vector<std::wstring> runningExes;
        const wchar_t* jvmHint;
    };

    const std::array<GameMetaSpec, 7> specs = {{
        {GameId::Roblox, L"Roblox", L"RobloxPlayerBeta.exe", {L"RobloxPlayerBeta.exe", L"RobloxPlayerLauncher.exe"}, L""},
        {GameId::MinecraftJava,
         L"Minecraft Java",
         L"javaw.exe",
         {L"javaw.exe"},
         L"-XX:+UseG1GC -XX:+UnlockExperimentalVMOptions -XX:G1NewSizePercent=20 -XX:G1ReservePercent=20 -XX:MaxGCPauseMillis=50 -XX:G1HeapRegionSize=32M"},
        {GameId::Valorant, L"Valorant", L"VALORANT-Win64-Shipping.exe", {L"VALORANT-Win64-Shipping.exe"}, L""},
        {GameId::Fortnite, L"Fortnite", L"FortniteClient-Win64-Shipping.exe", {L"FortniteClient-Win64-Shipping.exe"}, L""},
        {GameId::CS2, L"Counter-Strike 2", L"cs2.exe", {L"cs2.exe"}, L""},
        {GameId::GenshinImpact, L"Genshin Impact", L"GenshinImpact.exe", {L"GenshinImpact.exe"}, L""},
        {GameId::LeagueOfLegends, L"League of Legends", L"League of Legends.exe", {L"League of Legends.exe"}, L""},
    }};

    for (const auto& s : specs) {
        const ResolvedGamePaths paths = ResolvePathsForGame(s.id);
        const std::wstring bDir = GetGameBackupDir(backupRoot, s.id);

        GameProfileInfo info{};
        info.id = s.id;
        info.name = s.name;
        info.exeName = s.exe;
        info.detectedConfigPath = paths.primaryConfig;
        info.detectedLauncherLabel = paths.detectedLauncherLabel;
        info.secondaryClientSettingsPaths = paths.secondaryClientSettingsPaths;
        info.extraConfigPath = paths.extraConfig1;
        info.extraModsNote = paths.extraModsNote;
        info.installed = paths.installed;
        info.running = info.installed && IsAnyProcessRunning(s.runningExes);
        info.hasBackup = FileExistsW(bDir + L"\\manifest.tsv");
        info.applied = info.hasBackup && FileExistsW(bDir + L"\\applied.flag");
        info.highPerfGpu = info.installed && QueryGameHighPerfGpu(s.id);
        info.jvmArgsHint = s.jvmHint;
        list.push_back(std::move(info));
    }

    return list;
}

// ============================================================================
// 2. ApplyGamePresetSync
// ============================================================================

GameConfigOpResult GameConfigEngine::ApplyGamePresetSync(GameId id, GamePreset preset, int fpsCapOverride) {
    const auto all = DetectAllGamesSync();
    const GameProfileInfo* found = nullptr;
    for (const auto& g : all) {
        if (g.id == id) {
            found = &g;
            break;
        }
    }
    if (found == nullptr || !found->installed) {
        return {false, L"Chưa tìm thấy game trên máy này."};
    }
    if (found->running) {
        if (id == GameId::Roblox) {
            return {false, L"Hãy thoát Roblox trước khi áp dụng cấu hình."};
        }
        return {false, L"Hãy đóng hoàn toàn " + found->name + L" trước khi áp dụng cấu hình."};
    }

    const ResolvedGamePaths paths = ResolvePathsForGame(id);
    const std::wstring backupDir = GetGameBackupDir(GetDefaultGameBackupRootDir(), id);
    const int fpsCap = ComputeAutoFpsCap(fpsCapOverride);

    const GameConfigOpResult res = ApplyPresetToResolvedPaths(id, preset, fpsCap, paths, backupDir);
    if (res.ok) {
        (void)AtomicWriteUtf8File(backupDir + L"\\applied.flag", "1\n");
        BackupManager::Instance().RecordChange(
            "gamecfg_apply_" + GameIdSlug(id),
            "game_config",
            "preset=" + std::string(preset == GamePreset::MaxFps ? "MaxFps" : "Balanced") +
                " fpsCap=" + std::to_string(fpsCap),
            true);
    }
    return res;
}

// ============================================================================
// 3. RestoreGameBackupSync
// ============================================================================

GameConfigOpResult GameConfigEngine::RestoreGameBackupSync(GameId id) {
    const auto all = DetectAllGamesSync();
    for (const auto& g : all) {
        if (g.id == id && g.running) {
            return {false, L"Hãy đóng hoàn toàn " + g.name + L" trước khi khôi phục cấu hình."};
        }
    }

    const std::wstring backupDir = GetGameBackupDir(GetDefaultGameBackupRootDir(), id);
    std::wstring err;
    if (!RestoreFromBackupDir(backupDir, err)) {
        return {false, err};
    }

    if (id == GameId::GenshinImpact) {
        const auto savedValName = BackupManager::Instance().GetCustomOriginal("genshin_unity_q_valname");
        if (savedValName.has_value() && !savedValName->empty()) {
            (void)WinRegistry::RevertValue(
                "gamecfg_genshin_quality",
                HKEY_CURRENT_USER,
                L"Software\\miHoYo\\Genshin Impact",
                Utf8ToWide(*savedValName));
        }
        const std::wstring exePath = ResolveGameExePath(GameId::GenshinImpact);
        if (!exePath.empty()) {
            (void)WinRegistry::RevertValue(
                "gamecfg_gpu_genshin_impact",
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\DirectX\\UserGpuPreferences",
                exePath);
        }
    }

    ::DeleteFileW((backupDir + L"\\applied.flag").c_str());
    BackupManager::Instance().RecordChange(
        "gamecfg_restore_" + GameIdSlug(id),
        "game_config",
        "Restored original game config files",
        true);
    return {true, L"Đã khôi phục nguyên trạng cấu hình gốc cho " + GameDisplayName(id) + L"."};
}

// ============================================================================
// 3b. Per-Game Windows High-Performance GPU Preference
// ============================================================================

bool GameConfigEngine::QueryGameHighPerfGpu(GameId id) {
    const std::wstring exePath = ResolveGameExePath(id);
    if (exePath.empty()) {
        return false;
    }
    const auto val = WinRegistry::ReadString(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\DirectX\\UserGpuPreferences",
        exePath);
    if (!val.has_value()) {
        return false;
    }
    return val->find(L"GpuPreference=2") != std::wstring::npos;
}

GameConfigOpResult GameConfigEngine::SetGameHighPerfGpuSync(GameId id, bool enable) {
    const std::wstring exePath = ResolveGameExePath(id);
    if (exePath.empty()) {
        return {false, L"Không tìm thấy tệp thực thi của " + GameDisplayName(id) + L" để gán GPU hiệu năng cao."};
    }

    const std::string actionId = "gamecfg_gpu_" + GameIdSlug(id);
    constexpr const wchar_t* kGpuPrefKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";

    if (enable) {
        const OpResult res = WinRegistry::WriteString(
            actionId,
            HKEY_CURRENT_USER,
            kGpuPrefKey,
            exePath,
            L"GpuPreference=2;");
        if (!res.ok) {
            return {false, L"Không thể bật ưu tiên GPU hiệu năng cao: " + res.message};
        }
        return {true, L"Đã bật GPU hiệu năng cao (Windows Graphics) cho " + GameDisplayName(id) + L"."};
    }

    const OpResult res = WinRegistry::RevertValue(
        actionId,
        HKEY_CURRENT_USER,
        kGpuPrefKey,
        exePath);
    if (!res.ok) {
        return {false, L"Không thể khôi phục ưu tiên GPU cho " + GameDisplayName(id) + L": " + res.message};
    }
    return {true, L"Đã đặt lại tùy chọn GPU mặc định cho " + GameDisplayName(id) + L"."};
}

// ============================================================================
// 4. Gate 6 Sandbox Self-Test
// ============================================================================

bool GameConfigEngine::RunGameConfigSelfTestSync(std::wstring& outReport) {
    std::string report;
    report.reserve(2560);
    report += "Sora Utility — GameConfigEngine Sandbox Self-Test\n";

    // (a) Running-process refusal verification (simulate running game using current process exe)
    wchar_t selfPathBuf[MAX_PATH]{};
    const DWORD selfLen = ::GetModuleFileNameW(nullptr, selfPathBuf, static_cast<DWORD>(std::size(selfPathBuf)));
    std::wstring selfExe = L"SoraUtility.exe";
    if (selfLen > 0 && selfLen < std::size(selfPathBuf)) {
        const std::wstring full(selfPathBuf, selfLen);
        const size_t sl = full.find_last_of(L"\\/");
        selfExe = (sl != std::wstring::npos) ? full.substr(sl + 1) : full;
    }
    const bool runningRefusalOk = IsAnyProcessRunning({selfExe});
    report += std::string("CheckA_RunningProcessDetection = ") + (runningRefusalOk ? "PASS\n" : "FAIL\n");

    // Create temp sandbox
    wchar_t tempBuf[MAX_PATH]{};
    const DWORD tempLen = ::GetTempPathW(static_cast<DWORD>(std::size(tempBuf)), tempBuf);
    const std::wstring sandboxRoot =
        ((tempLen > 0 && tempLen < std::size(tempBuf)) ? std::wstring(tempBuf, tempLen) : L"C:\\Windows\\Temp\\") +
        L"SoraUtility_GameSandbox_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring backupRoot = sandboxRoot + L"\\backups";

    struct SandboxCleanup {
        std::wstring dir;
        ~SandboxCleanup() noexcept {
            try {
                std::error_code ec;
                for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
                    if (!ec && entry.is_regular_file()) {
                        ClearReadOnlyAttrIfSet(entry.path().wstring());
                    }
                }
                std::filesystem::remove_all(std::filesystem::path(dir), ec);
            } catch (...) {
            }
        }
    } cleanup{sandboxRoot};

    bool all5Ok = true;

    auto testGame = [&](GameId id,
                        const std::string& label,
                        const ResolvedGamePaths& paths,
                        const std::vector<std::pair<std::wstring, std::string>>& seedFiles,
                        const std::vector<std::wstring>& mustNotExistAfterRestore,
                        bool setFirstSeedReadOnly) {
        // Seed original files
        for (size_t i = 0; i < seedFiles.size(); ++i) {
            if (!WriteConfigFileVerified(seedFiles[i].first, seedFiles[i].second)) {
                report += "Game_" + label + " = FAIL (seed write failed)\n";
                all5Ok = false;
                return;
            }
            if (setFirstSeedReadOnly && i == 0) {
                ::SetFileAttributesW(seedFiles[i].first.c_str(), FILE_ATTRIBUTE_READONLY);
            }
        }

        const std::wstring bDir = GetGameBackupDir(backupRoot, id);
        const GameConfigOpResult balRes = ApplyPresetToResolvedPaths(id, GamePreset::Balanced, 137, paths, bDir);
        const GameConfigOpResult maxRes = ApplyPresetToResolvedPaths(id, GamePreset::MaxFps, 137, paths, bDir);

        std::wstring restoreErr;
        const bool restored = RestoreFromBackupDir(bDir, restoreErr);

        bool exactMatch = restored;
        for (const auto& sf : seedFiles) {
            const auto after = ReadUtf8FileSafe(sf.first);
            if (!after.has_value() || *after != sf.second) {
                exactMatch = false;
            }
        }
        for (const auto& removedPath : mustNotExistAfterRestore) {
            if (FileExistsW(removedPath)) {
                exactMatch = false;
            }
        }

        const bool ok = balRes.ok && maxRes.ok && exactMatch;
        report += "Game_" + label + " = " + std::string(ok ? "PASS\n" : "FAIL\n");
        if (!ok) {
            all5Ok = false;
        }
    };

    // 1. Roblox (ClientAppSettings.json newly created by Sora Utility + GlobalBasicSettings_13.xml pre-existing)
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\roblox\\ClientSettings\\ClientAppSettings.json";
        p.extraConfig1 = sandboxRoot + L"\\roblox\\GlobalBasicSettings_13.xml";
        const std::string seedXml =
            "<roblox><Properties><int name=\"SavedQualityLevel\">7</int>"
            "<int name=\"FramerateCap\">60</int><token name=\"GraphicsMode\">1</token></Properties></roblox>\n";
        testGame(GameId::Roblox, "Roblox", p, {{p.extraConfig1, seedXml}}, {p.primaryConfig}, false);
    }

    // 1b. Roblox Multi-Launcher (Fishstrap + Bloxstrap) detection, lossless FastFlag merge, untouched Settings.json & 100% byte-for-byte restore
    {
        const std::wstring sbLocal = sandboxRoot + L"\\localappdata_roblox";
        const std::wstring fishMod = sbLocal + L"\\Fishstrap\\Modifications\\ClientSettings\\ClientAppSettings.json";
        const std::wstring fishVerDir = sbLocal + L"\\Fishstrap\\Versions\\version-test123";
        const std::wstring fishVerExe = fishVerDir + L"\\RobloxPlayerBeta.exe";
        const std::wstring fishVerCfg = fishVerDir + L"\\ClientSettings\\ClientAppSettings.json";
        const std::wstring fishExe = sbLocal + L"\\Fishstrap\\Fishstrap.exe";
        const std::wstring bloxMod = sbLocal + L"\\Bloxstrap\\Modifications\\ClientSettings\\ClientAppSettings.json";
        const std::wstring bloxSettings = sbLocal + L"\\Bloxstrap\\Settings.json";
        const std::wstring bloxExe = sbLocal + L"\\Bloxstrap\\Bloxstrap.exe";
        const std::wstring sharedXml = sbLocal + L"\\Roblox\\GlobalBasicSettings_13.xml";

        const std::string seedFishMod = "{\n  \"FFlagCustomUserTest\": true,\n  \"FStringCustomNote\": \"keep_me\",\n  \"DFIntTaskSchedulerTargetFps\": \"9999\"\n}\n";
        const std::string seedFishVer = "{\n  \"FFlagCustomVerTest\": true\n}\n";
        const std::string seedBloxMod = "{\n  \"FFlagBloxCustom\": true\n}\n";
        const std::string seedBloxSettings = "{\n  \"Theme\": \"Dark\"\n}\n";
        const std::string seedXml =
            "<roblox><Properties><int name=\"SavedQualityLevel\">7</int>"
            "<int name=\"FramerateCap\">60</int><token name=\"GraphicsMode\">1</token></Properties></roblox>\n";

        bool seededOk =
            WriteConfigFileVerified(fishExe, "MZ") &&
            WriteConfigFileVerified(fishVerExe, "MZ") &&
            WriteConfigFileVerified(fishMod, seedFishMod) &&
            WriteConfigFileVerified(fishVerCfg, seedFishVer) &&
            WriteConfigFileVerified(bloxExe, "MZ") &&
            WriteConfigFileVerified(bloxMod, seedBloxMod) &&
            WriteConfigFileVerified(bloxSettings, seedBloxSettings) &&
            WriteConfigFileVerified(sharedXml, seedXml);

        const ResolvedGamePaths rp = ResolveRobloxPathsFromLocalAppData(sbLocal);
        const bool detectOk =
            seededOk && rp.installed &&
            rp.detectedLauncherLabel == L"Fishstrap + Bloxstrap" &&
            EqualsIgnoreCaseW(rp.primaryConfig, fishMod) &&
            rp.secondaryClientSettingsPaths.size() == 2u;

        const std::wstring bDir = sandboxRoot + L"\\backups_roblox_multi";
        const GameConfigOpResult balRes = ApplyPresetToResolvedPaths(GameId::Roblox, GamePreset::Balanced, 137, rp, bDir);
        const GameConfigOpResult maxRes = ApplyPresetToResolvedPaths(GameId::Roblox, GamePreset::MaxFps, 144, rp, bDir);

        const std::string afterFishMod = ReadUtf8FileSafe(fishMod).value_or("");
        const std::string afterFishVer = ReadUtf8FileSafe(fishVerCfg).value_or("");
        const std::string afterBloxMod = ReadUtf8FileSafe(bloxMod).value_or("");
        const std::string afterBloxSettings = ReadUtf8FileSafe(bloxSettings).value_or("");
        const bool mergePreservedOk =
            afterFishMod.find("\"FFlagCustomUserTest\": true") != std::string::npos &&
            afterFishMod.find("\"FStringCustomNote\": \"keep_me\"") != std::string::npos &&
            afterFishMod.find("\"DFIntTaskSchedulerTargetFps\": 144") != std::string::npos &&
            afterFishVer.find("\"FFlagCustomVerTest\": true") != std::string::npos &&
            afterBloxMod.find("\"FFlagBloxCustom\": true") != std::string::npos &&
            afterBloxSettings == seedBloxSettings;

        std::wstring restoreErr;
        const bool restored = RestoreFromBackupDir(bDir, restoreErr);
        const bool exactRestoreOk =
            restored &&
            ReadUtf8FileSafe(fishMod).value_or("") == seedFishMod &&
            ReadUtf8FileSafe(fishVerCfg).value_or("") == seedFishVer &&
            ReadUtf8FileSafe(bloxMod).value_or("") == seedBloxMod &&
            ReadUtf8FileSafe(bloxSettings).value_or("") == seedBloxSettings &&
            ReadUtf8FileSafe(sharedXml).value_or("") == seedXml;

        // Also verify malformed JSON is backed up and refused (never silently overwritten)
        const std::wstring badLocal = sandboxRoot + L"\\localappdata_badjson";
        const std::wstring badCfg = badLocal + L"\\Voidstrap\\Modifications\\ClientSettings\\ClientAppSettings.json";
        const std::string badRaw = "{ \"broken\": true, }";
        const bool badSeedOk =
            WriteConfigFileVerified(badLocal + L"\\Voidstrap\\Voidstrap.exe", "MZ") &&
            WriteConfigFileVerified(badCfg, badRaw);
        const ResolvedGamePaths badRp = ResolveRobloxPathsFromLocalAppData(badLocal);
        const GameConfigOpResult badRes = ApplyPresetToResolvedPaths(
            GameId::Roblox, GamePreset::MaxFps, 120, badRp, sandboxRoot + L"\\backups_roblox_bad");
        const bool badGuardedOk =
            badSeedOk && badRp.installed && badRp.detectedLauncherLabel == L"Voidstrap" &&
            !badRes.ok && ReadUtf8FileSafe(badCfg).value_or("") == badRaw;

        const bool multiOk = detectOk && balRes.ok && maxRes.ok && mergePreservedOk && exactRestoreOk && badGuardedOk;
        report += "Game_Roblox_MultiLauncher_Merge = " + std::string(multiOk ? "PASS\n" : "FAIL\n");
        if (!multiOk) {
            report += "  detect=" + std::to_string(detectOk ? 1 : 0) +
                      " bal=" + std::to_string(balRes.ok ? 1 : 0) +
                      " max=" + std::to_string(maxRes.ok ? 1 : 0) +
                      " merge=" + std::to_string(mergePreservedOk ? 1 : 0) +
                      " restore=" + std::to_string(exactRestoreOk ? 1 : 0) +
                      " badJsonGuard=" + std::to_string(badGuardedOk ? 1 : 0) + "\n";
            all5Ok = false;
        }
    }

    // 2. Minecraft Java (options.txt + sodium-options.json + optionsof.txt)
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\mc\\options.txt";
        p.extraConfig1 = sandboxRoot + L"\\mc\\config\\sodium-options.json";
        p.extraConfig2 = sandboxRoot + L"\\mc\\optionsof.txt";
        testGame(
            GameId::MinecraftJava,
            "MinecraftJava",
            p,
            {
                {p.primaryConfig, "renderDistance:16\ngraphicsMode:2\nmaxFps:260\nenableVsync:true\n"},
                {p.extraConfig1, "{\n  \"enable_vsync\": true,\n  \"use_fog_occlusion\": false\n}\n"},
                {p.extraConfig2, "ofFastRender:false\nofDynamicLights:3\n"},
            },
            {},
            false);
    }

    // 3. Valorant (with FILE_ATTRIBUTE_READONLY!)
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\valorant\\GameUserSettings.ini";
        const std::string seedIni =
            "[/Script/ShooterGame.ShooterGameUserSettings]\nbUseVSync=True\nFrameRateLimit=0.000000\n\n"
            "[ScalabilityGroups]\nsg.ShadowQuality=3\nsg.TextureQuality=3\nsg.ResolutionQuality=100.000000\n";
        testGame(GameId::Valorant, "Valorant_ReadOnly", p, {{p.primaryConfig, seedIni}}, {}, true);
    }

    // 4. Fortnite
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\fortnite\\GameUserSettings.ini";
        const std::string seedIni =
            "[/Script/FortniteGame.FortGameUserSettings]\nbUseVSync=True\nbRayTracing=True\nFrameRateLimit=0.000000\n\n"
            "[ScalabilityGroups]\nsg.ShadowQuality=3\nsg.PostProcessQuality=3\nsg.FoliageQuality=3\n";
        testGame(GameId::Fortnite, "Fortnite", p, {{p.primaryConfig, seedIni}}, {}, false);
    }

    // 5. CS2 (cs2_video.txt pre-existing + autoexec.cfg newly created by Sora Utility)
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\cs2\\cs2_video.txt";
        p.extraConfig1 = sandboxRoot + L"\\cs2\\cfg\\autoexec.cfg";
        const std::string seedVid =
            "\"video.cfg\"\n{\n\t\"setting.r_csgo_csm_shadows\"\t\t\"3\"\n\t\"setting.mat_vsync\"\t\t\"1\"\n}\n";
        testGame(GameId::CS2, "CS2", p, {{p.primaryConfig, seedVid}}, {p.extraConfig1}, false);
    }

    // 6. League of Legends (Config\game.cfg exact apply & restore)
    {
        ResolvedGamePaths p{};
        p.installed = true;
        p.primaryConfig = sandboxRoot + L"\\lol\\Config\\game.cfg";
        const std::string seedCfg =
            "[General]\nWaitForVerticalSync=1\n\n[Performance]\nShadowsEnabled=1\nCharacterInking=1\nEnableFXAA=1\n";
        testGame(GameId::LeagueOfLegends, "LeagueOfLegends", p, {{p.primaryConfig, seedCfg}}, {}, false);
    }

    // Verify IFEO anti-cheat / OS hard-block
    const bool ifeoSafetyOk =
        IsForbiddenIfeoExe(L"vgc.exe") &&
        IsForbiddenIfeoExe(L"EasyAntiCheat_EOS.exe") &&
        IsForbiddenIfeoExe(L"BEService.exe") &&
        IsForbiddenIfeoExe(L"csrss.exe") &&
        IsForbiddenIfeoExe(L"explorer.exe") &&
        IsForbiddenIfeoExe(L"UniKeyNT.exe") &&
        IsForbiddenIfeoExe(L"SoraUtility.exe") &&
        !IsForbiddenIfeoExe(L"RobloxPlayerBeta.exe");
    report += std::string("CheckB_IfeoForbiddenGuard = ") + (ifeoSafetyOk ? "PASS\n" : "FAIL\n");

    const bool overall = runningRefusalOk && all5Ok && ifeoSafetyOk;
    report += std::string("GameConfigSandboxOverall = ") + (overall ? "PASS\n" : "FAIL\n");
    outReport = Utf8ToWide(report);
    return overall;
}

// ============================================================================
// 5. IFEO PerfOptions Safe Manager (NEVER Writes Debugger!)
// ============================================================================

bool GameConfigEngine::IsForbiddenIfeoExe(const std::wstring& exeName) noexcept {
    if (exeName.empty() || exeName.size() > 128) {
        return true;
    }
    for (wchar_t ch : exeName) {
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' || ch == L'"') {
            return true;
        }
    }
    if (!EndsWithIgnoreCaseW(exeName, L".exe")) {
        return true;
    }

    // Exempt safe explicit game/emulator targets that might also be in emulator protection list
    if (!EqualsIgnoreCaseW(exeName, L"HD-Player.exe") && IsProtectedProcess(exeName)) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 20> kExactForbidden = {
        L"csrss.exe",
        L"lsass.exe",
        L"dwm.exe",
        L"explorer.exe",
        L"svchost.exe",
        L"winlogon.exe",
        L"services.exe",
        L"smss.exe",
        L"SearchHost.exe",
        L"ctfmon.exe",
        L"vgc.exe",
        L"vgtray.exe",
        L"vgk.sys",
        L"BEService.exe",
        L"BEDaisy.sys",
        L"mhyprot2.sys",
        L"HoYoKProtect.sys",
        L"MsMpEng.exe",
        L"SecurityHealthService.exe",
        L"SoraUtility.exe",
    };
    for (std::wstring_view f : kExactForbidden) {
        if (EqualsIgnoreCaseW(exeName, f)) {
            return true;
        }
    }

    if (StartsWithIgnoreCaseW(exeName, L"EasyAntiCheat") ||
        StartsWithIgnoreCaseW(exeName, L"Faceit") ||
        StartsWithIgnoreCaseW(exeName, L"UniKey") ||
        StartsWithIgnoreCaseW(exeName, L"EVKey")) {
        return true;
    }

    return false;
}

std::vector<IfeoGameEntry> GameConfigEngine::GetIfeoPresetEntries() {
    struct Spec {
        const wchar_t* exe;
        const wchar_t* label;
        bool isUpdater;
    };
    static constexpr std::array<Spec, 11> kSpecs = {{
        {L"RobloxPlayerBeta.exe", L"Roblox", false},
        {L"javaw.exe", L"Minecraft Java", false},
        {L"VALORANT-Win64-Shipping.exe", L"Valorant", false},
        {L"cs2.exe", L"Counter-Strike 2", false},
        {L"FortniteClient-Win64-Shipping.exe", L"Fortnite", false},
        {L"GenshinImpact.exe", L"Genshin Impact", false},
        {L"League of Legends.exe", L"League of Legends", false},
        {L"GTA5.exe", L"Grand Theft Auto V", false},
        {L"HD-Player.exe", L"BlueStacks / MSI App Player", false},
        {L"GoogleUpdate.exe", L"Trình cập nhật Google chạy nền", true},
        {L"MicrosoftEdgeUpdate.exe", L"Trình cập nhật Edge chạy nền", true},
    }};

    std::vector<IfeoGameEntry> out;
    out.reserve(kSpecs.size());
    for (const auto& s : kSpecs) {
        IfeoGameEntry e{};
        e.exeName = s.exe;
        e.displayName = s.label;
        e.isUpdaterLower = s.isUpdater;
        e.active = QueryIfeoPerfActive(s.exe, s.isUpdater);
        out.push_back(std::move(e));
    }
    return out;
}

bool GameConfigEngine::QueryIfeoPerfActive(const std::wstring& exeName, bool isUpdaterLower) {
    if (IsForbiddenIfeoExe(exeName)) {
        return false;
    }
    const std::wstring perfKey =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" +
        exeName + L"\\PerfOptions";
    const DWORD wantCpu = isUpdaterLower ? 5U : 3U;
    const DWORD wantIo = isUpdaterLower ? 1U : 3U;
    const auto cpu = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, perfKey, L"CpuPriorityClass");
    const auto io = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, perfKey, L"IoPriority");
    return cpu.has_value() && io.has_value() && (*cpu == wantCpu) && (*io == wantIo);
}

GameConfigOpResult GameConfigEngine::SetIfeoPerfOptionsSync(const std::wstring& exeName,
                                                            bool enable,
                                                            bool isUpdaterLower) {
    if (IsForbiddenIfeoExe(exeName)) {
        BackupManager::Instance().LogError(
            "ifeo_perf",
            "IsForbiddenIfeoExe",
            ERROR_ACCESS_DENIED,
            "Blocked forbidden IFEO target: " + WideToUtf8(exeName));
        return {false, L"Tệp này thuộc danh sách bảo vệ chống gian lận / hệ thống, không thể chỉnh ưu tiên."};
    }

    const std::wstring ifeoBase =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" + exeName;
    const std::wstring perfKey = ifeoBase + L"\\PerfOptions";
    const std::string actionId = "ifeo_perf_" + WideToUtf8(ToLowerW(exeName));
    const std::string parentFlagKey = "ifeo_parent_existed:" + WideToUtf8(ToLowerW(exeName));

    if (enable) {
        // Record whether parent <exe> key existed before VOLT created PerfOptions
        ScopedRegKey probeParent;
        const bool parentExisted =
            (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, ifeoBase.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, probeParent.Put()) ==
             ERROR_SUCCESS);
        BackupManager::Instance().RecordCustomOriginalOnce(parentFlagKey, parentExisted ? "1" : "0");

        const DWORD targetCpu = isUpdaterLower ? 5U : 3U;
        const DWORD targetIo = isUpdaterLower ? 1U : 3U;

        const OpResult rCpu = WinRegistry::WriteDword(actionId, HKEY_LOCAL_MACHINE, perfKey, L"CpuPriorityClass", targetCpu);
        if (!rCpu.ok) {
            return {false, rCpu.message};
        }
        const OpResult rIo = WinRegistry::WriteDword(actionId, HKEY_LOCAL_MACHINE, perfKey, L"IoPriority", targetIo);
        if (!rIo.ok) {
            return {false, rIo.message};
        }
        if (!QueryIfeoPerfActive(exeName, isUpdaterLower)) {
            return {false, L"Không thể xác minh mức ưu tiên sau khi ghi."};
        }
        return {true,
                isUpdaterLower
                    ? (L"Đã hạ ưu tiên CPU/I/O nền cho " + exeName + L".")
                    : (L"Đã bật ưu tiên CPU/I/O cao cho " + exeName + L".")};
    }

    // Disable: delete ONLY PerfOptions subkey (NEVER touches Debugger or other keys!)
    const LSTATUS delPerf = ::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, perfKey.c_str(), KEY_WOW64_64KEY, 0);
    if (delPerf != ERROR_SUCCESS && delPerf != ERROR_FILE_NOT_FOUND) {
        BackupManager::Instance().LogError(actionId, "RegDeleteKeyExW(PerfOptions)", static_cast<DWORD>(delPerf), WideToUtf8(exeName));
        return {false, L"Không thể gỡ cấu hình ưu tiên cho " + exeName + L"."};
    }

    // Clean empty parent <exe> key ONLY if it was originally created by VOLT
    const auto parentExistedOpt = BackupManager::Instance().GetCustomOriginal(parentFlagKey);
    if (parentExistedOpt.has_value() && *parentExistedOpt == "0" && RegKeyIsEmpty(HKEY_LOCAL_MACHINE, ifeoBase)) {
        (void)::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, ifeoBase.c_str(), KEY_WOW64_64KEY, 0);
    }

    if (QueryIfeoPerfActive(exeName, isUpdaterLower)) {
        return {false, L"Xác minh gỡ cấu hình ưu tiên thất bại."};
    }
    BackupManager::Instance().RecordChange(actionId, "ifeo", "REMOVED PerfOptions for " + WideToUtf8(exeName), true);
    return {true, L"Đã khôi phục mặc định mức ưu tiên cho " + exeName + L"."};
}

// ============================================================================
// 6. Dynamic NVIDIA DRS Profile (nvapi64.dll — ZERO Static Link!)
// ============================================================================

NvidiaDrsStatus GameConfigEngine::QueryNvidiaDrsStatusSync(const HardwareSnapshot& hw) {
    NvidiaDrsStatus st{};
    st.nvidiaGpuPresent = hw.hasNvidiaGpu;
    st.targetMaxFps = ComputeAutoFpsCap(0);
    if (!hw.hasNvidiaGpu) {
        return st;
    }

    ScopedDll dll(::LoadLibraryW(L"nvapi64.dll"));
    if (!dll) {
        return st;
    }

    NvDrsApiTable api{};
    if (!api.Resolve(dll.Get())) {
        return st;
    }
    if (api.init() != 0) {
        return st;
    }

    st.nvapiAvailable = true;
    void* session = nullptr;
    if (api.createSession(&session) == 0 && session != nullptr) {
        if (api.loadSettings(session) == 0) {
            void* baseProfile = nullptr;
            if (api.getBaseProfile(session, &baseProfile) == 0 && baseProfile != nullptr) {
                auto setting = std::make_unique<VoltNvDrsSetting>();
                std::memset(setting.get(), 0, sizeof(VoltNvDrsSetting));
                setting->version = kNvDrsSettingVer1;
                const int rcLowLat = api.getSetting(session, baseProfile, 0x0005F543U, setting.get());
                const bool lowLatOn = (rcLowLat == 0 && setting->u32CurrentValue == 2U);

                std::memset(setting.get(), 0, sizeof(VoltNvDrsSetting));
                setting->version = kNvDrsSettingVer1;
                const int rcPwr = api.getSetting(session, baseProfile, 0x1057EB71U, setting.get());
                const bool pwrMax = (rcPwr == 0 && setting->u32CurrentValue == 1U);

                st.profileApplied = lowLatOn && pwrMax;
            }
        }
        (void)api.destroySession(session);
    }
    (void)api.unload();
    return st;
}

GameConfigOpResult GameConfigEngine::ApplyNvidiaDrsProfileSync(const HardwareSnapshot& hw, bool enable) {
    if (!hw.hasNvidiaGpu) {
        return {false, L"Không áp dụng cho máy này (không có card đồ họa NVIDIA)."};
    }

    ScopedDll dll(::LoadLibraryW(L"nvapi64.dll"));
    if (!dll) {
        return {false, L"Không tìm thấy thư viện trình điều khiển NVIDIA trên máy."};
    }

    NvDrsApiTable api{};
    if (!api.Resolve(dll.Get())) {
        return {false, L"Phiên bản trình điều khiển NVIDIA không hỗ trợ cấu hình hồ sơ tự động."};
    }
    if (api.init() != 0) {
        return {false, L"Không thể khởi tạo giao diện hồ sơ đồ họa NVIDIA."};
    }

    struct ScopedNvUnload {
        NvApiUnloadFn fn;
        ~ScopedNvUnload() noexcept {
            if (fn) {
                (void)fn();
            }
        }
    } unloadGuard{api.unload};

    void* session = nullptr;
    if (api.createSession(&session) != 0 || session == nullptr) {
        return {false, L"Không thể mở phiên cấu hình đồ họa NVIDIA."};
    }

    struct ScopedNvSession {
        NvApiDrsDestroySessionFn fn;
        void* s;
        ~ScopedNvSession() noexcept {
            if (fn && s) {
                (void)fn(s);
            }
        }
    } sessionGuard{api.destroySession, session};

    if (api.loadSettings(session) != 0) {
        return {false, L"Không thể tải hồ sơ đồ họa NVIDIA hiện tại."};
    }

    void* baseProfile = nullptr;
    if (api.getBaseProfile(session, &baseProfile) != 0 || baseProfile == nullptr) {
        return {false, L"Không thể đọc hồ sơ toàn cục NVIDIA."};
    }

    const uint32_t targetFps = static_cast<uint32_t>(ComputeAutoFpsCap(0));
    const std::array<std::pair<uint32_t, uint32_t>, 6> kSettings = {{
        {0x0005F543U, 2U},          // Low Latency Ultra
        {0x1057EB71U, 1U},          // Power Management: Prefer Maximum Performance
        {0x198FFF45U, 0xFFFFFFFFU}, // Shader Cache Size: Unlimited
        {0x20C1221EU, 1U},          // Threaded Optimization: On
        {0x00CE2691U, 0x00000014U}, // Texture Filtering Quality: High Performance
        {0x10835002U, targetFps},   // Max Frame Rate: floor(MaxHz * 0.95)
    }};

    auto setting = std::make_unique<VoltNvDrsSetting>();
    auto& bm = BackupManager::Instance();

    if (enable) {
        for (const auto& [id, targetVal] : kSettings) {
            // First-Touch Backup original setting value
            std::memset(setting.get(), 0, sizeof(VoltNvDrsSetting));
            setting->version = kNvDrsSettingVer1;
            const int qRc = api.getSetting(session, baseProfile, id, setting.get());
            if (qRc == 0 && setting->isCurrentPredefined == 0U) {
                bm.RecordCustomOriginalOnce(MakeNvDrsBackupKey(id), "1:" + std::to_string(setting->u32CurrentValue));
            } else {
                bm.RecordCustomOriginalOnce(MakeNvDrsBackupKey(id), "0:0");
            }

            std::memset(setting.get(), 0, sizeof(VoltNvDrsSetting));
            setting->version = kNvDrsSettingVer1;
            setting->settingId = id;
            setting->settingType = kNvDrsDwordType;
            setting->u32CurrentValue = targetVal;
            (void)api.setSetting(session, baseProfile, setting.get());
        }

        if (api.saveSettings(session) != 0) {
            return {false, L"Lưu hồ sơ đồ họa NVIDIA thất bại."};
        }
        bm.RecordChange("nvapi_drs_profile", "gpu", "Applied 6 NVIDIA DRS FPS settings (fpsCap=" + std::to_string(targetFps) + ")", true);
        return {true, L"Đã áp dụng hồ sơ tối ưu đồ họa NVIDIA (giới hạn " + std::to_wstring(targetFps) + L" FPS)."};
    }

    // Revert: restore exact backed-up DWORDs or delete VOLT-added setting
    for (const auto& [id, unusedVal] : kSettings) {
        (void)unusedVal;
        const auto orig = bm.GetCustomOriginal(MakeNvDrsBackupKey(id));
        if (!orig.has_value() || orig->rfind("0:", 0) == 0) {
            (void)api.deleteSetting(session, baseProfile, id);
        } else if (orig->rfind("1:", 0) == 0) {
            try {
                const uint32_t origVal = static_cast<uint32_t>(std::stoul(orig->substr(2)));
                std::memset(setting.get(), 0, sizeof(VoltNvDrsSetting));
                setting->version = kNvDrsSettingVer1;
                setting->settingId = id;
                setting->settingType = kNvDrsDwordType;
                setting->u32CurrentValue = origVal;
                (void)api.setSetting(session, baseProfile, setting.get());
            } catch (...) {
                (void)api.deleteSetting(session, baseProfile, id);
            }
        }
    }

    if (api.saveSettings(session) != 0) {
        return {false, L"Khôi phục hồ sơ đồ họa NVIDIA thất bại."};
    }
    bm.RecordChange("nvapi_drs_profile", "gpu", "Reverted NVIDIA DRS profile to original values", true);
    return {true, L"Đã khôi phục cấu hình đồ họa NVIDIA về mặc định ban đầu."};
}

} // namespace volt
