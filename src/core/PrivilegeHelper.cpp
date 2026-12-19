#include "core/PrivilegeHelper.h"

#include <windows.h>
#include <array>

namespace volt {
namespace {

bool EnableSinglePrivilege(HANDLE hToken, const wchar_t* privilegeName) noexcept {
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, privilegeName, &luid)) {
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    SetLastError(ERROR_SUCCESS);
    if (!AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }

    // AdjustTokenPrivileges can return TRUE with ERROR_NOT_ALL_ASSIGNED when a privilege is missing.
    return GetLastError() == ERROR_SUCCESS;
}

} // namespace

bool IsProcessElevated() noexcept {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }

    TOKEN_ELEVATION elevation{};
    DWORD returnedBytes = 0;
    const BOOL ok = GetTokenInformation(
        hToken,
        TokenElevation,
        &elevation,
        sizeof(elevation),
        &returnedBytes);

    CloseHandle(hToken);
    return ok != FALSE && elevation.TokenIsElevated != 0;
}

PrivilegeReport EnableStartupPrivileges() noexcept {
    PrivilegeReport report{};
    report.isAdmin = IsProcessElevated();

    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return report;
    }

    static constexpr std::array<const wchar_t*, 6> kStartupPrivileges = {
        SE_DEBUG_NAME,
        SE_BACKUP_NAME,
        SE_RESTORE_NAME,
        SE_INC_BASE_PRIORITY_NAME,
        SE_PROF_SINGLE_PROCESS_NAME,
        SE_INCREASE_QUOTA_NAME,
    };

    for (const wchar_t* priv : kStartupPrivileges) {
        if (EnableSinglePrivilege(hToken, priv)) {
            ++report.enabledCount;
        }
    }

    CloseHandle(hToken);
    return report;
}

} // namespace volt
