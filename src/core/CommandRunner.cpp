#include "core/CommandRunner.h"

#include <cstddef>

namespace volt {
namespace {

constexpr size_t kMaxCapturedBytesPerStream = 4 * 1024 * 1024; // 4 MiB safety cap

class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE h) noexcept : handle_(h) {}
    ~UniqueHandle() noexcept { Reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = h;
    }

    HANDLE Get() const noexcept { return handle_; }
    HANDLE* Put() noexcept {
        Reset();
        return &handle_;
    }

    explicit operator bool() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_ = nullptr;
};

// Drains all currently available bytes from a pipe without blocking.
// Returns true if any bytes were read.
bool DrainPipeAvailable(HANDLE hPipe, std::string& outBuf, bool& pipeBroken) {
    if (!hPipe || pipeBroken) {
        return false;
    }

    bool readAny = false;
    char chunk[4096];

    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(hPipe, nullptr, 0, nullptr, &available, nullptr)) {
            const DWORD err = GetLastError();
            if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED) {
                pipeBroken = true;
            }
            break;
        }

        if (available == 0) {
            break;
        }

        const DWORD toRead = (available < sizeof(chunk)) ? available : static_cast<DWORD>(sizeof(chunk));
        DWORD bytesRead = 0;
        if (!ReadFile(hPipe, chunk, toRead, &bytesRead, nullptr) || bytesRead == 0) {
            const DWORD err = GetLastError();
            if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED) {
                pipeBroken = true;
            }
            break;
        }

        readAny = true;
        if (outBuf.size() < kMaxCapturedBytesPerStream) {
            const size_t remaining = kMaxCapturedBytesPerStream - outBuf.size();
            const size_t toAppend = (static_cast<size_t>(bytesRead) < remaining)
                                        ? static_cast<size_t>(bytesRead)
                                        : remaining;
            outBuf.append(chunk, toAppend);
        }
    }

    return readAny;
}

} // namespace

std::wstring GetSystem32Tool(const std::wstring& toolName) {
    UINT needed = GetSystemDirectoryW(nullptr, 0);
    if (needed == 0) {
        return L"C:\\Windows\\System32\\" + toolName;
    }

    std::wstring sysDir(needed, L'\0');
    const UINT written = GetSystemDirectoryW(sysDir.data(), needed);
    if (written == 0 || written >= needed) {
        return L"C:\\Windows\\System32\\" + toolName;
    }
    sysDir.resize(written);

    if (!sysDir.empty() && sysDir.back() != L'\\') {
        sysDir.push_back(L'\\');
    }

    size_t start = 0;
    while (start < toolName.size() && (toolName[start] == L'\\' || toolName[start] == L'/')) {
        ++start;
    }

    sysDir.append(toolName.substr(start));
    return sysDir;
}

CommandResult RunHidden(const std::wstring& exePath,
                        const std::wstring& args,
                        DWORD timeoutMs,
                        const std::atomic<bool>* cancelFlag) {
    CommandResult result{};

    if (exePath.empty()) {
        result.win32Error = ERROR_INVALID_PARAMETER;
        return result;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;

    UniqueHandle outRead;
    UniqueHandle outWrite;
    UniqueHandle errRead;
    UniqueHandle errWrite;

    if (!CreatePipe(outRead.Put(), outWrite.Put(), &sa, 0)) {
        result.win32Error = GetLastError();
        return result;
    }
    if (!SetHandleInformation(outRead.Get(), HANDLE_FLAG_INHERIT, 0)) {
        result.win32Error = GetLastError();
        return result;
    }

    if (!CreatePipe(errRead.Put(), errWrite.Put(), &sa, 0)) {
        result.win32Error = GetLastError();
        return result;
    }
    if (!SetHandleInformation(errRead.Get(), HANDLE_FLAG_INHERIT, 0)) {
        result.win32Error = GetLastError();
        return result;
    }

    // Bind child stdin to NUL so console tools never block waiting for interactive input.
    UniqueHandle nulInput(CreateFileW(
        L"NUL",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nulInput ? nulInput.Get() : nullptr;
    si.hStdOutput = outWrite.Get();
    si.hStdError = errWrite.Get();

    std::wstring cleanExe = exePath;
    if (cleanExe.size() >= 2 && cleanExe.front() == L'"' && cleanExe.back() == L'"') {
        cleanExe = cleanExe.substr(1, cleanExe.size() - 2);
    }
    if (cleanExe.empty()) {
        result.win32Error = ERROR_INVALID_PARAMETER;
        return result;
    }

    std::wstring cmdLine;
    cmdLine.reserve(cleanExe.size() + args.size() + 4);
    cmdLine.push_back(L'"');
    cmdLine.append(cleanExe);
    cmdLine.push_back(L'"');
    if (!args.empty()) {
        cmdLine.push_back(L' ');
        cmdLine.append(args);
    }

    // Use explicit lpApplicationName when cleanExe contains a directory separator;
    // otherwise allow CreateProcessW to resolve via standard search path.
    const bool hasSeparator = (cleanExe.find(L'\\') != std::wstring::npos ||
                               cleanExe.find(L'/') != std::wstring::npos);
    const wchar_t* appName = hasSeparator ? cleanExe.c_str() : nullptr;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        appName,
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    // Parent must close write ends immediately so pipes hit EOF when child exits.
    outWrite.Reset();
    errWrite.Reset();
    nulInput.Reset();

    if (!created) {
        result.win32Error = GetLastError();
        return result;
    }

    UniqueHandle procHandle(pi.hProcess);
    UniqueHandle threadHandle(pi.hThread);
    result.launched = true;

    const ULONGLONG startTick = GetTickCount64();
    bool outBroken = false;
    bool errBroken = false;

    for (;;) {
        const bool gotOut = DrainPipeAvailable(outRead.Get(), result.stdoutText, outBroken);
        const bool gotErr = DrainPipeAvailable(errRead.Get(), result.stderrText, errBroken);

        const DWORD procState = WaitForSingleObject(procHandle.Get(), 0);
        if (procState == WAIT_OBJECT_0) {
            // Process exited; do a final non-blocking drain of both pipes.
            while (DrainPipeAvailable(outRead.Get(), result.stdoutText, outBroken) ||
                   DrainPipeAvailable(errRead.Get(), result.stderrText, errBroken)) {
            }
            break;
        }

        if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            TerminateProcess(procHandle.Get(), 1);
            WaitForSingleObject(procHandle.Get(), 2000);
            DrainPipeAvailable(outRead.Get(), result.stdoutText, outBroken);
            DrainPipeAvailable(errRead.Get(), result.stderrText, errBroken);
            result.win32Error = ERROR_CANCELLED;
            break;
        }

        if (timeoutMs != INFINITE) {
            const ULONGLONG elapsed = GetTickCount64() - startTick;
            if (elapsed >= static_cast<ULONGLONG>(timeoutMs)) {
                result.timedOut = true;
                result.win32Error = ERROR_TIMEOUT;
                TerminateProcess(procHandle.Get(), 1);
                WaitForSingleObject(procHandle.Get(), 2000);
                DrainPipeAvailable(outRead.Get(), result.stdoutText, outBroken);
                DrainPipeAvailable(errRead.Get(), result.stderrText, errBroken);
                break;
            }
        }

        if (!gotOut && !gotErr) {
            DWORD waitSlice = 10;
            if (timeoutMs != INFINITE) {
                const ULONGLONG elapsed = GetTickCount64() - startTick;
                const ULONGLONG rem = (elapsed < static_cast<ULONGLONG>(timeoutMs))
                                          ? (static_cast<ULONGLONG>(timeoutMs) - elapsed)
                                          : 0;
                if (rem < waitSlice) {
                    waitSlice = static_cast<DWORD>(rem);
                }
            }
            WaitForSingleObject(procHandle.Get(), waitSlice);
        }
    }

    DWORD exitCode = 1;
    if (GetExitCodeProcess(procHandle.Get(), &exitCode)) {
        result.exitCode = exitCode;
    } else if (result.win32Error == 0) {
        result.win32Error = GetLastError();
    }

    return result;
}

} // namespace volt
