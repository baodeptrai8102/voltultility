#include "engine/DuplicateFinderEngine.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <unordered_map>

#include "core/Win32Guards.h"

#pragma comment(lib, "bcrypt.lib")

namespace volt {
namespace {

constexpr size_t kHeadHashBytes = 65536u; // 64 KB
constexpr size_t kFullHashChunk = 262144u; // 256 KB

std::wstring ToLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

std::wstring FormatFileTimeW(const FILETIME& ft) {
    FILETIME localFt{};
    SYSTEMTIME st{};
    if (::FileTimeToLocalFileTime(&ft, &localFt) && ::FileTimeToSystemTime(&localFt, &st)) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"%02u/%02u/%04u %02u:%02u", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
        return buf;
    }
    return L"-";
}

uint64_t FileTimeToU64(const FILETIME& ft) noexcept {
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return ui.QuadPart;
}

std::string ComputeSha256(const std::wstring& path,
                          bool headOnly,
                          const std::atomic<bool>& cancelFlag) {
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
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

    std::vector<UCHAR> buf(headOnly ? kHeadHashBytes : kFullHashChunk);
    size_t totalRead = 0;
    bool ok = true;
    while (!cancelFlag.load()) {
        const DWORD toRead = static_cast<DWORD>(headOnly ? (std::min)(buf.size(), kHeadHashBytes - totalRead) : buf.size());
        if (toRead == 0) break;
        DWORD bytesRead = 0;
        if (!::ReadFile(hFile.Get(), buf.data(), toRead, &bytesRead, nullptr)) {
            ok = false;
            break;
        }
        if (bytesRead == 0) break;
        if (::BCryptHashData(hHash, buf.data(), bytesRead, 0) != 0) {
            ok = false;
            break;
        }
        totalRead += bytesRead;
        if (headOnly && totalRead >= kHeadHashBytes) break;
    }

    UCHAR digest[32]{};
    if (ok && !cancelFlag.load()) {
        if (::BCryptFinishHash(hHash, digest, sizeof(digest), 0) != 0) ok = false;
    } else {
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

bool ContainsPathSegment(const std::wstring& lowerPath, const wchar_t* seg) noexcept {
    // seg like L"\\windows\\"
    return lowerPath.find(seg) != std::wstring::npos;
}

} // namespace

DuplicateFinderEngine& DuplicateFinderEngine::Instance() noexcept {
    static DuplicateFinderEngine inst;
    return inst;
}

DuplicateFinderEngine::DuplicateFinderEngine() {
    auto drives = GetAvailableDrives();
    if (!drives.empty()) {
        snap_.scanRoot = drives.front();
    } else {
        snap_.scanRoot = L"C:\\";
    }
}

DuplicateFinderEngine::~DuplicateFinderEngine() {
    Shutdown();
}

void DuplicateFinderEngine::SetOnStateChanged(std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onStateChanged_ = std::move(cb);
}

void DuplicateFinderEngine::Notify() {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = onStateChanged_;
    }
    if (cb && !shuttingDown_.load()) {
        cb();
    }
}

void DuplicateFinderEngine::JoinWorkerIfDone() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void DuplicateFinderEngine::EmitToastLocked(const std::wstring& msg, bool isError) {
    snap_.toastSeq += 1;
    snap_.toastMessage = msg;
    snap_.toastIsError = isError;
}

std::vector<std::wstring> DuplicateFinderEngine::GetAvailableDrives() {
    std::vector<std::wstring> out;
    wchar_t buf[512]{};
    const DWORD len = ::GetLogicalDriveStringsW(511, buf);
    if (len == 0) return out;
    for (const wchar_t* p = buf; *p; p += std::wcslen(p) + 1) {
        const UINT dt = ::GetDriveTypeW(p);
        if (dt == DRIVE_FIXED || dt == DRIVE_REMOVABLE) {
            out.push_back(p);
        }
    }
    return out;
}

bool DuplicateFinderEngine::IsPathProtected(const std::wstring& fullPath) noexcept {
    if (fullPath.size() < 3) return true;
    std::wstring lo = ToLowerW(fullPath);
    std::replace(lo.begin(), lo.end(), L'/', L'\\');
    if (lo.back() != L'\\' && lo.size() == 3) {
        // drive root OK as root check
    }
    // Check with trailing slash for folder comparisons
    const std::wstring loSlash = lo + L"\\";

    static const wchar_t* const kBlockedSegments[] = {
        L"\\windows\\",
        L"\\program files\\",
        L"\\program files (x86)\\",
        L"\\programdata\\",
        L"\\system volume information\\",
        L"\\$recycle.bin\\",
        L"\\recovery\\",
        L"\\boot\\",
        L"\\perflogs\\"
    };
    for (const wchar_t* seg : kBlockedSegments) {
        if (ContainsPathSegment(loSlash, seg)) {
            return true;
        }
    }

    // Never touch kernel driver .sys files
    if (lo.size() >= 4 && lo.rfind(L".sys") == lo.size() - 4) {
        return true;
    }

    // Check critical file attributes
    const DWORD attrs = ::GetFileAttributesW(fullPath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        if (attrs & FILE_ATTRIBUTE_SYSTEM) return true;
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) return true;
        if (attrs & FILE_ATTRIBUTE_OFFLINE) return true;
    }
    return false;
}

std::wstring DuplicateFinderEngine::FormatBytes(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= (1ull << 30)) {
        std::swprintf(buf, 64, L"%.2f GB", static_cast<double>(bytes) / static_cast<double>(1ull << 30));
    } else if (bytes >= (1ull << 20)) {
        std::swprintf(buf, 64, L"%.1f MB", static_cast<double>(bytes) / static_cast<double>(1ull << 20));
    } else if (bytes >= 1024ull) {
        std::swprintf(buf, 64, L"%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::swprintf(buf, 64, L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

void DuplicateFinderEngine::SetScanRoot(const std::wstring& root) {
    if (root.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    snap_.scanRoot = root;
}

void DuplicateFinderEngine::SetMinSizeBytes(uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    snap_.minSizeBytes = bytes;
}

void DuplicateFinderEngine::SetLargeThresholdBytes(uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    snap_.largeThresholdBytes = bytes;
}

void DuplicateFinderEngine::SetMode(DuplicateScanMode mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    snap_.mode = mode;
}

bool DuplicateFinderEngine::IsBusy() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_.scanning || snap_.deleting;
}

DuplicateFinderSnapshot DuplicateFinderEngine::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snap_;
}

void DuplicateFinderEngine::CancelActive() noexcept {
    cancelFlag_.store(true);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (snap_.scanning || snap_.deleting) {
            snap_.statusText = L"Đang hủy quét...";
        }
    }
    Notify();
}

void DuplicateFinderEngine::ToggleDuplicateFile(size_t clusterIdx, size_t fileIdx) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (clusterIdx < snap_.clusters.size() && fileIdx < snap_.clusters[clusterIdx].files.size()) {
            auto& f = snap_.clusters[clusterIdx].files[fileIdx];
            f.selected = !f.selected;
        }
    }
    Notify();
}

void DuplicateFinderEngine::ToggleLargeFile(size_t idx) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idx < snap_.largeFiles.size()) {
            snap_.largeFiles[idx].selected = !snap_.largeFiles[idx].selected;
        }
    }
    Notify();
}

void DuplicateFinderEngine::SelectSafeDuplicates() {
    size_t selected = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& cluster : snap_.clusters) {
            if (cluster.files.size() < 2) continue;
            // Keep 1 original: oldest modified time, tie-break shortest path
            size_t keepIdx = 0;
            for (size_t i = 1; i < cluster.files.size(); ++i) {
                const auto& a = cluster.files[i];
                const auto& b = cluster.files[keepIdx];
                if (a.modifiedRaw < b.modifiedRaw ||
                    (a.modifiedRaw == b.modifiedRaw && a.path.size() < b.path.size())) {
                    keepIdx = i;
                }
            }
            for (size_t i = 0; i < cluster.files.size(); ++i) {
                cluster.files[i].selected = (i != keepIdx);
                if (i != keepIdx) ++selected;
            }
        }
        EmitToastLocked(L"Đã chọn " + std::to_wstring(selected) + L" bản trùng (giữ 1 bản gốc mỗi cụm).", false);
    }
    Notify();
}

void DuplicateFinderEngine::ClearAllSelections() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& c : snap_.clusters) {
            for (auto& f : c.files) f.selected = false;
        }
        for (auto& f : snap_.largeFiles) f.selected = false;
    }
    Notify();
}

void DuplicateFinderEngine::StartScan(DuplicateScanMode mode, const std::wstring& root, uint64_t thresholdBytes) {
    if (IsBusy() || root.empty()) return;
    JoinWorkerIfDone();
    cancelFlag_.store(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.scanning = true;
        snap_.mode = mode;
        snap_.scanRoot = root;
        if (mode == DuplicateScanMode::Duplicates) {
            snap_.minSizeBytes = thresholdBytes;
            snap_.clusters.clear();
            snap_.totalReclaimableBytes = 0;
        } else {
            snap_.largeThresholdBytes = thresholdBytes;
            snap_.largeFiles.clear();
        }
        snap_.scannedFiles = 0;
        snap_.skippedProtected = 0;
        snap_.progress = 0.05f;
        snap_.phaseText = (mode == DuplicateScanMode::Duplicates)
            ? L"Bước 1/3: Gom nhóm theo kích thước..."
            : L"Đang quét tệp dung lượng lớn...";
        snap_.statusText = L"Đang duyệt thư mục: " + root;
    }
    Notify();
    if (mode == DuplicateScanMode::Duplicates) {
        worker_ = std::thread([this, root, thresholdBytes]() { RunDuplicateScanWorker(root, thresholdBytes); });
    } else {
        worker_ = std::thread([this, root, thresholdBytes]() { RunLargeFileScanWorker(root, thresholdBytes); });
    }
}

void DuplicateFinderEngine::RunDuplicateScanWorker(std::wstring root, uint64_t minSizeBytes) {
    std::unordered_map<uint64_t, std::vector<DuplicateFileItem>> bySize;
    uint64_t scanned = 0;
    uint64_t skipped = 0;

    std::error_code ec;
    const std::filesystem::path rootPath(root);
    auto opts = std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it(rootPath, opts, ec);
    std::filesystem::recursive_directory_iterator end;

    while (!ec && it != end) {
        if (cancelFlag_.load() || shuttingDown_.load()) break;
        const std::wstring curPath = it->path().wstring();

        if (IsPathProtected(curPath)) {
            ++skipped;
            if (it->is_directory(ec)) {
                it.disable_recursion_pending();
            }
            it.increment(ec);
            continue;
        }

        if (it->is_regular_file(ec)) {
            const uint64_t fsize = it->file_size(ec);
            if (!ec && fsize >= minSizeBytes) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                DuplicateFileItem item{};
                item.path = curPath;
                item.fileName = it->path().filename().wstring();
                item.dirPath = it->path().parent_path().wstring();
                item.sizeBytes = fsize;
                if (::GetFileAttributesExW(curPath.c_str(), GetFileExInfoStandard, &fad)) {
                    item.modifiedRaw = FileTimeToU64(fad.ftLastWriteTime);
                    item.modifiedText = FormatFileTimeW(fad.ftLastWriteTime);
                }
                bySize[fsize].push_back(std::move(item));
            }
            ++scanned;
            if ((scanned % 256u) == 0u) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    snap_.scannedFiles = scanned;
                    snap_.skippedProtected = skipped;
                    snap_.progress = 0.25f;
                    snap_.statusText = L"Đã duyệt " + std::to_wstring(scanned) + L" tệp...";
                }
                Notify();
            }
        }
        it.increment(ec);
    }

    // Step 2: 64 KB head SHA-256 for size collisions
    std::vector<DuplicateFileItem> headCandidates;
    for (auto& kv : bySize) {
        if (kv.second.size() >= 2) {
            for (auto& f : kv.second) headCandidates.push_back(std::move(f));
        }
    }
    bySize.clear();

    std::unordered_map<std::string, std::vector<DuplicateFileItem>> byHead;
    if (!cancelFlag_.load() && !headCandidates.empty()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.phaseText = L"Bước 2/3: Băm nhanh 64 KB đầu...";
            snap_.progress = 0.40f;
        }
        Notify();

        for (size_t i = 0; i < headCandidates.size(); ++i) {
            if (cancelFlag_.load() || shuttingDown_.load()) break;
            auto& f = headCandidates[i];
            const std::string h = ComputeSha256(f.path, true, cancelFlag_);
            if (!h.empty()) {
                const std::string key = std::to_string(f.sizeBytes) + ":" + h;
                byHead[key].push_back(std::move(f));
            }
            if ((i % 16u) == 0u) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    snap_.progress = 0.40f + 0.25f * static_cast<float>(i + 1) / static_cast<float>(headCandidates.size());
                }
                Notify();
            }
        }
    }

    // Step 3: Full-file SHA-256 for head collisions
    std::vector<DuplicateFileItem> fullCandidates;
    for (auto& kv : byHead) {
        if (kv.second.size() >= 2) {
            for (auto& f : kv.second) fullCandidates.push_back(std::move(f));
        }
    }
    byHead.clear();

    std::unordered_map<std::string, DuplicateCluster> byFull;
    if (!cancelFlag_.load() && !fullCandidates.empty()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snap_.phaseText = L"Bước 3/3: Kiểm chứng SHA-256 toàn bộ tệp...";
            snap_.progress = 0.68f;
        }
        Notify();

        for (size_t i = 0; i < fullCandidates.size(); ++i) {
            if (cancelFlag_.load() || shuttingDown_.load()) break;
            auto& f = fullCandidates[i];
            const std::string h = ComputeSha256(f.path, false, cancelFlag_);
            if (!h.empty()) {
                auto& cluster = byFull[h];
                if (cluster.sha256.empty()) {
                    cluster.sha256 = h;
                    cluster.fileSize = f.sizeBytes;
                }
                cluster.files.push_back(std::move(f));
            }
            if ((i % 4u) == 0u) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    snap_.progress = 0.68f + 0.30f * static_cast<float>(i + 1) / static_cast<float>(fullCandidates.size());
                }
                Notify();
            }
        }
    }

    std::vector<DuplicateCluster> clusters;
    uint64_t reclaimable = 0;
    for (auto& kv : byFull) {
        if (kv.second.files.size() >= 2) {
            reclaimable += kv.second.fileSize * static_cast<uint64_t>(kv.second.files.size() - 1);
            clusters.push_back(std::move(kv.second));
        }
    }
    std::sort(clusters.begin(), clusters.end(), [](const DuplicateCluster& a, const DuplicateCluster& b) {
        const uint64_t saveA = a.fileSize * static_cast<uint64_t>(a.files.size() - 1);
        const uint64_t saveB = b.fileSize * static_cast<uint64_t>(b.files.size() - 1);
        return saveA > saveB;
    });

    const bool cancelled = cancelFlag_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.scanning = false;
        snap_.scannedFiles = scanned;
        snap_.skippedProtected = skipped;
        snap_.progress = cancelled ? snap_.progress : 1.0f;
        snap_.clusters = std::move(clusters);
        snap_.totalReclaimableBytes = reclaimable;
        snap_.phaseText = cancelled ? L"Đã hủy quét" : L"Hoàn tất quét";
        if (cancelled) {
            snap_.statusText = L"Đã hủy quét tệp trùng.";
        } else if (snap_.clusters.empty()) {
            snap_.statusText = L"Không tìm thấy tệp trùng lặp (đã duyệt " + std::to_wstring(scanned) + L" tệp).";
        } else {
            snap_.statusText = L"Tìm thấy " + std::to_wstring(snap_.clusters.size()) +
                               L" cụm trùng • có thể giải phóng " + FormatBytes(reclaimable) + L".";
        }
    }
    Notify();
}

void DuplicateFinderEngine::RunLargeFileScanWorker(std::wstring root, uint64_t thresholdBytes) {
    std::vector<LargeFileItem> results;
    uint64_t scanned = 0;
    uint64_t skipped = 0;

    std::error_code ec;
    const std::filesystem::path rootPath(root);
    auto opts = std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it(rootPath, opts, ec);
    std::filesystem::recursive_directory_iterator end;

    while (!ec && it != end) {
        if (cancelFlag_.load() || shuttingDown_.load()) break;
        const std::wstring curPath = it->path().wstring();

        if (IsPathProtected(curPath)) {
            ++skipped;
            if (it->is_directory(ec)) {
                it.disable_recursion_pending();
            }
            it.increment(ec);
            continue;
        }

        if (it->is_regular_file(ec)) {
            const uint64_t fsize = it->file_size(ec);
            if (!ec && fsize >= thresholdBytes) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                LargeFileItem item{};
                item.path = curPath;
                item.fileName = it->path().filename().wstring();
                item.dirPath = it->path().parent_path().wstring();
                item.sizeBytes = fsize;
                if (::GetFileAttributesExW(curPath.c_str(), GetFileExInfoStandard, &fad)) {
                    item.modifiedRaw = FileTimeToU64(fad.ftLastWriteTime);
                    item.modifiedText = FormatFileTimeW(fad.ftLastWriteTime);
                }
                results.push_back(std::move(item));
            }
            ++scanned;
            if ((scanned % 256u) == 0u) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    snap_.scannedFiles = scanned;
                    snap_.skippedProtected = skipped;
                    snap_.progress = 0.5f;
                    snap_.statusText = L"Đã duyệt " + std::to_wstring(scanned) + L" tệp...";
                }
                Notify();
            }
        }
        it.increment(ec);
    }

    std::sort(results.begin(), results.end(), [](const LargeFileItem& a, const LargeFileItem& b) {
        return a.sizeBytes > b.sizeBytes;
    });

    const bool cancelled = cancelFlag_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.scanning = false;
        snap_.scannedFiles = scanned;
        snap_.skippedProtected = skipped;
        snap_.progress = cancelled ? snap_.progress : 1.0f;
        snap_.largeFiles = std::move(results);
        snap_.phaseText = cancelled ? L"Đã hủy quét" : L"Hoàn tất quét";
        snap_.statusText = cancelled
            ? L"Đã hủy quét tệp dung lượng lớn."
            : L"Tìm thấy " + std::to_wstring(snap_.largeFiles.size()) + L" tệp >= " + FormatBytes(thresholdBytes) + L".";
    }
    Notify();
}

void DuplicateFinderEngine::DeleteSelectedToRecycleBin() {
    if (IsBusy()) return;
    bool emptySelection = false;
    std::vector<std::wstring> paths;
    DuplicateScanMode mode = DuplicateScanMode::Duplicates;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        mode = snap_.mode;
        if (mode == DuplicateScanMode::Duplicates) {
            for (const auto& c : snap_.clusters) {
                for (const auto& f : c.files) {
                    if (f.selected && !IsPathProtected(f.path)) {
                        paths.push_back(f.path);
                    }
                }
            }
        } else {
            for (const auto& f : snap_.largeFiles) {
                if (f.selected && !IsPathProtected(f.path)) {
                    paths.push_back(f.path);
                }
            }
        }
        if (paths.empty()) {
            EmitToastLocked(L"Chưa chọn tệp hợp lệ nào để xóa.", true);
            emptySelection = true;
        } else {
            snap_.deleting = true;
            snap_.statusText = L"Đang chuyển " + std::to_wstring(paths.size()) + L" tệp vào Thùng rác...";
        }
    }
    if (emptySelection) { Notify(); return; }
    JoinWorkerIfDone();
    Notify();
    worker_ = std::thread([this, paths = std::move(paths), mode]() { RunDeleteWorker(paths, mode); });
}

void DuplicateFinderEngine::RunDeleteWorker(std::vector<std::wstring> paths, DuplicateScanMode mode) {
    int deletedCount = 0;
    int failCount = 0;
    std::vector<std::wstring> deletedSet;

    for (const auto& p : paths) {
        if (IsPathProtected(p)) {
            ++failCount;
            continue;
        }
        std::wstring fromDoubleNull = p;
        fromDoubleNull.push_back(L'\0');
        fromDoubleNull.push_back(L'\0');

        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = fromDoubleNull.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;

        const int rc = ::SHFileOperationW(&op);
        if (rc == 0 && !op.fAnyOperationsAborted) {
            ++deletedCount;
            deletedSet.push_back(p);
        } else {
            ++failCount;
        }
    }

    auto wasDeleted = [&](const std::wstring& p) {
        return std::find(deletedSet.begin(), deletedSet.end(), p) != deletedSet.end();
    };

    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_.deleting = false;
        if (mode == DuplicateScanMode::Duplicates) {
            uint64_t reclaimable = 0;
            for (auto& c : snap_.clusters) {
                c.files.erase(
                    std::remove_if(c.files.begin(), c.files.end(), [&](const DuplicateFileItem& f) {
                        return wasDeleted(f.path);
                    }),
                    c.files.end());
            }
            snap_.clusters.erase(
                std::remove_if(snap_.clusters.begin(), snap_.clusters.end(), [](const DuplicateCluster& c) {
                    return c.files.size() < 2;
                }),
                snap_.clusters.end());
            for (const auto& c : snap_.clusters) {
                reclaimable += c.fileSize * static_cast<uint64_t>(c.files.size() - 1);
            }
            snap_.totalReclaimableBytes = reclaimable;
        } else {
            snap_.largeFiles.erase(
                std::remove_if(snap_.largeFiles.begin(), snap_.largeFiles.end(), [&](const LargeFileItem& f) {
                    return wasDeleted(f.path);
                }),
                snap_.largeFiles.end());
        }

        std::wstring msg = L"Đã chuyển " + std::to_wstring(deletedCount) + L" tệp vào Thùng rác";
        if (failCount > 0) msg += L" (" + std::to_wstring(failCount) + L" tệp bỏ qua/đang bị khóa)";
        msg += L".";
        snap_.statusText = msg;
        EmitToastLocked(msg, deletedCount == 0 && failCount > 0);
    }
    Notify();
}

void DuplicateFinderEngine::Shutdown() noexcept {
    shuttingDown_.store(true);
    cancelFlag_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
}

} // namespace volt
