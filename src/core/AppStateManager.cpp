#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/AppStateManager.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <vector>

namespace volt {
namespace {

constexpr int64_t kNewBadgeExpirySeconds = 30LL * 86400LL; // Exact 30 days = 2,592,000 seconds

int64_t CurrentUtcEpochSeconds() noexcept {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    if (uli.QuadPart <= kEpochDiff100ns) {
        return 0LL;
    }
    return static_cast<int64_t>((uli.QuadPart - kEpochDiff100ns) / 10000000ULL);
}

std::wstring FormatStampFileSafeW() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
    ::swprintf_s(
        buf,
        _countof(buf),
        L"%04u%02u%02u_%02u%02u%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::wstring(buf);
}

bool FileExistsW(const std::wstring& path) noexcept {
    if (path.empty()) return false;
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool ReadWholeFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    ScopedHandle h(::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h) return false;
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(h.Get(), &sz) || sz.QuadPart <= 0 || sz.QuadPart > 2LL * 1024LL * 1024LL) {
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD total = 0;
    while (total < static_cast<DWORD>(out.size())) {
        DWORD got = 0;
        if (!::ReadFile(h.Get(), out.data() + total, static_cast<DWORD>(out.size()) - total, &got, nullptr) || got == 0) {
            break;
        }
        total += got;
    }
    out.resize(total);
    return !out.empty();
}

std::wstring ParentDirW(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

bool DetectLegacyVoltConfigPresence(const std::wstring& cfgDir) noexcept {
    static constexpr std::array<const wchar_t*, 8> kLegacyMarkers = {
        L"\\backups\\orig_state.json",
        L"\\orig_state.json",
        L"\\app_settings.json",
        L"\\hypercore_state.json",
        L"\\hypercore_backup.json",
        L"\\user_enabled_tweaks.json",
        L"\\turbo_prefs.json",
        L"\\tweak_state_cache.json",
    };
    for (const wchar_t* rel : kLegacyMarkers) {
        if (FileExistsW(cfgDir + rel)) {
            return true;
        }
    }
    return false;
}

std::string JsonEscapeString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8U);
    out.push_back('"');
    for (unsigned char ch : s) {
        if (ch == '"') out.append("\\\"");
        else if (ch == '\\') out.append("\\\\");
        else if (ch == '\n') out.append("\\n");
        else if (ch == '\r') out.append("\\r");
        else if (ch == '\t') out.append("\\t");
        else if (ch >= 0x20U) out.push_back(static_cast<char>(ch));
    }
    out.push_back('"');
    return out;
}

// Strict minimal JSON parser for AppStateData (rejects truncated/corrupt JSON cleanly!)
class StrictStateJsonParser {
public:
    explicit StrictStateJsonParser(std::string_view src) noexcept : src_(src) {}

    bool Parse(AppStateData& out) {
        SkipWs();
        if (!Consume('{')) return false;
        SkipWs();
        bool sawAnyValidField = false;

        if (!Peek('}')) {
            while (true) {
                SkipWs();
                std::string key;
                if (!ParseString(key)) return false;
                SkipWs();
                if (!Consume(':')) return false;
                SkipWs();

                if (key == "lastSeenVersion") {
                    if (!ParseString(out.lastSeenVersion)) return false;
                    sawAnyValidField = true;
                } else if (key == "firstRunDone") {
                    if (!ParseBool(out.firstRunDone)) return false;
                    sawAnyValidField = true;
                } else if (key == "whatsNewBannerDismissedVersion") {
                    if (!ParseString(out.whatsNewBannerDismissedVersion)) return false;
                    sawAnyValidField = true;
                } else if (key == "seenNewIds") {
                    if (!ParseStringArray(out.seenNewIds)) return false;
                    sawAnyValidField = true;
                } else if (key == "firstShownUtcById") {
                    if (!ParseInt64Map(out.firstShownUtcById)) return false;
                    sawAnyValidField = true;
                } else {
                    if (!SkipUnknownValue()) return false;
                }

                SkipWs();
                if (Consume(',')) {
                    continue;
                }
                break;
            }
        }
        if (!Consume('}')) return false;
        SkipWs();
        return (pos_ == src_.size()) && sawAnyValidField;
    }

private:
    void SkipWs() noexcept {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool Peek(char ch) const noexcept {
        return pos_ < src_.size() && src_[pos_] == ch;
    }

    bool Consume(char ch) noexcept {
        if (pos_ < src_.size() && src_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (!Consume('"')) return false;
        while (pos_ < src_.size()) {
            const char ch = src_[pos_++];
            if (ch == '"') {
                return true;
            }
            if (ch == '\\') {
                if (pos_ >= src_.size()) return false;
                const char esc = src_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else if (static_cast<unsigned char>(ch) < 0x20U) {
                return false;
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }

    bool ParseBool(bool& out) noexcept {
        if (src_.substr(pos_, 4U) == "true") {
            pos_ += 4U;
            out = true;
            return true;
        }
        if (src_.substr(pos_, 5U) == "false") {
            pos_ += 5U;
            out = false;
            return true;
        }
        return false;
    }

    bool ParseInt64(int64_t& out) noexcept {
        const size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        bool anyDigit = false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
            ++pos_;
            anyDigit = true;
        }
        if (!anyDigit) return false;
        const std::string num(src_.substr(start, pos_ - start));
        out = std::strtoll(num.c_str(), nullptr, 10);
        return true;
    }

    bool ParseStringArray(std::unordered_set<std::string>& out) {
        out.clear();
        if (!Consume('[')) return false;
        SkipWs();
        if (Consume(']')) return true;
        while (true) {
            SkipWs();
            std::string item;
            if (!ParseString(item)) return false;
            if (!item.empty()) {
                out.insert(std::move(item));
            }
            SkipWs();
            if (Consume(',')) continue;
            break;
        }
        return Consume(']');
    }

    bool ParseInt64Map(std::unordered_map<std::string, int64_t>& out) {
        out.clear();
        if (!Consume('{')) return false;
        SkipWs();
        if (Consume('}')) return true;
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (!Consume(':')) return false;
            SkipWs();
            int64_t val = 0;
            if (!ParseInt64(val)) return false;
            if (!key.empty()) {
                out[key] = val;
            }
            SkipWs();
            if (Consume(',')) continue;
            break;
        }
        return Consume('}');
    }

    bool SkipUnknownValue() {
        SkipWs();
        if (pos_ >= src_.size()) return false;
        if (Peek('"')) {
            std::string dummy;
            return ParseString(dummy);
        }
        if (Peek('{')) {
            int depth = 0;
            while (pos_ < src_.size()) {
                if (src_[pos_] == '"') {
                    std::string dummy;
                    if (!ParseString(dummy)) return false;
                    continue;
                }
                if (src_[pos_] == '{') ++depth;
                else if (src_[pos_] == '}') {
                    --depth;
                    ++pos_;
                    if (depth == 0) return true;
                    continue;
                }
                ++pos_;
            }
            return false;
        }
        if (Peek('[')) {
            int depth = 0;
            while (pos_ < src_.size()) {
                if (src_[pos_] == '"') {
                    std::string dummy;
                    if (!ParseString(dummy)) return false;
                    continue;
                }
                if (src_[pos_] == '[') ++depth;
                else if (src_[pos_] == ']') {
                    --depth;
                    ++pos_;
                    if (depth == 0) return true;
                    continue;
                }
                ++pos_;
            }
            return false;
        }
        while (pos_ < src_.size() && src_[pos_] != ',' && src_[pos_] != '}' && src_[pos_] != ']') {
            ++pos_;
        }
        return true;
    }

    std::string_view src_;
    size_t pos_ = 0;
};

std::string SerializeAppStateJson(const AppStateData& data) {
    std::string out;
    out.reserve(2048);
    out += "{\n";
    out += "  \"lastSeenVersion\": " + JsonEscapeString(data.lastSeenVersion) + ",\n";
    out += "  \"firstRunDone\": " + std::string(data.firstRunDone ? "true" : "false") + ",\n";
    out += "  \"whatsNewBannerDismissedVersion\": " + JsonEscapeString(data.whatsNewBannerDismissedVersion) + ",\n";

    std::vector<std::string> sortedSeen(data.seenNewIds.begin(), data.seenNewIds.end());
    std::sort(sortedSeen.begin(), sortedSeen.end());
    out += "  \"seenNewIds\": [";
    for (size_t i = 0; i < sortedSeen.size(); ++i) {
        if (i > 0) out += ", ";
        out += JsonEscapeString(sortedSeen[i]);
    }
    out += "],\n";

    std::vector<std::pair<std::string, int64_t>> sortedShown(
        data.firstShownUtcById.begin(), data.firstShownUtcById.end());
    std::sort(sortedShown.begin(), sortedShown.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    out += "  \"firstShownUtcById\": {\n";
    for (size_t i = 0; i < sortedShown.size(); ++i) {
        out += "    " + JsonEscapeString(sortedShown[i].first) + ": " + std::to_string(sortedShown[i].second);
        if (i + 1U < sortedShown.size()) out.push_back(',');
        out.push_back('\n');
    }
    out += "  }\n";
    out += "}\n";
    return out;
}

std::vector<int> ParseNumericVersionParts(std::string_view raw) noexcept {
    size_t s = 0;
    while (s < raw.size() && (raw[s] == ' ' || raw[s] == '\t' || raw[s] == '\r' || raw[s] == '\n')) ++s;
    if (s < raw.size() && (raw[s] == 'v' || raw[s] == 'V')) ++s;
    size_t e = raw.size();
    while (e > s && (raw[e - 1] == ' ' || raw[e - 1] == '\t' || raw[e - 1] == '\r' || raw[e - 1] == '\n')) --e;
    for (size_t i = s; i < e; ++i) {
        if (raw[i] == '-' || raw[i] == '+') {
            e = i;
            break;
        }
    }

    std::vector<int> parts;
    if (s >= e) return parts;

    int cur = 0;
    bool hasDigit = false;
    for (size_t i = s; i < e; ++i) {
        const char ch = raw[i];
        if (ch == '.') {
            parts.push_back(hasDigit ? cur : 0);
            cur = 0;
            hasDigit = false;
        } else if (ch >= '0' && ch <= '9') {
            cur = cur * 10 + (ch - '0');
            hasDigit = true;
        } else {
            break;
        }
    }
    if (hasDigit) {
        parts.push_back(cur);
    }
    while (parts.size() < 3U) {
        parts.push_back(0);
    }
    return parts;
}

} // namespace

// ============================================================================
// AppStateManager Implementation
// ============================================================================

AppStateManager& AppStateManager::Instance() {
    static AppStateManager inst;
    return inst;
}

int AppStateManager::CompareVersionNumeric(std::string_view a, std::string_view b) noexcept {
    const std::vector<int> pa = ParseNumericVersionParts(a);
    const std::vector<int> pb = ParseNumericVersionParts(b);
    if (pa.empty() && pb.empty()) return 0;
    if (pa.empty()) return -1;
    if (pb.empty()) return 1;

    const size_t maxLen = (std::max)(pa.size(), pb.size());
    for (size_t i = 0; i < maxLen; ++i) {
        const int va = (i < pa.size()) ? pa[i] : 0;
        const int vb = (i < pb.size()) ? pb[i] : 0;
        if (va != vb) {
            return (va < vb) ? -1 : 1;
        }
    }
    return 0;
}

std::wstring AppStateManager::GetChangelogVi(std::string_view version) {
    if (!version.empty() && CompareVersionNumeric(version, "3.1") == 0) {
        return L"Có gì mới ở Sora Utility v3.1:\n"
               L"• Bộ Lưới An Toàn (SafetyNet): áp dụng theo 4 tầng có kiểm tra âm thanh/mạng tự động, tự hoàn tác khi bất thường, hộp thoại xác nhận hiển thị 15 giây và gói khôi phục ngoại tuyến.\n"
               L"• 7 tinh chỉnh an toàn mới cho CPU Intel Speed Shift, hồ sơ nguồn thích ứng, ưu tiên GPU tự động cho game, tối ưu Office, trình duyệt và làm gọn dịch vụ nền.\n"
               L"• Trang Bản đồ phần cứng & Kiểm tra sức khỏe máy (Health Check) đo thật 100% và gợi ý sửa 1 chạm.";
    }
    return L"Có gì mới ở Sora Utility v3.2:\n"
           L"• Chế độ Overdrive (Tăng tốc chơi game) mở rộng lên 20 mô-đun thật: thêm cô lập nhân CPU cho game, tạm đóng băng tiến trình nền, bảo vệ nhiệt tự động, đo khung hình FPS thời gian thực, ưu tiên gói tin mạng trò chơi và chống tụt hiệu năng khi dùng pin.\n"
           L"• Đại tu HyperCore theo bố cục 3 tầng gọn gàng (Thẻ trạng thái → 3 mức tối ưu Cơ bản / Trung bình / Tối đa → Danh sách tinh chỉnh rõ ràng) kèm theo dõi trôi cấu hình chính xác và tên hiển thị tiếng Việt hoàn toàn tự nhiên.";
}

std::wstring AppStateManager::ResolveStatePathLocked() const {
    if (!activeStatePath_.empty()) {
        return activeStatePath_;
    }
    if (!testOverridePath_.empty()) {
        return testOverridePath_;
    }
    return BackupManager::Instance().GetConfigDir() + L"\\app_state.json";
}

bool AppStateManager::SaveLocked() const {
    const std::wstring path = ResolveStatePathLocked();
    if (path.empty()) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(ParentDirW(path)), ec);
    return AtomicWriteUtf8File(path, SerializeAppStateJson(data_));
}

AppStateData AppStateManager::LoadOrInitializeSync(const std::wstring& customStatePath,
                                                   const std::wstring& customConfigDir,
                                                   std::string_view currentVersion,
                                                   int64_t /*nowUtcOverride*/) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (!customStatePath.empty()) {
        activeStatePath_ = customStatePath;
    } else if (!testOverridePath_.empty()) {
        activeStatePath_ = testOverridePath_;
    } else {
        activeStatePath_ = BackupManager::Instance().GetConfigDir() + L"\\app_state.json";
    }

    const std::wstring cfgDir = !customConfigDir.empty() ? customConfigDir : ParentDirW(activeStatePath_);
    const std::string curVerStr(currentVersion.empty() ? "3.2" : currentVersion);

    data_ = AppStateData{};

    if (FileExistsW(activeStatePath_)) {
        std::string raw;
        AppStateData parsed{};
        if (ReadWholeFileUtf8(activeStatePath_, raw)) {
            StrictStateJsonParser p2(raw);
            if (p2.Parse(parsed) && !parsed.lastSeenVersion.empty()) {
                data_ = std::move(parsed);
                data_.firstRunDone = true;
                data_.quarantinedCorruptFile = false;
                // Downgrade safety: never wipe seenNewIds / firstShownUtcById if currentVersion < lastSeenVersion!
                loaded_ = true;
                return data_;
            }
        }

        // Corrupt JSON: quarantine safely to *.corrupt_<ts> and reset to currentVersion (0 false "Mới" spam!)
        const std::wstring quarantinePath = activeStatePath_ + L".corrupt_" + FormatStampFileSafeW();
        if (!::MoveFileExW(activeStatePath_.c_str(), quarantinePath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            ::DeleteFileW(activeStatePath_.c_str());
        }
        data_ = AppStateData{};
        data_.lastSeenVersion = curVerStr;
        data_.firstRunDone = true;
        data_.quarantinedCorruptFile = true;
        (void)SaveLocked();
        loaded_ = true;
        return data_;
    }

    // No app_state.json yet: distinguish Upgrade (legacy config present) vs Fresh Install!
    const bool isUpgradeFromV30 = DetectLegacyVoltConfigPresence(cfgDir);
    data_.lastSeenVersion = isUpgradeFromV30 ? "3.0" : curVerStr;
    data_.firstRunDone = true;
    data_.quarantinedCorruptFile = false;
    (void)SaveLocked();
    loaded_ = true;
    return data_;
}

bool AppStateManager::SaveSync() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return SaveLocked();
}

AppStateData AppStateManager::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return data_;
}

bool AppStateManager::EvaluateItemNewLocked(const std::string& id,
                                            const std::string& addedInVersion,
                                            bool applicable,
                                            int64_t nowUtc,
                                            bool& outDirty) {
    if (!applicable || id.empty() || addedInVersion.empty() || addedInVersion == "baseline") {
        return false;
    }
    if (data_.lastSeenVersion.empty() ||
        CompareVersionNumeric(addedInVersion, data_.lastSeenVersion) <= 0) {
        return false;
    }
    if (data_.seenNewIds.find(id) != data_.seenNewIds.end()) {
        return false;
    }

    auto it = data_.firstShownUtcById.find(id);
    if (it == data_.firstShownUtcById.end()) {
        data_.firstShownUtcById[id] = nowUtc;
        outDirty = true;
        return true;
    }

    const int64_t ageSec = (nowUtc >= it->second) ? (nowUtc - it->second) : 0LL;
    return ageSec < kNewBadgeExpirySeconds;
}

bool AppStateManager::IsItemNew(const std::string& id,
                                const std::string& addedInVersion,
                                bool applicable,
                                int64_t nowUtcOverride) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t nowUtc = (nowUtcOverride > 0LL) ? nowUtcOverride : CurrentUtcEpochSeconds();
    bool dirty = false;
    const bool isNew = EvaluateItemNewLocked(id, addedInVersion, applicable, nowUtc, dirty);
    if (dirty) {
        (void)SaveLocked();
    }
    return isNew;
}

std::unordered_set<std::string> AppStateManager::ComputeActiveNewIds(
    const std::vector<std::pair<std::string, std::pair<std::string, bool>>>& idVerApplicableList,
    int64_t nowUtcOverride) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t nowUtc = (nowUtcOverride > 0LL) ? nowUtcOverride : CurrentUtcEpochSeconds();
    std::unordered_set<std::string> active;
    bool dirty = false;

    for (const auto& entry : idVerApplicableList) {
        const std::string& id = entry.first;
        const std::string& addedVer = entry.second.first;
        const bool applicable = entry.second.second;
        if (EvaluateItemNewLocked(id, addedVer, applicable, nowUtc, dirty)) {
            active.insert(id);
        }
    }

    if (dirty) {
        (void)SaveLocked();
    }
    return active;
}

void AppStateManager::MarkItemSeen(const std::string& id) {
    if (id.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (data_.seenNewIds.insert(id).second) {
        (void)SaveLocked();
    }
}

void AppStateManager::MarkAllSeen(const std::vector<std::string>& ids) {
    if (ids.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    bool dirty = false;
    for (const auto& id : ids) {
        if (!id.empty() && data_.seenNewIds.insert(id).second) {
            dirty = true;
        }
    }
    if (dirty) {
        (void)SaveLocked();
    }
}

bool AppStateManager::ShouldShowWhatsNewBanner(int activeNewCount, std::string_view currentVersion) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (activeNewCount <= 0) {
        return false;
    }
    if (data_.lastSeenVersion.empty() ||
        CompareVersionNumeric(currentVersion, data_.lastSeenVersion) <= 0) {
        return false;
    }
    if (!data_.whatsNewBannerDismissedVersion.empty() &&
        CompareVersionNumeric(data_.whatsNewBannerDismissedVersion, currentVersion) >= 0) {
        return false;
    }
    return true;
}

void AppStateManager::DismissWhatsNewBanner(std::string_view currentVersion) {
    std::lock_guard<std::mutex> lock(mutex_);
    data_.whatsNewBannerDismissedVersion = std::string(currentVersion.empty() ? "3.2" : currentVersion);
    (void)SaveLocked();
}

void AppStateManager::SetOverrideStatePathForTest(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    testOverridePath_ = path;
    activeStatePath_ = path;
    loaded_ = false;
}

} // namespace volt
