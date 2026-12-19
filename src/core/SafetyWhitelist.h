#pragma once

#include <windows.h>
#include <string>
#include <string_view>

namespace volt {

struct TweakDef;

// Hard-locked safety whitelist at the core layer.
// Every system mutation in WinRegistry, WinService, and engine modules MUST consult
// these guards before performing any write or state change.

bool IsProtectedServiceOrDriver(std::wstring_view name) noexcept;
bool IsProtectedService(const std::wstring& serviceName) noexcept;
bool IsProtectedProcess(const std::wstring& exeName) noexcept;
bool IsTurboProtectedService(const std::wstring& serviceName) noexcept;
bool IsTurboCoreProtectedProcess(const std::wstring& exeName) noexcept;
bool IsProtectedRegistryTarget(HKEY root, const std::wstring& subKey, const std::wstring& valueName) noexcept;
bool IsProtectedAudioPciDevice(const std::wstring& className, const std::wstring& classGuid, const std::wstring& friendlyOrDesc) noexcept;
bool ValidateTweakDef(const TweakDef& def, std::string& outViolationReason) noexcept;
int AutoHealProtectedServicesIfDisabled() noexcept;

namespace SafetyWhitelist {
inline bool IsProtectedServiceOrDriver(std::wstring_view name) noexcept {
    return ::volt::IsProtectedServiceOrDriver(name);
}
} // namespace SafetyWhitelist

} // namespace volt
