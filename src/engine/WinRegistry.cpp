#include "engine/WinRegistry.h"

#include "core/BackupManager.h"
#include "core/SafetyWhitelist.h"

#include <cstring>
#include <iterator>
#include <sstream>
#include <vector>

namespace volt {

namespace {

class ScopedRegKey {
public:
    ScopedRegKey() = default;
    explicit ScopedRegKey(HKEY h) noexcept : h_(h) {}
    ~ScopedRegKey() { Reset(); }

    ScopedRegKey(const ScopedRegKey&) = delete;
    ScopedRegKey& operator=(const ScopedRegKey&) = delete;

    void Reset(HKEY h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::RegCloseKey(h_);
        }
        h_ = h;
    }

    HKEY* Out() noexcept {
        Reset();
        return &h_;
    }

    HKEY Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HKEY h_ = nullptr;
};

std::string RootToTag(HKEY root) {
    if (root == HKEY_LOCAL_MACHINE) return "HKLM";
    if (root == HKEY_CURRENT_USER) return "HKCU";
    if (root == HKEY_CLASSES_ROOT) return "HKCR";
    if (root == HKEY_USERS) return "HKU";
    if (root == HKEY_CURRENT_CONFIG) return "HKCC";
    std::ostringstream oss;
    oss << "HKEY_0x" << std::hex << reinterpret_cast<uintptr_t>(root);
    return oss.str();
}

std::wstring FormatErrMessage(const std::wstring& prefix, DWORD errCode) {
    return prefix + L" (mã lỗi " + std::to_wstring(errCode) + L")";
}

DWORD QueryRawValue(HKEY hKey,
                    const std::wstring& valueName,
                    DWORD& outType,
                    std::vector<uint8_t>& outBytes) {
    outType = 0;
    outBytes.clear();

    DWORD type = 0;
    DWORD cbData = 0;
    LSTATUS st = ::RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, nullptr, &cbData);
    if (st != ERROR_SUCCESS) {
        return static_cast<DWORD>(st);
    }

    std::vector<uint8_t> buf(cbData);
    if (cbData > 0) {
        DWORD actualSize = cbData;
        st = ::RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, buf.data(), &actualSize);
        if (st == ERROR_MORE_DATA) {
            buf.resize(actualSize);
            st = ::RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, buf.data(), &actualSize);
        }
        if (st != ERROR_SUCCESS) {
            return static_cast<DWORD>(st);
        }
        buf.resize(actualSize);
    }

    outType = type;
    outBytes = std::move(buf);
    return ERROR_SUCCESS;
}

DWORD CaptureOriginalStateOnce(HKEY root,
                               const std::wstring& subKey,
                               const std::wstring& valueName,
                               const std::string& keyId) {
    auto& backup = BackupManager::Instance();
    if (backup.GetRegOriginal(keyId).has_value()) {
        return ERROR_SUCCESS;
    }

    ScopedRegKey key;
    LSTATUS openSt = ::RegOpenKeyExW(
        root,
        subKey.c_str(),
        0,
        KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        key.Out());

    if (openSt == ERROR_FILE_NOT_FOUND) {
        RegOrigRecord orig{};
        orig.existed = false;
        orig.regType = 0;
        backup.RecordRegOriginalOnce(keyId, orig);
        return ERROR_SUCCESS;
    }
    if (openSt != ERROR_SUCCESS) {
        return static_cast<DWORD>(openSt);
    }

    DWORD origType = 0;
    std::vector<uint8_t> origBytes;
    DWORD qErr = QueryRawValue(key.Get(), valueName, origType, origBytes);
    if (qErr == ERROR_FILE_NOT_FOUND) {
        RegOrigRecord orig{};
        orig.existed = false;
        orig.regType = 0;
        backup.RecordRegOriginalOnce(keyId, orig);
        return ERROR_SUCCESS;
    }
    if (qErr != ERROR_SUCCESS) {
        return qErr;
    }

    RegOrigRecord orig{};
    orig.existed = true;
    orig.regType = origType;
    orig.rawBytes = std::move(origBytes);
    backup.RecordRegOriginalOnce(keyId, orig);
    return ERROR_SUCCESS;
}

OpResult WriteRawAndVerify(const std::string& actionId,
                           HKEY root,
                           const std::wstring& subKey,
                           const std::wstring& valueName,
                           DWORD regType,
                           const uint8_t* dataPtr,
                           DWORD dataSize,
                           const std::string& changeDetail) {
    auto& backup = BackupManager::Instance();
    const std::string keyId = WinRegistry::MakeKeyId(root, subKey, valueName);

    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected registry write: " + keyId);
        backup.RecordChange(actionId, "registry", "BLOCKED " + keyId, false);
        return {false, ERROR_ACCESS_DENIED, L"Mục Registry này nằm trong danh sách bảo vệ SafetyWhitelist"};
    }

    const DWORD capErr = CaptureOriginalStateOnce(root, subKey, valueName, keyId);
    if (capErr != ERROR_SUCCESS) {
        backup.LogError(actionId, "RegCaptureOriginal", capErr, "Failed to capture original state: " + keyId);
        backup.RecordChange(actionId, "registry", "CAPTURE_FAIL " + keyId, false);
        return {false, capErr, FormatErrMessage(L"Không thể sao lưu trạng thái Registry gốc", capErr)};
    }

    ScopedRegKey key;
    const LSTATUS createSt = ::RegCreateKeyExW(
        root,
        subKey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        key.Out(),
        nullptr);

    if (createSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(createSt);
        backup.LogError(actionId, "RegCreateKeyExW", err, keyId);
        backup.RecordChange(actionId, "registry", "OPEN_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Không thể mở/tạo khóa Registry", err)};
    }

    const LSTATUS setSt = ::RegSetValueExW(
        key.Get(),
        valueName.c_str(),
        0,
        regType,
        dataSize > 0 ? dataPtr : nullptr,
        dataSize);

    if (setSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(setSt);
        const bool isWin11FeedsDenied =
            (err == ERROR_ACCESS_DENIED &&
             actionId == "ov_core_feeds" &&
             _wcsicmp(valueName.c_str(), L"ShellFeedsTaskbarViewMode") == 0);
        if (!isWin11FeedsDenied) {
            backup.LogError(actionId, "RegSetValueExW", err, keyId);
            backup.RecordChange(actionId, "registry", "WRITE_FAIL " + keyId, false);
        }
        return {false, err, FormatErrMessage(L"Không thể ghi giá trị Registry", err)};
    }

    DWORD verifyType = 0;
    std::vector<uint8_t> verifyBytes;
    const DWORD verifyErr = QueryRawValue(key.Get(), valueName, verifyType, verifyBytes);
    const bool exactMatch =
        (verifyErr == ERROR_SUCCESS) &&
        (verifyType == regType) &&
        (verifyBytes.size() == static_cast<size_t>(dataSize)) &&
        (dataSize == 0 || std::memcmp(verifyBytes.data(), dataPtr, dataSize) == 0);

    if (!exactMatch) {
        const DWORD err = (verifyErr != ERROR_SUCCESS) ? verifyErr : ERROR_INVALID_DATA;
        backup.LogError(actionId, "RegQueryValueExW(Verify)", err,
                        "Read-back verification failed for " + keyId);
        backup.RecordChange(actionId, "registry", "VERIFY_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Xác minh sau khi ghi Registry không khớp", err)};
    }

    backup.RecordChange(actionId, "registry", changeDetail, true);
    return {true, ERROR_SUCCESS, L"Đã ghi và xác minh Registry thành công"};
}

} // namespace

std::string WinRegistry::MakeKeyId(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    return RootToTag(root) + "\\" + WideToUtf8(subKey) + "|" + WideToUtf8(valueName);
}

std::optional<DWORD> WinRegistry::ReadDword(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Out()) != ERROR_SUCCESS) {
        return std::nullopt;
    }

    DWORD type = 0;
    DWORD value = 0;
    DWORD cbData = sizeof(value);
    if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type,
                           reinterpret_cast<LPBYTE>(&value), &cbData) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    if (type != REG_DWORD || cbData != sizeof(DWORD)) {
        return std::nullopt;
    }
    return value;
}

std::optional<uint64_t> WinRegistry::ReadQword(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Out()) != ERROR_SUCCESS) {
        return std::nullopt;
    }

    DWORD type = 0;
    uint64_t value = 0;
    DWORD cbData = sizeof(value);
    if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type,
                           reinterpret_cast<LPBYTE>(&value), &cbData) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    if (type != REG_QWORD || cbData != sizeof(uint64_t)) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::wstring> WinRegistry::ReadString(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Out()) != ERROR_SUCCESS) {
        return std::nullopt;
    }

    DWORD type = 0;
    std::vector<uint8_t> raw;
    if (QueryRawValue(key.Get(), valueName, type, raw) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        return std::nullopt;
    }

    const size_t charCount = raw.size() / sizeof(wchar_t);
    std::wstring result(charCount, L'\0');
    if (charCount > 0) {
        std::memcpy(result.data(), raw.data(), charCount * sizeof(wchar_t));
    }
    while (!result.empty() && result.back() == L'\0') {
        result.pop_back();
    }
    return result;
}

std::optional<std::vector<uint8_t>> WinRegistry::ReadBinary(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Out()) != ERROR_SUCCESS) {
        return std::nullopt;
    }

    DWORD type = 0;
    std::vector<uint8_t> raw;
    if (QueryRawValue(key.Get(), valueName, type, raw) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    if (type != REG_BINARY) {
        return std::nullopt;
    }
    return raw;
}

OpResult WinRegistry::WriteDword(const std::string& actionId,
                                 HKEY root,
                                 const std::wstring& subKey,
                                 const std::wstring& valueName,
                                 DWORD value) {
    const std::string detail = MakeKeyId(root, subKey, valueName) + " = DWORD:" + std::to_string(value);
    return WriteRawAndVerify(
        actionId,
        root,
        subKey,
        valueName,
        REG_DWORD,
        reinterpret_cast<const uint8_t*>(&value),
        static_cast<DWORD>(sizeof(value)),
        detail);
}

OpResult WinRegistry::WriteQword(const std::string& actionId,
                                 HKEY root,
                                 const std::wstring& subKey,
                                 const std::wstring& valueName,
                                 uint64_t value) {
    const std::string detail = MakeKeyId(root, subKey, valueName) + " = QWORD:" + std::to_string(value);
    return WriteRawAndVerify(
        actionId,
        root,
        subKey,
        valueName,
        REG_QWORD,
        reinterpret_cast<const uint8_t*>(&value),
        static_cast<DWORD>(sizeof(value)),
        detail);
}

OpResult WinRegistry::WriteString(const std::string& actionId,
                                  HKEY root,
                                  const std::wstring& subKey,
                                  const std::wstring& valueName,
                                  const std::wstring& value,
                                  DWORD regType) {
    const DWORD effectiveType = (regType == REG_EXPAND_SZ) ? REG_EXPAND_SZ : REG_SZ;
    const DWORD cbData = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const std::string detail = MakeKeyId(root, subKey, valueName) + " = STR:" + WideToUtf8(value);
    return WriteRawAndVerify(
        actionId,
        root,
        subKey,
        valueName,
        effectiveType,
        reinterpret_cast<const uint8_t*>(value.c_str()),
        cbData,
        detail);
}

OpResult WinRegistry::WriteBinary(const std::string& actionId,
                                  HKEY root,
                                  const std::wstring& subKey,
                                  const std::wstring& valueName,
                                  const std::vector<uint8_t>& value) {
    const std::string detail =
        MakeKeyId(root, subKey, valueName) + " = BIN(" + std::to_string(value.size()) + "B)";
    return WriteRawAndVerify(
        actionId,
        root,
        subKey,
        valueName,
        REG_BINARY,
        value.empty() ? nullptr : value.data(),
        static_cast<DWORD>(value.size()),
        detail);
}

OpResult WinRegistry::DeleteValue(const std::string& actionId,
                                  HKEY root,
                                  const std::wstring& subKey,
                                  const std::wstring& valueName) {
    auto& backup = BackupManager::Instance();
    const std::string keyId = MakeKeyId(root, subKey, valueName);

    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected registry delete: " + keyId);
        backup.RecordChange(actionId, "registry", "BLOCKED_DELETE " + keyId, false);
        return {false, ERROR_ACCESS_DENIED, L"Mục Registry này nằm trong danh sách bảo vệ SafetyWhitelist"};
    }

    const DWORD capErr = CaptureOriginalStateOnce(root, subKey, valueName, keyId);
    if (capErr != ERROR_SUCCESS) {
        backup.LogError(actionId, "RegCaptureOriginal(Delete)", capErr,
                        "Failed to capture original state before delete: " + keyId);
        backup.RecordChange(actionId, "registry", "DELETE_CAPTURE_FAIL " + keyId, false);
        return {false, capErr, FormatErrMessage(L"Không thể sao lưu trạng thái Registry gốc", capErr)};
    }

    ScopedRegKey key;
    const LSTATUS openSt = ::RegOpenKeyExW(
        root,
        subKey.c_str(),
        0,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        key.Out());

    if (openSt == ERROR_FILE_NOT_FOUND) {
        backup.RecordChange(actionId, "registry", "DELETE_ABSENT " + keyId, true);
        return {true, ERROR_SUCCESS, L"Giá trị Registry đã không tồn tại"};
    }
    if (openSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(openSt);
        backup.LogError(actionId, "RegOpenKeyExW(Delete)", err, keyId);
        backup.RecordChange(actionId, "registry", "DELETE_OPEN_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Không thể mở khóa Registry để xóa giá trị", err)};
    }

    const LSTATUS delSt = ::RegDeleteValueW(key.Get(), valueName.c_str());
    if (delSt != ERROR_SUCCESS && delSt != ERROR_FILE_NOT_FOUND) {
        const DWORD err = static_cast<DWORD>(delSt);
        backup.LogError(actionId, "RegDeleteValueW", err, keyId);
        backup.RecordChange(actionId, "registry", "DELETE_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Không thể xóa giá trị Registry", err)};
    }

    DWORD verifyType = 0;
    std::vector<uint8_t> verifyBytes;
    const DWORD verifyErr = QueryRawValue(key.Get(), valueName, verifyType, verifyBytes);
    if (verifyErr != ERROR_FILE_NOT_FOUND) {
        const DWORD err = (verifyErr == ERROR_SUCCESS) ? ERROR_INVALID_DATA : verifyErr;
        backup.LogError(actionId, "RegQueryValueExW(VerifyDelete)", err,
                        "Value still present after delete: " + keyId);
        backup.RecordChange(actionId, "registry", "DELETE_VERIFY_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Xác minh xóa giá trị Registry thất bại", err)};
    }

    backup.RecordChange(actionId, "registry", "DELETE " + keyId, true);
    return {true, ERROR_SUCCESS, L"Đã xóa và xác minh giá trị Registry"};
}

std::vector<std::wstring> WinRegistry::EnumSubKeys(HKEY root, const std::wstring& subKey) {
    std::vector<std::wstring> names;

    ScopedRegKey key;
    if (::RegOpenKeyExW(
            root,
            subKey.c_str(),
            0,
            KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY,
            key.Out()) != ERROR_SUCCESS) {
        return names;
    }

    for (DWORD index = 0;; ++index) {
        wchar_t nameBuf[256]{};
        DWORD nameLen = static_cast<DWORD>(std::size(nameBuf));
        const LSTATUS st = ::RegEnumKeyExW(
            key.Get(),
            index,
            nameBuf,
            &nameLen,
            nullptr,
            nullptr,
            nullptr,
            nullptr);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_SUCCESS && nameLen > 0) {
            names.emplace_back(nameBuf, nameLen);
        }
    }

    return names;
}

OpResult WinRegistry::RevertValue(const std::string& actionId,
                                  HKEY root,
                                  const std::wstring& subKey,
                                  const std::wstring& valueName) {
    auto& backup = BackupManager::Instance();
    const std::string keyId = MakeKeyId(root, subKey, valueName);

    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected registry revert: " + keyId);
        backup.RecordChange(actionId, "registry", "BLOCKED_REVERT " + keyId, false);
        return {false, ERROR_ACCESS_DENIED, L"Mục Registry này nằm trong danh sách bảo vệ SafetyWhitelist"};
    }

    const auto origOpt = backup.GetRegOriginal(keyId);
    if (!origOpt.has_value()) {
        backup.LogError(actionId, "GetRegOriginal", ERROR_NOT_FOUND,
                        "No original backup recorded for " + keyId);
        backup.RecordChange(actionId, "registry", "REVERT_NO_BACKUP " + keyId, false);
        return {false, ERROR_NOT_FOUND, L"Không tìm thấy bản sao lưu gốc cho mục Registry này"};
    }

    const RegOrigRecord& orig = *origOpt;
    if (!orig.existed) {
        ScopedRegKey key;
        const LSTATUS openSt = ::RegOpenKeyExW(
            root,
            subKey.c_str(),
            0,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            key.Out());

        if (openSt == ERROR_FILE_NOT_FOUND) {
            backup.RecordChange(actionId, "registry", "REVERT_DELETE_ALREADY_ABSENT " + keyId, true);
            return {true, ERROR_SUCCESS, L"Đã khôi phục (khóa không còn tồn tại)"};
        }
        if (openSt != ERROR_SUCCESS) {
            const DWORD err = static_cast<DWORD>(openSt);
            backup.LogError(actionId, "RegOpenKeyExW(RevertDelete)", err, keyId);
            backup.RecordChange(actionId, "registry", "REVERT_OPEN_FAIL " + keyId, false);
            return {false, err, FormatErrMessage(L"Không thể mở khóa Registry để hoàn tác", err)};
        }

        const LSTATUS delSt = ::RegDeleteValueW(key.Get(), valueName.c_str());
        if (delSt != ERROR_SUCCESS && delSt != ERROR_FILE_NOT_FOUND) {
            const DWORD err = static_cast<DWORD>(delSt);
            backup.LogError(actionId, "RegDeleteValueW", err, keyId);
            backup.RecordChange(actionId, "registry", "REVERT_DELETE_FAIL " + keyId, false);
            return {false, err, FormatErrMessage(L"Không thể xóa giá trị Registry đã thêm", err)};
        }

        DWORD verifyType = 0;
        std::vector<uint8_t> verifyBytes;
        const DWORD verifyErr = QueryRawValue(key.Get(), valueName, verifyType, verifyBytes);
        if (verifyErr != ERROR_FILE_NOT_FOUND) {
            const DWORD err = (verifyErr == ERROR_SUCCESS) ? ERROR_INVALID_DATA : verifyErr;
            backup.LogError(actionId, "RegQueryValueExW(VerifyDelete)", err,
                            "Value still present after delete: " + keyId);
            backup.RecordChange(actionId, "registry", "REVERT_DELETE_VERIFY_FAIL " + keyId, false);
            return {false, err, FormatErrMessage(L"Xác minh xóa giá trị Registry thất bại", err)};
        }

        backup.RecordChange(actionId, "registry", "REVERT_DELETE " + keyId, true);
        return {true, ERROR_SUCCESS, L"Đã xóa sạch giá trị Registry để khôi phục gốc"};
    }

    ScopedRegKey key;
    const LSTATUS createSt = ::RegCreateKeyExW(
        root,
        subKey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        key.Out(),
        nullptr);

    if (createSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(createSt);
        backup.LogError(actionId, "RegCreateKeyExW(Revert)", err, keyId);
        backup.RecordChange(actionId, "registry", "REVERT_CREATE_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Không thể mở/tạo khóa Registry để khôi phục", err)};
    }

    const DWORD origSize = static_cast<DWORD>(orig.rawBytes.size());
    const uint8_t* origPtr = orig.rawBytes.empty() ? nullptr : orig.rawBytes.data();
    const LSTATUS setSt = ::RegSetValueExW(
        key.Get(),
        valueName.c_str(),
        0,
        orig.regType,
        origPtr,
        origSize);

    if (setSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(setSt);
        backup.LogError(actionId, "RegSetValueExW(Revert)", err, keyId);
        backup.RecordChange(actionId, "registry", "REVERT_WRITE_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Không thể ghi lại giá trị Registry gốc", err)};
    }

    DWORD verifyType = 0;
    std::vector<uint8_t> verifyBytes;
    const DWORD verifyErr = QueryRawValue(key.Get(), valueName, verifyType, verifyBytes);
    const bool exactMatch =
        (verifyErr == ERROR_SUCCESS) &&
        (verifyType == orig.regType) &&
        (verifyBytes == orig.rawBytes);

    if (!exactMatch) {
        const DWORD err = (verifyErr != ERROR_SUCCESS) ? verifyErr : ERROR_INVALID_DATA;
        backup.LogError(actionId, "RegQueryValueExW(VerifyRevert)", err,
                        "Read-back verification failed after revert: " + keyId);
        backup.RecordChange(actionId, "registry", "REVERT_VERIFY_FAIL " + keyId, false);
        return {false, err, FormatErrMessage(L"Xác minh khôi phục Registry thất bại", err)};
    }

    backup.RecordChange(actionId, "registry", "REVERT_RESTORE " + keyId, true);
    return {true, ERROR_SUCCESS, L"Đã khôi phục và xác minh giá trị Registry gốc"};
}

} // namespace volt
