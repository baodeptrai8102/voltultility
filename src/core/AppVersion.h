#pragma once

// Single source of truth for both C++ code and Windows RC VERSIONINFO.
#define VOLT_VERSION_MAJOR       3
#define VOLT_VERSION_MINOR       3
#define VOLT_VERSION_PATCH       4
#define VOLT_VERSION_BUILD       0
#define VOLT_VERSION_STR         "3.3.4"
#define VOLT_VERSION_FULL_STR    "3.3.4.0"
#define VOLT_VERSION_FULL_RC_STR "3.3.4.0\0"

#ifndef RC_INVOKED

namespace volt {

inline constexpr int kVoltVersionMajor = VOLT_VERSION_MAJOR;
inline constexpr int kVoltVersionMinor = VOLT_VERSION_MINOR;
inline constexpr int kVoltVersionPatch = VOLT_VERSION_PATCH;

inline constexpr char    kVoltShortVersion[]   = "3.3";
inline constexpr char    kVoltVersionString[]  = VOLT_VERSION_STR;
inline constexpr wchar_t kVoltVersionWide[]    = L"3.3.4";
inline constexpr wchar_t kVoltVersionDisplay[] = L"v3.3.4";
inline constexpr wchar_t kVoltVersionFull[]    = L"3.3.4.0";

inline constexpr char kVoltDefaultGithubOwner[] = "baodeptrai8102";
inline constexpr char kVoltDefaultGithubRepo[]  = "baodeptrai8102/voltultility";
inline constexpr char kVoltDefaultRawManifestUrl[] =
    "https://raw.githubusercontent.com/baodeptrai8102/voltultility/main/version.json";

// Implemented in src/main.cpp; invoked right before exiting during auto-update
// so the newly launched updated SoraUtility.exe can acquire the single-instance mutex cleanly.
void ReleaseSingleInstanceMutex() noexcept;

} // namespace volt

#endif // RC_INVOKED
