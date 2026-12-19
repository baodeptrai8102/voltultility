#pragma once

#include "core/Win32Guards.h"

#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>

namespace volt {

inline bool AtomicWriteUtf8File(const std::wstring& targetPath,
                                const std::string& utf8Content,
                                std::wstring* errOut = nullptr) noexcept {
    try {
        if (targetPath.empty()) {
            if (errOut) {
                *errOut = L"Target path is empty";
            }
            return false;
        }

        const std::filesystem::path p(targetPath);
        const std::filesystem::path parent = p.parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }

        const std::wstring tmpPath = targetPath + L".tmp";
        ScopedHandle hFile(::CreateFileW(
            tmpPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hFile) {
            if (errOut) {
                *errOut = L"CreateFileW failed (err=" + std::to_wstring(::GetLastError()) + L")";
            }
            return false;
        }

        size_t totalWritten = 0;
        while (totalWritten < utf8Content.size()) {
            const size_t remaining = utf8Content.size() - totalWritten;
            const DWORD chunk = (remaining > 65536UL) ? 65536UL : static_cast<DWORD>(remaining);
            DWORD written = 0;
            if (!::WriteFile(hFile.Get(), utf8Content.data() + totalWritten, chunk, &written, nullptr) ||
                written == 0) {
                const DWORD err = ::GetLastError();
                hFile.Reset();
                ::DeleteFileW(tmpPath.c_str());
                if (errOut) {
                    *errOut = L"WriteFile failed (err=" + std::to_wstring(err) + L")";
                }
                return false;
            }
            totalWritten += written;
        }

        if (totalWritten != utf8Content.size()) {
            hFile.Reset();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) {
                *errOut = L"Incomplete byte write";
            }
            return false;
        }

        if (!::FlushFileBuffers(hFile.Get())) {
            const DWORD err = ::GetLastError();
            hFile.Reset();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) {
                *errOut = L"FlushFileBuffers failed (err=" + std::to_wstring(err) + L")";
            }
            return false;
        }

        hFile.Reset();

        if (!::MoveFileExW(
                tmpPath.c_str(),
                targetPath.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD err = ::GetLastError();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) {
                *errOut = L"MoveFileExW failed (err=" + std::to_wstring(err) + L")";
            }
            return false;
        }

        return true;
    } catch (...) {
        try {
            if (!targetPath.empty()) {
                ::DeleteFileW((targetPath + L".tmp").c_str());
            }
            if (errOut) {
                *errOut = L"Unexpected exception during atomic write";
            }
        } catch (...) {
        }
        return false;
    }
}

inline std::optional<std::string> ReadUtf8FileSafe(const std::wstring& path) noexcept {
    try {
        if (path.empty()) {
            return std::nullopt;
        }

        ScopedHandle hFile(::CreateFileW(
            path.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hFile) {
            return std::nullopt;
        }

        LARGE_INTEGER fileSize{};
        if (!::GetFileSizeEx(hFile.Get(), &fileSize) ||
            fileSize.QuadPart < 0 ||
            fileSize.QuadPart > 64LL * 1024LL * 1024LL) {
            return std::nullopt;
        }

        const size_t totalBytes = static_cast<size_t>(fileSize.QuadPart);
        std::string out(totalBytes, '\0');

        size_t offset = 0;
        while (offset < totalBytes) {
            const size_t remaining = totalBytes - offset;
            const DWORD chunk = (remaining > 65536UL) ? 65536UL : static_cast<DWORD>(remaining);
            DWORD bytesRead = 0;
            if (!::ReadFile(hFile.Get(), out.data() + offset, chunk, &bytesRead, nullptr)) {
                return std::nullopt;
            }
            if (bytesRead == 0) {
                break;
            }
            offset += bytesRead;
        }

        out.resize(offset);
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

inline void QuarantineCorruptFile(const std::wstring& path,
                                  const std::wstring& errorsLogPath,
                                  const std::string& component,
                                  const std::string& reason) noexcept {
    try {
        if (!path.empty() && ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            const std::wstring corruptPath = path + L".corrupt";
            ::MoveFileExW(path.c_str(), corruptPath.c_str(), MOVEFILE_REPLACE_EXISTING);
        }

        if (errorsLogPath.empty()) {
            return;
        }

        const std::filesystem::path logPath(errorsLogPath);
        const std::filesystem::path parent = logPath.parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }

        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char ts[32] = {};
        std::snprintf(
            ts,
            sizeof(ts),
            "%04u-%02u-%02u %02u:%02u:%02u",
            static_cast<unsigned>(st.wYear),
            static_cast<unsigned>(st.wMonth),
            static_cast<unsigned>(st.wDay),
            static_cast<unsigned>(st.wHour),
            static_cast<unsigned>(st.wMinute),
            static_cast<unsigned>(st.wSecond));

        std::string sanitizedReason;
        sanitizedReason.reserve(reason.size());
        for (char ch : reason) {
            sanitizedReason.push_back((ch == '\r' || ch == '\n') ? ' ' : ch);
        }

        std::string line;
        line.reserve(96 + component.size() + sanitizedReason.size());
        line.push_back('[');
        line.append(ts);
        line.append("] [");
        line.append(component);
        line.append(" | CorruptJson | Quarantined -> .corrupt] ");
        line.append(sanitizedReason);
        line.push_back('\n');

        ScopedHandle hLog(::CreateFileW(
            errorsLogPath.c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hLog) {
            return;
        }

        size_t offset = 0;
        while (offset < line.size()) {
            const size_t rem = line.size() - offset;
            const DWORD chunk = (rem > 65536UL) ? 65536UL : static_cast<DWORD>(rem);
            DWORD written = 0;
            if (!::WriteFile(hLog.Get(), line.data() + offset, chunk, &written, nullptr) || written == 0) {
                break;
            }
            offset += written;
        }
    } catch (...) {
    }
}

} // namespace volt
