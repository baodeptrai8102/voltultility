#include "engine/ToolRunner.h"

#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <vector>

namespace volt {

namespace {

constexpr size_t kMaxCapturedOutputBytes = 2u * 1024u * 1024u; // 2 MB cap prevents runaway output OOM

std::wstring BuildCommandLine(const std::wstring& exePath, const std::wstring& args) {
    std::wstring cmd;
    cmd.reserve(exePath.size() + args.size() + 4u);

    const bool alreadyQuoted =
        (exePath.size() >= 2u && exePath.front() == L'"' && exePath.back() == L'"');
    if (alreadyQuoted) {
        cmd.append(exePath);
    } else {
        cmd.push_back(L'"');
        cmd.append(exePath);
        cmd.push_back(L'"');
    }

    if (!args.empty()) {
        cmd.push_back(L' ');
        cmd.append(args);
    }
    return cmd;
}

void DrainPipeNonBlocking(HANDLE readPipe, std::string* stdoutOut) {
    if (readPipe == nullptr || readPipe == INVALID_HANDLE_VALUE) {
        return;
    }

    std::array<char, 4096> buf{};
    for (;;) {
        DWORD avail = 0;
        if (!::PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) {
            break;
        }

        const DWORD toRead = (std::min)(avail, static_cast<DWORD>(buf.size()));
        DWORD bytesRead = 0;
        if (!::ReadFile(readPipe, buf.data(), toRead, &bytesRead, nullptr) || bytesRead == 0) {
            break;
        }

        if (stdoutOut != nullptr && stdoutOut->size() < kMaxCapturedOutputBytes) {
            const size_t remaining = kMaxCapturedOutputBytes - stdoutOut->size();
            const size_t copyBytes = (std::min)(static_cast<size_t>(bytesRead), remaining);
            stdoutOut->append(buf.data(), copyBytes);
        }
    }
}

} // namespace

bool ToolRunner::RunSilent(const std::wstring& exePath,
                           const std::wstring& args,
                           uint32_t timeoutMs,
                           std::string* stdoutOut,
                           DWORD* exitCodeOut,
                           const std::atomic<bool>* cancelFlag) noexcept {
    try {
        if (stdoutOut != nullptr) {
            stdoutOut->clear();
        }
        if (exitCodeOut != nullptr) {
            *exitCodeOut = static_cast<DWORD>(-1);
        }

        if (exePath.empty()) {
            return false;
        }
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            return false;
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        sa.lpSecurityDescriptor = nullptr;

        ScopedHandle hReadPipe;
        ScopedHandle hWritePipe;
        if (!::CreatePipe(hReadPipe.Put(), hWritePipe.Put(), &sa, 0)) {
            return false;
        }

        // Prevent child process from inheriting the read end so EOF works cleanly.
        if (!::SetHandleInformation(hReadPipe.Get(), HANDLE_FLAG_INHERIT, 0)) {
            return false;
        }

        std::wstring cleanExe = exePath;
        if (cleanExe.size() >= 2u && cleanExe.front() == L'"' && cleanExe.back() == L'"') {
            cleanExe = cleanExe.substr(1u, cleanExe.size() - 2u);
        }

        const std::wstring cmdLine = BuildCommandLine(cleanExe, args);
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWritePipe.Get();
        si.hStdError = hWritePipe.Get();
        si.hStdInput = nullptr;

        PROCESS_INFORMATION pi{};
        const bool hasPathSeparator =
            (cleanExe.find(L'\\') != std::wstring::npos || cleanExe.find(L'/') != std::wstring::npos);
        const wchar_t* appName = hasPathSeparator ? cleanExe.c_str() : nullptr;

        const BOOL created = ::CreateProcessW(
            appName,
            cmdBuf.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi);

        // Immediately wrap child handles in RAII and close parent's write end of the pipe.
        ScopedHandle hProcess(created ? pi.hProcess : nullptr);
        ScopedHandle hThread(created ? pi.hThread : nullptr);
        hWritePipe.Reset();

        if (!created || !hProcess) {
            return false;
        }

        const ULONGLONG startTick = ::GetTickCount64();
        const ULONGLONG budgetMs = (timeoutMs == 0u) ? 15000ULL : static_cast<ULONGLONG>(timeoutMs);

        bool timedOut = false;
        bool cancelled = false;

        for (;;) {
            DrainPipeNonBlocking(hReadPipe.Get(), stdoutOut);

            if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
                cancelled = true;
                ::TerminateProcess(hProcess.Get(), 1u);
                ::WaitForSingleObject(hProcess.Get(), 500u);
                break;
            }

            const ULONGLONG elapsed = ::GetTickCount64() - startTick;
            if (elapsed >= budgetMs) {
                timedOut = true;
                ::TerminateProcess(hProcess.Get(), 1u);
                ::WaitForSingleObject(hProcess.Get(), 500u);
                DrainPipeNonBlocking(hReadPipe.Get(), stdoutOut);
                break;
            }

            const ULONGLONG remaining = budgetMs - elapsed;
            const DWORD sliceMs = static_cast<DWORD>((std::min)(remaining, 25ULL));
            const DWORD waitRes = ::WaitForSingleObject(hProcess.Get(), sliceMs);
            if (waitRes == WAIT_OBJECT_0) {
                DrainPipeNonBlocking(hReadPipe.Get(), stdoutOut);
                break;
            }
            if (waitRes == WAIT_FAILED) {
                return false;
            }
        }

        if (cancelled || timedOut) {
            if (exitCodeOut != nullptr) {
                *exitCodeOut = static_cast<DWORD>(cancelled ? ERROR_CANCELLED : WAIT_TIMEOUT);
            }
            return false;
        }

        DWORD exitCode = 1u;
        if (!::GetExitCodeProcess(hProcess.Get(), &exitCode)) {
            return false;
        }

        if (exitCodeOut != nullptr) {
            *exitCodeOut = exitCode;
        }
        return (exitCode == 0u);
    } catch (...) {
        return false;
    }
}

} // namespace volt
