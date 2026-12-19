#pragma once

namespace volt {

inline constexpr int kVoltVersionMajor = 3;
inline constexpr int kVoltVersionMinor = 3;
inline constexpr int kVoltVersionPatch = 0;

inline constexpr char    kVoltShortVersion[]   = "3.3";
inline constexpr char    kVoltVersionString[]  = "3.3.0";
inline constexpr wchar_t kVoltVersionWide[]    = L"3.3.0";
inline constexpr wchar_t kVoltVersionDisplay[] = L"v3.3.0";
inline constexpr wchar_t kVoltVersionFull[]    = L"3.3.0.0";

inline constexpr char kVoltDefaultGithubOwner[] = "baodeptrai8102";
inline constexpr char kVoltDefaultGithubRepo[]  = "baodeptrai8102/voltultility";
inline constexpr char kVoltDefaultRawManifestUrl[] =
    "https://raw.githubusercontent.com/baodeptrai8102/voltultility/main/version.json";

// Implemented in src/main.cpp; invoked right before exiting during auto-update
// so the newly launched updated VOLT.exe can acquire the single-instance mutex cleanly.
void ReleaseSingleInstanceMutex() noexcept;

} // namespace volt
