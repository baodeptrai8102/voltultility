cmake_minimum_required(VERSION 3.20)

project(VOLT VERSION 3.3.6 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static MSVC CRT (/MT in Release, /MTd in Debug)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Explicit source list ONLY — file(GLOB) is strictly forbidden
set(VOLT_SOURCES
    src/main.cpp
    src/core/SafetyWhitelist.cpp
    src/core/PrivilegeHelper.cpp
    src/core/CommandRunner.cpp
    src/core/BackupManager.cpp
    src/core/AppStateManager.cpp
    src/core/HardwareProfileDetector.cpp
    src/core/OemVendorDetector.cpp
    src/engine/WinRegistry.cpp
    src/engine/WinService.cpp
    src/engine/HardwareProbe.cpp
    src/engine/MetricsSampler.cpp
    src/engine/BoostEngine.cpp
    src/engine/OverdriveMonitors.cpp
    src/engine/AutoTurboWatcher.cpp
    src/engine/TweakEngine.cpp
    src/engine/tweaks/TweaksOverview.cpp
    src/engine/tweaks/TweaksHardware.cpp
    src/engine/tweaks/TweaksNetwork.cpp
    src/engine/tweaks/TweaksAdvanced.cpp
    src/engine/EmulatorSafetyGuard.cpp
    src/engine/EmulatorManager.cpp
    src/engine/DnsOptimizer.cpp
    src/engine/SystemRepairer.cpp
    src/engine/RestorePointManager.cpp
    src/engine/VoltHybridVssEngine.cpp
    src/engine/HomeTelemetry.cpp
    src/engine/DisplayEngine.cpp
    src/engine/PartitionEngine.cpp
    src/engine/ProfileManager.cpp
    src/engine/DeepCleanerEngine.cpp
    src/engine/IconBitmapCache.cpp
    src/engine/AppManagerEngine.cpp
    src/engine/StartupManagerEngine.cpp
    src/engine/PowerProfileEngine.cpp
    src/engine/HyperCoreEngine.cpp
    src/engine/HyperCoreOrchestrator.cpp
    src/engine/HyperCoreBenchmark.cpp
    src/engine/CompatProfileEngine.cpp
    src/engine/SafetyNetEngine.cpp
    src/engine/HardwareInventoryEngine.cpp
    src/engine/HealthCheckEngine.cpp
    src/engine/SpeedTestEngine.cpp
    src/engine/ToolRunner.cpp
    src/engine/ToolBootstrapEngine.cpp
    src/engine/MicrosoftRuntimeBootstrapEngine.cpp
    src/engine/BundledSilentInstallerEngine.cpp
    src/engine/DeepSystemKernelEngine.cpp
    src/engine/AuthManager.cpp
    src/engine/AutoUpdateEngine.cpp
    src/engine/DynamicPriorityEngine.cpp
    src/engine/GameConfigEngine.cpp
    src/engine/ProToolsEngine.cpp
    src/engine/ShutdownScheduler.cpp
    src/engine/FastDownloadEngine.cpp
    src/engine/AppOptimizerEngine.cpp
    src/engine/DriverBackupEngine.cpp
    src/engine/DuplicateFinderEngine.cpp
    src/engine/KeyRemapEngine.cpp
    src/engine/PerfAuditEngine.cpp
    src/ui/MenuAnimator.cpp
    src/ui/BrandAssets.cpp
    src/ui/SmoothScrollController.cpp
    src/ui/IconRenderer.cpp
    src/ui/BottomDock.cpp
    src/ui/ToastManager.cpp
    src/ui/DeepCleanerModal.cpp
    src/ui/LegalModal.cpp
    src/ui/ConfirmRevertModal.cpp
    src/ui/LiveMetricsChart.cpp
    src/ui/AssistantPopup.cpp
    src/ui/MainWindow.cpp
    src/views/HomeView.cpp
    src/views/TurboView.cpp
    src/views/TweaksView.cpp
    src/views/DisplayView.cpp
    src/views/EmulatorView.cpp
    src/views/PartitionView.cpp
    src/views/RepairView.cpp
    src/views/SettingsView.cpp
    src/views/CleanerSubView.cpp
    src/views/AppManagerSubView.cpp
    src/views/StartupSubView.cpp
    src/views/PowerSubView.cpp
    src/views/ShutdownSubView.cpp
    src/views/DownloadSubView.cpp
    src/views/AppOptimizerSubView.cpp
    src/views/DriverBackupSubView.cpp
    src/views/DuplicateFinderSubView.cpp
    src/views/KeyRemapSubView.cpp
    src/views/HyperCoreSubView.cpp
    src/views/SpeedTestSubView.cpp
    src/views/ProToolsSubView.cpp
    src/views/GameConfigSubView.cpp
    src/views/HealthCheckSubView.cpp
    src/views/InventorySubView.cpp
    src/views/SplashView.cpp
    src/views/AuthView.cpp
    src/views/UpdateModal.cpp
    resources/app.rc
)

add_executable(VOLT WIN32 ${VOLT_SOURCES})

set_target_properties(VOLT PROPERTIES
    OUTPUT_NAME "SoraUtility"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_include_directories(VOLT PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources"
)

target_compile_definitions(VOLT PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    WINVER=0x0601
    _WIN32_WINNT=0x0601
)

if(MSVC)
    target_compile_options(VOLT PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:
            /W4
            /permissive-
            /utf-8
            /EHsc
            /Zc:__cplusplus
        >
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:
            /O2
            /Oi
            /Ot
            /GL
            /Gy
            /Gw
            /guard:cf
            /DNDEBUG
        >
    )

    target_link_options(VOLT PRIVATE
        /MANIFEST:NO
        /SUBSYSTEM:WINDOWS
        /NXCOMPAT
        /DYNAMICBASE
        /HIGHENTROPYVA
        $<$<CONFIG:Release>:
            /LTCG
            /OPT:REF
            /OPT:ICF
            /DEBUG:NONE
            /Brepro
            /GUARD:CF
        >
    )
endif()

target_link_libraries(VOLT PRIVATE
    d2d1.lib
    dwrite.lib
    dxgi.lib
    dwmapi.lib
    wbemuuid.lib
    ole32.lib
    oleaut32.lib
    uuid.lib
    advapi32.lib
    shell32.lib
    psapi.lib
    user32.lib
    gdi32.lib
    winmm.lib
    ntdll.lib
    powrprof.lib
    iphlpapi.lib
    ws2_32.lib
    pdh.lib
    comdlg32.lib
    windowscodecs.lib
    winhttp.lib
    bcrypt.lib
    setupapi.lib
    taskschd.lib
    version.lib
    wintrust.lib
    crypt32.lib
)

set_source_files_properties(resources/app.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/src/core/AppVersion.h;${CMAKE_SOURCE_DIR}/resources/app.manifest;${CMAKE_SOURCE_DIR}/assets/volt.ico"
)

# Automatically sync the built SoraUtility.exe to release/SoraUtility.exe after every build.
# Declare it as a BYPRODUCT so Ninja orders VOLT_Setup's SetupResources.rc after the copy
# and always re-embeds the latest SoraUtility.exe payload.
set(VOLT_RELEASE_EXE "${CMAKE_SOURCE_DIR}/release/SoraUtility.exe")
add_custom_command(TARGET VOLT POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/release"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:VOLT>" "${VOLT_RELEASE_EXE}"
    BYPRODUCTS "${VOLT_RELEASE_EXE}"
    COMMENT "Syncing built SoraUtility.exe to ${VOLT_RELEASE_EXE}"
    VERBATIM
)

# ============================================================================
# Wave 46 Gold Master: Native C++20 Static /MT Installer (VOLT_Setup.exe)
# ============================================================================
# Explicit source list ONLY — file(GLOB) is strictly forbidden
set(VOLT_SETUP_SOURCES
    installer/VoltSetupMain.cpp
    src/core/BackupManager.cpp
    src/core/CommandRunner.cpp
    src/engine/ToolRunner.cpp
    src/engine/BundledSilentInstallerEngine.cpp
    installer/SetupResources.rc
)

add_executable(VOLT_Setup WIN32 ${VOLT_SETUP_SOURCES})
add_dependencies(VOLT_Setup VOLT)

set_source_files_properties(installer/SetupResources.rc PROPERTIES
    OBJECT_DEPENDS "${VOLT_RELEASE_EXE};${CMAKE_SOURCE_DIR}/src/core/AppVersion.h;${CMAKE_SOURCE_DIR}/installer/setup.manifest;${CMAKE_SOURCE_DIR}/assets/volt.ico;${CMAKE_SOURCE_DIR}/installer/default_auth_config.json;${CMAKE_SOURCE_DIR}/installer/default_update_config.json"
)

set_target_properties(VOLT_Setup PROPERTIES
    OUTPUT_NAME "SoraUtility_Setup"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_include_directories(VOLT_Setup PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    "${CMAKE_CURRENT_SOURCE_DIR}/installer"
)

target_compile_definitions(VOLT_Setup PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    WINVER=0x0601
    _WIN32_WINNT=0x0601
)

if(MSVC)
    target_compile_options(VOLT_Setup PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:
            /W4
            /permissive-
            /utf-8
            /EHsc
            /Zc:__cplusplus
        >
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:
            /O2
            /Oi
            /Ot
            /GL
            /Gy
            /Gw
            /guard:cf
            /DNDEBUG
        >
    )

    target_link_options(VOLT_Setup PRIVATE
        /MANIFEST:NO
        /SUBSYSTEM:WINDOWS
        /NXCOMPAT
        /DYNAMICBASE
        /HIGHENTROPYVA
        $<$<CONFIG:Release>:
            /LTCG
            /OPT:REF
            /OPT:ICF
            /DEBUG:NONE
            /Brepro
            /GUARD:CF
        >
    )
endif()

target_link_libraries(VOLT_Setup PRIVATE
    d2d1.lib
    dwrite.lib
    dwmapi.lib
    ole32.lib
    oleaut32.lib
    uuid.lib
    advapi32.lib
    shell32.lib
    user32.lib
    gdi32.lib
    windowscodecs.lib
    version.lib
)

# Automatically sync the built SoraUtility_Setup.exe to release/SoraUtility_Setup.exe after every build
add_custom_command(TARGET VOLT_Setup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/release"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:VOLT_Setup>" "${CMAKE_SOURCE_DIR}/release/SoraUtility_Setup.exe"
    COMMENT "Syncing built SoraUtility_Setup.exe to ${CMAKE_SOURCE_DIR}/release/SoraUtility_Setup.exe"
    VERBATIM
)
