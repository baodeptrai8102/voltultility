#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace volt {

class ToolRunner {
public:
    // Runs exePath with args completely hidden (CREATE_NO_WINDOW), capturing stdout+stderr
    // via anonymous pipe without deadlock, enforcing timeoutMs (TerminateProcess on timeout
    // or cancellation). Returns true iff the process launched, exited cleanly (no timeout/cancel),
    // and returned exit code 0.
    static bool RunSilent(const std::wstring& exePath,
                          const std::wstring& args,
                          uint32_t timeoutMs = 15000,
                          std::string* stdoutOut = nullptr,
                          DWORD* exitCodeOut = nullptr,
                          const std::atomic<bool>* cancelFlag = nullptr) noexcept;
};

} // namespace volt
