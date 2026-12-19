#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>
#include <wincodec.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace volt {

// Raw 32bpp premultiplied BGRA pixel buffer decoded off the UI thread.
struct PreloadedIconPixels {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pbgra;
    bool valid = false;
};

// Real Win32/Shell/UWP app icon extractor -> cached Direct2D ID2D1Bitmap via WIC.
// Supports Worker-Thread raw-pixel preloading (PreloadRawIcon) + sub-millisecond
// UI-thread RAM upload (CommitPreloadedBitmaps) + O(1) Render()-safe lookup
// (GetCachedBitmapOnly) with ZERO disk I/O or WIC work inside Render().
// Zero HICON / HBITMAP / COM leaks via RAII guards.
class IconBitmapCache {
public:
    IconBitmapCache() noexcept = default;
    ~IconBitmapCache() noexcept;

    IconBitmapCache(const IconBitmapCache&) = delete;
    IconBitmapCache& operator=(const IconBitmapCache&) = delete;
    IconBitmapCache(IconBitmapCache&&) = delete;
    IconBitmapCache& operator=(IconBitmapCache&&) = delete;

    // Thread-safe! Call on a Worker Thread to decode icon pixels into RAM (rawCache_).
    // Skips keys already present in rawCache_. Never touches D2D render target.
    void PreloadRawIcon(const std::wstring& cacheKey,
                        const std::wstring& iconSpec,
                        const std::wstring& exeOrFolderFallback,
                        const std::wstring& uwpAumid = L"");

    // UI-Thread ONLY: uploads any preloaded raw pixel entries not yet in `cache_`
    // directly from RAM via ID2D1RenderTarget::CreateBitmap (< 0.5ms, ZERO disk I/O).
    // Preserves `rawCache_` so device-loss recovery re-uploads instantaneously from RAM.
    void CommitPreloadedBitmaps(ID2D1RenderTarget* rt);

    // O(1) read-only check whether Worker Thread has preloaded entries waiting for GPU upload.
    bool HasPendingCommits() const noexcept {
        return hasPendingCommit_.load(std::memory_order_acquire);
    }

    // Strictly O(1) read-only lookup in GPU bitmap `cache_`.
    // Safe for Render(): NEVER touches disk, NEVER calls ExtractIconExW, NEVER calls WIC.
    ID2D1Bitmap* GetCachedBitmapOnly(const std::wstring& cacheKey) const noexcept;

    // Backward-compatible synchronous extraction + GPU bitmap creation.
    // Checks `cache_` first, then `rawCache_` (RAM upload), then disk fallback.
    ID2D1Bitmap* GetOrLoadIcon(ID2D1RenderTarget* rt,
                               const std::wstring& cacheKey,
                               const std::wstring& iconSpec,
                               const std::wstring& exeOrFolderFallback,
                               const std::wstring& uwpAumid = L"");

    // Releases all GPU ID2D1Bitmap objects in `cache_` (keeps `rawCache_` for fast device-loss / tray re-upload).
    void Clear() noexcept;
    void ClearBitmaps() noexcept { Clear(); }

    // Total number of entries currently in GPU `cache_` (including negative-cached misses).
    size_t GetCachedCount() const noexcept;

    // Number of successfully loaded non-null Direct2D icon bitmaps in GPU `cache_`.
    size_t GetLoadedBitmapCount() const noexcept;

private:
    bool EnsureWicFactory() noexcept;

    IWICImagingFactory* wicFactory_ = nullptr;
    bool wicInitAttempted_ = false;
    bool comInitializedByUs_ = false;
    std::unordered_map<std::wstring, ID2D1Bitmap*> cache_;

    mutable std::mutex rawMutex_;
    std::unordered_map<std::wstring, PreloadedIconPixels> rawCache_;
    std::atomic<bool> hasPendingCommit_{false};
};

} // namespace volt
