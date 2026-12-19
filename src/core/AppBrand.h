#pragma once

#include "core/AppVersion.h"

namespace volt {

inline constexpr wchar_t kAppBrandName[]       = L"VOLT Engine";
inline constexpr wchar_t kAppBrandShort[]      = L"VOLT";
inline constexpr wchar_t kAppBrandAccentWord[] = L"Engine";
inline constexpr wchar_t kAppVersion[]         = L"v3.0";
inline constexpr wchar_t kAppFullTitle[]        = L"VOLT Engine v3.0";
inline constexpr wchar_t kAppCleanerTitle[]     = L"VOLT CLEAN";

inline constexpr wchar_t kSingleInstanceMutex[] = L"Local\\VOLT_Engine_v3_SingleInstance_Mutex";
inline constexpr wchar_t kMainWindowClass[]     = L"VOLT_Engine_v3_MainWindowClass";
inline constexpr wchar_t kWakeMessageName[]     = L"VOLT_ENGINE_V3_WAKE_WINDOW_MSG";

} // namespace volt
