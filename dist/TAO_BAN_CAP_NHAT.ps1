[CmdletBinding()]
param(
    [string]$Version = "",
    [string[]]$Changelog = @(),
    [string]$VoltExePath = "",
    [string]$SetupExePath = "",
    [string]$OutDir = "",
    [switch]$NonInteractive
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoSlug = "baodeptrai8102/voltultility"
$ReleasesNewUrl = "https://github.com/$RepoSlug/releases/new"

function Escape-JsonString {
    param([string]$Text)
    if ($null -eq $Text) {
        return ""
    }
    $sb = New-Object System.Text.StringBuilder
    for ($i = 0; $i -lt $Text.Length; $i++) {
        $ch = $Text[$i]
        $code = [int][char]$ch
        switch ($code) {
            34 { [void]$sb.Append('\"'); break }
            92 { [void]$sb.Append('\\'); break }
            8  { [void]$sb.Append('\b'); break }
            12 { [void]$sb.Append('\f'); break }
            10 { [void]$sb.Append('\n'); break }
            13 { [void]$sb.Append('\r'); break }
            9  { [void]$sb.Append('\t'); break }
            default {
                if ($code -lt 32) {
                    [void]$sb.AppendFormat('\u{0:x4}', $code)
                } else {
                    [void]$sb.Append($ch)
                }
            }
        }
    }
    return $sb.ToString()
}

function Normalize-SemVer {
    param([string]$Raw)
    if ([string]::IsNullOrWhiteSpace($Raw)) {
        return ""
    }
    $trimmed = $Raw.Trim()
    if ($trimmed.StartsWith("v") -or $trimmed.StartsWith("V")) {
        $trimmed = $trimmed.Substring(1).Trim()
    }
    if ($trimmed -match '^\d+\.\d+\.\d+$') {
        return $trimmed
    }
    return ""
}

function Resolve-CandidatePath {
    param(
        [string]$ExplicitPath,
        [string[]]$Fallbacks
    )
    if (-not [string]::IsNullOrWhiteSpace($ExplicitPath)) {
        if (Test-Path -LiteralPath $ExplicitPath -PathType Leaf) {
            return (Resolve-Path -LiteralPath $ExplicitPath).Path
        }
        $relToScript = Join-Path $PSScriptRoot $ExplicitPath
        if (Test-Path -LiteralPath $relToScript -PathType Leaf) {
            return (Resolve-Path -LiteralPath $relToScript).Path
        }
        return ""
    }
    foreach ($cand in $Fallbacks) {
        if (Test-Path -LiteralPath $cand -PathType Leaf) {
            return (Resolve-Path -LiteralPath $cand).Path
        }
    }
    return ""
}

function Format-Megabytes {
    param([int64]$Bytes)
    $mb = [double]$Bytes / (1024.0 * 1024.0)
    return [string]::Format([System.Globalization.CultureInfo]::InvariantCulture, "{0:0.00} MB", $mb)
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  VOLT Engine — Trình tạo gói phát hành cập nhật tự động" -ForegroundColor Cyan
Write-Host "  Kho chính thức: https://github.com/$RepoSlug" -ForegroundColor DarkCyan
Write-Host "============================================================" -ForegroundColor Cyan

# 1. Xác thực hoặc hỏi phiên bản mới (SemVer X.Y.Z)
$cleanVersion = Normalize-SemVer -Raw $Version
if ([string]::IsNullOrEmpty($cleanVersion)) {
    if ($NonInteractive) {
        Write-Error "Thiếu hoặc sai định dạng tham số -Version (yêu cầu dạng SemVer X.Y.Z, ví dụ: 3.1.0)."
        exit 1
    }
    while ([string]::IsNullOrEmpty($cleanVersion)) {
        $inputVer = Read-Host "Nhập phiên bản mới (ví dụ 3.1.0)"
        $cleanVersion = Normalize-SemVer -Raw $inputVer
        if ([string]::IsNullOrEmpty($cleanVersion)) {
            Write-Host "  [!] Định dạng không hợp lệ. Vui lòng nhập đúng 3 chữ số SemVer (ví dụ: 3.1.0)." -ForegroundColor Yellow
        }
    }
}

# 2. Thu thập danh sách thay đổi (Changelog)
$cleanChangelog = New-Object System.Collections.Generic.List[string]
if ($null -ne $Changelog) {
    foreach ($entry in $Changelog) {
        if (-not [string]::IsNullOrWhiteSpace($entry)) {
            $cleanChangelog.Add($entry.Trim())
        }
    }
}

if ($cleanChangelog.Count -eq 0 -and (-not $NonInteractive)) {
    Write-Host ""
    Write-Host "Nhập từng dòng ghi chú thay đổi (nhấn Enter trên dòng trống để kết thúc):" -ForegroundColor White
    $lineIdx = 1
    while ($true) {
        $line = Read-Host "  Mục #$lineIdx"
        if ([string]::IsNullOrWhiteSpace($line)) {
            break
        }
        $cleanChangelog.Add($line.Trim())
        $lineIdx++
    }
}

if ($cleanChangelog.Count -eq 0) {
    $cleanChangelog.Add("Cải thiện hiệu năng, độ ổn định và bảo mật cho VOLT Engine.")
}

# 3. Tìm tệp nhị phân VOLT.exe (bắt buộc) và VOLT_Setup.exe (tùy chọn)
$voltFallbacks = @(
    (Join-Path $PSScriptRoot "VOLT_Engine_v3.0\portable\VOLT.exe"),
    (Join-Path $PSScriptRoot "..\release\VOLT.exe")
)
$resolvedVoltExe = Resolve-CandidatePath -ExplicitPath $VoltExePath -Fallbacks $voltFallbacks
if ([string]::IsNullOrEmpty($resolvedVoltExe)) {
    Write-Error "Không tìm thấy tệp VOLT.exe. Hãy kiểm tra đường dẫn -VoltExePath hoặc build bản Release trước."
    exit 1
}

$setupFallbacks = @(
    (Join-Path $PSScriptRoot "VOLT_Engine_v3.0\VOLT_Setup.exe"),
    (Join-Path $PSScriptRoot "..\release\VOLT_Setup.exe")
)
$resolvedSetupExe = Resolve-CandidatePath -ExplicitPath $SetupExePath -Fallbacks $setupFallbacks

# 4. Tính hàm băm SHA-256 thực và dung lượng chính xác
$voltItem = Get-Item -LiteralPath $resolvedVoltExe
[int64]$voltSizeBytes = $voltItem.Length
$voltSha256 = (Get-FileHash -LiteralPath $resolvedVoltExe -Algorithm SHA256).Hash.ToLowerInvariant()

$hasSetup = (-not [string]::IsNullOrEmpty($resolvedSetupExe))
[int64]$setupSizeBytes = 0
$setupSha256 = ""
if ($hasSetup) {
    $setupItem = Get-Item -LiteralPath $resolvedSetupExe
    $setupSizeBytes = $setupItem.Length
    $setupSha256 = (Get-FileHash -LiteralPath $resolvedSetupExe -Algorithm SHA256).Hash.ToLowerInvariant()
}

# 5. Chuẩn bị thư mục xuất bản
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $resolvedOutDir = Join-Path $PSScriptRoot "release_publish"
} else {
    $resolvedOutDir = $OutDir
}
if (-not (Test-Path -LiteralPath $resolvedOutDir -PathType Container)) {
    New-Item -ItemType Directory -Path $resolvedOutDir -Force | Out-Null
}
$resolvedOutDir = (Resolve-Path -LiteralPath $resolvedOutDir).Path

$releaseDate = (Get-Date).ToString("yyyy-MM-dd")
$downloadUrl = "https://github.com/$RepoSlug/releases/download/v$cleanVersion/VOLT.exe"

# 6. Tạo tệp version.json (UTF-8 không BOM, đúng cấu trúc AutoUpdateEngine)
$jsonSb = New-Object System.Text.StringBuilder
[void]$jsonSb.AppendLine("{")
[void]$jsonSb.AppendLine("  `"version`": `"$(Escape-JsonString $cleanVersion)`",")
[void]$jsonSb.AppendLine("  `"releaseDate`": `"$(Escape-JsonString $releaseDate)`",")
[void]$jsonSb.AppendLine("  `"downloadUrl`": `"$(Escape-JsonString $downloadUrl)`",")
[void]$jsonSb.AppendLine("  `"sha256`": `"$(Escape-JsonString $voltSha256)`",")
[void]$jsonSb.AppendLine("  `"assetName`": `"VOLT.exe`",")
[void]$jsonSb.AppendLine("  `"sizeBytes`": $voltSizeBytes,")
[void]$jsonSb.AppendLine("  `"mandatory`": false,")
[void]$jsonSb.AppendLine("  `"isSetupPackage`": false,")
[void]$jsonSb.AppendLine("  `"changelog`": [")
for ($idx = 0; $idx -lt $cleanChangelog.Count; $idx++) {
    $comma = ""
    if ($idx + 1 -lt $cleanChangelog.Count) {
        $comma = ","
    }
    [void]$jsonSb.AppendLine("    `"$(Escape-JsonString $cleanChangelog[$idx])`"$comma")
}
[void]$jsonSb.AppendLine("  ]")
[void]$jsonSb.AppendLine("}")

$versionJsonText = $jsonSb.ToString()
# Tự kiểm tra cú pháp JSON hợp lệ trước khi ghi xuống đĩa
$null = $versionJsonText | ConvertFrom-Json

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$versionJsonPath = Join-Path $resolvedOutDir "version.json"
[System.IO.File]::WriteAllText($versionJsonPath, $versionJsonText, $utf8NoBom)

# 7. Tạo tệp RELEASE_NOTES.md (sẵn sàng dán vào GitHub Releases)
$mdSb = New-Object System.Text.StringBuilder
[void]$mdSb.AppendLine("## VOLT Engine v$cleanVersion ($releaseDate)")
[void]$mdSb.AppendLine("")
[void]$mdSb.AppendLine("### Có gì mới")
foreach ($entry in $cleanChangelog) {
    [void]$mdSb.AppendLine("- $entry")
}
[void]$mdSb.AppendLine("")
[void]$mdSb.AppendLine("### Xác minh toàn vẹn (SHA-256)")
[void]$mdSb.AppendLine("SHA256: $voltSha256")
[void]$mdSb.AppendLine("")
[void]$mdSb.AppendLine("| Tệp phát hành | Dung lượng | Mã băm SHA-256 |")
[void]$mdSb.AppendLine("| --- | --- | --- |")
[void]$mdSb.AppendLine("| ``VOLT.exe`` | $(Format-Megabytes $voltSizeBytes) ($voltSizeBytes bytes) | ``$voltSha256`` |")
if ($hasSetup) {
    [void]$mdSb.AppendLine("| ``VOLT_Setup.exe`` | $(Format-Megabytes $setupSizeBytes) ($setupSizeBytes bytes) | ``$setupSha256`` |")
}
[void]$mdSb.AppendLine("")
[void]$mdSb.AppendLine("### Hướng dẫn đăng bản cập nhật lên GitHub")
[void]$mdSb.AppendLine("1. Mở trang tạo bản phát hành: $ReleasesNewUrl")
[void]$mdSb.AppendLine("2. Đặt **Tag**: ``v$cleanVersion`` và **Title**: ``VOLT Engine v$cleanVersion``.")
[void]$mdSb.AppendLine("3. Dán toàn bộ nội dung tệp này vào ô mô tả (giữ nguyên dòng ``SHA256: ...`` để VOLT tự động xác minh).")
[void]$mdSb.AppendLine("4. Đính kèm tệp ``VOLT.exe`` (và ``VOLT_Setup.exe`` nếu phát hành kèm bộ cài), rồi bấm **Publish release**.")
[void]$mdSb.AppendLine("5. (Tùy chọn dự phòng Tầng 3) Đẩy tệp ``version.json`` lên thư mục gốc nhánh ``main`` của kho ``$RepoSlug``.")

$releaseNotesPath = Join-Path $resolvedOutDir "RELEASE_NOTES.md"
[System.IO.File]::WriteAllText($releaseNotesPath, $mdSb.ToString(), $utf8NoBom)

Write-Host ""
Write-Host "[OK] Đã tạo gói thông tin phát hành thành công!" -ForegroundColor Green
Write-Host "  - Phiên bản      : v$cleanVersion ($releaseDate)" -ForegroundColor White
Write-Host "  - VOLT.exe       : $resolvedVoltExe ($(Format-Megabytes $voltSizeBytes))" -ForegroundColor White
Write-Host "  - SHA-256        : $voltSha256" -ForegroundColor Green
if ($hasSetup) {
    Write-Host "  - VOLT_Setup.exe : $resolvedSetupExe ($(Format-Megabytes $setupSizeBytes))" -ForegroundColor White
    Write-Host "  - Setup SHA-256  : $setupSha256" -ForegroundColor Gray
}
Write-Host "  - version.json   : $versionJsonPath" -ForegroundColor Cyan
Write-Host "  - RELEASE_NOTES  : $releaseNotesPath" -ForegroundColor Cyan
Write-Host "  - GitHub Release : $ReleasesNewUrl" -ForegroundColor Yellow
exit 0
