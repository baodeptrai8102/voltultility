#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "engine/HardwareProbe.h"

namespace volt {

enum class GameId : int {
    Roblox = 0,
    MinecraftJava = 1,
    Valorant = 2,
    Fortnite = 3,
    CS2 = 4,
};

enum class GamePreset : int {
    Balanced = 0,
    MaxFps = 1,
};

struct GameProfileInfo {
    GameId id = GameId::Roblox;
    std::wstring name;
    std::wstring exeName;
    std::wstring detectedConfigPath;
    std::wstring detectedLauncherLabel; // e.g. L"Fishstrap", L"Fishstrap + Bloxstrap", L"Roblox gốc"
    std::vector<std::wstring> secondaryClientSettingsPaths;
    std::wstring extraConfigPath; // e.g. GlobalBasicSettings_13.xml, Sodium/OptiFine, autoexec.cfg
    std::wstring extraModsNote;   // e.g. L"Đã phát hiện Sodium / OptiFine"
    bool installed = false;
    bool running = false;
    bool hasBackup = false;
    bool applied = false;
    std::wstring jvmArgsHint;     // Minecraft Java only (copy-only, NEVER auto-written!)
};

struct GameConfigOpResult {
    bool ok = false;
    std::wstring message;
};

struct IfeoGameEntry {
    std::wstring exeName;
    std::wstring displayName;
    bool isUpdaterLower = false; // false = High (Cpu=3, Io=3), true = Low (Cpu=5, Io=1)
    bool active = false;
};

struct NvidiaDrsStatus {
    bool nvidiaGpuPresent = false;
    bool nvapiAvailable = false;
    bool profileApplied = false;
    int targetMaxFps = 57;
};

class GameConfigEngine {
public:
    // 1. Auto-detect all 5 official games safely (read-only, zero game binary/memory access)
    static std::vector<GameProfileInfo> DetectAllGamesSync();

    // 2. Apply safe config preset (atomic temp->MoveFileExW, First-Touch Backup, read-back verified)
    static GameConfigOpResult ApplyGamePresetSync(GameId id, GamePreset preset, int fpsCapOverride = 0);

    // 3. Restore original backed-up config files 100% atomically (or remove VOLT-created files)
    static GameConfigOpResult RestoreGameBackupSync(GameId id);

    // 4. Gate 6 sandbox self-test covering all 5 games, READONLY clear, running-refusal, atomic apply & 100% restore
    static bool RunGameConfigSelfTestSync(std::wstring& outReport);

    // 5. Safe IFEO PerfOptions manager (writes ONLY PerfOptions CpuPriorityClass/IoPriority — NEVER Debugger!)
    static std::vector<IfeoGameEntry> GetIfeoPresetEntries();
    static bool IsForbiddenIfeoExe(const std::wstring& exeName) noexcept;
    static GameConfigOpResult SetIfeoPerfOptionsSync(const std::wstring& exeName, bool enable, bool isUpdaterLower);
    static bool QueryIfeoPerfActive(const std::wstring& exeName, bool isUpdaterLower);

    // 6. Dynamic NVIDIA DRS profile (nvapi64.dll via LoadLibraryW — ZERO static link!)
    static NvidiaDrsStatus QueryNvidiaDrsStatusSync(const HardwareSnapshot& hw);
    static GameConfigOpResult ApplyNvidiaDrsProfileSync(const HardwareSnapshot& hw, bool enable);
};

} // namespace volt
