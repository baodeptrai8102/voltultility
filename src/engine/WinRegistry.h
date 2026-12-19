#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace volt {

struct OpResult {
    bool ok = false;
    DWORD errCode = 0;
    std::wstring message;
};

class WinRegistry {
public:
    static std::string MakeKeyId(HKEY root, const std::wstring& subKey, const std::wstring& valueName);

    static std::optional<DWORD> ReadDword(HKEY root, const std::wstring& subKey, const std::wstring& valueName);
    static std::optional<uint64_t> ReadQword(HKEY root, const std::wstring& subKey, const std::wstring& valueName);
    static std::optional<std::wstring> ReadString(HKEY root, const std::wstring& subKey, const std::wstring& valueName);
    static std::optional<std::vector<uint8_t>> ReadBinary(HKEY root, const std::wstring& subKey, const std::wstring& valueName);

    static OpResult WriteDword(const std::string& actionId,
                               HKEY root,
                               const std::wstring& subKey,
                               const std::wstring& valueName,
                               DWORD value);

    static OpResult WriteQword(const std::string& actionId,
                               HKEY root,
                               const std::wstring& subKey,
                               const std::wstring& valueName,
                               uint64_t value);

    static OpResult WriteString(const std::string& actionId,
                                HKEY root,
                                const std::wstring& subKey,
                                const std::wstring& valueName,
                                const std::wstring& value,
                                DWORD regType = REG_SZ);

    static OpResult WriteBinary(const std::string& actionId,
                                HKEY root,
                                const std::wstring& subKey,
                                const std::wstring& valueName,
                                const std::vector<uint8_t>& value);

    static OpResult DeleteValue(const std::string& actionId,
                                HKEY root,
                                const std::wstring& subKey,
                                const std::wstring& valueName);

    static std::vector<std::wstring> EnumSubKeys(HKEY root, const std::wstring& subKey);

    static OpResult RevertValue(const std::string& actionId,
                                HKEY root,
                                const std::wstring& subKey,
                                const std::wstring& valueName);
};

} // namespace volt
