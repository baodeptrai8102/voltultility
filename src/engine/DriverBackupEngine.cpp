#include "engine/DriverBackupEngine.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/AtomicFile.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"

#pragma comment(lib, "bcrypt.lib")

namespace volt {
namespace {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        needed = ::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (needed <= 0) return {};
        std::wstring out(static_cast<size_t>(needed), L'\0');
        ::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
        return out;
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring TrimW(std::wstring s) {
    while (!s.empty() && std::iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && std::iswspace(s.back())) s.pop_back();
    return s;
}

std::wstring ToLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

std::string JsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

std::string ExtractJsonStringField(const std::string& obj, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return {};
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = obj.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    ++pos;
    std::string out;
    while (pos < obj.size()) {
        const char ch = obj[pos++];
        if (ch == '\\' && pos < obj.size()) {
            const char esc = obj[pos++];
            switch (esc) {
            case '\\': out.push_back('\\'); break;
            case '"':  out.push_back('"'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            default:   out.push_back(esc); break;
            }
        } else if (ch == '"') {
            break;
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

uint64_t ExtractJsonUint64Field(const std::string& obj, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return 0;
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return 0;
    ++pos;
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) ++pos;
    uint64_t val = 0;
    while (pos < obj.size() && obj[pos] >= '0' && obj[pos] <= '9') {
        val = val * 10u + static_cast<uint64_t>(obj[pos] - '0');
        ++pos;
    }
    return val;
}

std::string ComputeFileSha256Hex(const std::wstring& filePath) {
    ScopedHandle hFile(::CreateFileW(
        filePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr));
    if (!hFile) return {};

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return {};
    }
    BCRYPT_HASH_HANDLE hHash = nullptr;
    DWORD hashObjLen = 0, cbData = 0;
    ::BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjLen), sizeof(hashObjLen), &cbData, 0);
    std::vector<UCHAR> hashObj(hashObjLen);
    if (::BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjLen, nullptr, 0, 0) != 0) {
        ::BCryptCloseAlgorithmProvider(hAlg, 0);
        return {};
    }

    std::vector<UCHAR> buf(65536);
    DWORD bytesRead = 0;
    bool ok = true;
    while (::ReadFile(hFile.Get(), buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) && bytesRead > 0) {
        if (::BCryptHashData(hHash, buf.data(), bytesRead, 0) != 0) {
            ok = false;
            break;
        }
    }

    UCHAR digest[32]{};
    if (ok && ::BCryptFinishHash(hHash, digest, sizeof(digest), 0) != 0) {
        ok = false;
    }
    ::BCryptDestroyHash(hHash);
    ::BCryptCloseAlgorithmProvider(hAlg, 0);
    if (!ok) return {};

    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (UCHAR b : digest) {
        hex.push_back(kHex[b >> 4]);
        hex.push_back(kHex[b & 0x0Fu]);
    }
    return hex;
}

std::wstring GetComputerNameStr() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD len = MAX_COMPUTERNAME_LENGTH + 1;
    if (::GetComputerNameW(buf, &len)) return std::wstring(buf, len);
    return L"Unknown";
}

std::wstring GetOsBuildStr() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(hNtdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (fn(&vi) == 0) {
                return std::to_wstring(vi.dwMajorVersion) + L"." +
                       std::to_wstring(vi.dwMinorVersion) + L"." +
                       std::to_wstring(vi.dwBuildNumber);
            }
        }
    }
    return L"Windows";
}

std::wstring GetTimestampStr(bool compact) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
    if (compact) {
        std::swprintf(buf, 64, L"%04u%02u%02u_%02u%02u%02u",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    } else {
        std::swprintf(buf, 64, L"%04u-%02u-%02u %02u:%02u:%02u",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    }
    return buf;
}

bool LooksLikeOemInf(const std::wstring& s) {
    const std::wstring lo = ToLowerW(TrimW(s));
    return lo.size() >= 8 && lo.rfind(L"oem", 0) == 0 && lo.rfind(L".inf") == lo.size() - 4;
}

std::vector<InstalledDriverEntry> ParseEnumDriversOutput(const std::string& stdoutText) {
    std::vector<InstalledDriverEntry> list;
    const std::wstring wide = Utf8ToWide(stdoutText);
    std::wistringstream iss(wide);
    std::wstring line;

    InstalledDriverEntry cur{};
    bool hasCurrent = false;
    auto flushCurrent = [&]() {
        if (hasCurrent && !cur.publishedName.empty()) {
            if (cur.originalName.empty()) cur.originalName = cur.publishedName;
            list.push_back(cur);
        }
        cur = InstalledDriverEntry{};
        hasCurrent = false;
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        const std::wstring trimmed = TrimW(line);
        if (trimmed.empty()) {
            flushCurrent();
            continue;
        }
        const size_t colon = trimmed.find(L':');
        if (colon == std::wstring::npos) continue;
        const std::wstring key = ToLowerW(TrimW(trimmed.substr(0, colon)));
        const std::wstring val = TrimW(trimmed.substr(colon + 1));

        if (LooksLikeOemInf(val)) {
            flushCurrent();
            cur.publishedName = ToLowerW(val);
            hasCurrent = true;
            continue;
        }
        if (!hasCurrent) continue;

        if (key.find(L"original") != std::wstring::npos || key.find(L"tên gốc") != std::wstring::npos) {
            cur.originalName = val;
        } else if (key.find(L"provider") != std::wstring::npos || key.find(L"nhà cung") != std::wstring::npos) {
            cur.providerName = val;
        } else if (key.find(L"class name") != std::wstring::npos || key.find(L"tên lớp") != std::wstring::npos) {
            cur.className = val;
        } else if (key.find(L"driver version") != std::wstring::npos || key.find(L"phiên bản") != std::wstring::npos) {
            // Usually "MM/DD/YYYY 1.2.3.4"
            const size_t sp = val.find(L' ');
            if (sp != std::wstring::npos) {
                cur.date = TrimW(val.substr(0, sp));
                cur.version = TrimW(val.substr(sp + 1));
            } else {
                cur.version = val;
            }
        }
    }
    flushCurrent();

    std::sort(list.begin(), list.end(), [](const InstalledDriverEntry& a, const InstalledDriverEntry& b) {
        if (a.className != b.className) return a.className < b.className;
        return a.originalName < b.originalName;
    });
    return list;
}

uint64_t ComputeDirSize(const std::filesystem::path& dir) {
    uint64_t total = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

void FillInfMetadataQuick(const std::wstring& infPath, BackupDriverEntry& out) {
    std::ifstream f{std::filesystem::path(infPath)};
    if (!f.is_open()) return;
    std::string line;
    int linesRead = 0;
    while (std::getline(f, line) && linesRead < 120) {
        ++linesRead;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::wstring w = TrimW(Utf8ToWide(line));
        if (w.empty() || w.front() == L';') continue;
        const size_t eq = w.find(L'=');
        if (eq == std::wstring::npos) continue;
        const std::wstring k = ToLowerW(TrimW(w.substr(0, eq)));
        std::wstring v = TrimW(w.substr(eq + 1));
        if (v.size() >= 2 && v.front() == L'"' && v.back() == L'"') {
            v = v.substr(1, v.size() - 2);
        }
        if (k == L"class" && out.className.empty()) out.className = v;
        else if (k == L"provider" && out.providerName.empty() && v.find(L'%') == std::wstring::npos) out.providerName = v;
        else if (k == L"driverver" && out.version.empty()) {
            const size_t comma = v.find(L',');
            out.version = (comma != std::wstring::npos) ? TrimW(v.substr(comma + 1)) : v;
        }
    }
}

std::wstring QuoteArg(const std::wstring& s) {
    return L"\"" + s + L"\"";
}

} // namespace

DriverBackupEngine& DriverBackupEngine::Instance() noexcept {
    static DriverBackupEngine inst;
    return inst;
}

DriverBackupEngine::DriverBackupEngine() {
    snap_.defaultBackupRoot = GetDefaultBackupRoot();
    snap_.targetBackupDir = BuildTimestampedBackupDir(snap_.defaultBackupRoot);
}

DriverBackupEngine::~DriverBackupEngine() {
    Shutdown();
}

void DriverBackupEngine::SetOnStateChanged(std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onStateChanged_ = std::move(cb);
}

void DriverBackupEngine::Notify() {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = onStateChanged_;
    }
    if (cb && !shuttingDown_.load()) {
        cb();
    }
}

void DriverBackupEngine::JoinWorkerIfDone(std::thread& t) {
    if (t.joinable()) {
        t.join();
    }
}

void DriverBackupEngine::EmitToastLocked(const std::wstring& msg, bool isError) {
    snap_.hasFinishToast = true;
    snap_.toastSeq += 1;
    snap_.toastMessage = msg;
    snap_.toastIsError = isError;
}

std::wstring DriverBackupEngine::GetDefaultBackupRoot() {
    wchar_t buf[MAX_PATH]{};
    if (::GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH) > 0) {
        return std::wstring(buf) + L"\\VOLT_Engine\\driver_backups";
    }
    return L"C:\\ProgramData\\VOLT_Engine\\driver_backups";
}

std::wstring DriverBackupEngine::BuildTimestampedBackupDir(const std::wstring& rootDir) {
    std::wstring base = rootDir.empty() ? GetDefaultBackupRoot() : rootDir;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    return base + L"\\" + GetTimestampStr(true);
}

bool DriverBackupEngine::IsProcessAdmin() noexcept {
    BOOL isAdmin = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (::AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                   DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        ::CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        ::FreeSid(adminGroup);
    }
    return isAdmin == TRUE;
}

void DriverBackupEngine::SetTargetBackupDir(const std::wstring& dir) {
    if (dir.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    snap_.targetBackupDir = dir;
}

bool DriverBackupEngine::IsBusy() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_.scanning || snap_.exporting || snap_.applying || snap_.loadingBackup;
}

DriverBackupSnapshot DriverBackupEngine::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_;
}

void DriverBackupEngine::CancelActive() noexcept {
    cancelFlag_.store(true);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (snap_.scanning || snap_.exporting || snap_.applying || snap_.loadingBackup) {
            snap_.statusText = L"Đang hủy tác vụ...";
        }
    }
    Notify();
}

void DriverBackupEngine::SetInstalledSelected(size_t idx, bool selected) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idx < snap_.installedDrivers.size()) {
            snap_.installedDrivers[idx].selected = selected;
        }
    }
    Notify();
}

void DriverBackupEngine::SetAllInstalledSelected(bool selected) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& d : snap_.installedDrivers) d.selected = selected;
    }
    Notify();
}

void DriverBackupEngine::SetBackupSelected(size_t idx, bool selected) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idx < snap_.backupDrivers.size()) {
            snap_.backupDrivers[idx].selected = selected;
        }
    }
    Notify();
}

void DriverBackupEngine::SetAllBackupSelected(bool selected) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& d : snap_.backupDrivers) d.selected = selected;
    }
    Notify();
}

void DriverBackupEngine::StartScanInstalled() {
    if (IsBusy()) return;
    JoinWorkerIfDone(worker_);
    cancelFlag_.store(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.scanning = true;
        snap_.progress = 0.25f;
        snap_.statusText = L"Đang quét danh sách driver bên thứ 3...";
    }
    Notify();
    worker_ = std::thread([this]() { RunScanInstalledWorker(); });
}

void DriverBackupEngine::RunScanInstalledWorker() {
    // pnputil /export-driver requires Windows 10 1607 (build 14393+).
    if (compat::GetWindowsVersionQuick().build < 14393u) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.exporting = false;
            snap_.progress = 0.0f;
            snap_.statusText = L"Sao lưu driver chỉ hỗ trợ Windows 10 (1607) trở lên.";
            EmitToastLocked(L"Sao lưu gói driver (pnputil /export-driver) chỉ hỗ trợ từ Windows 10 1607 trở lên.", true);
        }
        Notify();
        return;
    }

    const std::wstring pnputil = GetSystem32Tool(L"pnputil.exe");
    const CommandResult res = RunHidden(pnputil, L"/enum-drivers", 30000);
    std::vector<InstalledDriverEntry> parsed;
    if (res.launched && res.exitCode == 0) {
        parsed = ParseEnumDriversOutput(res.stdoutText);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.scanning = false;
        snap_.progress = 1.0f;
        if (!res.launched || res.exitCode != 0) {
            snap_.statusText = L"Không đọc được danh sách driver (mã " + std::to_wstring(res.exitCode) + L").";
            EmitToastLocked(snap_.statusText, true);
        } else {
            snap_.installedDrivers = std::move(parsed);
            snap_.statusText = L"Tìm thấy " + std::to_wstring(snap_.installedDrivers.size()) + L" gói driver bên thứ 3.";
        }
    }
    Notify();
}

void DriverBackupEngine::StartExport(bool onlySelected, const std::wstring& destDir) {
    if (IsBusy()) return;
    if (!IsProcessAdmin()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            EmitToastLocked(L"Cần quyền Quản trị viên (Admin) để sao lưu driver.", true);
        }
        Notify();
        return;
    }

    std::vector<InstalledDriverEntry> targets;
    std::wstring outDir = destDir;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (outDir.empty()) {
            outDir = snap_.targetBackupDir.empty()
                ? BuildTimestampedBackupDir(GetDefaultBackupRoot())
                : snap_.targetBackupDir;
        }
        snap_.targetBackupDir = outDir;
        if (onlySelected) {
            for (const auto& d : snap_.installedDrivers) {
                if (d.selected) targets.push_back(d);
            }
            if (targets.empty()) {
                EmitToastLocked(L"Hãy chọn ít nhất 1 gói driver để sao lưu.", true);
                onlySelected = false;
            }
        } else {
            targets = snap_.installedDrivers;
        }
        snap_.exporting = true;
        snap_.progress = 0.05f;
        snap_.doneCount = 0;
        snap_.totalCount = onlySelected ? static_cast<int>(targets.size()) : (std::max)(1, static_cast<int>(targets.size()));
        snap_.statusText = onlySelected
            ? L"Đang sao lưu " + std::to_wstring(targets.size()) + L" gói driver đã chọn..."
            : L"Đang sao lưu toàn bộ driver bên thứ 3...";
    }
    cancelFlag_.store(false);
    JoinWorkerIfDone(worker_);
    Notify();
    worker_ = std::thread([this, targets = std::move(targets), onlySelected, outDir = std::move(outDir)]() {
        RunExportWorker(targets, !onlySelected, outDir);
    });
}

void DriverBackupEngine::RunExportWorker(std::vector<InstalledDriverEntry> targets, bool exportAll, std::wstring destDir) {
    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);
    if (ec) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.exporting = false;
            snap_.progress = 0.0f;
            snap_.statusText = L"Không tạo được thư mục sao lưu.";
            EmitToastLocked(L"Không tạo được thư mục sao lưu: " + destDir, true);
        }
        Notify();
        return;
    }

    // pnputil /export-driver requires Windows 10 1607 (build 14393+).
    if (compat::GetWindowsVersionQuick().build < 14393u) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.exporting = false;
            snap_.progress = 0.0f;
            snap_.statusText = L"Sao lưu driver chỉ hỗ trợ Windows 10 (1607) trở lên.";
            EmitToastLocked(L"Sao lưu gói driver (pnputil /export-driver) chỉ hỗ trợ từ Windows 10 1607 trở lên.", true);
        }
        Notify();
        return;
    }

    const std::wstring pnputil = GetSystem32Tool(L"pnputil.exe");
    int okCount = 0;
    int failCount = 0;
    bool cancelled = false;

    if (exportAll) {
        const CommandResult res = RunHidden(pnputil, L"/export-driver * " + QuoteArg(destDir), 180000);
        if (cancelFlag_.load()) {
            cancelled = true;
        } else if (res.launched && res.exitCode == 0) {
            okCount = static_cast<int>(targets.size());
        } else {
            failCount = 1;
        }
    } else {
        for (size_t i = 0; i < targets.size(); ++i) {
            if (cancelFlag_.load() || shuttingDown_.load()) {
                cancelled = true;
                break;
            }
            const auto& drv = targets[i];
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snap_.doneCount = static_cast<int>(i);
                snap_.progress = static_cast<float>(i) / static_cast<float>((std::max)(size_t(1), targets.size()));
                snap_.statusText = L"Đang xuất " + drv.publishedName + L" (" + drv.originalName + L")...";
            }
            Notify();

            const std::wstring args = L"/export-driver " + drv.publishedName + L" " + QuoteArg(destDir);
            const CommandResult res = RunHidden(pnputil, args, 60000);
            if (res.launched && res.exitCode == 0) ++okCount;
            else ++failCount;
        }
    }

    // Build backup_manifest.json atomically from actually exported *.inf files
    std::vector<BackupDriverEntry> exported;
    const std::filesystem::path rootPath(destDir);
    if (!cancelled) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 rootPath, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const std::wstring ext = ToLowerW(entry.path().extension().wstring());
            if (ext != L".inf") continue;

            BackupDriverEntry be{};
            be.infFullPath = entry.path().wstring();
            std::error_code relEc;
            be.infRelativePath = std::filesystem::relative(entry.path(), rootPath, relEc).wstring();
            if (relEc) be.infRelativePath = entry.path().filename().wstring();
            be.displayName = entry.path().filename().wstring();
            be.sizeBytes = ComputeDirSize(entry.path().parent_path());
            be.sha256 = ComputeFileSha256Hex(be.infFullPath);
            FillInfMetadataQuick(be.infFullPath, be);
            exported.push_back(std::move(be));
        }

        std::ostringstream json;
        json << "{\n";
        json << "  \"app\": \"Sora Utility\",\n";
        json << "  \"machine\": \"" << JsonEscape(WideToUtf8(GetComputerNameStr())) << "\",\n";
        json << "  \"osBuild\": \"" << JsonEscape(WideToUtf8(GetOsBuildStr())) << "\",\n";
        json << "  \"createdAt\": \"" << JsonEscape(WideToUtf8(GetTimestampStr(false))) << "\",\n";
        json << "  \"driverCount\": " << exported.size() << ",\n";
        json << "  \"drivers\": [\n";
        for (size_t i = 0; i < exported.size(); ++i) {
            const auto& d = exported[i];
            json << "    {\n";
            json << "      \"infRelativePath\": \"" << JsonEscape(WideToUtf8(d.infRelativePath)) << "\",\n";
            json << "      \"displayName\": \"" << JsonEscape(WideToUtf8(d.displayName)) << "\",\n";
            json << "      \"provider\": \"" << JsonEscape(WideToUtf8(d.providerName)) << "\",\n";
            json << "      \"class\": \"" << JsonEscape(WideToUtf8(d.className)) << "\",\n";
            json << "      \"version\": \"" << JsonEscape(WideToUtf8(d.version)) << "\",\n";
            json << "      \"sizeBytes\": " << d.sizeBytes << ",\n";
            json << "      \"sha256\": \"" << JsonEscape(d.sha256) << "\"\n";
            json << "    }" << (i + 1 < exported.size() ? "," : "") << "\n";
        }
        json << "  ]\n";
        json << "}\n";

        AtomicWriteUtf8File(destDir + L"\\backup_manifest.json", json.str());
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.exporting = false;
        snap_.progress = cancelled ? 0.0f : 1.0f;
        snap_.doneCount = okCount;
        if (cancelled) {
            snap_.statusText = L"Đã hủy sao lưu driver.";
            EmitToastLocked(L"Đã hủy sao lưu driver.", false);
        } else if (failCount > 0 && exported.empty()) {
            snap_.statusText = L"Sao lưu thất bại (" + std::to_wstring(failCount) + L" lỗi).";
            EmitToastLocked(snap_.statusText, true);
        } else {
            snap_.lastExportedDir = destDir;
            snap_.statusText = L"Đã sao lưu " + std::to_wstring(exported.size()) + L" gói driver vào thư mục đích.";
            EmitToastLocked(snap_.statusText, false);
        }
    }
    Notify();
}

void DriverBackupEngine::StartLoadBackupFolder(const std::wstring& folder) {
    if (IsBusy() || folder.empty()) return;
    JoinWorkerIfDone(worker_);
    cancelFlag_.store(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.loadingBackup = true;
        snap_.loadedRestoreDir = folder;
        snap_.manifestNote.clear();
        snap_.progress = 0.2f;
        snap_.statusText = L"Đang đọc gói sao lưu driver...";
    }
    Notify();
    worker_ = std::thread([this, folder]() { RunLoadBackupWorker(folder); });
}

void DriverBackupEngine::RunLoadBackupWorker(std::wstring folder) {
    std::vector<BackupDriverEntry> found;
    std::wstring note;

    const std::wstring manifestPath = folder + L"\\backup_manifest.json";
    auto manifestOpt = ReadUtf8FileSafe(manifestPath);
    if (manifestOpt && !manifestOpt->empty()) {
        const std::string& json = *manifestOpt;
        const std::string machine = ExtractJsonStringField(json, "machine");
        const std::string created = ExtractJsonStringField(json, "createdAt");
        if (!machine.empty() || !created.empty()) {
            note = L"Manifest: " + Utf8ToWide(machine) + (created.empty() ? L"" : L" • " + Utf8ToWide(created));
        }

        size_t pos = json.find("\"drivers\"");
        if (pos != std::string::npos) {
            pos = json.find('[', pos);
            while (pos != std::string::npos) {
                const size_t objStart = json.find('{', pos);
                if (objStart == std::string::npos) break;
                const size_t objEnd = json.find('}', objStart);
                if (objEnd == std::string::npos) break;
                const std::string obj = json.substr(objStart, objEnd - objStart + 1);
                const std::string rel = ExtractJsonStringField(obj, "infRelativePath");
                if (!rel.empty()) {
                    const std::wstring full = (std::filesystem::path(folder) / Utf8ToWide(rel)).wstring();
                    std::error_code ec;
                    if (std::filesystem::exists(full, ec)) {
                        BackupDriverEntry be{};
                        be.infRelativePath = Utf8ToWide(rel);
                        be.infFullPath = full;
                        be.displayName = Utf8ToWide(ExtractJsonStringField(obj, "displayName"));
                        if (be.displayName.empty()) be.displayName = std::filesystem::path(full).filename().wstring();
                        be.providerName = Utf8ToWide(ExtractJsonStringField(obj, "provider"));
                        be.className = Utf8ToWide(ExtractJsonStringField(obj, "class"));
                        be.version = Utf8ToWide(ExtractJsonStringField(obj, "version"));
                        be.sizeBytes = ExtractJsonUint64Field(obj, "sizeBytes");
                        be.sha256 = ExtractJsonStringField(obj, "sha256");
                        be.selected = true;
                        found.push_back(std::move(be));
                    }
                }
                pos = objEnd + 1;
            }
        }
    }

    // Fallback recursive scan if manifest absent or yielded 0 files
    if (found.empty()) {
        std::error_code ec;
        const std::filesystem::path rootPath(folder);
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 rootPath, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (cancelFlag_.load() || ec) break;
            if (!entry.is_regular_file(ec)) continue;
            if (ToLowerW(entry.path().extension().wstring()) != L".inf") continue;

            BackupDriverEntry be{};
            be.infFullPath = entry.path().wstring();
            std::error_code relEc;
            be.infRelativePath = std::filesystem::relative(entry.path(), rootPath, relEc).wstring();
            if (relEc) be.infRelativePath = entry.path().filename().wstring();
            be.displayName = entry.path().filename().wstring();
            be.sizeBytes = entry.file_size(ec);
            FillInfMetadataQuick(be.infFullPath, be);
            be.selected = true;
            found.push_back(std::move(be));
        }
        note = L"Quét trực tiếp tệp .inf (không có manifest)";
    }

    std::sort(found.begin(), found.end(), [](const BackupDriverEntry& a, const BackupDriverEntry& b) {
        if (a.className != b.className) return a.className < b.className;
        return a.displayName < b.displayName;
    });

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.loadingBackup = false;
        snap_.progress = 1.0f;
        snap_.backupDrivers = std::move(found);
        snap_.manifestNote = note;
        snap_.statusText = L"Đã nạp " + std::to_wstring(snap_.backupDrivers.size()) + L" gói driver từ thư mục sao lưu.";
    }
    Notify();
}

void DriverBackupEngine::StartApplySelectedBackupDrivers() {
    if (IsBusy()) return;
    if (!IsProcessAdmin()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            EmitToastLocked(L"Cần quyền Quản trị viên (Admin) để áp dụng driver.", true);
        }
        Notify();
        return;
    }

    std::vector<size_t> selectedIndices;
    std::vector<BackupDriverEntry> entriesCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (size_t i = 0; i < snap_.backupDrivers.size(); ++i) {
            if (snap_.backupDrivers[i].selected) selectedIndices.push_back(i);
        }
        if (selectedIndices.empty()) {
            EmitToastLocked(L"Hãy chọn ít nhất 1 gói driver để áp dụng.", true);
            return;
        }
        entriesCopy = snap_.backupDrivers;
        snap_.applying = true;
        snap_.doneCount = 0;
        snap_.totalCount = static_cast<int>(selectedIndices.size());
        snap_.progress = 0.0f;
        snap_.statusText = L"Đang áp dụng " + std::to_wstring(selectedIndices.size()) + L" gói driver...";
    }
    cancelFlag_.store(false);
    JoinWorkerIfDone(worker_);
    Notify();
    worker_ = std::thread([this, selectedIndices = std::move(selectedIndices), entriesCopy = std::move(entriesCopy)]() {
        RunApplyBackupWorker(selectedIndices, entriesCopy);
    });
}

void DriverBackupEngine::RunApplyBackupWorker(std::vector<size_t> selectedIndices,
                                              std::vector<BackupDriverEntry> entries) {
    // pnputil /export-driver requires Windows 10 1607 (build 14393+).
    if (compat::GetWindowsVersionQuick().build < 14393u) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.exporting = false;
            snap_.progress = 0.0f;
            snap_.statusText = L"Sao lưu driver chỉ hỗ trợ Windows 10 (1607) trở lên.";
            EmitToastLocked(L"Sao lưu gói driver (pnputil /export-driver) chỉ hỗ trợ từ Windows 10 1607 trở lên.", true);
        }
        Notify();
        return;
    }

    const std::wstring pnputil = GetSystem32Tool(L"pnputil.exe");
    int okCount = 0, rebootCount = 0, failCount = 0;
    bool cancelled = false;

    for (size_t k = 0; k < selectedIndices.size(); ++k) {
        if (cancelFlag_.load() || shuttingDown_.load()) {
            cancelled = true;
            break;
        }
        const size_t idx = selectedIndices[k];
        const auto& drv = entries[idx];
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (idx < snap_.backupDrivers.size()) {
                snap_.backupDrivers[idx].status = DriverApplyStatus::Applying;
                snap_.backupDrivers[idx].statusText = L"Đang cài...";
            }
            snap_.doneCount = static_cast<int>(k);
            snap_.progress = static_cast<float>(k) / static_cast<float>((std::max)(size_t(1), selectedIndices.size()));
            snap_.statusText = L"Đang áp dụng " + drv.displayName + L"...";
        }
        Notify();

        // NO /force — safe pnputil install that preserves newer drivers
        const std::wstring args = L"/add-driver " + QuoteArg(drv.infFullPath) + L" /install";
        const CommandResult res = RunHidden(pnputil, args, 120000);

        DriverApplyStatus st = DriverApplyStatus::Failed;
        std::wstring stText;
        if (res.launched && res.exitCode == 0) {
            st = DriverApplyStatus::Success;
            stText = L"Thành công";
            ++okCount;
        } else if (res.launched && res.exitCode == 3010) {
            st = DriverApplyStatus::RebootRequired;
            stText = L"Cần khởi động lại";
            ++rebootCount;
        } else if (res.launched && res.exitCode == 259) {
            st = DriverApplyStatus::AlreadyNewer;
            stText = L"Đã có bản mới hơn";
            ++okCount;
        } else {
            st = DriverApplyStatus::Failed;
            stText = L"Lỗi (" + std::to_wstring(res.exitCode) + L")";
            ++failCount;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (idx < snap_.backupDrivers.size()) {
                snap_.backupDrivers[idx].status = st;
                snap_.backupDrivers[idx].statusText = stText;
                snap_.backupDrivers[idx].exitCode = res.exitCode;
            }
        }
        Notify();
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.applying = false;
        snap_.progress = cancelled ? snap_.progress : 1.0f;
        if (cancelled) {
            snap_.statusText = L"Đã hủy áp dụng driver.";
            EmitToastLocked(L"Đã hủy áp dụng driver.", false);
        } else {
            std::wstring summary = L"Xong: " + std::to_wstring(okCount) + L" thành công";
            if (rebootCount > 0) summary += L", " + std::to_wstring(rebootCount) + L" cần khởi động lại";
            if (failCount > 0) summary += L", " + std::to_wstring(failCount) + L" lỗi";
            snap_.statusText = summary;
            EmitToastLocked(summary, failCount > 0 && okCount == 0 && rebootCount == 0);
        }
    }
    Notify();
}

void DriverBackupEngine::Shutdown() noexcept {
    shuttingDown_.store(true);
    cancelFlag_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
}

} // namespace volt
