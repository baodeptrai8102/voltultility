#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/PartitionEngine.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"

#include <windows.h>
#include <shellapi.h>
#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace volt {
namespace {

constexpr uint32_t kMaxPhysicalDrives = 16;
constexpr DWORD kDiskpartTimeoutMs = 120000;
constexpr DWORD kTrimTimeoutMs = 120000;
constexpr DWORD kHddOptimizeTimeoutMs = 180000;
constexpr DWORD kChkdskTimeoutMs = 180000;
constexpr int kMaxTempCleanDepth = 8;

std::atomic<bool> sPartitionCancelRequested{false};

bool IsPartitionCancelRequested() noexcept {
    return sPartitionCancelRequested.load(std::memory_order_acquire);
}

// Standard GPT Partition Type GUIDs (UEFI / Microsoft specification)
constexpr GUID kGuidGptEfiSystem = {
    0xc12a7328U, 0xf81fU, 0x11d2U,
    {0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b}
};

constexpr GUID kGuidGptMsftReserved = {
    0xe3c9e316U, 0x0b5cU, 0x4db8U,
    {0x81, 0x7d, 0xf9, 0x2d, 0xf0, 0x02, 0x15, 0xae}
};

constexpr GUID kGuidGptMsftRecovery = {
    0xde94bba4U, 0x06d1U, 0x4d40U,
    {0xa1, 0x6a, 0xbf, 0xd5, 0x01, 0x79, 0xd6, 0xac}
};

constexpr GUID kGuidGptBasicData = {
    0xebd0a0a2U, 0xb9e5U, 0x4433U,
    {0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7}
};

constexpr GUID kGuidGptLdmMetadata = {
    0x5808c8aaU, 0x7e8fU, 0x42e0U,
    {0x85, 0xd2, 0xe1, 0xe9, 0x04, 0x34, 0xcf, 0xb3}
};

constexpr GUID kGuidGptLdmData = {
    0xaf9b60a0U, 0x1431U, 0x4f62U,
    {0xbc, 0x68, 0x33, 0x11, 0x71, 0x4a, 0x69, 0xad}
};

constexpr GUID kGuidGptStorageSpaces = {
    0xe75caf8fU, 0xf680U, 0x4ceeU,
    {0xaf, 0xa3, 0xb0, 0x01, 0xe5, 0x6e, 0xfc, 0x2d}
};

// ============================================================================
// RAII Guards (Zero Handle / Temp File / ErrorMode Leaks; HANDLE uses volt::ScopedHandle)
// ============================================================================

class ScopedLocalMem {
public:
    ScopedLocalMem() noexcept = default;
    explicit ScopedLocalMem(HLOCAL m) noexcept : mem_(m) {}
    ~ScopedLocalMem() noexcept { Reset(); }

    ScopedLocalMem(const ScopedLocalMem&) = delete;
    ScopedLocalMem& operator=(const ScopedLocalMem&) = delete;

    void Reset(HLOCAL m = nullptr) noexcept {
        if (mem_ != nullptr) {
            ::LocalFree(mem_);
        }
        mem_ = m;
    }

private:
    HLOCAL mem_ = nullptr;
};

class ScopedVolumeFindHandle {
public:
    ScopedVolumeFindHandle() noexcept = default;
    explicit ScopedVolumeFindHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedVolumeFindHandle() noexcept { Reset(); }

    ScopedVolumeFindHandle(const ScopedVolumeFindHandle&) = delete;
    ScopedVolumeFindHandle& operator=(const ScopedVolumeFindHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::FindVolumeClose(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }
    explicit operator bool() const noexcept { return Valid(); }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedFindFileHandle {
public:
    ScopedFindFileHandle() noexcept = default;
    explicit ScopedFindFileHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedFindFileHandle() noexcept { Reset(); }

    ScopedFindFileHandle(const ScopedFindFileHandle&) = delete;
    ScopedFindFileHandle& operator=(const ScopedFindFileHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::FindClose(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }
    explicit operator bool() const noexcept { return Valid(); }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedThreadErrorMode {
public:
    explicit ScopedThreadErrorMode(DWORD newMode) noexcept {
        active_ = (::SetThreadErrorMode(newMode, &oldMode_) != FALSE);
    }
    ~ScopedThreadErrorMode() noexcept {
        if (active_) {
            DWORD ignored = 0;
            ::SetThreadErrorMode(oldMode_, &ignored);
        }
    }

    ScopedThreadErrorMode(const ScopedThreadErrorMode&) = delete;
    ScopedThreadErrorMode& operator=(const ScopedThreadErrorMode&) = delete;

private:
    DWORD oldMode_ = 0;
    bool active_ = false;
};

class ScopedTempFile {
public:
    explicit ScopedTempFile(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempFile() noexcept {
        if (!path_.empty()) {
            ::DeleteFileW(path_.c_str());
        }
    }

    ScopedTempFile(const ScopedTempFile&) = delete;
    ScopedTempFile& operator=(const ScopedTempFile&) = delete;

    const std::wstring& Path() const noexcept { return path_; }

private:
    std::wstring path_;
};

// ============================================================================
// String / GUID / Win32 Helpers
// ============================================================================

bool GuidEquals(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

bool IsZeroGuid(const GUID& g) noexcept {
    static constexpr GUID kZero{};
    return GuidEquals(g, kZero);
}

bool IsMbrContainerType(BYTE t) noexcept {
    return (t == PARTITION_EXTENDED || t == PARTITION_XINT13_EXTENDED);
}

wchar_t NormalizeDriveLetter(wchar_t ch) noexcept {
    if (ch >= L'a' && ch <= L'z') {
        return static_cast<wchar_t>(ch - L'a' + L'A');
    }
    if (ch >= L'A' && ch <= L'Z') {
        return ch;
    }
    return 0;
}

bool IsNtfsFileSystem(const std::wstring& fs) noexcept {
    return !fs.empty() && ::_wcsicmp(fs.c_str(), L"NTFS") == 0;
}

wchar_t DetectOsDriveLetter() {
    wchar_t winDir[MAX_PATH] = {};
    const UINT len = ::GetWindowsDirectoryW(winDir, ARRAYSIZE(winDir));
    if (len >= 2 && winDir[1] == L':') {
        const wchar_t letter = NormalizeDriveLetter(winDir[0]);
        if (letter != 0) {
            return letter;
        }
    }
    return L'C';
}

std::wstring TrimCollapseAsciiToWide(const char* raw, size_t maxBytes) {
    if (raw == nullptr || maxBytes == 0) {
        return {};
    }

    std::string cleaned;
    cleaned.reserve(64);
    bool lastWasSpace = true;

    for (size_t i = 0; i < maxBytes; ++i) {
        const unsigned char ch = static_cast<unsigned char>(raw[i]);
        if (ch == 0) {
            break;
        }
        if (ch < 0x20 || ch == 0x7F) {
            continue;
        }
        if (ch == ' ' || ch == '\t') {
            if (!lastWasSpace) {
                cleaned.push_back(' ');
                lastWasSpace = true;
            }
        } else {
            cleaned.push_back(static_cast<char>(ch));
            lastWasSpace = false;
        }
    }

    while (!cleaned.empty() && cleaned.back() == ' ') {
        cleaned.pop_back();
    }

    return Utf8ToWide(cleaned);
}

std::wstring TrimWide(std::wstring_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::iswspace(static_cast<wint_t>(sv[start])) != 0) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::iswspace(static_cast<wint_t>(sv[end - 1])) != 0) {
        --end;
    }
    return std::wstring(sv.substr(start, end - start));
}

bool StartsWithCaseInsensitive(const std::wstring& text, const std::wstring& prefix) {
    if (prefix.empty() || text.size() < prefix.size()) {
        return false;
    }
    return ::_wcsnicmp(text.c_str(), prefix.c_str(), prefix.size()) == 0;
}

bool IsSafeDiskpartAsciiLabel(const std::wstring& label) noexcept {
    if (label.empty()) {
        return false;
    }
    for (wchar_t ch : label) {
        const bool ok =
            (ch >= L'A' && ch <= L'Z') ||
            (ch >= L'a' && ch <= L'z') ||
            (ch >= L'0' && ch <= L'9') ||
            ch == L' ' || ch == L'-' || ch == L'_' || ch == L'.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::wstring FormatWin32Error(DWORD errCode) {
    if (errCode == 0) {
        return L"OK";
    }

    LPWSTR msgBuf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER |
                        FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = ::FormatMessageW(
        flags,
        nullptr,
        errCode,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr);

    std::wstring result;
    if (len > 0 && msgBuf != nullptr) {
        ScopedLocalMem msgGuard(msgBuf);
        result = TrimWide(std::wstring_view(msgBuf, len));
    }

    if (result.empty()) {
        return L"Win32 Error " + std::to_wstring(errCode);
    }
    return result + L" (Mã lỗi: " + std::to_wstring(errCode) + L")";
}

std::string CompactSnippetUtf8(const std::string& raw, size_t maxChars = 320) {
    std::string out;
    out.reserve((std::min)(raw.size(), maxChars));
    bool lastSpace = true;
    for (unsigned char ch : raw) {
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!lastSpace) {
                out.push_back(' ');
                lastSpace = true;
            }
        } else if (ch >= 0x20) {
            out.push_back(static_cast<char>(ch));
            lastSpace = false;
        }
        if (out.size() >= maxChars) {
            break;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::wstring BusTypeToLabel(STORAGE_BUS_TYPE busType) {
    switch (busType) {
        case BusTypeNvme:
            return L"NVMe";
        case BusTypeSata:
            return L"SATA";
        case BusTypeUsb:
            return L"USB";
        case BusTypeScsi:
        case BusTypeSas:
        case BusTypeiScsi:
        case BusTypeFibre:
            return L"SCSI";
        case BusTypeAta:
        case BusTypeAtapi:
            return L"ATA";
        case BusTypeRAID:
            return L"RAID";
        case BusTypeSd:
        case BusTypeMmc:
            return L"SD";
        case BusTypeVirtual:
        case BusTypeFileBackedVirtual:
        case BusTypeSpaces:
            return L"Virtual";
        default:
            return L"Khác";
    }
}

// ============================================================================
// Volume Enumeration & Extent Mapping
// ============================================================================

struct VolumeExtent {
    uint32_t diskNumber = 0;
    uint64_t startingOffset = 0;
    uint64_t extentLength = 0;
};

struct MappedVolumeInfo {
    std::wstring volumeGuidPath; // e.g. \\?\Volume{...}\ (with trailing backslash)
    wchar_t driveLetter = 0;     // Uppercase 'C'..'Z' or 0 if unmounted
    std::wstring label;
    std::wstring fileSystem;
    uint64_t totalBytes = 0;
    uint64_t usedBytes = 0;
    uint64_t freeBytes = 0;
    bool spansMultipleExtents = false;
    std::vector<VolumeExtent> extents;
};

bool QueryVolumeExtents(const std::wstring& devicePathNoSlash,
                        std::vector<VolumeExtent>& outExtents,
                        bool& outMultiExtent) {
    outExtents.clear();
    outMultiExtent = false;

    auto tryQueryWithAccess = [&](DWORD accessFlags) -> bool {
        ScopedHandle hVol(::CreateFileW(
            devicePathNoSlash.c_str(),
            accessFlags,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr));
        if (!hVol) {
            return false;
        }

        size_t allocSize = sizeof(VOLUME_DISK_EXTENTS) + 16 * sizeof(DISK_EXTENT);
        for (int attempt = 0; attempt < 3; ++attempt) {
            std::vector<uint8_t> buf(allocSize, 0);
            DWORD bytesReturned = 0;
            const BOOL ok = ::DeviceIoControl(
                hVol.Get(),
                IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,
                nullptr,
                0,
                buf.data(),
                static_cast<DWORD>(buf.size()),
                &bytesReturned,
                nullptr);

            if (ok) {
                const auto* vde = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(buf.data());
                outMultiExtent = (vde->NumberOfDiskExtents > 1);
                outExtents.reserve(vde->NumberOfDiskExtents);
                for (DWORD i = 0; i < vde->NumberOfDiskExtents; ++i) {
                    const DISK_EXTENT& ext = vde->Extents[i];
                    if (ext.StartingOffset.QuadPart >= 0 && ext.ExtentLength.QuadPart > 0) {
                        VolumeExtent ve{};
                        ve.diskNumber = ext.DiskNumber;
                        ve.startingOffset = static_cast<uint64_t>(ext.StartingOffset.QuadPart);
                        ve.extentLength = static_cast<uint64_t>(ext.ExtentLength.QuadPart);
                        outExtents.push_back(ve);
                    }
                }
                return !outExtents.empty();
            }

            const DWORD err = ::GetLastError();
            if (err == ERROR_MORE_DATA && bytesReturned >= sizeof(VOLUME_DISK_EXTENTS)) {
                const auto* vde = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(buf.data());
                const size_t needed = sizeof(VOLUME_DISK_EXTENTS) +
                                      static_cast<size_t>(vde->NumberOfDiskExtents) * sizeof(DISK_EXTENT);
                if (needed > allocSize && needed <= 1024 * 1024) {
                    allocSize = needed;
                    continue;
                }
            }
            break;
        }
        return false;
    };

    if (tryQueryWithAccess(0)) {
        return true;
    }
    return tryQueryWithAccess(GENERIC_READ);
}

wchar_t QueryFirstDriveLetterForVolume(const std::wstring& volumeGuidWithSlash) {
    DWORD needed = 512;
    std::vector<wchar_t> multiSz(needed, L'\0');
    DWORD returned = 0;

    if (!::GetVolumePathNamesForVolumeNameW(
            volumeGuidWithSlash.c_str(),
            multiSz.data(),
            needed,
            &returned)) {
        if (::GetLastError() == ERROR_MORE_DATA && returned > needed && returned <= 65536) {
            multiSz.assign(returned, L'\0');
            if (!::GetVolumePathNamesForVolumeNameW(
                    volumeGuidWithSlash.c_str(),
                    multiSz.data(),
                    returned,
                    &returned)) {
                return 0;
            }
        } else {
            return 0;
        }
    }

    const wchar_t* p = multiSz.data();
    while (*p != L'\0') {
        const size_t len = std::wcslen(p);
        if (len == 3 && p[1] == L':' && p[2] == L'\\') {
            const wchar_t letter = NormalizeDriveLetter(p[0]);
            if (letter != 0) {
                return letter;
            }
        }
        p += len + 1;
    }
    return 0;
}

void QueryVolumeFilesystemAndSpace(const std::wstring& rootPathWithSlash,
                                   MappedVolumeInfo& vol) {
    wchar_t labelBuf[MAX_PATH + 1] = {};
    wchar_t fsBuf[MAX_PATH + 1] = {};
    DWORD serialNumber = 0;
    DWORD maxCompLen = 0;
    DWORD fsFlags = 0;

    if (::GetVolumeInformationW(
            rootPathWithSlash.c_str(),
            labelBuf,
            ARRAYSIZE(labelBuf),
            &serialNumber,
            &maxCompLen,
            &fsFlags,
            fsBuf,
            ARRAYSIZE(fsBuf))) {
        vol.label = labelBuf;
        vol.fileSystem = fsBuf;
    }

    ULARGE_INTEGER freeAvail{};
    ULARGE_INTEGER totalBytes{};
    ULARGE_INTEGER totalFree{};
    if (::GetDiskFreeSpaceExW(
            rootPathWithSlash.c_str(),
            &freeAvail,
            &totalBytes,
            &totalFree)) {
        vol.totalBytes = static_cast<uint64_t>(totalBytes.QuadPart);
        vol.freeBytes = static_cast<uint64_t>(totalFree.QuadPart);
        vol.usedBytes = (vol.totalBytes >= vol.freeBytes)
                            ? (vol.totalBytes - vol.freeBytes)
                            : 0ULL;
    }
}

std::vector<MappedVolumeInfo> EnumerateAllVolumes() {
    std::vector<MappedVolumeInfo> volumes;
    DWORD mappedLettersMask = 0;

    wchar_t volName[MAX_PATH] = {};
    ScopedVolumeFindHandle findHandle(::FindFirstVolumeW(volName, ARRAYSIZE(volName)));
    if (findHandle.Valid()) {
        do {
            if (IsPartitionCancelRequested()) {
                return volumes;
            }
            std::wstring volPath(volName);
            if (volPath.size() < 5) {
                continue;
            }

            std::wstring devPath = volPath;
            if (!devPath.empty() && devPath.back() == L'\\') {
                devPath.pop_back();
            }

            MappedVolumeInfo info{};
            info.volumeGuidPath = volPath;
            if (!QueryVolumeExtents(devPath, info.extents, info.spansMultipleExtents)) {
                continue;
            }

            info.driveLetter = QueryFirstDriveLetterForVolume(volPath);
            std::wstring queryRoot = volPath;
            if (info.driveLetter != 0) {
                queryRoot = std::wstring(1, info.driveLetter) + L":\\";
                mappedLettersMask |= (1u << static_cast<uint32_t>(info.driveLetter - L'A'));
            }

            QueryVolumeFilesystemAndSpace(queryRoot, info);
            volumes.push_back(std::move(info));
        } while (::FindNextVolumeW(findHandle.Get(), volName, ARRAYSIZE(volName)));
    }

    // Fallback pass for any mounted logical fixed/removable drive not mapped above
    const DWORD logicalMask = ::GetLogicalDrives();
    for (wchar_t ch = L'A'; ch <= L'Z'; ++ch) {
        if (IsPartitionCancelRequested()) {
            break;
        }
        const uint32_t bit = static_cast<uint32_t>(ch - L'A');
        if ((logicalMask & (1u << bit)) == 0 || (mappedLettersMask & (1u << bit)) != 0) {
            continue;
        }

        const std::wstring rootPath = std::wstring(1, ch) + L":\\";
        const UINT driveType = ::GetDriveTypeW(rootPath.c_str());
        if (driveType != DRIVE_FIXED && driveType != DRIVE_REMOVABLE) {
            continue;
        }

        const std::wstring devPath = L"\\\\.\\" + std::wstring(1, ch) + L":";
        MappedVolumeInfo info{};
        info.driveLetter = ch;
        if (!QueryVolumeExtents(devPath, info.extents, info.spansMultipleExtents)) {
            continue;
        }

        QueryVolumeFilesystemAndSpace(rootPath, info);
        volumes.push_back(std::move(info));
    }

    return volumes;
}

const MappedVolumeInfo* FindVolumeForPartition(const std::vector<MappedVolumeInfo>& volumes,
                                               uint32_t diskIndex,
                                               uint64_t offsetBytes) noexcept {
    // Pass 1: exact disk + byte offset match
    for (const MappedVolumeInfo& vol : volumes) {
        for (const VolumeExtent& ext : vol.extents) {
            if (ext.diskNumber == diskIndex && ext.startingOffset == offsetBytes) {
                return &vol;
            }
        }
    }

    // Pass 2: 4 KiB sector-rounding tolerance fallback
    for (const MappedVolumeInfo& vol : volumes) {
        for (const VolumeExtent& ext : vol.extents) {
            if (ext.diskNumber == diskIndex) {
                const uint64_t diff = (ext.startingOffset >= offsetBytes)
                                          ? (ext.startingOffset - offsetBytes)
                                          : (offsetBytes - ext.startingOffset);
                if (diff <= 4096ULL) {
                    return &vol;
                }
            }
        }
    }

    return nullptr;
}

// ============================================================================
// Physical Disk IOCTL Helpers
// ============================================================================

struct DiskDeviceProps {
    std::wstring model;
    std::wstring busType = L"Khác";
    STORAGE_BUS_TYPE rawBusType = BusTypeUnknown;
    bool removableMedia = false;
};

void QueryStorageDeviceProperties(HANDLE hDisk, uint32_t diskIndex, DiskDeviceProps& outProps) {
    outProps.model = L"Ổ đĩa vật lý " + std::to_wstring(diskIndex);
    outProps.busType = L"Khác";
    outProps.rawBusType = BusTypeUnknown;
    outProps.removableMedia = false;

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;

    std::vector<uint8_t> buf(4096, 0);
    DWORD bytesReturned = 0;

    if (!::DeviceIoControl(
            hDisk,
            IOCTL_STORAGE_QUERY_PROPERTY,
            &query,
            sizeof(query),
            buf.data(),
            static_cast<DWORD>(buf.size()),
            &bytesReturned,
            nullptr) ||
        bytesReturned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        return;
    }

    const auto* desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf.data());
    if (desc->Size > buf.size() && desc->Size <= 65536) {
        buf.assign(desc->Size, 0);
        bytesReturned = 0;
        if (!::DeviceIoControl(
                hDisk,
                IOCTL_STORAGE_QUERY_PROPERTY,
                &query,
                sizeof(query),
                buf.data(),
                static_cast<DWORD>(buf.size()),
                &bytesReturned,
                nullptr) ||
            bytesReturned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            return;
        }
        desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf.data());
    }

    outProps.rawBusType = desc->BusType;
    outProps.busType = BusTypeToLabel(desc->BusType);
    outProps.removableMedia = (desc->RemovableMedia != FALSE);

    const size_t validLen = (std::min)(static_cast<size_t>(bytesReturned), buf.size());
    std::wstring vendor;
    std::wstring product;

    if (desc->VendorIdOffset != 0 && desc->VendorIdOffset < validLen) {
        vendor = TrimCollapseAsciiToWide(
            reinterpret_cast<const char*>(buf.data() + desc->VendorIdOffset),
            validLen - desc->VendorIdOffset);
    }
    if (desc->ProductIdOffset != 0 && desc->ProductIdOffset < validLen) {
        product = TrimCollapseAsciiToWide(
            reinterpret_cast<const char*>(buf.data() + desc->ProductIdOffset),
            validLen - desc->ProductIdOffset);
    }

    if (!vendor.empty() && !product.empty()) {
        if (StartsWithCaseInsensitive(product, vendor)) {
            outProps.model = product;
        } else {
            outProps.model = vendor + L" " + product;
        }
    } else if (!product.empty()) {
        outProps.model = product;
    } else if (!vendor.empty()) {
        outProps.model = vendor;
    }
}

std::wstring QueryMediaType(HANDLE hDisk, STORAGE_BUS_TYPE busType, bool removableMedia) {
    if (busType == BusTypeNvme) {
        return L"SSD";
    }

    // Primary check: StorageDeviceSeekPenaltyProperty (standard Windows SSD vs HDD detection)
    {
        STORAGE_PROPERTY_QUERY query{};
        query.PropertyId = StorageDeviceSeekPenaltyProperty;
        query.QueryType = PropertyStandardQuery;

        DEVICE_SEEK_PENALTY_DESCRIPTOR desc{};
        DWORD bytesReturned = 0;
        if (::DeviceIoControl(
                hDisk,
                IOCTL_STORAGE_QUERY_PROPERTY,
                &query,
                sizeof(query),
                &desc,
                sizeof(desc),
                &bytesReturned,
                nullptr) &&
            bytesReturned >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
            return (desc.IncursSeekPenalty == FALSE) ? L"SSD" : L"HDD";
        }
    }

    // Secondary check: StorageDeviceTrimProperty
    {
        STORAGE_PROPERTY_QUERY query{};
        query.PropertyId = StorageDeviceTrimProperty;
        query.QueryType = PropertyStandardQuery;

        DEVICE_TRIM_DESCRIPTOR trimDesc{};
        DWORD bytesReturned = 0;
        if (::DeviceIoControl(
                hDisk,
                IOCTL_STORAGE_QUERY_PROPERTY,
                &query,
                sizeof(query),
                &trimDesc,
                sizeof(trimDesc),
                &bytesReturned,
                nullptr) &&
            bytesReturned >= sizeof(DEVICE_TRIM_DESCRIPTOR)) {
            if (trimDesc.TrimEnabled != FALSE) {
                return L"SSD";
            }
        }
    }

    if (busType == BusTypeUsb || busType == BusTypeSd || busType == BusTypeMmc || removableMedia) {
        return L"USB";
    }
    return L"HDD";
}

bool QuerySupportsTrim(HANDLE hDisk, bool& outIoctlAnswered) noexcept {
    outIoctlAnswered = false;
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceTrimProperty;
    query.QueryType = PropertyStandardQuery;

    DEVICE_TRIM_DESCRIPTOR trimDesc{};
    DWORD bytesReturned = 0;
    if (::DeviceIoControl(
            hDisk,
            IOCTL_STORAGE_QUERY_PROPERTY,
            &query,
            sizeof(query),
            &trimDesc,
            sizeof(trimDesc),
            &bytesReturned,
            nullptr) &&
        bytesReturned >= sizeof(DEVICE_TRIM_DESCRIPTOR)) {
        outIoctlAnswered = true;
        return (trimDesc.TrimEnabled != FALSE);
    }
    return false;
}

bool IsSsdDiskInfo(const PhysicalDiskInfo& disk) noexcept {
    return ::_wcsicmp(disk.mediaType.c_str(), L"SSD") == 0 ||
           ::_wcsicmp(disk.busType.c_str(), L"NVMe") == 0;
}

std::wstring NormalizeAllowedFormatFs(const std::wstring& fsType) {
    const std::wstring trimmed = TrimWide(fsType);
    if (::_wcsicmp(trimmed.c_str(), L"NTFS") == 0) {
        return L"NTFS";
    }
    if (::_wcsicmp(trimmed.c_str(), L"exFAT") == 0) {
        return L"exFAT";
    }
    if (::_wcsicmp(trimmed.c_str(), L"FAT32") == 0) {
        return L"FAT32";
    }
    return {};
}

bool IsSupportedCheckFs(const std::wstring& fsType) noexcept {
    return ::_wcsicmp(fsType.c_str(), L"NTFS") == 0 ||
           ::_wcsicmp(fsType.c_str(), L"exFAT") == 0 ||
           ::_wcsicmp(fsType.c_str(), L"FAT32") == 0;
}

std::wstring QueryHealthStatus(HANDLE hDisk) {
    STORAGE_PREDICT_FAILURE predict{};
    DWORD bytesReturned = 0;
    if (::DeviceIoControl(
            hDisk,
            IOCTL_STORAGE_PREDICT_FAILURE,
            nullptr,
            0,
            &predict,
            sizeof(predict),
            &bytesReturned,
            nullptr) &&
        bytesReturned >= sizeof(ULONG)) {
        return (predict.PredictFailure != 0) ? L"Cảnh báo S.M.A.R.T." : L"Tốt";
    }

    if (!::DeviceIoControl(
            hDisk,
            IOCTL_DISK_IS_WRITABLE,
            nullptr,
            0,
            nullptr,
            0,
            &bytesReturned,
            nullptr) &&
        ::GetLastError() == ERROR_WRITE_PROTECT) {
        return L"Chỉ đọc";
    }

    return L"Tốt";
}

bool QueryDiskLengthBytes(HANDLE hDisk, uint64_t& outBytes) noexcept {
    outBytes = 0;
    GET_LENGTH_INFORMATION lenInfo{};
    DWORD bytesReturned = 0;
    if (!::DeviceIoControl(
            hDisk,
            IOCTL_DISK_GET_LENGTH_INFO,
            nullptr,
            0,
            &lenInfo,
            sizeof(lenInfo),
            &bytesReturned,
            nullptr)) {
        return false;
    }
    if (lenInfo.Length.QuadPart <= 0) {
        return false;
    }
    outBytes = static_cast<uint64_t>(lenInfo.Length.QuadPart);
    return true;
}

bool QueryDriveLayoutBuffer(HANDLE hDisk, std::vector<uint8_t>& outBuf) {
    size_t bufSize = sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 128 * sizeof(PARTITION_INFORMATION_EX);
    for (int attempt = 0; attempt < 6; ++attempt) {
        outBuf.assign(bufSize, 0);
        DWORD bytesReturned = 0;
        if (::DeviceIoControl(
                hDisk,
                IOCTL_DISK_GET_DRIVE_LAYOUT_EX,
                nullptr,
                0,
                outBuf.data(),
                static_cast<DWORD>(outBuf.size()),
                &bytesReturned,
                nullptr)) {
            return bytesReturned >= sizeof(DRIVE_LAYOUT_INFORMATION_EX);
        }

        const DWORD err = ::GetLastError();
        if (err == ERROR_INSUFFICIENT_BUFFER || err == ERROR_MORE_DATA) {
            bufSize *= 2;
            if (bufSize > 4 * 1024 * 1024) {
                break;
            }
            continue;
        }
        break;
    }
    outBuf.clear();
    return false;
}

PartitionSegment MakeUnallocatedSegment(uint32_t diskIndex,
                                        uint64_t offsetBytes,
                                        uint64_t sizeBytes) {
    PartitionSegment seg{};
    seg.diskIndex = diskIndex;
    seg.partitionNumber = 0;
    seg.offsetBytes = offsetBytes;
    seg.sizeBytes = sizeBytes;
    seg.usedBytes = 0;
    seg.freeBytes = sizeBytes;
    seg.driveLetter = 0;
    seg.label = L"Chưa phân vùng";
    seg.fileSystem = L"Unallocated";
    seg.roleText = L"Trống (Unallocated)";
    seg.role = PartitionRole::Unallocated;
    seg.isLocked = false;
    seg.isPendingPreview = false;
    return seg;
}

// ============================================================================
// Segment Matching Helper (Shared by Preview & Live Execution)
// ============================================================================

size_t FindTargetSegmentIndex(const PhysicalDiskInfo& disk,
                              const PendingPartitionOp& op,
                              bool expectUnallocated) noexcept {
    const wchar_t targetLetter = NormalizeDriveLetter(op.targetDriveLetter);

    if (expectUnallocated) {
        // Exact offset match first
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            const PartitionSegment& s = disk.segments[i];
            if (s.role == PartitionRole::Unallocated && s.offsetBytes == op.targetOffsetBytes) {
                return i;
            }
        }
        // Nearest unallocated within 2 MiB tolerance (handles alignment shift after preceding op)
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            const PartitionSegment& s = disk.segments[i];
            if (s.role == PartitionRole::Unallocated) {
                const uint64_t diff = (s.offsetBytes >= op.targetOffsetBytes)
                                          ? (s.offsetBytes - op.targetOffsetBytes)
                                          : (op.targetOffsetBytes - s.offsetBytes);
                if (diff <= 2ULL * PartitionSafetyGuard::kBytesPerMB) {
                    return i;
                }
            }
        }
        // Fallback: first unallocated segment large enough
        const uint64_t neededBytes = (op.newSizeMB > 0)
                                         ? (op.newSizeMB * PartitionSafetyGuard::kBytesPerMB)
                                         : (PartitionSafetyGuard::kMinNewPartitionMB *
                                            PartitionSafetyGuard::kBytesPerMB);
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            const PartitionSegment& s = disk.segments[i];
            if (s.role == PartitionRole::Unallocated && s.sizeBytes >= neededBytes) {
                return i;
            }
        }
        return static_cast<size_t>(-1);
    }

    // Primary match by mounted drive letter
    if (targetLetter != 0) {
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            if (NormalizeDriveLetter(disk.segments[i].driveLetter) == targetLetter) {
                return i;
            }
        }
    }

    // Secondary match by exact byte offset
    if (op.targetOffsetBytes > 0) {
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            if (disk.segments[i].role != PartitionRole::Unallocated &&
                disk.segments[i].offsetBytes == op.targetOffsetBytes) {
                return i;
            }
        }
    }

    // Tertiary match by partition number
    if (op.targetPartNumber > 0) {
        for (size_t i = 0; i < disk.segments.size(); ++i) {
            if (disk.segments[i].role != PartitionRole::Unallocated &&
                disk.segments[i].partitionNumber == op.targetPartNumber) {
                return i;
            }
        }
    }

    return static_cast<size_t>(-1);
}

// ============================================================================
// Temp Script Creation & Diskpart Execution Helpers
// ============================================================================

std::wstring CreateTempScriptPath() {
    static std::atomic<uint32_t> sSeq{0};

    wchar_t tempDir[MAX_PATH] = {};
    const DWORD len = ::GetTempPathW(ARRAYSIZE(tempDir), tempDir);
    std::wstring baseDir = (len > 0 && len < ARRAYSIZE(tempDir))
                               ? std::wstring(tempDir, len)
                               : BackupManager::Instance().GetConfigDir() + L"\\";
    if (!baseDir.empty() && baseDir.back() != L'\\' && baseDir.back() != L'/') {
        baseDir.push_back(L'\\');
    }

    const DWORD pid = ::GetCurrentProcessId();
    const ULONGLONG tick = ::GetTickCount64();
    const uint32_t seq = ++sSeq;

    std::wostringstream oss;
    oss << baseDir << L"volt_dp_" << pid << L"_" << tick << L"_" << seq << L".txt";
    return oss.str();
}

bool WriteAsciiFileStrict(const std::wstring& path, const std::string& content, DWORD& outErr) {
    outErr = 0;
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY,
        nullptr));
    if (!hFile) {
        outErr = ::GetLastError();
        return false;
    }

    const char* ptr = content.data();
    size_t remaining = content.size();
    while (remaining > 0) {
        const DWORD chunk = static_cast<DWORD>((std::min)(remaining, static_cast<size_t>(65536)));
        DWORD written = 0;
        if (!::WriteFile(hFile.Get(), ptr, chunk, &written, nullptr) || written == 0) {
            outErr = ::GetLastError();
            return false;
        }
        ptr += written;
        remaining -= written;
    }

    ::FlushFileBuffers(hFile.Get());
    return true;
}

wchar_t FindNewlyAssignedDriveLetter(DWORD beforeMask, DWORD afterMask) noexcept {
    const DWORD diff = afterMask & (~beforeMask);
    if (diff == 0) {
        return 0;
    }
    for (wchar_t ch = L'D'; ch <= L'Z'; ++ch) {
        const uint32_t bit = static_cast<uint32_t>(ch - L'A');
        if ((diff & (1u << bit)) != 0) {
            return ch;
        }
    }
    return 0;
}

bool IsDriveLetterAvailableNow(wchar_t letter) noexcept {
    const wchar_t norm = NormalizeDriveLetter(letter);
    if (norm < L'D' || norm > L'Z') {
        return false;
    }
    const DWORD mask = ::GetLogicalDrives();
    const uint32_t bit = static_cast<uint32_t>(norm - L'A');
    return (mask & (1u << bit)) == 0;
}

// ============================================================================
// Safe Temp Directory Cleanup Helper (for RunCleanAndTrimSync on OS Drive)
// ============================================================================

struct CleanStats {
    uint64_t filesDeleted = 0;
    uint64_t bytesFreed = 0;
};

void CleanDirectoryContentsSafe(const std::wstring& dirPath,
                                int depth,
                                CleanStats& stats) {
    if (IsPartitionCancelRequested() || dirPath.empty() || depth > kMaxTempCleanDepth) {
        return;
    }

    const DWORD dirAttrs = ::GetFileAttributesW(dirPath.c_str());
    if (dirAttrs == INVALID_FILE_ATTRIBUTES ||
        (dirAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (dirAttrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return;
    }

    std::wstring base = dirPath;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) {
        base.pop_back();
    }
    if (base.size() <= 2) {
        // Hard guard: never recurse on a bare drive root like "C:"
        return;
    }

    const std::wstring pattern = base + L"\\*";
    WIN32_FIND_DATAW ffd{};
    ScopedFindFileHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &ffd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (IsPartitionCancelRequested()) {
            break;
        }
        if (std::wcscmp(ffd.cFileName, L".") == 0 || std::wcscmp(ffd.cFileName, L"..") == 0) {
            continue;
        }

        // Never traverse symlinks / junctions
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }

        const std::wstring fullPath = base + L"\\" + ffd.cFileName;

        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            CleanDirectoryContentsSafe(fullPath, depth + 1, stats);
            ::RemoveDirectoryW(fullPath.c_str());
        } else {
            const uint64_t fileSize =
                (static_cast<uint64_t>(ffd.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(ffd.nFileSizeLow);
            if (::DeleteFileW(fullPath.c_str())) {
                ++stats.filesDeleted;
                stats.bytesFreed += fileSize;
            }
        }
    } while (::FindNextFileW(hFind.Get(), &ffd));
}

} // namespace

// ============================================================================
// PartitionSafetyGuard Implementation
// ============================================================================

bool PartitionSafetyGuard::IsProtectedRole(PartitionRole role) noexcept {
    return role == PartitionRole::Efi ||
           role == PartitionRole::Msr ||
           role == PartitionRole::Recovery;
}

std::wstring PartitionSafetyGuard::SanitizeVolumeLabel(const std::wstring& rawLabel,
                                                       const std::wstring& fileSystem) {
    const size_t maxLen = IsNtfsFileSystem(fileSystem) || fileSystem.empty() ? 32u : 11u;

    std::wstring out;
    out.reserve((std::min)(rawLabel.size(), maxLen));
    for (wchar_t ch : rawLabel) {
        if (ch < 0x20 || ch == 0x7F) {
            continue;
        }
        // Strip characters unsafe for volume labels or diskpart quoting
        if (ch == L'"' || ch == L'\\' || ch == L'/' || ch == L':' ||
            ch == L'*' || ch == L'?' || ch == L'<' || ch == L'>' || ch == L'|') {
            continue;
        }
        out.push_back(ch);
        if (out.size() >= maxLen) {
            break;
        }
    }
    return TrimWide(out);
}

bool PartitionSafetyGuard::CanSplit(const PartitionSegment& seg,
                                    uint64_t& outMaxShrinkMB,
                                    std::wstring& outReason) {
    outMaxShrinkMB = 0;
    outReason.clear();

    if (seg.role == PartitionRole::Efi) {
        outReason = L"Khóa bảo vệ: Không được chia tách phân vùng hệ thống EFI.";
        return false;
    }
    if (seg.role == PartitionRole::Msr) {
        outReason = L"Khóa bảo vệ: Không được chia tách phân vùng dự trữ MSR.";
        return false;
    }
    if (seg.role == PartitionRole::Recovery) {
        outReason = L"Khóa bảo vệ: Không được chia tách phân vùng Khôi phục (Recovery).";
        return false;
    }
    if (seg.role == PartitionRole::Unallocated) {
        outReason = L"Đây là vùng trống (Unallocated) — hãy dùng chức năng Tạo phân vùng mới.";
        return false;
    }
    if (seg.isLocked) {
        outReason = L"Phân vùng đang được khóa bảo vệ an toàn (Dynamic / Hệ thống).";
        return false;
    }
    if (!IsNtfsFileSystem(seg.fileSystem)) {
        outReason = L"Windows chỉ hỗ trợ chia tách trực tuyến phân vùng định dạng NTFS.";
        return false;
    }
    if (NormalizeDriveLetter(seg.driveLetter) == 0) {
        outReason = L"Phân vùng chưa có ký tự ổ đĩa nên không thể xác minh dung lượng trống an toàn.";
        return false;
    }

    const uint64_t minKeepBytes =
        (seg.role == PartitionRole::OS) ? (kOsMinFreeMB * kBytesPerMB)
                                        : (kDataMinFreeMB * kBytesPerMB);

    if (seg.freeBytes <= minKeepBytes) {
        outMaxShrinkMB = 0;
        outReason = (seg.role == PartitionRole::OS)
                        ? L"Ổ hệ điều hành (OS) bắt buộc giữ tối thiểu 20 GB trống sau khi tách."
                        : L"Phân vùng dữ liệu bắt buộc giữ tối thiểu 2 GB trống sau khi tách.";
        return false;
    }

    outMaxShrinkMB = (seg.freeBytes - minKeepBytes) / kBytesPerMB;
    if (outMaxShrinkMB < kMinNewPartitionMB) {
        outReason = (seg.role == PartitionRole::OS)
                        ? L"Dung lượng dư sau khi chừa mức an toàn 20 GB chưa đủ 100 MB để tạo phân vùng mới."
                        : L"Dung lượng dư sau khi chừa mức an toàn 2 GB chưa đủ 100 MB để tạo phân vùng mới.";
        return false;
    }

    outReason = L"An toàn để chia tách (tối đa " +
                PartitionEngine::FormatBytesHuman(outMaxShrinkMB * kBytesPerMB) + L").";
    return true;
}

bool PartitionSafetyGuard::CanCreateFromUnallocated(const PartitionSegment& seg,
                                                    std::wstring& outReason) {
    outReason.clear();

    if (seg.role != PartitionRole::Unallocated) {
        outReason = L"Chỉ có thể tạo phân vùng mới từ vùng trống (Unallocated).";
        return false;
    }
    if (seg.sizeBytes < kMinNewPartitionMB * kBytesPerMB) {
        outReason = L"Vùng trống quá nhỏ (cần tối thiểu 100 MB để tạo phân vùng NTFS mới).";
        return false;
    }

    outReason = L"Sẵn sàng tạo phân vùng NTFS mới (" +
                PartitionEngine::FormatBytesHuman(seg.sizeBytes) + L").";
    return true;
}

bool PartitionSafetyGuard::CanExtendMerge(const PhysicalDiskInfo& disk,
                                          size_t segIdx,
                                          uint64_t& outAvailableMB,
                                          std::wstring& outReason) {
    outAvailableMB = 0;
    outReason.clear();

    if (segIdx >= disk.segments.size()) {
        outReason = L"Không tìm thấy phân vùng mục tiêu trên ổ đĩa.";
        return false;
    }

    const PartitionSegment& seg = disk.segments[segIdx];
    if (seg.role != PartitionRole::OS && seg.role != PartitionRole::Data) {
        outReason = L"Chỉ hỗ trợ gộp/mở rộng cho phân vùng Hệ điều hành (OS) hoặc Dữ liệu (Data).";
        return false;
    }
    if (seg.isLocked) {
        outReason = L"Phân vùng đang được khóa bảo vệ an toàn.";
        return false;
    }
    if (!IsNtfsFileSystem(seg.fileSystem)) {
        outReason = L"Windows chỉ hỗ trợ mở rộng trực tuyến phân vùng định dạng NTFS.";
        return false;
    }
    if (segIdx + 1 >= disk.segments.size() ||
        disk.segments[segIdx + 1].role != PartitionRole::Unallocated) {
        outReason = L"Cần có vùng trống (Unallocated) nằm liền kề ngay bên phải để gộp/mở rộng.";
        return false;
    }

    const PartitionSegment& nextSeg = disk.segments[segIdx + 1];
    outAvailableMB = nextSeg.sizeBytes / kBytesPerMB;
    if (outAvailableMB < 16ULL) {
        outAvailableMB = 0;
        outReason = L"Vùng trống liền kề quá nhỏ (< 16 MB) để mở rộng.";
        return false;
    }

    outReason = L"Có thể gộp thêm tối đa " +
                PartitionEngine::FormatBytesHuman(nextSeg.sizeBytes) + L" liền kề.";
    return true;
}

bool PartitionSafetyGuard::CanRename(const PartitionSegment& seg,
                                     std::wstring& outReason) {
    outReason.clear();

    if (seg.role != PartitionRole::OS && seg.role != PartitionRole::Data) {
        outReason = L"Không thể đổi tên nhãn cho phân vùng hệ thống/ẩn hoặc vùng trống.";
        return false;
    }
    if (seg.isLocked) {
        outReason = L"Phân vùng đang được khóa bảo vệ an toàn.";
        return false;
    }
    if (NormalizeDriveLetter(seg.driveLetter) == 0) {
        outReason = L"Phân vùng chưa được gắn ký tự ổ đĩa nên không thể đổi tên nhãn.";
        return false;
    }

    outReason = L"Có thể đổi tên nhãn trực tiếp.";
    return true;
}

std::vector<wchar_t> PartitionSafetyGuard::GetAvailableDriveLetters() {
    std::vector<wchar_t> letters;
    const DWORD mask = ::GetLogicalDrives();
    letters.reserve(23);
    for (wchar_t ch = L'D'; ch <= L'Z'; ++ch) {
        const uint32_t bit = static_cast<uint32_t>(ch - L'A');
        if ((mask & (1u << bit)) == 0) {
            letters.push_back(ch);
        }
    }
    return letters;
}

std::vector<wchar_t> PartitionSafetyGuard::GetAvailableDriveLetters(
    const std::vector<PendingPartitionOp>& pendingQueue) {
    std::vector<wchar_t> letters = GetAvailableDriveLetters();
    if (pendingQueue.empty()) {
        return letters;
    }

    uint32_t reservedMask = 0;
    for (const PendingPartitionOp& op : pendingQueue) {
        if (op.kind == PartitionOpKind::Split ||
            op.kind == PartitionOpKind::CreateFromUnallocated) {
            const wchar_t ch = NormalizeDriveLetter(op.newDriveLetter);
            if (ch >= L'A' && ch <= L'Z') {
                reservedMask |= (1u << static_cast<uint32_t>(ch - L'A'));
            }
        }
    }

    letters.erase(
        std::remove_if(letters.begin(), letters.end(), [reservedMask](wchar_t ch) {
            const uint32_t bit = static_cast<uint32_t>(ch - L'A');
            return (reservedMask & (1u << bit)) != 0;
        }),
        letters.end());
    return letters;
}

// ============================================================================
// PendingOperationQueue Implementation (Undo / Redo)
// ============================================================================

void PendingOperationQueue::Push(PendingPartitionOp op) {
    if (op.summaryText.empty()) {
        op.summaryText = PartitionEngine::BuildOperationSummary(op);
    }
    items_.push_back(std::move(op));
    redoStack_.clear();
}

bool PendingOperationQueue::Undo() {
    if (items_.empty()) {
        return false;
    }
    redoStack_.push_back(std::move(items_.back()));
    items_.pop_back();
    return true;
}

bool PendingOperationQueue::Redo() {
    if (redoStack_.empty()) {
        return false;
    }
    items_.push_back(std::move(redoStack_.back()));
    redoStack_.pop_back();
    return true;
}

void PendingOperationQueue::Clear() {
    items_.clear();
    redoStack_.clear();
}

bool PendingOperationQueue::CanUndo() const noexcept {
    return !items_.empty();
}

bool PendingOperationQueue::CanRedo() const noexcept {
    return !redoStack_.empty();
}

bool PendingOperationQueue::Empty() const noexcept {
    return items_.empty();
}

size_t PendingOperationQueue::Size() const noexcept {
    return items_.size();
}

const std::vector<PendingPartitionOp>& PendingOperationQueue::Items() const noexcept {
    return items_;
}

// ============================================================================
// PartitionEngine Implementation
// ============================================================================

void PartitionEngine::RequestCancel() noexcept {
    cancelRequested_.store(true, std::memory_order_release);
    sPartitionCancelRequested.store(true, std::memory_order_release);
}

void PartitionEngine::ResetCancel() noexcept {
    cancelRequested_.store(false, std::memory_order_release);
    sPartitionCancelRequested.store(false, std::memory_order_release);
}

bool PartitionEngine::IsCancelRequested() const noexcept {
    return cancelRequested_.load(std::memory_order_acquire) ||
           sPartitionCancelRequested.load(std::memory_order_acquire);
}

bool PartitionEngine::CanSplit(const PartitionSegment& seg,
                               uint64_t& outMaxShrinkMB,
                               std::wstring& outReason) {
    return PartitionSafetyGuard::CanSplit(seg, outMaxShrinkMB, outReason);
}

bool PartitionEngine::CanCreateFromUnallocated(const PartitionSegment& seg,
                                               std::wstring& outReason) {
    return PartitionSafetyGuard::CanCreateFromUnallocated(seg, outReason);
}

bool PartitionEngine::CanExtendMerge(const PhysicalDiskInfo& disk,
                                     size_t segIdx,
                                     uint64_t& outAvailableMB,
                                     std::wstring& outReason) {
    return PartitionSafetyGuard::CanExtendMerge(disk, segIdx, outAvailableMB, outReason);
}

bool PartitionEngine::CanRename(const PartitionSegment& seg,
                                std::wstring& outReason) {
    return PartitionSafetyGuard::CanRename(seg, outReason);
}

std::vector<wchar_t> PartitionEngine::GetAvailableDriveLetters() {
    return PartitionSafetyGuard::GetAvailableDriveLetters();
}

std::vector<wchar_t> PartitionEngine::GetAvailableDriveLetters(
    const std::vector<PendingPartitionOp>& pendingQueue) {
    return PartitionSafetyGuard::GetAvailableDriveLetters(pendingQueue);
}

std::wstring PartitionEngine::FormatBytesHuman(uint64_t bytes) {
    constexpr double kKB = 1024.0;
    constexpr double kMB = 1024.0 * 1024.0;
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    constexpr double kTB = 1024.0 * 1024.0 * 1024.0 * 1024.0;

    std::wostringstream oss;
    oss << std::fixed;
    if (static_cast<double>(bytes) >= kTB) {
        oss << std::setprecision(2) << (static_cast<double>(bytes) / kTB) << L" TB";
    } else if (static_cast<double>(bytes) >= kGB) {
        oss << std::setprecision(1) << (static_cast<double>(bytes) / kGB) << L" GB";
    } else if (static_cast<double>(bytes) >= kMB) {
        oss << std::setprecision(0) << (static_cast<double>(bytes) / kMB) << L" MB";
    } else if (static_cast<double>(bytes) >= kKB) {
        oss << std::setprecision(0) << (static_cast<double>(bytes) / kKB) << L" KB";
    } else {
        oss << bytes << L" B";
    }
    return oss.str();
}

std::wstring PartitionEngine::BuildOperationSummary(const PendingPartitionOp& op) {
    const wchar_t tgtLetter = NormalizeDriveLetter(op.targetDriveLetter);
    const wchar_t newLetter = NormalizeDriveLetter(op.newDriveLetter);

    std::wostringstream oss;
    switch (op.kind) {
        case PartitionOpKind::Split: {
            oss << L"Chia tách ổ ";
            if (tgtLetter != 0) {
                oss << tgtLetter << L":";
            } else {
                oss << L"Disk " << op.diskIndex << L" #" << op.targetPartNumber;
            }
            oss << L" → tạo phân vùng mới ";
            if (newLetter != 0) {
                oss << newLetter << L": ";
            }
            oss << L"(" << FormatBytesHuman(op.newSizeMB * PartitionSafetyGuard::kBytesPerMB) << L")";
            if (!op.newLabel.empty()) {
                oss << L" [" << op.newLabel << L"]";
            }
            break;
        }
        case PartitionOpKind::CreateFromUnallocated: {
            oss << L"Tạo phân vùng mới ";
            if (newLetter != 0) {
                oss << newLetter << L": ";
            }
            oss << L"từ vùng trống trên Disk " << op.diskIndex;
            if (op.newSizeMB > 0) {
                oss << L" (" << FormatBytesHuman(op.newSizeMB * PartitionSafetyGuard::kBytesPerMB) << L")";
            }
            if (!op.newLabel.empty()) {
                oss << L" [" << op.newLabel << L"]";
            }
            break;
        }
        case PartitionOpKind::ExtendMerge: {
            oss << L"Gộp/Mở rộng ổ ";
            if (tgtLetter != 0) {
                oss << tgtLetter << L":";
            } else {
                oss << L"Disk " << op.diskIndex << L" #" << op.targetPartNumber;
            }
            if (op.newSizeMB > 0) {
                oss << L" (+" << FormatBytesHuman(op.newSizeMB * PartitionSafetyGuard::kBytesPerMB) << L")";
            } else {
                oss << L" (toàn bộ vùng trống liền kề)";
            }
            break;
        }
        case PartitionOpKind::RenameLabel: {
            oss << L"Đổi tên nhãn ổ ";
            if (tgtLetter != 0) {
                oss << tgtLetter << L":";
            } else {
                oss << L"Disk " << op.diskIndex;
            }
            oss << L" → \"" << (op.newLabel.empty() ? L"(Mặc định)" : op.newLabel) << L"\"";
            break;
        }
    }
    return oss.str();
}

std::vector<PhysicalDiskInfo> PartitionEngine::ScanDisksSync() {
    ScopedThreadErrorMode errorModeGuard(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    std::vector<PhysicalDiskInfo> disks;
    if (IsPartitionCancelRequested()) {
        return disks;
    }

    const wchar_t osDriveLetter = DetectOsDriveLetter();
    const std::vector<MappedVolumeInfo> volumes = EnumerateAllVolumes();
    if (IsPartitionCancelRequested()) {
        return disks;
    }

    disks.reserve(4);

    for (uint32_t diskIdx = 0; diskIdx < kMaxPhysicalDrives; ++diskIdx) {
        if (IsPartitionCancelRequested()) {
            break;
        }
        const std::wstring physPath = L"\\\\.\\PhysicalDrive" + std::to_wstring(diskIdx);
        ScopedHandle hDisk(::CreateFileW(
            physPath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr));
        if (!hDisk) {
            continue;
        }

        uint64_t totalBytes = 0;
        if (!QueryDiskLengthBytes(hDisk.Get(), totalBytes) || totalBytes == 0) {
            continue;
        }

        DiskDeviceProps devProps{};
        QueryStorageDeviceProperties(hDisk.Get(), diskIdx, devProps);

        bool trimIoctlAnswered = false;
        const bool diskSupportsTrim = QuerySupportsTrim(hDisk.Get(), trimIoctlAnswered);

        PhysicalDiskInfo disk{};
        disk.diskIndex = diskIdx;
        disk.model = devProps.model;
        disk.busType = devProps.busType;
        disk.mediaType = QueryMediaType(hDisk.Get(), devProps.rawBusType, devProps.removableMedia);
        disk.healthStatus = QueryHealthStatus(hDisk.Get());
        disk.totalBytes = totalBytes;
        disk.partitionStyle = L"RAW";
        const bool effectiveTrimSupport =
            trimIoctlAnswered ? diskSupportsTrim : false;

        std::vector<uint8_t> layoutBuf;
        uint64_t usableStart = 1024ULL * 1024ULL; // 1 MiB default alignment start
        uint64_t usableEnd = totalBytes;

        std::vector<PartitionSegment> realParts;

        if (QueryDriveLayoutBuffer(hDisk.Get(), layoutBuf)) {
            const auto* layout = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(layoutBuf.data());
            if (layout->PartitionStyle == PARTITION_STYLE_GPT) {
                disk.partitionStyle = L"GPT";
                if (layout->Gpt.StartingUsableOffset.QuadPart > 0 &&
                    layout->Gpt.UsableLength.QuadPart > 0) {
                    usableStart = static_cast<uint64_t>(layout->Gpt.StartingUsableOffset.QuadPart);
                    const uint64_t gptEnd = usableStart +
                                            static_cast<uint64_t>(layout->Gpt.UsableLength.QuadPart);
                    usableEnd = (std::min)(gptEnd, totalBytes);
                }
            } else if (layout->PartitionStyle == PARTITION_STYLE_MBR) {
                disk.partitionStyle = L"MBR";
            } else {
                disk.partitionStyle = L"RAW";
            }

            const size_t maxEntriesByBuf =
                (layoutBuf.size() >= offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry))
                    ? (layoutBuf.size() - offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry)) /
                          sizeof(PARTITION_INFORMATION_EX)
                    : 0;
            const size_t entryCount = (std::min)(static_cast<size_t>(layout->PartitionCount), maxEntriesByBuf);

            realParts.reserve(entryCount);

            for (size_t i = 0; i < entryCount; ++i) {
                const PARTITION_INFORMATION_EX& pe = layout->PartitionEntry[i];
                if (pe.StartingOffset.QuadPart < 0 || pe.PartitionLength.QuadPart <= 0) {
                    continue;
                }

                if (pe.PartitionStyle == PARTITION_STYLE_MBR) {
                    if (pe.Mbr.PartitionType == PARTITION_ENTRY_UNUSED ||
                        IsMbrContainerType(pe.Mbr.PartitionType)) {
                        continue;
                    }
                } else if (pe.PartitionStyle == PARTITION_STYLE_GPT) {
                    if (IsZeroGuid(pe.Gpt.PartitionType)) {
                        continue;
                    }
                } else {
                    continue;
                }

                PartitionSegment seg{};
                seg.diskIndex = diskIdx;
                seg.partitionNumber = pe.PartitionNumber;
                seg.offsetBytes = static_cast<uint64_t>(pe.StartingOffset.QuadPart);
                seg.sizeBytes = static_cast<uint64_t>(pe.PartitionLength.QuadPart);
                seg.role = PartitionRole::Data;
                seg.roleText = L"Dữ liệu (Data)";
                seg.isLocked = false;
                seg.isPendingPreview = false;
                seg.is4kAligned = (seg.offsetBytes % 4096ULL == 0ULL);
                seg.supportsTrim = effectiveTrimSupport;

                // Classify by GPT PartitionType GUID or MBR PartitionType byte
                if (pe.PartitionStyle == PARTITION_STYLE_GPT) {
                    const GUID& g = pe.Gpt.PartitionType;
                    if (GuidEquals(g, kGuidGptEfiSystem)) {
                        seg.role = PartitionRole::Efi;
                        seg.roleText = L"Hệ thống EFI";
                        seg.label = L"EFI System";
                        seg.fileSystem = L"FAT32";
                        seg.isLocked = true;
                    } else if (GuidEquals(g, kGuidGptMsftReserved)) {
                        seg.role = PartitionRole::Msr;
                        seg.roleText = L"Dự trữ MSR";
                        seg.label = L"Microsoft Reserved";
                        seg.fileSystem = L"MSR";
                        seg.isLocked = true;
                    } else if (GuidEquals(g, kGuidGptMsftRecovery)) {
                        seg.role = PartitionRole::Recovery;
                        seg.roleText = L"Khôi phục (Recovery)";
                        seg.label = L"Recovery";
                        seg.fileSystem = L"NTFS";
                        seg.isLocked = true;
                    } else if (GuidEquals(g, kGuidGptLdmMetadata) ||
                               GuidEquals(g, kGuidGptLdmData) ||
                               GuidEquals(g, kGuidGptStorageSpaces)) {
                        seg.role = PartitionRole::Data;
                        seg.roleText = L"Dynamic / Storage Spaces";
                        seg.isLocked = true;
                    } else if (GuidEquals(g, kGuidGptBasicData)) {
                        seg.role = PartitionRole::Data;
                        seg.roleText = L"Dữ liệu (Data)";
                    } else {
                        seg.role = PartitionRole::Data;
                        seg.roleText = L"Phân vùng khác";
                        seg.isLocked = true;
                    }
                } else if (pe.PartitionStyle == PARTITION_STYLE_MBR) {
                    const BYTE t = pe.Mbr.PartitionType;
                    if (t == 0xEF || t == 0xEE) {
                        seg.role = PartitionRole::Efi;
                        seg.roleText = L"Hệ thống EFI";
                        seg.label = L"EFI System";
                        seg.fileSystem = L"FAT32";
                        seg.isLocked = true;
                    } else if (t == 0x27 || t == 0x12 || t == 0x84 || t == 0xDE || t == 0xFE) {
                        seg.role = PartitionRole::Recovery;
                        seg.roleText = L"Khôi phục (Recovery)";
                        seg.label = L"Recovery";
                        seg.fileSystem = L"NTFS";
                        seg.isLocked = true;
                    } else if (t == 0x42) {
                        seg.role = PartitionRole::Data;
                        seg.roleText = L"Dynamic Disk";
                        seg.isLocked = true;
                    }
                }

                // Enrich with real Win32 Volume info (drive letter, label, filesystem, used/free)
                const MappedVolumeInfo* vol = FindVolumeForPartition(volumes, diskIdx, seg.offsetBytes);
                if (vol != nullptr) {
                    seg.driveLetter = vol->driveLetter;
                    if (!vol->label.empty()) {
                        seg.label = vol->label;
                    }
                    if (!vol->fileSystem.empty()) {
                        seg.fileSystem = vol->fileSystem;
                    }
                    seg.usedBytes = (std::min)(vol->usedBytes, seg.sizeBytes);
                    seg.freeBytes = (std::min)(vol->freeBytes, seg.sizeBytes);
                    if (vol->spansMultipleExtents) {
                        seg.isLocked = true;
                    }
                }

                // Promote OS drive via GetWindowsDirectoryW drive letter
                if (seg.driveLetter != 0 &&
                    NormalizeDriveLetter(seg.driveLetter) == osDriveLetter) {
                    seg.role = PartitionRole::OS;
                    seg.roleText = L"Hệ điều hành (OS)";
                    seg.isLocked = (vol != nullptr && vol->spansMultipleExtents);
                } else if (pe.PartitionStyle == PARTITION_STYLE_MBR &&
                           pe.Mbr.BootIndicator != FALSE &&
                           seg.driveLetter == 0 &&
                           seg.role == PartitionRole::Data &&
                           seg.sizeBytes <= 2ULL * 1024ULL * 1024ULL * 1024ULL) {
                    // Protect unmounted MBR System Reserved boot partition
                    seg.role = PartitionRole::Efi;
                    seg.roleText = L"Khởi động Hệ thống";
                    if (seg.label.empty()) {
                        seg.label = L"System Reserved";
                    }
                    seg.isLocked = true;
                } else if (seg.role == PartitionRole::Data &&
                           seg.driveLetter == 0 &&
                           seg.fileSystem.empty()) {
                    seg.fileSystem = L"RAW";
                    seg.roleText = L"Dữ liệu (Chưa gắn)";
                }

                realParts.push_back(std::move(seg));
            }
        }

        // Sort partitions by starting offset ascending
        std::sort(realParts.begin(), realParts.end(),
                  [](const PartitionSegment& a, const PartitionSegment& b) noexcept {
                      if (a.offsetBytes != b.offsetBytes) {
                          return a.offsetBytes < b.offsetBytes;
                      }
                      return a.sizeBytes > b.sizeBytes;
                  });

        // Synthesize Unallocated segments for every gap >= 16 MB
        uint64_t cursor = usableStart;
        if (!realParts.empty() && realParts.front().offsetBytes < cursor) {
            cursor = realParts.front().offsetBytes;
        }

        for (PartitionSegment& part : realParts) {
            if (part.offsetBytes > cursor) {
                const uint64_t gap = part.offsetBytes - cursor;
                if (gap >= PartitionSafetyGuard::kMinUnallocatedGapBytes) {
                    disk.segments.push_back(MakeUnallocatedSegment(diskIdx, cursor, gap));
                }
            }
            const uint64_t partEnd = part.offsetBytes + part.sizeBytes;
            disk.segments.push_back(std::move(part));
            if (partEnd > cursor) {
                cursor = partEnd;
            }
        }

        if (usableEnd > cursor) {
            const uint64_t tailGap = usableEnd - cursor;
            if (tailGap >= PartitionSafetyGuard::kMinUnallocatedGapBytes) {
                disk.segments.push_back(MakeUnallocatedSegment(diskIdx, cursor, tailGap));
            }
        }

        disks.push_back(std::move(disk));
    }

    return disks;
}

PhysicalDiskInfo PartitionEngine::BuildPreviewDisk(
    const PhysicalDiskInfo& realDisk,
    const std::vector<PendingPartitionOp>& queue) {
    PhysicalDiskInfo preview = realDisk;

    for (const PendingPartitionOp& op : queue) {
        if (op.diskIndex != preview.diskIndex) {
            continue;
        }

        switch (op.kind) {
            case PartitionOpKind::Split: {
                const size_t idx = FindTargetSegmentIndex(preview, op, false);
                if (idx >= preview.segments.size()) {
                    break;
                }

                uint64_t maxShrinkMB = 0;
                std::wstring reason;
                if (!PartitionSafetyGuard::CanSplit(preview.segments[idx], maxShrinkMB, reason)) {
                    break;
                }

                const uint64_t shrinkMB = (std::min)(op.newSizeMB, maxShrinkMB);
                if (shrinkMB < PartitionSafetyGuard::kMinNewPartitionMB) {
                    break;
                }

                const uint64_t shrinkBytes = shrinkMB * PartitionSafetyGuard::kBytesPerMB;
                PartitionSegment& target = preview.segments[idx];
                if (target.sizeBytes <= shrinkBytes) {
                    break;
                }

                target.sizeBytes -= shrinkBytes;
                target.freeBytes = (target.freeBytes >= shrinkBytes)
                                       ? (target.freeBytes - shrinkBytes)
                                       : 0ULL;
                target.isPendingPreview = true;

                PartitionSegment created{};
                created.diskIndex = preview.diskIndex;
                created.partitionNumber = 0;
                created.offsetBytes = target.offsetBytes + target.sizeBytes;
                created.sizeBytes = shrinkBytes;
                created.usedBytes = 0;
                created.freeBytes = shrinkBytes;
                created.driveLetter = NormalizeDriveLetter(op.newDriveLetter);
                created.label = op.newLabel.empty()
                                    ? L"Phân vùng mới"
                                    : PartitionSafetyGuard::SanitizeVolumeLabel(op.newLabel, L"NTFS");
                created.fileSystem = L"NTFS";
                created.roleText = L"Dữ liệu mới (Chờ áp dụng)";
                created.role = PartitionRole::Data;
                created.isLocked = false;
                created.isPendingPreview = true;

                preview.segments.insert(
                    preview.segments.begin() + static_cast<std::ptrdiff_t>(idx + 1),
                    std::move(created));
                break;
            }

            case PartitionOpKind::CreateFromUnallocated: {
                const size_t idx = FindTargetSegmentIndex(preview, op, true);
                if (idx >= preview.segments.size()) {
                    break;
                }

                std::wstring reason;
                if (!PartitionSafetyGuard::CanCreateFromUnallocated(preview.segments[idx], reason)) {
                    break;
                }

                const uint64_t origOffset = preview.segments[idx].offsetBytes;
                const uint64_t origSize = preview.segments[idx].sizeBytes;
                uint64_t createBytes = origSize;
                if (op.newSizeMB > 0) {
                    const uint64_t requested = op.newSizeMB * PartitionSafetyGuard::kBytesPerMB;
                    if (requested >= PartitionSafetyGuard::kMinNewPartitionMB * PartitionSafetyGuard::kBytesPerMB &&
                        requested < origSize) {
                        createBytes = requested;
                    }
                }

                PartitionSegment created{};
                created.diskIndex = preview.diskIndex;
                created.partitionNumber = 0;
                created.offsetBytes = origOffset;
                created.sizeBytes = createBytes;
                created.usedBytes = 0;
                created.freeBytes = createBytes;
                created.driveLetter = NormalizeDriveLetter(op.newDriveLetter);
                created.label = op.newLabel.empty()
                                    ? L"Phân vùng mới"
                                    : PartitionSafetyGuard::SanitizeVolumeLabel(op.newLabel, L"NTFS");
                created.fileSystem = L"NTFS";
                created.roleText = L"Dữ liệu mới (Chờ áp dụng)";
                created.role = PartitionRole::Data;
                created.isLocked = false;
                created.isPendingPreview = true;

                preview.segments[idx] = std::move(created);

                const uint64_t remainder = origSize - createBytes;
                if (remainder >= PartitionSafetyGuard::kMinUnallocatedGapBytes) {
                    preview.segments.insert(
                        preview.segments.begin() + static_cast<std::ptrdiff_t>(idx + 1),
                        MakeUnallocatedSegment(preview.diskIndex, origOffset + createBytes, remainder));
                }
                break;
            }

            case PartitionOpKind::ExtendMerge: {
                const size_t idx = FindTargetSegmentIndex(preview, op, false);
                if (idx >= preview.segments.size()) {
                    break;
                }

                uint64_t availMB = 0;
                std::wstring reason;
                if (!PartitionSafetyGuard::CanExtendMerge(preview, idx, availMB, reason)) {
                    break;
                }

                const uint64_t nextTotalBytes = preview.segments[idx + 1].sizeBytes;
                uint64_t addBytes = nextTotalBytes;
                if (op.newSizeMB > 0 && op.newSizeMB < availMB) {
                    addBytes = op.newSizeMB * PartitionSafetyGuard::kBytesPerMB;
                }
                addBytes = (std::min)(addBytes, nextTotalBytes);

                preview.segments[idx].sizeBytes += addBytes;
                preview.segments[idx].freeBytes += addBytes;
                preview.segments[idx].isPendingPreview = true;

                const uint64_t remBytes = nextTotalBytes - addBytes;
                if (remBytes < PartitionSafetyGuard::kMinUnallocatedGapBytes) {
                    preview.segments.erase(
                        preview.segments.begin() + static_cast<std::ptrdiff_t>(idx + 1));
                } else {
                    preview.segments[idx + 1].offsetBytes += addBytes;
                    preview.segments[idx + 1].sizeBytes = remBytes;
                    preview.segments[idx + 1].freeBytes = remBytes;
                }
                break;
            }

            case PartitionOpKind::RenameLabel: {
                const size_t idx = FindTargetSegmentIndex(preview, op, false);
                if (idx >= preview.segments.size()) {
                    break;
                }

                std::wstring reason;
                if (!PartitionSafetyGuard::CanRename(preview.segments[idx], reason)) {
                    break;
                }

                preview.segments[idx].label = PartitionSafetyGuard::SanitizeVolumeLabel(
                    op.newLabel, preview.segments[idx].fileSystem);
                preview.segments[idx].isPendingPreview = true;
                break;
            }
        }
    }

    return preview;
}

PartitionOpExecResult PartitionEngine::ExecutePendingQueueSync(
    const std::vector<PendingPartitionOp>& queue) {
    PartitionOpExecResult out{};
    if (queue.empty()) {
        out.success = false;
        out.message = L"Hàng chờ đang trống.";
        out.detail = L"Chưa có thao tác phân vùng nào được thêm vào hàng chờ.";
        return out;
    }

    auto& bm = BackupManager::Instance();
    const std::wstring diskpartExe = GetSystem32Tool(L"diskpart.exe");
    size_t completedCount = 0;
    std::wstring detailLines;

    for (size_t stepIdx = 0; stepIdx < queue.size(); ++stepIdx) {
        if (IsPartitionCancelRequested()) {
            const std::wstring cancelMsg = L"Đã hủy thực thi hàng chờ phân vùng theo yêu cầu.";
            bm.AppendPartitionAuditLog("CANCELLED | Step " + std::to_string(stepIdx + 1) +
                                       " | Completed=" + std::to_string(completedCount));
            out.success = false;
            out.message = cancelMsg;
            out.detail = detailLines.empty() ? cancelMsg : detailLines;
            return out;
        }

        const PendingPartitionOp& op = queue[stepIdx];
        const std::wstring opSummary =
            op.summaryText.empty() ? BuildOperationSummary(op) : op.summaryText;

        // Re-scan live physical disk state before every operation to prevent stale targets
        const std::vector<PhysicalDiskInfo> liveDisks = ScanDisksSync();
        if (IsPartitionCancelRequested()) {
            const std::wstring cancelMsg = L"Đã hủy thực thi hàng chờ phân vùng theo yêu cầu.";
            bm.AppendPartitionAuditLog("CANCELLED | Step " + std::to_string(stepIdx + 1) +
                                       " | AfterScan | Completed=" + std::to_string(completedCount));
            out.success = false;
            out.message = cancelMsg;
            out.detail = detailLines.empty() ? cancelMsg : detailLines;
            return out;
        }
        const PhysicalDiskInfo* targetDisk = nullptr;
        for (const PhysicalDiskInfo& d : liveDisks) {
            if (d.diskIndex == op.diskIndex) {
                targetDisk = &d;
                break;
            }
        }

        if (targetDisk == nullptr) {
            const std::wstring errMsg =
                L"Không tìm thấy ổ đĩa vật lý Disk " + std::to_wstring(op.diskIndex) + L".";
            bm.AppendPartitionAuditLog("FAIL | Step " + std::to_string(stepIdx + 1) +
                                       " | " + WideToUtf8(opSummary) + " | " + WideToUtf8(errMsg));
            bm.LogError("partition_exec", "ScanDisksSync", ERROR_DEV_NOT_EXIST, WideToUtf8(errMsg));
            out.success = false;
            out.message = L"Không thể thực thi thao tác phân vùng.";
            out.detail = errMsg;
            return out;
        }

        const bool expectUnalloc = (op.kind == PartitionOpKind::CreateFromUnallocated);
        const size_t segIdx = FindTargetSegmentIndex(*targetDisk, op, expectUnalloc);
        if (segIdx >= targetDisk->segments.size()) {
            const std::wstring errMsg = L"Không xác định được phân vùng mục tiêu trên ổ đĩa thật.";
            bm.AppendPartitionAuditLog("FAIL | Step " + std::to_string(stepIdx + 1) +
                                       " | " + WideToUtf8(opSummary) + " | " + WideToUtf8(errMsg));
            bm.LogError("partition_exec", "FindTargetSegment", ERROR_NOT_FOUND, WideToUtf8(errMsg));
            out.success = false;
            out.message = L"Phân vùng mục tiêu đã thay đổi hoặc không còn tồn tại.";
            out.detail = errMsg;
            return out;
        }

        const PartitionSegment& seg = targetDisk->segments[segIdx];

        // --------------------------------------------------------------------
        // Direct Win32 Volume Label Rename (SetVolumeLabelW — no diskpart)
        // --------------------------------------------------------------------
        if (op.kind == PartitionOpKind::RenameLabel) {
            std::wstring guardReason;
            if (!PartitionSafetyGuard::CanRename(seg, guardReason)) {
                bm.AppendPartitionAuditLog("BLOCKED | RenameLabel | " + WideToUtf8(opSummary) +
                                           " | " + WideToUtf8(guardReason));
                out.success = false;
                out.message = L"Thao tác đổi tên bị chặn bởi lớp bảo vệ an toàn.";
                out.detail = guardReason;
                return out;
            }

            const wchar_t drive = NormalizeDriveLetter(seg.driveLetter);
            const std::wstring rootPath = std::wstring(1, drive) + L":\\";
            const std::wstring cleanLabel =
                PartitionSafetyGuard::SanitizeVolumeLabel(op.newLabel, seg.fileSystem);

            const BOOL ok = ::SetVolumeLabelW(
                rootPath.c_str(),
                cleanLabel.empty() ? nullptr : cleanLabel.c_str());
            if (!ok) {
                const DWORD err = ::GetLastError();
                const std::wstring errText = FormatWin32Error(err);
                bm.AppendPartitionAuditLog("FAIL | SetVolumeLabelW | " + WideToUtf8(rootPath) +
                                           " -> \"" + WideToUtf8(cleanLabel) + "\" | " +
                                           WideToUtf8(errText));
                bm.LogError("partition_rename", "SetVolumeLabelW", err, WideToUtf8(errText));
                bm.RecordChange("partition_rename", "Partition",
                                WideToUtf8(opSummary + L" — " + errText), false);
                out.success = false;
                out.message = L"Đổi tên nhãn phân vùng thất bại.";
                out.detail = errText;
                return out;
            }

            bm.AppendPartitionAuditLog("OK | RenameLabel | " + WideToUtf8(rootPath) +
                                       " -> \"" + WideToUtf8(cleanLabel) + "\"");
            bm.RecordChange("partition_rename", "Partition", WideToUtf8(opSummary), true);
            ++completedCount;
            if (!detailLines.empty()) {
                detailLines += L"\n";
            }
            detailLines += L"✓ " + opSummary;
            continue;
        }

        // --------------------------------------------------------------------
        // Structural Operations via Hard-Validated Hidden diskpart.exe Script
        // --------------------------------------------------------------------
        std::ostringstream script;
        std::wstring postUnicodeLabel;
        wchar_t requestedNewLetter = 0;

        if (op.kind == PartitionOpKind::Split) {
            uint64_t maxShrinkMB = 0;
            std::wstring guardReason;
            if (!PartitionSafetyGuard::CanSplit(seg, maxShrinkMB, guardReason)) {
                bm.AppendPartitionAuditLog("BLOCKED | Split | " + WideToUtf8(opSummary) +
                                           " | " + WideToUtf8(guardReason));
                out.success = false;
                out.message = L"Thao tác chia tách bị chặn bởi lớp bảo vệ an toàn.";
                out.detail = guardReason;
                return out;
            }

            if (op.newSizeMB < PartitionSafetyGuard::kMinNewPartitionMB ||
                op.newSizeMB > maxShrinkMB) {
                const std::wstring errMsg =
                    L"Dung lượng tách không hợp lệ (" + std::to_wstring(op.newSizeMB) +
                    L" MB; giới hạn an toàn: 100 MB .. " + std::to_wstring(maxShrinkMB) + L" MB).";
                bm.AppendPartitionAuditLog("BLOCKED | Split | " + WideToUtf8(opSummary) +
                                           " | " + WideToUtf8(errMsg));
                out.success = false;
                out.message = L"Dung lượng chia tách vượt giới hạn an toàn.";
                out.detail = errMsg;
                return out;
            }

            requestedNewLetter = NormalizeDriveLetter(op.newDriveLetter);
            if (requestedNewLetter != 0 && !IsDriveLetterAvailableNow(requestedNewLetter)) {
                const std::wstring errMsg =
                    L"Ký tự ổ đĩa " + std::wstring(1, requestedNewLetter) +
                    L": đã được sử dụng trên hệ thống.";
                bm.AppendPartitionAuditLog("BLOCKED | Split | " + WideToUtf8(errMsg));
                out.success = false;
                out.message = L"Trùng ký tự ổ đĩa.";
                out.detail = errMsg;
                return out;
            }

            const wchar_t srcDrive = NormalizeDriveLetter(seg.driveLetter);
            const std::wstring cleanLabel =
                PartitionSafetyGuard::SanitizeVolumeLabel(op.newLabel, L"NTFS");
            const uint64_t minShrinkMB =
                (op.newSizeMB > PartitionSafetyGuard::kMinNewPartitionMB + 16ULL)
                    ? (op.newSizeMB - 16ULL)
                    : op.newSizeMB;

            script << "select disk " << targetDisk->diskIndex << "\r\n";
            if (srcDrive != 0) {
                script << "select volume " << static_cast<char>(srcDrive) << "\r\n";
            } else {
                script << "select partition " << seg.partitionNumber << "\r\n";
            }
            script << "shrink desired=" << op.newSizeMB
                   << " minimum=" << minShrinkMB << "\r\n";
            script << "select disk " << targetDisk->diskIndex << "\r\n";
            script << "create partition primary size=" << op.newSizeMB << "\r\n";
            script << "format fs=ntfs quick";
            if (IsSafeDiskpartAsciiLabel(cleanLabel)) {
                script << " label=\"" << WideToUtf8(cleanLabel) << "\"";
            } else if (!cleanLabel.empty()) {
                postUnicodeLabel = cleanLabel;
            }
            script << "\r\n";
            if (requestedNewLetter != 0) {
                script << "assign letter=" << static_cast<char>(requestedNewLetter) << "\r\n";
            } else {
                script << "assign\r\n";
            }
            script << "exit\r\n";
        } else if (op.kind == PartitionOpKind::CreateFromUnallocated) {
            std::wstring guardReason;
            if (!PartitionSafetyGuard::CanCreateFromUnallocated(seg, guardReason)) {
                bm.AppendPartitionAuditLog("BLOCKED | CreateFromUnallocated | " +
                                           WideToUtf8(opSummary) + " | " + WideToUtf8(guardReason));
                out.success = false;
                out.message = L"Thao tác tạo phân vùng bị chặn bởi lớp bảo vệ an toàn.";
                out.detail = guardReason;
                return out;
            }

            const uint64_t availMB = seg.sizeBytes / PartitionSafetyGuard::kBytesPerMB;
            if (op.newSizeMB != 0 &&
                (op.newSizeMB < PartitionSafetyGuard::kMinNewPartitionMB || op.newSizeMB > availMB)) {
                const std::wstring errMsg =
                    L"Dung lượng phân vùng mới không hợp lệ (" + std::to_wstring(op.newSizeMB) +
                    L" MB; vùng trống khả dụng: " + std::to_wstring(availMB) + L" MB).";
                bm.AppendPartitionAuditLog("BLOCKED | CreateFromUnallocated | " + WideToUtf8(errMsg));
                out.success = false;
                out.message = L"Dung lượng phân vùng mới vượt vùng trống khả dụng.";
                out.detail = errMsg;
                return out;
            }

            requestedNewLetter = NormalizeDriveLetter(op.newDriveLetter);
            if (requestedNewLetter != 0 && !IsDriveLetterAvailableNow(requestedNewLetter)) {
                const std::wstring errMsg =
                    L"Ký tự ổ đĩa " + std::wstring(1, requestedNewLetter) +
                    L": đã được sử dụng trên hệ thống.";
                bm.AppendPartitionAuditLog("BLOCKED | CreateFromUnallocated | " + WideToUtf8(errMsg));
                out.success = false;
                out.message = L"Trùng ký tự ổ đĩa.";
                out.detail = errMsg;
                return out;
            }

            // Check if there is an earlier large unallocated gap on the same disk;
            // only pass explicit 1 MiB-aligned offset=<KB> when needed to disambiguate.
            bool hasEarlierUnalloc = false;
            for (size_t i = 0; i < segIdx; ++i) {
                if (targetDisk->segments[i].role == PartitionRole::Unallocated &&
                    targetDisk->segments[i].sizeBytes >=
                        PartitionSafetyGuard::kMinNewPartitionMB * PartitionSafetyGuard::kBytesPerMB) {
                    hasEarlierUnalloc = true;
                    break;
                }
            }

            const std::wstring cleanLabel =
                PartitionSafetyGuard::SanitizeVolumeLabel(op.newLabel, L"NTFS");

            script << "select disk " << targetDisk->diskIndex << "\r\n";
            script << "create partition primary";
            if (op.newSizeMB > 0 && op.newSizeMB + 2ULL < availMB) {
                script << " size=" << op.newSizeMB;
            }
            if (hasEarlierUnalloc) {
                const uint64_t alignedMB =
                    (seg.offsetBytes + PartitionSafetyGuard::kBytesPerMB - 1ULL) /
                    PartitionSafetyGuard::kBytesPerMB;
                script << " offset=" << (alignedMB * 1024ULL);
            }
            script << "\r\n";
            script << "format fs=ntfs quick";
            if (IsSafeDiskpartAsciiLabel(cleanLabel)) {
                script << " label=\"" << WideToUtf8(cleanLabel) << "\"";
            } else if (!cleanLabel.empty()) {
                postUnicodeLabel = cleanLabel;
            }
            script << "\r\n";
            if (requestedNewLetter != 0) {
                script << "assign letter=" << static_cast<char>(requestedNewLetter) << "\r\n";
            } else {
                script << "assign\r\n";
            }
            script << "exit\r\n";
        } else if (op.kind == PartitionOpKind::ExtendMerge) {
            uint64_t availMB = 0;
            std::wstring guardReason;
            if (!PartitionSafetyGuard::CanExtendMerge(*targetDisk, segIdx, availMB, guardReason)) {
                bm.AppendPartitionAuditLog("BLOCKED | ExtendMerge | " + WideToUtf8(opSummary) +
                                           " | " + WideToUtf8(guardReason));
                out.success = false;
                out.message = L"Thao tác gộp/mở rộng bị chặn bởi lớp bảo vệ an toàn.";
                out.detail = guardReason;
                return out;
            }

            if (op.newSizeMB != 0 && (op.newSizeMB < 16ULL || op.newSizeMB > availMB)) {
                const std::wstring errMsg =
                    L"Dung lượng mở rộng không hợp lệ (" + std::to_wstring(op.newSizeMB) +
                    L" MB; vùng trống liền kề: " + std::to_wstring(availMB) + L" MB).";
                bm.AppendPartitionAuditLog("BLOCKED | ExtendMerge | " + WideToUtf8(errMsg));
                out.success = false;
                out.message = L"Dung lượng mở rộng vượt vùng trống liền kề.";
                out.detail = errMsg;
                return out;
            }

            const wchar_t srcDrive = NormalizeDriveLetter(seg.driveLetter);
            script << "select disk " << targetDisk->diskIndex << "\r\n";
            if (srcDrive != 0) {
                script << "select volume " << static_cast<char>(srcDrive) << "\r\n";
            } else {
                script << "select partition " << seg.partitionNumber << "\r\n";
            }
            if (op.newSizeMB > 0 && op.newSizeMB + 2ULL < availMB) {
                script << "extend size=" << op.newSizeMB << "\r\n";
            } else {
                script << "extend\r\n";
            }
            script << "exit\r\n";
        }

        if (IsPartitionCancelRequested()) {
            const std::wstring cancelMsg = L"Đã hủy thực thi hàng chờ phân vùng trước khi chạy diskpart.";
            bm.AppendPartitionAuditLog("CANCELLED | PreDiskpart | " + WideToUtf8(opSummary));
            out.success = false;
            out.message = cancelMsg;
            out.detail = detailLines.empty() ? cancelMsg : detailLines;
            return out;
        }

        // Write temp diskpart script protected by RAII ScopedTempFile
        ScopedTempFile tempScript(CreateTempScriptPath());
        DWORD writeErr = 0;
        if (!WriteAsciiFileStrict(tempScript.Path(), script.str(), writeErr)) {
            const std::wstring errText = FormatWin32Error(writeErr);
            bm.AppendPartitionAuditLog("FAIL | TempScriptWrite | " + WideToUtf8(opSummary) +
                                       " | " + WideToUtf8(errText));
            bm.LogError("partition_diskpart", "CreateFileW/WriteFile", writeErr, WideToUtf8(errText));
            out.success = false;
            out.message = L"Không thể tạo tệp lệnh tạm cho diskpart.";
            out.detail = errText;
            return out;
        }

        const DWORD drivesBefore = ::GetLogicalDrives();
        const std::wstring dpArgs = L"/s \"" + tempScript.Path() + L"\"";
        const CommandResult dpRes = RunHidden(diskpartExe, dpArgs, kDiskpartTimeoutMs);
        const DWORD drivesAfter = ::GetLogicalDrives();

        const std::string outputSnippet = CompactSnippetUtf8(
            !dpRes.stderrText.empty() ? (dpRes.stdoutText + " | STDERR: " + dpRes.stderrText)
                                      : dpRes.stdoutText);

        if (!dpRes.launched || dpRes.timedOut || dpRes.exitCode != 0) {
            std::wstring errDetail;
            if (dpRes.timedOut) {
                errDetail = L"diskpart.exe hết thời gian chờ (120 giây).";
            } else if (!dpRes.launched) {
                errDetail = L"Không thể khởi chạy diskpart.exe: " + FormatWin32Error(dpRes.win32Error);
            } else {
                errDetail = L"diskpart.exe trả về mã lỗi " + std::to_wstring(dpRes.exitCode) +
                            L". " + Utf8ToWide(outputSnippet);
            }

            bm.AppendPartitionAuditLog("FAIL | diskpart | " + WideToUtf8(opSummary) +
                                       " | Exit=" + std::to_string(dpRes.exitCode) +
                                       " | " + outputSnippet);
            bm.LogError("partition_diskpart", "diskpart.exe",
                        dpRes.win32Error != 0 ? dpRes.win32Error : dpRes.exitCode,
                        outputSnippet);
            bm.RecordChange("partition_op", "Partition",
                            WideToUtf8(opSummary) + " (FAILED)", false);

            out.success = false;
            out.message = L"Thực thi phân vùng qua diskpart thất bại.";
            out.detail = errDetail;
            return out;
        }

        // Apply Unicode label via SetVolumeLabelW if requested (supports full Vietnamese diacritics)
        if (!postUnicodeLabel.empty()) {
            wchar_t createdLetter = requestedNewLetter;
            if (createdLetter == 0) {
                createdLetter = FindNewlyAssignedDriveLetter(drivesBefore, drivesAfter);
            }
            if (createdLetter != 0) {
                const std::wstring newRoot = std::wstring(1, createdLetter) + L":\\";
                ::SetVolumeLabelW(newRoot.c_str(), postUnicodeLabel.c_str());
            }
        }

        bm.AppendPartitionAuditLog("OK | diskpart | " + WideToUtf8(opSummary) +
                                   " | Exit=0 | " + outputSnippet);
        bm.RecordChange("partition_op", "Partition", WideToUtf8(opSummary), true);

        ++completedCount;
        if (!detailLines.empty()) {
            detailLines += L"\n";
        }
        detailLines += L"✓ " + opSummary;
    }

    out.success = true;
    out.message = L"Đã áp dụng thành công " + std::to_wstring(completedCount) +
                  L" thao tác phân vùng.";
    out.detail = detailLines;
    return out;
}

PartitionOpExecResult PartitionEngine::RunCleanAndTrimSync(wchar_t driveLetter, bool isSsd) {
    PartitionOpExecResult out{};
    auto& bm = BackupManager::Instance();

    if (IsPartitionCancelRequested()) {
        out.success = false;
        out.message = L"Đã hủy dọn dẹp & tối ưu TRIM theo yêu cầu.";
        out.detail = out.message;
        return out;
    }

    const wchar_t drive = NormalizeDriveLetter(driveLetter);
    if (drive == 0) {
        out.success = false;
        out.message = L"Ký tự ổ đĩa không hợp lệ.";
        out.detail = L"Vui lòng chọn một phân vùng đã được gắn ký tự ổ đĩa (C: .. Z:).";
        return out;
    }

    const std::wstring rootPath = std::wstring(1, drive) + L":\\";
    const UINT driveType = ::GetDriveTypeW(rootPath.c_str());
    if (driveType != DRIVE_FIXED) {
        out.success = false;
        out.message = L"Chỉ hỗ trợ dọn dẹp & tối ưu TRIM cho ổ cứng cố định.";
        out.detail = L"Ổ đĩa " + rootPath + L" không phải ổ cố định (DRIVE_FIXED).";
        return out;
    }

    const wchar_t osDrive = DetectOsDriveLetter();
    CleanStats cleanStats{};
    bool cleanedTempAndRecycle = false;

    if (drive == osDrive || drive == L'C') {
        cleanedTempAndRecycle = true;

        wchar_t userTemp[MAX_PATH] = {};
        const DWORD userTempLen = ::GetTempPathW(ARRAYSIZE(userTemp), userTemp);
        if (userTempLen > 0 && userTempLen < ARRAYSIZE(userTemp)) {
            CleanDirectoryContentsSafe(std::wstring(userTemp, userTempLen), 0, cleanStats);
        }

        wchar_t winDir[MAX_PATH] = {};
        const UINT winDirLen = ::GetWindowsDirectoryW(winDir, ARRAYSIZE(winDir));
        if (winDirLen > 0 && winDirLen < ARRAYSIZE(winDir)) {
            std::wstring winTemp(winDir, winDirLen);
            if (!winTemp.empty() && winTemp.back() != L'\\') {
                winTemp.push_back(L'\\');
            }
            winTemp += L"Temp";
            CleanDirectoryContentsSafe(winTemp, 0, cleanStats);
        }

        // Empty Recycle Bin silently on OS drive (already-empty returns non-S_OK, ignored safely)
        (void)::SHEmptyRecycleBinW(
            nullptr,
            rootPath.c_str(),
            SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    }

    if (IsPartitionCancelRequested()) {
        bm.AppendPartitionAuditLog("CANCELLED | CleanAndTrim | Drive=" + std::string(1, static_cast<char>(drive)) + ":");
        out.success = false;
        out.message = L"Đã hủy dọn dẹp & tối ưu TRIM theo yêu cầu.";
        out.detail = out.message;
        return out;
    }

    const bool isWin8Plus = (compat::GetWindowsVersionQuick().build >= 9200u);
    if (isSsd && !isWin8Plus) {
        out.success = false;
        out.message = L"Lệnh TRIM SSD (defrag /L) chỉ hỗ trợ từ Windows 8 trở lên.";
        out.detail = out.message;
        return out;
    }
    // SSD: strictly /L (Retrim / SSD TRIM ONLY — NEVER defragments SSD!)
    // HDD: /O on Win8+, /U /V on Win7
    const std::wstring defragExe = GetSystem32Tool(L"defrag.exe");
    const std::wstring defragArgs = isSsd
                                        ? (std::wstring(1, drive) + L": /L /V")
                                        : (isWin8Plus ? (std::wstring(1, drive) + L": /O /V")
                                                      : (std::wstring(1, drive) + L": /U /V"));
    const DWORD timeoutMs = isSsd ? kTrimTimeoutMs : kHddOptimizeTimeoutMs;

    const CommandResult defragRes = RunHidden(defragExe, defragArgs, timeoutMs);
    const std::string outSnippet = CompactSnippetUtf8(
        !defragRes.stderrText.empty()
            ? (defragRes.stdoutText + " | STDERR: " + defragRes.stderrText)
            : defragRes.stdoutText);

    const std::string modeTag = isSsd ? "SSD_TRIM(/L)" : "HDD_OPTIMIZE(/O)";
    std::ostringstream audit;
    audit << (defragRes.launched && !defragRes.timedOut && defragRes.exitCode == 0 ? "OK" : "FAIL")
          << " | CleanAndTrim | Drive=" << static_cast<char>(drive) << ":"
          << " | Mode=" << modeTag;
    if (cleanedTempAndRecycle) {
        audit << " | CleanedFiles=" << cleanStats.filesDeleted
              << " | FreedBytes=" << cleanStats.bytesFreed;
    }
    audit << " | Exit=" << defragRes.exitCode << " | " << outSnippet;
    bm.AppendPartitionAuditLog(audit.str());

    if (!defragRes.launched || defragRes.timedOut || defragRes.exitCode != 0) {
        std::wstring errDetail;
        if (defragRes.timedOut) {
            errDetail = L"Lệnh defrag.exe hết thời gian chờ.";
        } else if (!defragRes.launched) {
            errDetail = L"Không thể khởi chạy defrag.exe: " + FormatWin32Error(defragRes.win32Error);
        } else {
            errDetail = L"defrag.exe trả về mã lỗi " + std::to_wstring(defragRes.exitCode) +
                        L". " + Utf8ToWide(outSnippet);
        }

        bm.LogError("partition_trim", "defrag.exe",
                    defragRes.win32Error != 0 ? defragRes.win32Error : defragRes.exitCode,
                    outSnippet);
        bm.RecordChange("partition_trim", "Partition", audit.str(), false);

        out.success = false;
        out.message = isSsd ? L"Thực thi TRIM SSD thất bại." : L"Tối ưu ổ đĩa thất bại.";
        out.detail = errDetail;
        return out;
    }

    bm.RecordChange("partition_trim", "Partition", audit.str(), true);

    std::wostringstream msg;
    msg << (isSsd ? L"Đã hoàn tất TRIM SSD cho ổ " : L"Đã tối ưu hóa ổ ")
        << drive << L":";
    if (cleanedTempAndRecycle && cleanStats.bytesFreed > 0) {
        msg << L" (Dọn thêm " << FormatBytesHuman(cleanStats.bytesFreed) << L" tệp tạm)";
    }

    out.success = true;
    out.message = msg.str();
    out.detail = Utf8ToWide(outSnippet);
    return out;
}

PartitionAdvancedCaps PartitionEngine::QueryPartitionAdvancedCaps(
    const PhysicalDiskInfo& disk,
    const PartitionSegment& seg) {
    PartitionAdvancedCaps caps{};
    const bool isUnalloc = (seg.role == PartitionRole::Unallocated);
    const bool isProtected = PartitionSafetyGuard::IsProtectedRole(seg.role);
    const bool isOs = (seg.role == PartitionRole::OS);
    const bool isData = (seg.role == PartitionRole::Data);
    const bool isMounted = (NormalizeDriveLetter(seg.driveLetter) != 0);
    const bool isSsd = IsSsdDiskInfo(disk);
    const bool isUsb = (::_wcsicmp(disk.mediaType.c_str(), L"USB") == 0);
    const bool isNtfs = IsNtfsFileSystem(seg.fileSystem);

    // 1. Format (Data partitions ONLY)
    if (seg.isPendingPreview) {
        caps.canFormat = {false, L"Hãy áp dụng thay đổi đang chờ trước khi định dạng."};
    } else if (isOs) {
        caps.canFormat = {false, L"Khóa bảo vệ: Không thể định dạng ổ hệ điều hành."};
    } else if (isProtected) {
        caps.canFormat = {false, L"Khóa bảo vệ: Không thể định dạng phân vùng EFI/MSR/Recovery."};
    } else if (isUnalloc) {
        caps.canFormat = {false, L"Vùng trống — hãy dùng chức năng Tạo phân vùng mới."};
    } else if (seg.isLocked) {
        caps.canFormat = {false, L"Phân vùng đang được khóa bảo vệ an toàn."};
    } else if (seg.partitionNumber == 0 && !isMounted) {
        caps.canFormat = {false, L"Không xác định được số hiệu phân vùng."};
    } else {
        caps.canFormat = {true, L"Định dạng nhanh NTFS / exFAT / FAT32 (sẽ xóa sạch dữ liệu)."};
    }

    // 2. Change Drive Letter (Data partitions ONLY)
    if (seg.isPendingPreview) {
        caps.canChangeLetter = {false, L"Hãy áp dụng thay đổi đang chờ trước."};
    } else if (isOs) {
        caps.canChangeLetter = {false, L"Khóa bảo vệ: Không được đổi ký tự ổ hệ điều hành."};
    } else if (isProtected) {
        caps.canChangeLetter = {false, L"Không hỗ trợ đổi ký tự cho phân vùng EFI/MSR/Recovery."};
    } else if (isUnalloc) {
        caps.canChangeLetter = {false, L"Vùng trống chưa có phân vùng để gắn ký tự."};
    } else if (seg.isLocked) {
        caps.canChangeLetter = {false, L"Phân vùng đang được khóa bảo vệ an toàn."};
    } else if (!isMounted) {
        caps.canChangeLetter = {false, L"Phân vùng chưa có ký tự ổ đĩa để đổi."};
    } else if (PartitionSafetyGuard::GetAvailableDriveLetters().empty()) {
        caps.canChangeLetter = {false, L"Không còn ký tự ổ trống (D–Z) trên hệ thống."};
    } else {
        caps.canChangeLetter = {true, L"Đổi ký tự ổ đĩa trực tiếp sang ký tự trống (D–Z)."};
    }

    // 3. chkdsk /scan (read-only online NTFS scan)
    if (seg.isPendingPreview) {
        caps.canChkdskScan = {false, L"Phân vùng đang chờ áp dụng thay đổi."};
    } else if (!isMounted || (!isOs && !isData)) {
        caps.canChkdskScan = {false, L"Cần phân vùng OS/Data đã gắn ký tự ổ đĩa."};
    } else if (!isNtfs) {
        caps.canChkdskScan = {false, L"chkdsk /scan trực tuyến chỉ hỗ trợ định dạng NTFS."};
    } else {
        caps.canChkdskScan = {true, L"Quét kiểm tra lỗi trực tuyến (chỉ đọc, an toàn)."};
    }

    // 4. chkdsk /f (Data partitions ONLY)
    if (seg.isPendingPreview) {
        caps.canChkdskFix = {false, L"Phân vùng đang chờ áp dụng thay đổi."};
    } else if (isOs) {
        caps.canChkdskFix = {false, L"Ổ hệ điều hành cần sửa lỗi khi khởi động lại máy."};
    } else if (!isData || isProtected || isUnalloc) {
        caps.canChkdskFix = {false, L"Chỉ hỗ trợ sửa lỗi trực tiếp cho phân vùng dữ liệu."};
    } else if (seg.isLocked) {
        caps.canChkdskFix = {false, L"Phân vùng đang được khóa bảo vệ an toàn."};
    } else if (!isMounted) {
        caps.canChkdskFix = {false, L"Phân vùng chưa có ký tự ổ đĩa."};
    } else if (!IsSupportedCheckFs(seg.fileSystem)) {
        caps.canChkdskFix = {false, L"Chỉ hỗ trợ NTFS / exFAT / FAT32."};
    } else {
        caps.canChkdskFix = {true, L"Tự động sửa lỗi hệ thống tệp trên ổ dữ liệu."};
    }

    // 5. TRIM SSD (/L)
    if (compat::GetWindowsVersionQuick().build < 9200u) {
        caps.canTrimSsd = {false, L"Lệnh TRIM (defrag /L) chỉ hỗ trợ từ Windows 8 trở lên."};
    } else if (seg.isPendingPreview) {
        caps.canTrimSsd = {false, L"Phân vùng đang chờ áp dụng thay đổi."};
    } else if (!isMounted || (!isOs && !isData)) {
        caps.canTrimSsd = {false, L"Cần phân vùng OS/Data đã gắn ký tự ổ đĩa."};
    } else if (!isSsd) {
        caps.canTrimSsd = {false, L"Không phải ổ SSD/NVMe — hãy dùng tối ưu HDD."};
    } else if (!seg.supportsTrim) {
        caps.canTrimSsd = {false, L"Ổ đĩa chưa báo hỗ trợ TRIM hoặc cần quyền quản trị."};
    } else {
        caps.canTrimSsd = {true, L"Gửi lệnh TRIM (Retrim /L) giúp SSD duy trì tốc độ ghi."};
    }

    // 6. Defrag HDD (/O)
    if (seg.isPendingPreview) {
        caps.canDefragHdd = {false, L"Phân vùng đang chờ áp dụng thay đổi."};
    } else if (!isMounted || (!isOs && !isData)) {
        caps.canDefragHdd = {false, L"Cần phân vùng OS/Data đã gắn ký tự ổ đĩa."};
    } else if (isSsd) {
        caps.canDefragHdd = {false, L"Tuyệt đối không chống phân mảnh SSD — chỉ dùng TRIM."};
    } else if (isUsb) {
        caps.canDefragHdd = {false, L"Không khuyến nghị chống phân mảnh thiết bị USB/SD."};
    } else {
        caps.canDefragHdd = {true, L"Chống phân mảnh & tối ưu hóa ổ cứng cơ (HDD)."};
    }

    // 7. Split / Create
    if (isUnalloc) {
        caps.canSplit.supported = PartitionSafetyGuard::CanCreateFromUnallocated(seg, caps.canSplit.reason);
    } else {
        uint64_t maxShrinkMB = 0;
        caps.canSplit.supported = PartitionSafetyGuard::CanSplit(seg, maxShrinkMB, caps.canSplit.reason);
    }

    // 8. Merge / Extend
    size_t segIdx = disk.segments.size();
    for (size_t i = 0; i < disk.segments.size(); ++i) {
        if (disk.segments[i].offsetBytes == seg.offsetBytes &&
            disk.segments[i].partitionNumber == seg.partitionNumber &&
            disk.segments[i].driveLetter == seg.driveLetter) {
            segIdx = i;
            break;
        }
    }
    if (segIdx < disk.segments.size()) {
        uint64_t availMB = 0;
        caps.canMerge.supported = PartitionSafetyGuard::CanExtendMerge(disk, segIdx, availMB, caps.canMerge.reason);
    } else {
        caps.canMerge = {false, L"Không xác định được vị trí phân vùng liền kề."};
    }

    // 9. 4K Alignment check
    if (isUnalloc) {
        caps.canCheck4k = {false, L"Vùng trống chưa có phân vùng để kiểm tra 4K."};
    } else if (seg.isPendingPreview) {
        caps.canCheck4k = {false, L"Chưa áp dụng lên ổ đĩa thật để đo offset 4K."};
    } else if (seg.is4kAligned) {
        caps.canCheck4k = {true, L"Đã căn chỉnh chuẩn 4K (offset chia hết 4096 byte)."};
    } else {
        caps.canCheck4k = {true, L"Cảnh báo: Phân vùng lệch 4K — hiệu năng ghi có thể giảm."};
    }

    return caps;
}

PartitionOpExecResult PartitionEngine::FormatPartitionSync(
    int diskIndex,
    int partitionNumber,
    wchar_t driveLetter,
    const std::wstring& fsType,
    const std::wstring& label) {
    PartitionOpExecResult out{};
    auto& bm = BackupManager::Instance();

    if (IsPartitionCancelRequested()) {
        out.message = L"Đã hủy thao tác định dạng.";
        out.detail = out.message;
        return out;
    }

    const std::wstring normFs = NormalizeAllowedFormatFs(fsType);
    if (normFs.empty()) {
        out.message = L"Hệ thống tệp không hợp lệ.";
        out.detail = L"Chỉ hỗ trợ định dạng nhanh NTFS, exFAT hoặc FAT32.";
        return out;
    }

    const wchar_t reqLetter = NormalizeDriveLetter(driveLetter);
    const wchar_t osDrive = DetectOsDriveLetter();
    if (reqLetter != 0 && (reqLetter == osDrive || reqLetter == L'C')) {
        bm.AppendPartitionAuditLog("BLOCKED | Format | Attempted OS drive " + std::string(1, static_cast<char>(reqLetter)) + ":");
        out.message = L"Từ chối thao tác vì an toàn.";
        out.detail = L"Tuyệt đối không được định dạng ổ hệ điều hành (" + std::wstring(1, osDrive) + L":).";
        return out;
    }

    if (diskIndex < 0) {
        out.message = L"Chỉ số ổ đĩa không hợp lệ.";
        out.detail = L"Không thể xác định ổ đĩa mục tiêu.";
        return out;
    }

    const std::vector<PhysicalDiskInfo> liveDisks = ScanDisksSync();
    const PhysicalDiskInfo* targetDisk = nullptr;
    for (const auto& d : liveDisks) {
        if (static_cast<int>(d.diskIndex) == diskIndex) {
            targetDisk = &d;
            break;
        }
    }
    if (!targetDisk) {
        out.message = L"Không tìm thấy ổ đĩa vật lý mục tiêu.";
        out.detail = L"Disk " + std::to_wstring(diskIndex) + L" không còn kết nối.";
        return out;
    }

    const PartitionSegment* targetSeg = nullptr;
    for (const auto& s : targetDisk->segments) {
        if (s.role == PartitionRole::Unallocated) {
            continue;
        }
        if (reqLetter != 0 && NormalizeDriveLetter(s.driveLetter) == reqLetter) {
            targetSeg = &s;
            break;
        }
        if (partitionNumber > 0 && static_cast<int>(s.partitionNumber) == partitionNumber) {
            targetSeg = &s;
            break;
        }
    }
    if (!targetSeg) {
        out.message = L"Không tìm thấy phân vùng mục tiêu.";
        out.detail = L"Phân vùng có thể đã thay đổi trạng thái — hãy làm mới danh sách ổ đĩa.";
        return out;
    }

    const wchar_t liveLetter = NormalizeDriveLetter(targetSeg->driveLetter);
    if (targetSeg->role == PartitionRole::OS || liveLetter == osDrive || liveLetter == L'C') {
        bm.AppendPartitionAuditLog("BLOCKED | Format | OS partition on Disk " + std::to_string(diskIndex));
        out.message = L"Từ chối định dạng ổ hệ điều hành.";
        out.detail = L"Sora Utility khóa cứng không cho phép định dạng phân vùng Windows.";
        return out;
    }
    if (PartitionSafetyGuard::IsProtectedRole(targetSeg->role) || targetSeg->isLocked) {
        bm.AppendPartitionAuditLog("BLOCKED | Format | Protected/Locked partition Disk " +
                                   std::to_string(diskIndex) + " #" + std::to_string(targetSeg->partitionNumber));
        out.message = L"Từ chối định dạng phân vùng được bảo vệ.";
        out.detail = L"Không được định dạng phân vùng EFI, MSR, Recovery hoặc ổ Dynamic đang khóa.";
        return out;
    }

    const std::wstring cleanLabel = PartitionSafetyGuard::SanitizeVolumeLabel(label, normFs);
    std::wstring postUnicodeLabel;
    std::string fsLower = WideToUtf8(normFs);
    std::transform(fsLower.begin(), fsLower.end(), fsLower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

    std::ostringstream script;
    script << "select disk " << targetDisk->diskIndex << "\r\n";
    if (liveLetter != 0) {
        script << "select volume " << static_cast<char>(liveLetter) << "\r\n";
    } else {
        script << "select partition " << targetSeg->partitionNumber << "\r\n";
    }
    script << "format fs=" << fsLower << " quick";
    if (IsSafeDiskpartAsciiLabel(cleanLabel)) {
        script << " label=\"" << WideToUtf8(cleanLabel) << "\"";
    } else if (!cleanLabel.empty()) {
        postUnicodeLabel = cleanLabel;
    }
    script << "\r\nexit\r\n";

    ScopedTempFile tempScript(CreateTempScriptPath());
    DWORD writeErr = 0;
    if (!WriteAsciiFileStrict(tempScript.Path(), script.str(), writeErr)) {
        const std::wstring errText = FormatWin32Error(writeErr);
        bm.LogError("partition_format", "WriteAsciiFileStrict", writeErr, WideToUtf8(errText));
        out.message = L"Không thể tạo tệp lệnh tạm cho diskpart.";
        out.detail = errText;
        return out;
    }

    const std::wstring dpExe = GetSystem32Tool(L"diskpart.exe");
    const CommandResult dpRes = RunHidden(dpExe, L"/s \"" + tempScript.Path() + L"\"", kDiskpartTimeoutMs);
    const std::string snippet = CompactSnippetUtf8(
        !dpRes.stderrText.empty() ? (dpRes.stdoutText + " | STDERR: " + dpRes.stderrText) : dpRes.stdoutText);

    const std::string summary = "Format | Disk=" + std::to_string(targetDisk->diskIndex) +
                                " Part=" + std::to_string(targetSeg->partitionNumber) +
                                " Drive=" + (liveLetter ? std::string(1, static_cast<char>(liveLetter)) + ":" : "none") +
                                " FS=" + WideToUtf8(normFs) +
                                " Label=\"" + WideToUtf8(cleanLabel) + "\"";
    bm.AppendPartitionAuditLog((dpRes.launched && !dpRes.timedOut && dpRes.exitCode == 0 ? "OK | " : "FAIL | ") +
                               summary + " | Exit=" + std::to_string(dpRes.exitCode) + " | " + snippet);

    if (!dpRes.launched || dpRes.timedOut || dpRes.exitCode != 0) {
        bm.LogError("partition_format", "diskpart.exe",
                    dpRes.win32Error != 0 ? dpRes.win32Error : dpRes.exitCode, snippet);
        bm.RecordChange("partition_format", "Partition", summary + " (FAILED)", false);
        out.message = L"Định dạng phân vùng thất bại.";
        out.detail = dpRes.timedOut
                         ? L"diskpart.exe hết thời gian chờ (120 giây)."
                         : (dpRes.launched
                                ? (L"diskpart.exe mã lỗi " + std::to_wstring(dpRes.exitCode) + L". " + Utf8ToWide(snippet))
                                : FormatWin32Error(dpRes.win32Error));
        return out;
    }

    if (!postUnicodeLabel.empty() && liveLetter != 0) {
        const std::wstring rootPath = std::wstring(1, liveLetter) + L":\\";
        ::SetVolumeLabelW(rootPath.c_str(), postUnicodeLabel.c_str());
    }

    bm.RecordChange("partition_format", "Partition", summary, true);
    out.success = true;
    out.message = L"Đã định dạng nhanh phân vùng " +
                  (liveLetter ? (std::wstring(1, liveLetter) + L":") : (L"#" + std::to_wstring(targetSeg->partitionNumber))) +
                  L" sang " + normFs + L".";
    out.detail = Utf8ToWide(snippet);
    return out;
}

PartitionOpExecResult PartitionEngine::ChangeDriveLetterSync(
    int diskIndex,
    int partitionNumber,
    wchar_t oldLetter,
    wchar_t newLetter) {
    PartitionOpExecResult out{};
    auto& bm = BackupManager::Instance();

    const wchar_t oldNorm = NormalizeDriveLetter(oldLetter);
    const wchar_t newNorm = NormalizeDriveLetter(newLetter);
    const wchar_t osDrive = DetectOsDriveLetter();

    if (newNorm < L'D' || newNorm > L'Z') {
        out.message = L"Ký tự ổ đĩa mới không hợp lệ.";
        out.detail = L"Chỉ cho phép gán ký tự từ D: đến Z:.";
        return out;
    }
    if (oldNorm != 0 && (oldNorm == osDrive || oldNorm == L'C')) {
        bm.AppendPartitionAuditLog("BLOCKED | ChangeLetter | Attempted OS drive " + std::string(1, static_cast<char>(oldNorm)) + ":");
        out.message = L"Từ chối đổi ký tự ổ hệ điều hành.";
        out.detail = L"Không được đổi ký tự của ổ chứa Windows (" + std::wstring(1, osDrive) + L":).";
        return out;
    }
    if (oldNorm == newNorm) {
        out.message = L"Ký tự mới trùng với ký tự hiện tại.";
        out.detail = L"Vui lòng chọn một ký tự ổ đĩa khác.";
        return out;
    }
    if (!IsDriveLetterAvailableNow(newNorm)) {
        out.message = L"Ký tự ổ đĩa đã được sử dụng.";
        out.detail = L"Ổ " + std::wstring(1, newNorm) + L": đang gắn với thiết bị khác.";
        return out;
    }
    if (diskIndex < 0) {
        out.message = L"Chỉ số ổ đĩa không hợp lệ.";
        out.detail = L"Không thể xác định ổ đĩa mục tiêu.";
        return out;
    }

    const std::vector<PhysicalDiskInfo> liveDisks = ScanDisksSync();
    const PhysicalDiskInfo* targetDisk = nullptr;
    for (const auto& d : liveDisks) {
        if (static_cast<int>(d.diskIndex) == diskIndex) {
            targetDisk = &d;
            break;
        }
    }
    if (!targetDisk) {
        out.message = L"Không tìm thấy ổ đĩa vật lý mục tiêu.";
        out.detail = L"Disk " + std::to_wstring(diskIndex) + L" không còn kết nối.";
        return out;
    }

    const PartitionSegment* targetSeg = nullptr;
    for (const auto& s : targetDisk->segments) {
        if (s.role == PartitionRole::Unallocated) {
            continue;
        }
        if (oldNorm != 0 && NormalizeDriveLetter(s.driveLetter) == oldNorm) {
            targetSeg = &s;
            break;
        }
        if (partitionNumber > 0 && static_cast<int>(s.partitionNumber) == partitionNumber) {
            targetSeg = &s;
            break;
        }
    }
    if (!targetSeg) {
        out.message = L"Không tìm thấy phân vùng mục tiêu.";
        out.detail = L"Hãy làm mới danh sách ổ đĩa trước khi thử lại.";
        return out;
    }

    const wchar_t liveOld = NormalizeDriveLetter(targetSeg->driveLetter);
    if (targetSeg->role != PartitionRole::Data || targetSeg->isLocked ||
        liveOld == osDrive || liveOld == L'C') {
        bm.AppendPartitionAuditLog("BLOCKED | ChangeLetter | Protected/OS/Locked Disk " +
                                   std::to_string(diskIndex) + " #" + std::to_string(targetSeg->partitionNumber));
        out.message = L"Từ chối đổi ký tự phân vùng được bảo vệ.";
        out.detail = L"Chỉ hỗ trợ đổi ký tự ổ đĩa cho phân vùng dữ liệu (Data).";
        return out;
    }

    std::ostringstream script;
    script << "select disk " << targetDisk->diskIndex << "\r\n";
    if (liveOld != 0) {
        script << "select volume " << static_cast<char>(liveOld) << "\r\n";
    } else {
        script << "select partition " << targetSeg->partitionNumber << "\r\n";
    }
    script << "assign letter=" << static_cast<char>(newNorm) << "\r\n";
    script << "exit\r\n";

    ScopedTempFile tempScript(CreateTempScriptPath());
    DWORD writeErr = 0;
    if (!WriteAsciiFileStrict(tempScript.Path(), script.str(), writeErr)) {
        const std::wstring errText = FormatWin32Error(writeErr);
        bm.LogError("partition_letter", "WriteAsciiFileStrict", writeErr, WideToUtf8(errText));
        out.message = L"Không thể tạo tệp lệnh tạm cho diskpart.";
        out.detail = errText;
        return out;
    }

    const std::wstring dpExe = GetSystem32Tool(L"diskpart.exe");
    const CommandResult dpRes = RunHidden(dpExe, L"/s \"" + tempScript.Path() + L"\"", kDiskpartTimeoutMs);
    const std::string snippet = CompactSnippetUtf8(
        !dpRes.stderrText.empty() ? (dpRes.stdoutText + " | STDERR: " + dpRes.stderrText) : dpRes.stdoutText);

    const std::string summary = "ChangeLetter | Disk=" + std::to_string(targetDisk->diskIndex) +
                                " Part=" + std::to_string(targetSeg->partitionNumber) +
                                " " + (liveOld ? std::string(1, static_cast<char>(liveOld)) + ":" : "none") +
                                " -> " + std::string(1, static_cast<char>(newNorm)) + ":";
    bm.AppendPartitionAuditLog((dpRes.launched && !dpRes.timedOut && dpRes.exitCode == 0 ? "OK | " : "FAIL | ") +
                               summary + " | Exit=" + std::to_string(dpRes.exitCode) + " | " + snippet);

    if (!dpRes.launched || dpRes.timedOut || dpRes.exitCode != 0) {
        bm.LogError("partition_letter", "diskpart.exe",
                    dpRes.win32Error != 0 ? dpRes.win32Error : dpRes.exitCode, snippet);
        bm.RecordChange("partition_letter", "Partition", summary + " (FAILED)", false);
        out.message = L"Đổi ký tự ổ đĩa thất bại.";
        out.detail = dpRes.timedOut
                         ? L"diskpart.exe hết thời gian chờ (120 giây)."
                         : (dpRes.launched
                                ? (L"diskpart.exe mã lỗi " + std::to_wstring(dpRes.exitCode) + L". " + Utf8ToWide(snippet))
                                : FormatWin32Error(dpRes.win32Error));
        return out;
    }

    bm.RecordChange("partition_letter", "Partition", summary, true);
    out.success = true;
    out.message = L"Đã đổi ký tự ổ " +
                  (liveOld ? (std::wstring(1, liveOld) + L":") : L"mới") +
                  L" sang " + std::wstring(1, newNorm) + L":.";
    out.detail = Utf8ToWide(snippet);
    return out;
}

PartitionOpExecResult PartitionEngine::RunChkdskSync(wchar_t driveLetter, bool fixErrors) {
    PartitionOpExecResult out{};
    auto& bm = BackupManager::Instance();

    const wchar_t drive = NormalizeDriveLetter(driveLetter);
    if (drive == 0) {
        out.message = L"Ký tự ổ đĩa không hợp lệ.";
        out.detail = L"Vui lòng chọn phân vùng đã gắn ký tự ổ đĩa (C: .. Z:).";
        return out;
    }

    const std::wstring rootPath = std::wstring(1, drive) + L":\\";
    if (::GetDriveTypeW(rootPath.c_str()) != DRIVE_FIXED) {
        out.message = L"Chỉ hỗ trợ kiểm tra lỗi trên ổ cứng cố định.";
        out.detail = L"Ổ " + rootPath + L" không phải DRIVE_FIXED.";
        return out;
    }

    const wchar_t osDrive = DetectOsDriveLetter();
    if (fixErrors && (drive == osDrive || drive == L'C')) {
        bm.AppendPartitionAuditLog("BLOCKED | chkdsk /f | OS drive " + std::string(1, static_cast<char>(drive)) + ":");
        out.message = L"Không chạy chkdsk /f trực tiếp trên ổ hệ điều hành.";
        out.detail = L"Hãy dùng chế độ Kiểm tra lỗi (/scan chỉ đọc) cho ổ chứa Windows.";
        return out;
    }

    wchar_t fsBuf[MAX_PATH + 1] = {};
    if (!::GetVolumeInformationW(rootPath.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fsBuf, ARRAYSIZE(fsBuf))) {
        const DWORD err = ::GetLastError();
        out.message = L"Không đọc được thông tin hệ thống tệp.";
        out.detail = FormatWin32Error(err);
        return out;
    }
    const std::wstring fsName(fsBuf);

    if (!fixErrors && !IsNtfsFileSystem(fsName)) {
        out.message = L"chkdsk /scan chỉ hỗ trợ NTFS.";
        out.detail = L"Phân vùng " + std::wstring(1, drive) + L": đang là " + fsName + L".";
        return out;
    }
    if (fixErrors && !IsSupportedCheckFs(fsName)) {
        out.message = L"Hệ thống tệp chưa được hỗ trợ sửa lỗi.";
        out.detail = L"Phân vùng " + std::wstring(1, drive) + L": đang là " + fsName + L".";
        return out;
    }

    // Double-check live role for destructive /f fix mode
    if (fixErrors) {
        const auto liveDisks = ScanDisksSync();
        for (const auto& d : liveDisks) {
            for (const auto& s : d.segments) {
                if (NormalizeDriveLetter(s.driveLetter) == drive) {
                    if (s.role != PartitionRole::Data || s.isLocked) {
                        bm.AppendPartitionAuditLog("BLOCKED | chkdsk /f | Protected/Locked " + std::string(1, static_cast<char>(drive)) + ":");
                        out.message = L"Từ chối sửa lỗi trên phân vùng được bảo vệ.";
                        out.detail = L"Chỉ cho phép chạy chkdsk /f trên phân vùng dữ liệu (Data).";
                        return out;
                    }
                }
            }
        }
    }

    const std::wstring chkdskExe = GetSystem32Tool(L"chkdsk.exe");
    const std::wstring args = std::wstring(1, drive) + (fixErrors ? L": /f" : L": /scan");
    const CommandResult res = RunHidden(chkdskExe, args, kChkdskTimeoutMs);
    const std::string snippet = CompactSnippetUtf8(
        !res.stderrText.empty() ? (res.stdoutText + " | STDERR: " + res.stderrText) : res.stdoutText);

    const std::string modeTag = fixErrors ? "/f" : "/scan";
    const std::string summary = "chkdsk " + std::string(1, static_cast<char>(drive)) + ": " + modeTag;

    // chkdsk exit codes: 0 = no errors, 1 = errors found & fixed (/f), 2 = cleanup performed, 3 = could not check
    const bool ok = res.launched && !res.timedOut && (res.exitCode == 0 || (fixErrors && (res.exitCode == 1 || res.exitCode == 2)));
    bm.AppendPartitionAuditLog((ok ? "OK | " : "FAIL | ") + summary +
                               " | Exit=" + std::to_string(res.exitCode) + " | " + snippet);

    if (!ok) {
        bm.LogError("partition_chkdsk", "chkdsk.exe",
                    res.win32Error != 0 ? res.win32Error : res.exitCode, snippet);
        bm.RecordChange("partition_chkdsk", "Partition", summary + " (FAILED)", false);
        if (res.timedOut) {
            out.message = L"Kiểm tra ổ đĩa hết thời gian chờ.";
            out.detail = L"chkdsk.exe quá 180 giây (ổ đĩa có thể đang bị ứng dụng khác khóa).";
        } else if (!res.launched) {
            out.message = L"Không thể khởi chạy chkdsk.exe.";
            out.detail = FormatWin32Error(res.win32Error);
        } else if (res.exitCode == 3) {
            out.message = L"Ổ đĩa đang bận hoặc không thể khóa để sửa lỗi.";
            out.detail = L"Hãy đóng các ứng dụng đang mở tệp trên ổ " + std::wstring(1, drive) + L": rồi thử lại.";
        } else {
            out.message = fixErrors ? L"Sửa lỗi ổ đĩa chưa hoàn tất." : L"Phát hiện lỗi trên hệ thống tệp.";
            out.detail = L"chkdsk mã " + std::to_wstring(res.exitCode) + L". " + Utf8ToWide(snippet);
        }
        return out;
    }

    bm.RecordChange("partition_chkdsk", "Partition", summary, true);
    out.success = true;
    out.message = fixErrors
                      ? (L"Hoàn tất kiểm tra & sửa lỗi ổ " + std::wstring(1, drive) + L":.")
                      : (L"Ổ " + std::wstring(1, drive) + L": không phát hiện lỗi (chkdsk /scan).");
    out.detail = Utf8ToWide(snippet);
    return out;
}

} // namespace volt
