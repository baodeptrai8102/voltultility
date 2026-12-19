#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/IconBitmapCache.h"

#include "core/Win32Guards.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

namespace volt {
namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset(T* ptr = nullptr) noexcept {
        if (ptr_) {
            ptr_->Release();
        }
        ptr_ = ptr;
    }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

class ScopedFindHandle {
public:
    explicit ScopedFindHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedFindHandle() noexcept {
        if (h_ != INVALID_HANDLE_VALUE && h_ != nullptr) {
            ::FindClose(h_);
        }
    }

    ScopedFindHandle(const ScopedFindHandle&) = delete;
    ScopedFindHandle& operator=(const ScopedFindHandle&) = delete;

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != INVALID_HANDLE_VALUE && h_ != nullptr; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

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

std::wstring ToLowerWide(std::wstring_view sv) {
    std::wstring out;
    out.reserve(sv.size());
    for (wchar_t ch : sv) {
        out.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

bool EndsWithIgnoreCase(std::wstring_view text, std::wstring_view suffix) noexcept {
    if (suffix.empty() || text.size() < suffix.size()) {
        return false;
    }
    const size_t offset = text.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(text[offset + i])) !=
            std::towlower(static_cast<wint_t>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

std::wstring StripOuterQuotes(std::wstring_view sv) {
    std::wstring s = TrimWide(sv);
    while (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = TrimWide(std::wstring_view(s).substr(1, s.size() - 2));
    }
    return s;
}

std::wstring ExpandEnvVars(const std::wstring& input) {
    if (input.find(L'%') == std::wstring::npos) {
        return input;
    }
    const DWORD needed = ::ExpandEnvironmentStringsW(input.c_str(), nullptr, 0);
    if (needed == 0 || needed > 32768) {
        return input;
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = ::ExpandEnvironmentStringsW(input.c_str(), buf.data(), needed);
    if (written == 0 || written > needed) {
        return input;
    }
    if (written > 0 && buf[written - 1] == L'\0') {
        buf.resize(written - 1);
    } else {
        buf.resize(written);
    }
    return buf;
}

bool PathIsExistingFile(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool PathIsExistingDir(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool TryParseSignedInt(std::wstring_view sv, int& outVal) noexcept {
    const std::wstring trimmed = TrimWide(sv);
    if (trimmed.empty()) {
        return false;
    }
    size_t idx = 0;
    bool neg = false;
    if (trimmed[0] == L'-') {
        neg = true;
        idx = 1;
    } else if (trimmed[0] == L'+') {
        idx = 1;
    }
    if (idx >= trimmed.size()) {
        return false;
    }
    long long acc = 0;
    for (; idx < trimmed.size(); ++idx) {
        const wchar_t ch = trimmed[idx];
        if (ch < L'0' || ch > L'9') {
            return false;
        }
        acc = acc * 10 + (ch - L'0');
        if (acc > 1000000LL) {
            return false;
        }
    }
    outVal = static_cast<int>(neg ? -acc : acc);
    return true;
}

// Parses iconSpec like `"C:\App\app.exe",0`, `C:\App\app.exe,-101`, or `"C:\App\icon.ico"`
void ParseIconSpec(const std::wstring& rawSpec, std::wstring& outPath, int& outIndex) {
    outPath.clear();
    outIndex = 0;

    std::wstring s = TrimWide(rawSpec);
    if (s.empty()) {
        return;
    }

    // Check for trailing `,iconIndex` (outside quotes or at end)
    const size_t lastComma = s.rfind(L',');
    if (lastComma != std::wstring::npos && lastComma + 1 < s.size()) {
        std::wstring_view rightPart = std::wstring_view(s).substr(lastComma + 1);
        // Strip accidental trailing quote if someone wrote `"C:\foo.exe,0"`
        std::wstring rightClean = TrimWide(rightPart);
        if (!rightClean.empty() && rightClean.back() == L'"') {
            rightClean.pop_back();
        }
        int parsedIdx = 0;
        if (TryParseSignedInt(rightClean, parsedIdx)) {
            outIndex = parsedIdx;
            s = s.substr(0, lastComma);
        }
    }

    outPath = ExpandEnvVars(StripOuterQuotes(s));
}

// Resolves a command-line string or path (quoted or unquoted with spaces) to an existing file/dir
std::wstring ExtractExistingPathFromCommandOrPath(const std::wstring& rawInput) {
    std::wstring s = TrimWide(rawInput);
    if (s.empty()) {
        return {};
    }

    // Quoted path at start: `"C:\Program Files\App\app.exe" --arg`
    if (s.front() == L'"') {
        const size_t closeQuote = s.find(L'"', 1);
        if (closeQuote != std::wstring::npos) {
            const std::wstring inner = ExpandEnvVars(TrimWide(std::wstring_view(s).substr(1, closeQuote - 1)));
            if (PathIsExistingFile(inner) || PathIsExistingDir(inner)) {
                return inner;
            }
        }
    }

    const std::wstring expanded = ExpandEnvVars(StripOuterQuotes(s));
    if (PathIsExistingFile(expanded) || PathIsExistingDir(expanded)) {
        return expanded;
    }

    // Unquoted command line with args (try progressively shorter prefixes at spaces)
    size_t pos = expanded.size();
    while ((pos = expanded.rfind(L' ', pos)) != std::wstring::npos) {
        const std::wstring prefix = TrimWide(std::wstring_view(expanded).substr(0, pos));
        if (PathIsExistingFile(prefix) || PathIsExistingDir(prefix)) {
            return prefix;
        }
        if (pos == 0) {
            break;
        }
        --pos;
    }

    return {};
}

bool IsLikelyUninstallerOrHelperExe(const std::wstring& lowerFileName) noexcept {
    static constexpr std::array<std::wstring_view, 10> kAvoid = {
        L"unins", L"uninst", L"uninstall", L"setup", L"update",
        L"updater", L"crash", L"helper", L"vcredist", L"redist"
    };
    for (const auto& kw : kAvoid) {
        if (lowerFileName.find(kw) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

std::wstring FindBestExeInFolder(const std::wstring& folderPath) {
    std::wstring base = folderPath;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) {
        base.pop_back();
    }
    if (base.empty()) {
        return {};
    }

    const std::wstring pattern = base + L"\\*.exe";
    WIN32_FIND_DATAW ffd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &ffd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return {};
    }

    std::wstring fallbackExe;
    int checked = 0;
    do {
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        const std::wstring fileName(ffd.cFileName);
        const std::wstring fullPath = base + L"\\" + fileName;
        const std::wstring lowerName = ToLowerWide(fileName);

        if (!IsLikelyUninstallerOrHelperExe(lowerName)) {
            return fullPath;
        }
        if (fallbackExe.empty()) {
            fallbackExe = fullPath;
        }
        ++checked;
    } while (checked < 32 && ::FindNextFileW(hFind.Get(), &ffd));

    return fallbackExe;
}

ScopedIcon ExtractHIconFromFileSpec(const std::wstring& filePath, int iconIndex) {
    if (!PathIsExistingFile(filePath)) {
        return {};
    }

    // Direct .ico file load preserves 32x32+ RGBA icons cleanly
    if (EndsWithIgnoreCase(filePath, L".ico")) {
        ScopedIcon loaded(static_cast<HICON>(::LoadImageW(
            nullptr,
            filePath.c_str(),
            IMAGE_ICON,
            32,
            32,
            LR_LOADFROMFILE | LR_DEFAULTSIZE)));
        if (loaded) {
            return loaded;
        }
    }

    // ExtractIconExW for .exe / .dll / .ico resource indices
    {
        ScopedIcon largeIcon;
        ScopedIcon smallIcon;
        const UINT count = ::ExtractIconExW(filePath.c_str(), iconIndex, largeIcon.Put(), smallIcon.Put(), 1);
        if (count > 0) {
            if (largeIcon) {
                return largeIcon;
            }
            if (smallIcon) {
                return smallIcon;
            }
        }
    }

    // Retry index 0 if a non-zero index failed
    if (iconIndex != 0) {
        ScopedIcon largeIcon;
        ScopedIcon smallIcon;
        const UINT count = ::ExtractIconExW(filePath.c_str(), 0, largeIcon.Put(), smallIcon.Put(), 1);
        if (count > 0) {
            if (largeIcon) {
                return largeIcon;
            }
            if (smallIcon) {
                return smallIcon;
            }
        }
    }

    // Shell large icon fallback
    SHFILEINFOW sfi{};
    if (::SHGetFileInfoW(filePath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) != 0 &&
        sfi.hIcon != nullptr) {
        return ScopedIcon(sfi.hIcon);
    }

    return {};
}

ScopedIcon ExtractHIconFromFallback(const std::wstring& exeOrFolderFallback) {
    const std::wstring resolved = ExtractExistingPathFromCommandOrPath(exeOrFolderFallback);
    if (resolved.empty()) {
        return {};
    }

    std::wstring targetFile;
    if (PathIsExistingFile(resolved)) {
        targetFile = resolved;
    } else if (PathIsExistingDir(resolved)) {
        targetFile = FindBestExeInFolder(resolved);
    }

    if (targetFile.empty()) {
        return {};
    }

    SHFILEINFOW sfi{};
    if (::SHGetFileInfoW(targetFile.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) != 0 &&
        sfi.hIcon != nullptr) {
        return ScopedIcon(sfi.hIcon);
    }

    return ExtractHIconFromFileSpec(targetFile, 0);
}

ScopedGdiObject ExtractHBitmapFromUwpAumid(const std::wstring& uwpAumid) {
    if (uwpAumid.empty()) {
        return {};
    }

    const std::wstring parsingPath = L"shell:AppsFolder\\" + uwpAumid;
    ComPtr<IShellItem> shellItem;
    if (FAILED(::SHCreateItemFromParsingName(
            parsingPath.c_str(),
            nullptr,
            IID_PPV_ARGS(shellItem.Put()))) || !shellItem) {
        return {};
    }

    ComPtr<IShellItemImageFactory> imgFactory;
    if (FAILED(shellItem->QueryInterface(IID_PPV_ARGS(imgFactory.Put()))) || !imgFactory) {
        return {};
    }

    HBITMAP rawBmp = nullptr;
    const SIZE reqSize{36, 36};
    const HRESULT hr = imgFactory->GetImage(reqSize, SIIGBF_ICONONLY, &rawBmp);
    ScopedGdiObject bmp(rawBmp);
    if (FAILED(hr) || !bmp) {
        return {};
    }
    return bmp;
}

bool ConvertWicSourceToPbgra(IWICImagingFactory* wicFactory,
                             IWICBitmapSource* source,
                             PreloadedIconPixels& outPixels) {
    outPixels = {};
    if (!wicFactory || !source) {
        return false;
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wicFactory->CreateFormatConverter(converter.Put())) || !converter) {
        return false;
    }

    if (FAILED(converter->Initialize(
            source,
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeMedianCut))) {
        return false;
    }

    UINT w = 0;
    UINT h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0 || w > 512 || h > 512) {
        return false;
    }

    const UINT stride = w * 4u;
    const UINT totalBytes = stride * h;
    std::vector<uint8_t> buf(totalBytes, 0);
    if (FAILED(converter->CopyPixels(nullptr, stride, totalBytes, buf.data()))) {
        return false;
    }

    outPixels.width = w;
    outPixels.height = h;
    outPixels.pbgra = std::move(buf);
    outPixels.valid = true;
    return true;
}

PreloadedIconPixels DecodeIconToRawPixels(IWICImagingFactory* wicFactory,
                                          const std::wstring& iconSpec,
                                          const std::wstring& exeOrFolderFallback,
                                          const std::wstring& uwpAumid) {
    PreloadedIconPixels pixels{};
    if (!wicFactory) {
        return pixels;
    }

    // Step 1: Parse iconSpec (strip quotes, split `,iconIndex`, expand env vars, ExtractIconExW / LoadImageW)
    ScopedIcon hIcon;
    if (!iconSpec.empty()) {
        std::wstring specPath;
        int iconIndex = 0;
        ParseIconSpec(iconSpec, specPath, iconIndex);
        if (!specPath.empty()) {
            hIcon = ExtractHIconFromFileSpec(specPath, iconIndex);
        }
    }

    // Step 2: Fallback via exeOrFolderFallback (.exe or best non-uninstaller .exe in folder)
    if (!hIcon && !exeOrFolderFallback.empty()) {
        hIcon = ExtractHIconFromFallback(exeOrFolderFallback);
    }

    // Convert HICON via WIC -> 32bppPBGRA RAM buffer
    if (hIcon) {
        ComPtr<IWICBitmap> wicBmp;
        if (SUCCEEDED(wicFactory->CreateBitmapFromHICON(hIcon.Get(), wicBmp.Put())) && wicBmp) {
            if (ConvertWicSourceToPbgra(wicFactory, wicBmp.Get(), pixels)) {
                return pixels;
            }
        }
    }

    // Step 3: Optional UWP AUMID fallback via IShellItemImageFactory::GetImage
    if (!uwpAumid.empty()) {
        ScopedGdiObject hBmp = ExtractHBitmapFromUwpAumid(uwpAumid);
        if (hBmp) {
            ComPtr<IWICBitmap> wicBmp;
            if (SUCCEEDED(wicFactory->CreateBitmapFromHBITMAP(
                    hBmp.AsBitmap(), nullptr, WICBitmapUseAlpha, wicBmp.Put())) && wicBmp) {
                if (ConvertWicSourceToPbgra(wicFactory, wicBmp.Get(), pixels)) {
                    return pixels;
                }
            }
        }
    }

    return pixels;
}

ID2D1Bitmap* UploadRawPixelsToD2DBitmap(ID2D1RenderTarget* rt,
                                        const PreloadedIconPixels& pixels) noexcept {
    if (!rt || !pixels.valid || pixels.width == 0 || pixels.height == 0) {
        return nullptr;
    }
    const size_t expectedBytes = static_cast<size_t>(pixels.width) * static_cast<size_t>(pixels.height) * 4u;
    if (pixels.pbgra.size() < expectedBytes) {
        return nullptr;
    }

    ID2D1Bitmap* bmp = nullptr;
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(rt->CreateBitmap(
            D2D1::SizeU(pixels.width, pixels.height),
            pixels.pbgra.data(),
            pixels.width * 4u,
            props,
            &bmp))) {
        return nullptr;
    }
    return bmp;
}

class ScopedComThreadGuard {
public:
    ScopedComThreadGuard() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (hr == S_OK || hr == S_FALSE) {
            uninit_ = true;
            ok_ = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            ok_ = true;
        }
    }
    ~ScopedComThreadGuard() noexcept {
        if (uninit_) {
            ::CoUninitialize();
        }
    }

    ScopedComThreadGuard(const ScopedComThreadGuard&) = delete;
    ScopedComThreadGuard& operator=(const ScopedComThreadGuard&) = delete;

    bool Ok() const noexcept { return ok_; }

private:
    bool uninit_ = false;
    bool ok_ = false;
};

} // namespace

// ============================================================================
// IconBitmapCache Implementation
// ============================================================================

IconBitmapCache::~IconBitmapCache() noexcept {
    Clear();
    {
        std::lock_guard<std::mutex> lock(rawMutex_);
        rawCache_.clear();
    }
    if (wicFactory_) {
        wicFactory_->Release();
        wicFactory_ = nullptr;
    }
    if (comInitializedByUs_) {
        ::CoUninitialize();
        comInitializedByUs_ = false;
    }
}

bool IconBitmapCache::EnsureWicFactory() noexcept {
    if (wicFactory_) {
        return true;
    }
    if (wicInitAttempted_) {
        return false;
    }
    wicInitAttempted_ = true;

    const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (coHr == S_OK || coHr == S_FALSE) {
        comInitializedByUs_ = true;
    } else if (coHr != RPC_E_CHANGED_MODE) {
        return false;
    }

    const HRESULT hr = ::CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&wicFactory_));
    if (FAILED(hr) || !wicFactory_) {
        wicFactory_ = nullptr;
        return false;
    }
    return true;
}

void IconBitmapCache::PreloadRawIcon(const std::wstring& cacheKey,
                                     const std::wstring& iconSpec,
                                     const std::wstring& exeOrFolderFallback,
                                     const std::wstring& uwpAumid) {
    if (cacheKey.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(rawMutex_);
        if (rawCache_.find(cacheKey) != rawCache_.end()) {
            return;
        }
    }

    PreloadedIconPixels pixels{};
    ScopedComThreadGuard comGuard;
    if (comGuard.Ok()) {
        ComPtr<IWICImagingFactory> localWic;
        if (SUCCEEDED(::CoCreateInstance(
                CLSID_WICImagingFactory,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(localWic.Put()))) && localWic) {
            pixels = DecodeIconToRawPixels(localWic.Get(), iconSpec, exeOrFolderFallback, uwpAumid);
        }
    }

    {
        std::lock_guard<std::mutex> lock(rawMutex_);
        rawCache_.emplace(cacheKey, std::move(pixels));
    }
    hasPendingCommit_.store(true, std::memory_order_release);
}

void IconBitmapCache::CommitPreloadedBitmaps(ID2D1RenderTarget* rt) {
    if (!rt) {
        return;
    }

    std::vector<std::pair<std::wstring, PreloadedIconPixels>> pending;
    {
        std::lock_guard<std::mutex> lock(rawMutex_);
        hasPendingCommit_.store(false, std::memory_order_release);
        for (const auto& kv : rawCache_) {
            if (cache_.find(kv.first) == cache_.end()) {
                pending.emplace_back(kv.first, kv.second);
            }
        }
    }

    for (const auto& item : pending) {
        ID2D1Bitmap* bmp = UploadRawPixelsToD2DBitmap(rt, item.second);
        cache_.emplace(item.first, bmp);
    }
}

ID2D1Bitmap* IconBitmapCache::GetCachedBitmapOnly(const std::wstring& cacheKey) const noexcept {
    if (cacheKey.empty()) {
        return nullptr;
    }
    const auto it = cache_.find(cacheKey);
    return (it != cache_.end()) ? it->second : nullptr;
}

ID2D1Bitmap* IconBitmapCache::GetOrLoadIcon(ID2D1RenderTarget* rt,
                                            const std::wstring& cacheKey,
                                            const std::wstring& iconSpec,
                                            const std::wstring& exeOrFolderFallback,
                                            const std::wstring& uwpAumid) {
    if (!rt || cacheKey.empty()) {
        return nullptr;
    }

    const auto it = cache_.find(cacheKey);
    if (it != cache_.end()) {
        return it->second;
    }

    // Fast path: check if Worker Thread already preloaded raw pixels in RAM!
    {
        PreloadedIconPixels preloaded{};
        bool foundRaw = false;
        {
            std::lock_guard<std::mutex> lock(rawMutex_);
            const auto rawIt = rawCache_.find(cacheKey);
            if (rawIt != rawCache_.end()) {
                preloaded = rawIt->second;
                foundRaw = true;
            }
        }
        if (foundRaw) {
            ID2D1Bitmap* bmp = UploadRawPixelsToD2DBitmap(rt, preloaded);
            cache_.emplace(cacheKey, bmp);
            return bmp;
        }
    }

    if (!EnsureWicFactory()) {
        cache_.emplace(cacheKey, nullptr);
        return nullptr;
    }

    PreloadedIconPixels pixels = DecodeIconToRawPixels(wicFactory_, iconSpec, exeOrFolderFallback, uwpAumid);
    ID2D1Bitmap* resultBitmap = UploadRawPixelsToD2DBitmap(rt, pixels);
    {
        std::lock_guard<std::mutex> lock(rawMutex_);
        rawCache_.emplace(cacheKey, std::move(pixels));
    }
    cache_.emplace(cacheKey, resultBitmap);
    return resultBitmap;
}

void IconBitmapCache::Clear() noexcept {
    for (auto& kv : cache_) {
        if (kv.second) {
            kv.second->Release();
            kv.second = nullptr;
        }
    }
    cache_.clear();
    // Keep rawCache_ intact so device-loss recovery can re-upload from RAM instantaneously!
    std::lock_guard<std::mutex> lock(rawMutex_);
    if (!rawCache_.empty()) {
        hasPendingCommit_.store(true, std::memory_order_release);
    }
}

size_t IconBitmapCache::GetCachedCount() const noexcept {
    return cache_.size();
}

size_t IconBitmapCache::GetLoadedBitmapCount() const noexcept {
    size_t count = 0;
    for (const auto& kv : cache_) {
        if (kv.second != nullptr) {
            ++count;
        }
    }
    return count;
}

} // namespace volt
