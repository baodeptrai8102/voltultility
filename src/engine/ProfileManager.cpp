#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/ProfileManager.h"

#include "core/AtomicFile.h"
#include "core/Win32Guards.h"
#include "engine/TweakEngine.h"

#include <windows.h>
#include <commdlg.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

constexpr uint64_t kMaxProfileFileBytes = 2ULL * 1024ULL * 1024ULL; // 2 MB hard cap

std::string FormatUtcIso8601() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buf[32]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned int>(st.wYear),
        static_cast<unsigned int>(st.wMonth),
        static_cast<unsigned int>(st.wDay),
        static_cast<unsigned int>(st.wHour),
        static_cast<unsigned int>(st.wMinute),
        static_cast<unsigned int>(st.wSecond));
    return std::string(buf);
}

std::string EscapeJsonString(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20) {
                char hex[8]{};
                std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(ch));
                out += hex;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

const char* BoolJson(bool v) noexcept {
    return v ? "true" : "false";
}

// Lightweight self-contained JSON DOM & recursive-descent parser (zero external deps)
struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Kind kind = Kind::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::map<std::string, JsonValue> objVal;

    const JsonValue* Find(const std::string& key) const {
        if (kind != Kind::Object) {
            return nullptr;
        }
        const auto it = objVal.find(key);
        return (it != objVal.end()) ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) noexcept : src_(src) {}

    bool Parse(JsonValue& outRoot) {
        SkipWs();
        if (!ParseValue(outRoot, 0)) {
            return false;
        }
        SkipWs();
        return pos_ == src_.size();
    }

private:
    static constexpr int kMaxDepth = 16;

    void SkipWs() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxDepth || pos_ >= src_.size()) {
            return false;
        }
        SkipWs();
        if (pos_ >= src_.size()) {
            return false;
        }

        const char c = src_[pos_];
        if (c == '{') {
            return ParseObject(out, depth + 1);
        }
        if (c == '[') {
            return ParseArray(out, depth + 1);
        }
        if (c == '"') {
            out.kind = JsonValue::Kind::String;
            return ParseString(out.strVal);
        }
        if (c == 't') {
            if (src_.compare(pos_, 4, "true") == 0) {
                pos_ += 4;
                out.kind = JsonValue::Kind::Bool;
                out.boolVal = true;
                return true;
            }
            return false;
        }
        if (c == 'f') {
            if (src_.compare(pos_, 5, "false") == 0) {
                pos_ += 5;
                out.kind = JsonValue::Kind::Bool;
                out.boolVal = false;
                return true;
            }
            return false;
        }
        if (c == 'n') {
            if (src_.compare(pos_, 4, "null") == 0) {
                pos_ += 4;
                out.kind = JsonValue::Kind::Null;
                return true;
            }
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return ParseNumber(out);
        }
        return false;
    }

    bool ParseObject(JsonValue& out, int depth) {
        out.kind = JsonValue::Kind::Object;
        out.objVal.clear();
        ++pos_; // skip '{'
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }

        while (pos_ < src_.size()) {
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != '"') {
                return false;
            }
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                return false;
            }
            ++pos_;
            JsonValue val{};
            if (!ParseValue(val, depth)) {
                return false;
            }
            out.objVal[std::move(key)] = std::move(val);
            SkipWs();
            if (pos_ >= src_.size()) {
                return false;
            }
            if (src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (src_[pos_] != ',') {
                return false;
            }
            ++pos_;
        }
        return false;
    }

    bool ParseArray(JsonValue& out, int depth) {
        out.kind = JsonValue::Kind::Array;
        out.arrVal.clear();
        ++pos_; // skip '['
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }

        while (pos_ < src_.size()) {
            JsonValue elem{};
            if (!ParseValue(elem, depth)) {
                return false;
            }
            out.arrVal.push_back(std::move(elem));
            SkipWs();
            if (pos_ >= src_.size()) {
                return false;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (src_[pos_] != ',') {
                return false;
            }
            ++pos_;
        }
        return false;
    }

    static bool ParseHex4(const std::string& s, size_t offset, uint32_t& outCode) noexcept {
        if (offset + 4 > s.size()) {
            return false;
        }
        uint32_t val = 0;
        for (size_t i = 0; i < 4; ++i) {
            const char c = s[offset + i];
            val <<= 4;
            if (c >= '0' && c <= '9') {
                val |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                val |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                val |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        outCode = val;
        return true;
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_; // skip '"'
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20u) {
                return false;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= src_.size()) {
                return false;
            }
            const char esc = src_[pos_++];
            switch (esc) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                uint32_t cp = 0;
                if (!ParseHex4(src_, pos_, cp)) {
                    return false;
                }
                pos_ += 4;
                if (cp >= 0xD800u && cp <= 0xDBFFu &&
                    pos_ + 6 <= src_.size() &&
                    src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                    uint32_t low = 0;
                    if (ParseHex4(src_, pos_ + 2, low) && low >= 0xDC00u && low <= 0xDFFFu) {
                        pos_ += 6;
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    }
                }
                AppendUtf8(out, cp);
                break;
            }
            default:
                return false;
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        const size_t start = pos_;
        if (src_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            return false;
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }

        const std::string token = src_.substr(start, pos_ - start);
        char* endPtr = nullptr;
        const double val = std::strtod(token.c_str(), &endPtr);
        if (endPtr == nullptr || *endPtr != '\0') {
            return false;
        }
        out.kind = JsonValue::Kind::Number;
        out.numVal = val;
        return true;
    }

    const std::string& src_;
    size_t pos_ = 0;
};

void ReadBoolField(const JsonValue* obj, const std::string& key, bool& target) noexcept {
    if (!obj) {
        return;
    }
    const JsonValue* v = obj->Find(key);
    if (v && v->kind == JsonValue::Kind::Bool) {
        target = v->boolVal;
    }
}

void ReadStringFieldWide(const JsonValue* obj, const std::string& key, std::wstring& target) {
    if (!obj) {
        return;
    }
    const JsonValue* v = obj->Find(key);
    if (v && v->kind == JsonValue::Kind::String) {
        target = Utf8ToWide(v->strVal);
    }
}

std::string SerializeProfileJson(const VoltProfileBundle& bundle) {
    std::string json;
    json.reserve(4096);

    json += "{\n";
    json += "  \"schemaVersion\": " + std::to_string(bundle.schemaVersion) + ",\n";
    json += "  \"exportedAtUtc\": \"" + EscapeJsonString(bundle.exportedAtUtc) + "\",\n";

    json += "  \"enabledTweakIds\": [";
    if (!bundle.enabledTweakIds.empty()) {
        json += "\n";
        for (size_t i = 0; i < bundle.enabledTweakIds.size(); ++i) {
            json += "    \"" + EscapeJsonString(bundle.enabledTweakIds[i]) + "\"";
            if (i + 1 < bundle.enabledTweakIds.size()) {
                json += ",";
            }
            json += "\n";
        }
        json += "  ";
    }
    json += "],\n";

    json += "  \"turboPrefs\": {\n";
    json += std::string("    \"cleanStandbyRam\": ") + BoolJson(bundle.turboPrefs.cleanStandbyRam) + ",\n";
    json += std::string("    \"pauseBgServices\": ") + BoolJson(bundle.turboPrefs.pauseBgServices) + ",\n";
    json += std::string("    \"highPerfPowerPlan\": ") + BoolJson(bundle.turboPrefs.highPerfPowerPlan) + ",\n";
    json += std::string("    \"ultraLightMode\": ") + BoolJson(bundle.turboPrefs.ultraLightMode) + ",\n";
    json += std::string("    \"autoTurboGames\": ") + BoolJson(bundle.turboPrefs.autoTurboGames) + "\n";
    json += "  },\n";

    json += "  \"dns\": {\n";
    json += std::string("    \"isDhcp\": ") + BoolJson(bundle.dnsIsDhcp) + ",\n";
    json += "    \"primary\": \"" + EscapeJsonString(WideToUtf8(bundle.dnsPrimary)) + "\",\n";
    json += "    \"secondary\": \"" + EscapeJsonString(WideToUtf8(bundle.dnsSecondary)) + "\"\n";
    json += "  },\n";

    json += "  \"appSettings\": {\n";
    json += std::string("    \"startWithWindows\": ") + BoolJson(bundle.appSettings.startWithWindows) + ",\n";
    json += std::string("    \"startMinimizedWithWindows\": ") + BoolJson(bundle.appSettings.startMinimizedWithWindows) + ",\n";
    json += std::string("    \"minimizeToTray\": ") + BoolJson(bundle.appSettings.minimizeToTray) + ",\n";
    json += std::string("    \"showToasts\": ") + BoolJson(bundle.appSettings.showToasts) + ",\n";
    json += std::string("    \"autoSafetyCheckOnStartup\": ") + BoolJson(bundle.appSettings.autoSafetyCheckOnStartup) + ",\n";
    json += std::string("    \"autoTrimRamInBackground\": ") + BoolJson(bundle.appSettings.autoTrimRamInBackground) + ",\n";
    json += std::string("    \"warnRestorePointBeforeRisky\": ") + BoolJson(bundle.appSettings.warnRestorePointBeforeRisky) + "\n";
    json += "  }\n";

    json += "}\n";
    return json;
}

} // namespace

std::optional<std::wstring> ProfileManager::ShowExportDialog(HWND ownerHwnd) {
    static constexpr wchar_t kFilter[] =
        L"VOLT Profile (*.json)\0*.json\0All Files (*.*)\0*.*\0";

    wchar_t fileBuf[MAX_PATH * 2] = L"VOLT_Profile.json";

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = ownerHwnd;
    ofn.lpstrFilter = kFilter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (::GetSaveFileNameW(&ofn)) {
        return std::wstring(fileBuf);
    }
    return std::nullopt;
}

std::optional<std::wstring> ProfileManager::ShowImportDialog(HWND ownerHwnd) {
    static constexpr wchar_t kFilter[] =
        L"VOLT Profile (*.json)\0*.json\0All Files (*.*)\0*.*\0";

    wchar_t fileBuf[MAX_PATH * 2]{};

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = ownerHwnd;
    ofn.lpstrFilter = kFilter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (::GetOpenFileNameW(&ofn)) {
        return std::wstring(fileBuf);
    }
    return std::nullopt;
}

VoltProfileBundle ProfileManager::CaptureCurrentProfileSync(const TweakEngine& tweakEngine,
                                                            const ActiveNetAdapterInfo& dnsAdapter) {
    VoltProfileBundle bundle{};
    bundle.schemaVersion = 1;
    bundle.exportedAtUtc = FormatUtcIso8601();

    const std::vector<TweakViewItem> items = tweakEngine.GetItemsSnapshot();
    bundle.enabledTweakIds.reserve(items.size());
    for (const auto& item : items) {
        if (item.active && !item.id.empty()) {
            bundle.enabledTweakIds.push_back(item.id);
        }
    }
    bundle.enabledTweakIds.shrink_to_fit();

    bundle.turboPrefs = BackupManager::Instance().LoadTurboPrefs();
    bundle.appSettings = BackupManager::Instance().LoadAppSettings();

    if (dnsAdapter.hasAdapter) {
        bundle.dnsIsDhcp = dnsAdapter.isDhcp;
        bundle.dnsPrimary = dnsAdapter.primaryDns;
        bundle.dnsSecondary = dnsAdapter.secondaryDns;
    } else {
        bundle.dnsIsDhcp = true;
    }

    return bundle;
}

ProfileOpResult ProfileManager::ExportProfileToFileSync(const std::wstring& filePath,
                                                        const VoltProfileBundle& bundle) {
    ProfileOpResult res{};
    res.filePath = filePath;

    if (filePath.empty()) {
        res.message = L"Đường dẫn tệp xuất hồ sơ không hợp lệ.";
        return res;
    }

    const std::string payload = SerializeProfileJson(bundle);
    std::wstring writeErr;
    if (!AtomicWriteUtf8File(filePath, payload, &writeErr)) {
        BackupManager::Instance().LogError(
            "ProfileManager", "AtomicWriteUtf8File(export)", ::GetLastError(),
            WideToUtf8(filePath) + " | " + WideToUtf8(writeErr));
        res.message = L"Không thể lưu hoàn tất tệp hồ sơ (kiểm tra quyền thư mục).";
        return res;
    }

    res.success = true;
    res.tweaksApplied = static_cast<int>(bundle.enabledTweakIds.size());
    res.message = L"Đã xuất hồ sơ cấu hình thành công (" +
                  std::to_wstring(bundle.enabledTweakIds.size()) + L" mục tối ưu).";

    BackupManager::Instance().RecordChange(
        "profile_export",
        "settings",
        "path=" + WideToUtf8(filePath) + " tweaks=" + std::to_string(bundle.enabledTweakIds.size()),
        true);

    return res;
}

bool ProfileManager::LoadProfileFromFileSync(const std::wstring& filePath,
                                             VoltProfileBundle& outBundle,
                                             std::wstring& outError) {
    outError.clear();
    outBundle = VoltProfileBundle{};

    if (filePath.empty()) {
        outError = L"Chưa chọn tệp hồ sơ hợp lệ.";
        return false;
    }

    {
        ScopedHandle hFile(::CreateFileW(
            filePath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hFile) {
            const DWORD err = ::GetLastError();
            BackupManager::Instance().LogError(
                "ProfileManager", "CreateFileW(import)", err, WideToUtf8(filePath));
            outError = L"Không thể mở tệp hồ sơ đã chọn.";
            return false;
        }

        LARGE_INTEGER fileSize{};
        if (!::GetFileSizeEx(hFile.Get(), &fileSize) ||
            fileSize.QuadPart <= 0 ||
            static_cast<uint64_t>(fileSize.QuadPart) > kMaxProfileFileBytes) {
            outError = L"Tệp hồ sơ trống hoặc vượt quá giới hạn 2 MB.";
            return false;
        }
    }

    const auto rawOpt = ReadUtf8FileSafe(filePath);
    if (!rawOpt.has_value()) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "ProfileManager", "ReadUtf8FileSafe(import)", err, WideToUtf8(filePath));
        outError = L"Đọc nội dung tệp hồ sơ thất bại.";
        return false;
    }
    std::string raw = *rawOpt;
    if (raw.empty() || raw.size() > kMaxProfileFileBytes) {
        outError = L"Tệp hồ sơ trống hoặc vượt quá giới hạn 2 MB.";
        return false;
    }

    // Strip optional UTF-8 BOM
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEFu &&
        static_cast<unsigned char>(raw[1]) == 0xBBu &&
        static_cast<unsigned char>(raw[2]) == 0xBFu) {
        raw.erase(0, 3);
    }

    JsonValue root{};
    JsonParser parser(raw);
    if (!parser.Parse(root) || root.kind != JsonValue::Kind::Object) {
        outError = L"Định dạng JSON trong tệp hồ sơ không hợp lệ.";
        return false;
    }

    const JsonValue* verVal = root.Find("schemaVersion");
    if (!verVal || verVal->kind != JsonValue::Kind::Number || verVal->numVal < 1.0) {
        outError = L"Tệp hồ sơ không chứa phiên bản cấu trúc VOLT hợp lệ.";
        return false;
    }
    outBundle.schemaVersion = static_cast<int>(verVal->numVal);

    if (const JsonValue* ts = root.Find("exportedAtUtc"); ts && ts->kind == JsonValue::Kind::String) {
        outBundle.exportedAtUtc = ts->strVal;
    }

    if (const JsonValue* arr = root.Find("enabledTweakIds"); arr && arr->kind == JsonValue::Kind::Array) {
        std::unordered_set<std::string> seen;
        outBundle.enabledTweakIds.reserve(arr->arrVal.size());
        for (const auto& elem : arr->arrVal) {
            if (elem.kind == JsonValue::Kind::String && !elem.strVal.empty()) {
                if (seen.insert(elem.strVal).second) {
                    outBundle.enabledTweakIds.push_back(elem.strVal);
                }
            }
        }
    }

    if (const JsonValue* turboObj = root.Find("turboPrefs"); turboObj && turboObj->kind == JsonValue::Kind::Object) {
        ReadBoolField(turboObj, "cleanStandbyRam", outBundle.turboPrefs.cleanStandbyRam);
        ReadBoolField(turboObj, "pauseBgServices", outBundle.turboPrefs.pauseBgServices);
        ReadBoolField(turboObj, "highPerfPowerPlan", outBundle.turboPrefs.highPerfPowerPlan);
        ReadBoolField(turboObj, "ultraLightMode", outBundle.turboPrefs.ultraLightMode);
        ReadBoolField(turboObj, "autoTurboGames", outBundle.turboPrefs.autoTurboGames);
    }

    if (const JsonValue* dnsObj = root.Find("dns"); dnsObj && dnsObj->kind == JsonValue::Kind::Object) {
        ReadBoolField(dnsObj, "isDhcp", outBundle.dnsIsDhcp);
        ReadStringFieldWide(dnsObj, "primary", outBundle.dnsPrimary);
        ReadStringFieldWide(dnsObj, "secondary", outBundle.dnsSecondary);
    }

    if (const JsonValue* appObj = root.Find("appSettings"); appObj && appObj->kind == JsonValue::Kind::Object) {
        ReadBoolField(appObj, "startWithWindows", outBundle.appSettings.startWithWindows);
        ReadBoolField(appObj, "startMinimizedWithWindows", outBundle.appSettings.startMinimizedWithWindows);
        ReadBoolField(appObj, "minimizeToTray", outBundle.appSettings.minimizeToTray);
        ReadBoolField(appObj, "showToasts", outBundle.appSettings.showToasts);
        ReadBoolField(appObj, "autoSafetyCheckOnStartup", outBundle.appSettings.autoSafetyCheckOnStartup);
        ReadBoolField(appObj, "autoTrimRamInBackground", outBundle.appSettings.autoTrimRamInBackground);
        ReadBoolField(appObj, "warnRestorePointBeforeRisky", outBundle.appSettings.warnRestorePointBeforeRisky);
    }

    return true;
}

ProfileOpResult ProfileManager::ApplyProfileBundleSync(const VoltProfileBundle& bundle,
                                                       TweakEngine& tweakEngine,
                                                       const ActiveNetAdapterInfo& dnsAdapter) {
    ProfileOpResult res{};

    // 1. Persist Turbo prefs & App Settings (preserving local lastCleanedEpochSec)
    BackupManager::Instance().SaveTurboPrefsAtomic(bundle.turboPrefs);

    AppSettingsRecord mergedSettings = bundle.appSettings;
    const AppSettingsRecord existingSettings = BackupManager::Instance().LoadAppSettings();
    mergedSettings.lastCleanedEpochSec = existingSettings.lastCleanedEpochSec;
    BackupManager::Instance().SaveAppSettingsAtomic(mergedSettings);
    BackupManager::Instance().ApplyStartWithWindowsRegistry(
        mergedSettings.startWithWindows, mergedSettings.startMinimizedWithWindows);

    // 2. Apply DNS configuration if an active network adapter is present
    if (dnsAdapter.hasAdapter && !dnsAdapter.friendlyName.empty()) {
        if (bundle.dnsIsDhcp) {
            if (!dnsAdapter.isDhcp) {
                DnsOptimizer::ResetDhcpDnsSync(dnsAdapter.friendlyName);
            }
        } else if (!bundle.dnsPrimary.empty()) {
            DnsOptimizer::ApplyDnsSync(dnsAdapter.friendlyName, bundle.dnsPrimary, bundle.dnsSecondary);
        }
    }

    // 3. Enable applicable tweaks listed in the profile (SafetyWhitelist enforced inside TweakEngine)
    const std::vector<TweakViewItem> currentItems = tweakEngine.GetItemsSnapshot();
    std::unordered_map<std::string, TweakViewItem> itemById;
    itemById.reserve(currentItems.size());
    for (const auto& item : currentItems) {
        itemById[item.id] = item;
    }

    for (const std::string& tweakId : bundle.enabledTweakIds) {
        const auto it = itemById.find(tweakId);
        if (it == itemById.end()) {
            continue;
        }
        if (!it->second.applicable || it->second.active) {
            continue;
        }

        const TweakOpSummary op = tweakEngine.SetTweakEnabled(tweakId, true);
        if (op.ok) {
            ++res.tweaksApplied;
        } else {
            ++res.tweaksFailed;
        }
    }

    res.success = true;
    res.message = L"Đã nhập hồ sơ: bật " + std::to_wstring(res.tweaksApplied) +
                  L" mục tối ưu, cập nhật Turbo, DNS và Cài đặt.";
    if (res.tweaksFailed > 0) {
        res.message += L" (" + std::to_wstring(res.tweaksFailed) + L" mục cần kiểm tra lại.)";
    }

    BackupManager::Instance().RecordChange(
        "profile_import",
        "settings",
        "applied=" + std::to_string(res.tweaksApplied) +
            " failed=" + std::to_string(res.tweaksFailed),
        res.tweaksFailed == 0);

    return res;
}

} // namespace volt
