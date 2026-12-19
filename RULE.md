# VOLT v3.0 — Authoritative Architecture & Engineering Ruleset

This document is the single source of truth for the clean C++20 rewrite of **VOLT** (`namespace volt`), synchronized with `RULE/01_COLOR_RULES.md`, `RULE/02_UI_UX_RULES.md`, `RULE/03_PC_OPTIMIZATION_RULES.md`, and `RULE/04_ANTIGRAVITY_AI_RULES.md`. All contributors and verification passes MUST comply with every rule below without exception.

---

## 1. Clean Rewrite Mandate

- **100% Legacy Discard**: All legacy `pcopt` core, engine, UI, view, and helper source code is permanently discarded. Zero legacy files, symbols, or namespaces may be reused or linked.
- **Sole Ported Concept — Menu Animation**: Only the visual feel and timing model of the sidebar/top navigation pill animation is ported from legacy experience:
  - Smooth sliding active indicator pill (~420–480 ms settle duration, damped ease-out motion, `#E3F0FE` pill + `#4DA3F5` indicator + `#1D66B8` active text).
  - Animation timer MUST stop immediately once settled so steady-state CPU usage returns to **0.0% CPU Idle**.
- **Explicit Build Manifest**: `CMakeLists.txt` MUST list every compiled source file explicitly. `file(GLOB ...)` is strictly forbidden so stale or legacy source files can never enter the build.

---

## 2. Platform, Toolchain & Runtime Architecture

- **Language & API**: Native C++20 (`/std:c++20`), Win32 + Direct2D + DirectWrite. No Electron, WebView2, Qt, or third-party GUI frameworks.
- **DPI Awareness**: `PerMonitorV2` declared via embedded `app.manifest`, with full dynamic DPI scaling on `WM_DPICHANGED`.
- **Static Standalone Binary**: Built as `VOLT.exe` with static MSVC runtime (`/MT` in Release, `/MTd` in Debug), `/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus`, and Release LTCG optimizations (`/O2 /GL /Gy /Gw /DNDEBUG` + `/LTCG /OPT:REF /OPT:ICF /MANIFEST:NO /SUBSYSTEM:WINDOWS`).
- **Elevation & Privileges**: Manifest enforces `level="requireAdministrator"`. Startup enables `SeDebugPrivilege`, `SeBackupPrivilege`, `SeRestorePrivilege`, `SeIncreaseBasePriorityPrivilege`, `SeProfileSingleProcessPrivilege`, and `SeIncreaseQuotaPrivilege` via `volt::EnableStartupPrivileges()`.
- **0.0% CPU Idle Policy**:
  - Zero background polling timers or busy-wait loops while minimized or on non-live tabs.
  - All registry, service, WMI, hardware probe, turbo boost, and CLI operations execute asynchronously on a dedicated Worker Thread and post completion notifications back to the UI thread.
  - UI renders on-demand (`WM_PAINT`) and stops any animation timer immediately upon settling.

---

## 3. Zero Stub Policy & Fail-Loud Semantics

- **Real Win32 Execution Only**: Every system mutation and hardware query MUST use real Win32 / WMI / DXGI / SCM / Registry / `ntdll` APIs. Stubbed implementations, mocked success flags, or fake progress bars are strictly prohibited.
- **Mandatory Read-Back Verification**: Every write operation (Registry value, Windows Service start type/state, external tool command) MUST perform a real read-back verification after applying the change.
- **Fail-Loud Error Handling**:
  - If any API call, SafetyWhitelist guard, or read-back verification fails:
    1. Keep the UI toggle/control state **unchanged** (never display an unverified state as applied).
    2. Log the failure (timestamp, `actionId`, Win32 API name, exact `GetLastError()` code, detail) to `config/errors.log`.
    3. Display a **Fail-Loud Toast** notifying the user of the exact reason for failure.
- **Immutable First-Time Backup**:
  - Before the first modification to any Registry key or Windows Service, `volt::BackupManager` MUST capture and atomically persist (`*.tmp` + `MoveFileExW`) the original OS state to `config/backups/orig_state.json`.
  - Original records are immutable and MUST NEVER be overwritten by subsequent toggles.
  - All state transitions are logged to `config/change_history.tsv`.

---

## 4. SafetyWhitelist — Hard-Locked Core Layer

Safety guards live at the lowest core layer (`src/core/SafetyWhitelist.h/.cpp`) and MUST be checked inside `WinRegistry`, `WinService`, `BoostEngine`, and any system-mutating engine before any write occurs. UI-only checks are insufficient.

### 4.1 Protected Audio Stack
- **Services**: `Audiosrv`, `AudioEndpointBuilder`, `MMCSS`, and any service matching (case-insensitive) `audio`, `realtek`, `rtk`, `intelaudio`, `intcsst`, `intcoed`, `intcaudio`, `waves`, `dolby`, `dts`, `nahimic`.
- **Processes**: `audiodg`, and any process matching `rtkaud`, `realtek`, `wavessvc`, `wavesmaxx`, `nahimic`, `dolby`, `dtsaudio`, `intelaudio`, `intcsst`.
- **Registry Targets**: `DependOnService`, `Multimedia\SystemProfile\Tasks\Audio`, `Enum\HDAUDIO`, `Enum\INTELAUDIO`, any `Services\<protectedSvc>` subtree, and `MSISupported` / `IdlePowerState` on Audio PCI keys.
- **PCI MEDIA Devices**: Any device with `Class == MEDIA`, `ClassGUID == {4d36e96c-e325-11ce-bfc1-08002be10318}`, or friendly name / description containing `audio`, `sound`, `sst`, `hdaudio`, `intelaudio` (explicitly excluding bare `realtek` on PCI devices so `Realtek PCIe GbE` network adapters are not misclassified as audio).

### 4.2 Protected Core Network Services
- `WlanSvc`, `Dhcp`, `Dnscache`, `NlaSvc`, `Nsi`, `Netman`, `netprofm`, `WcmSvc`, `BFE`, `mpssvc`.

### 4.3 Protected Core OS, Input, WebView, Security & Anti-Cheat
- **Services**: `PlugPlay`, `RpcSs`, `DcomLaunch`, `WinDefend`, `WdNisSvc`, `Sense`, `SecurityHealthService`, `SgrmBroker`, `vgc`, `vgk`, `EasyAntiCheat`, `EasyAntiCheat_EOS`, `BEService`.
- **Processes**: `csrss`, `lsass`, `winlogon`, `dwm`, `MsMpEng`, `NisSrv`, `SecurityHealthService`, `SgrmBroker`, `smss`, `services`, `svchost`, `explorer`, `TextInputHost`, `msedgewebview2`.

### 4.4 Strictly Forbidden Techniques
- **Zero DLL injection** into external processes.
- **Zero runtime memory tampering** or process patching.
- **Zero unsigned kernel drivers** or vulnerable driver loading (BYOVD).
- **Never auto-disable Hyper-V** or **Memory Compression** on systems with `<= 8 GB` physical RAM.

---

## 5. Visual Design & Direct2D Rendering Rules (Ice White & Soft Sky Blue)

VOLT v3.0 uses a bright, flat **Ice White & Soft Sky Blue** engineering palette defined exclusively in `src/ui/Theme.h` (zero hardcoded colors in views).

### 5.1 Official Palette
| Token | Hex | Usage |
| :--- | :--- | :--- |
| `WindowBg` | `#F5F8FC` | Window canvas / root background |
| `CardBg` | `#FFFFFF` | Card surface (`14px` radius, `1px` `#E1EAF5` border) |
| `CardTintBg` | `#F0F6FE` | Soft blue tinted secondary card / panel |
| `SurfaceHover` | `#EBF3FD` | Hovered rows, buttons, interactive items |
| `BorderDefault` | `#E1EAF5` | `1px` card outlines and hairlines |
| `BorderActive` | `#B8D4F4` | Hovered / focused / active borders |
| `AccentPrimary` | `#4DA3F5` | Primary CTA, active switch, tab indicator |
| `AccentHover` | `#358FE6` | Primary CTA hover |
| `AccentPressed` | `#257AD0` | Primary CTA pressed |
| `AccentSoftBg` | `#E3F0FE` | Active tab pill / soft highlight background (`#1D66B8` text) |
| `ChartCpu` | `#4DA3F5` | Live CPU spline stroke + vertical fill alpha `0.22 -> 0.00` |
| `ChartRam` | `#38BDF8` | Live RAM spline stroke + vertical fill alpha `0.20 -> 0.00` |
| `TextPrimary` | `#182334` | Headings, values, primary labels |
| `TextSecondary` | `#62748A` | Descriptions, subtitles |
| `TextMuted` | `#94A3B8` | Metadata, secondary notes |
| `TextOnAccent` | `#FFFFFF` | Text on `#4DA3F5` primary buttons |
| `Status Ok` | `#E8F8F0` / `#15803D` | Pastel background / text for verified healthy / active |
| `Status Warn` | `#FEF6E7` / `#B45309` | Pastel background / text for caution / optional / restart |
| `Status Error` | `#FDECEC` / `#B91C1C` | Pastel background / text for Fail-Loud / blocked / error |

### 5.2 Strict Rendering Constraints
- **Flat Crisp Geometry**: 0 neon glows, 0 heavy drop shadows, 0 blur passes.
- **Zero `PushLayer`**: `ID2D1RenderTarget::PushLayer` is strictly forbidden. Use direct solid fills, rounded rectangles, stroked borders, linear gradient chart fills, and axis-aligned clip rects (`PushAxisAlignedClip`) only.
- **Zero UI Formula Leaks**: Never expose internal math expressions, raw debug tokens, or unresolved placeholders in user-facing text.
