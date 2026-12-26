#pragma once

#include <windows.h>
#include <atomic>
#include <string>

namespace volt {

struct CommandResult {
    bool launched = false;
    bool timedOut = false;
    DWORD exitCode = 1;
    DWORD win32Error = 0;
    std::string stdoutText;
    std::string stderrText;
};

CommandResult RunHidden(const std::wstring& exePath,
                        const std::wstring& args,
                        DWORD timeoutMs = 15000,
                        const std::atomic<bool>* cancelFlag = nullptr);
std::wstring GetSystem32Tool(const std::wstring& toolName);

} // namespace volt
