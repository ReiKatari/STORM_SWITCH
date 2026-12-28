$ErrorActionPreference = "Stop"
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = [System.Diagnostics.ProcessPriorityClass]::BelowNormal
$baseDir = Split-Path -Parent $PSScriptRoot
$gitTagPath = Join-Path $PSScriptRoot "GIT-TAG"
if (-not (Test-Path $gitTagPath)) {
    throw "K-07: Single version source '$gitTagPath' is missing."
}
$version = (Get-Content $gitTagPath -Raw -Encoding UTF8).Trim().TrimStart([char]0xFEFF)
if ($version -notmatch '^\d+\.\d+\.\d+$') {
    throw "K-07: Invalid version '$version' in GIT-TAG (expected MAJOR.MINOR.PATCH without 'v')."
}

$assemblingDir = Join-Path $baseDir "Assembling"
$filesDir = Join-Path $baseDir "Files"
$buildNinjaBin = Join-Path $PSScriptRoot "build_ninja\bin"

Write-Host "================================================="
Write-Host "Packaging STORM SWITCH $version Releases"
Write-Host "================================================="

if (-not (Test-Path $assemblingDir)) { New-Item -ItemType Directory -Path $assemblingDir -Force | Out-Null }
if (-not (Test-Path $filesDir)) { New-Item -ItemType Directory -Path $filesDir -Force | Out-Null }

Write-Host "Copying fresh compiled executables to $assemblingDir..."
Copy-Item "$buildNinjaBin\STORM_SWITCH.exe" "$assemblingDir\" -Force
Copy-Item "$buildNinjaBin\STORM_SWITCH-cli.exe" "$assemblingDir\" -Force
Copy-Item "$buildNinjaBin\STORM_SWITCH-room.exe" "$assemblingDir\" -Force
$cheatsBundleSrc = Join-Path $PSScriptRoot "dist\cheats\cheats_bundle.szb"
if (Test-Path $cheatsBundleSrc) {
    $assemblingCheatsDir = Join-Path $assemblingDir "cheats"
    if (-not (Test-Path $assemblingCheatsDir)) { New-Item -ItemType Directory -Path $assemblingCheatsDir -Force | Out-Null }
    Copy-Item $cheatsBundleSrc (Join-Path $assemblingCheatsDir "cheats_bundle.szb") -Force
}

if (-not (Test-Path "$assemblingDir\7z.exe")) {
    if (Test-Path "C:\Program Files\7-Zip\7z.exe") {
        Copy-Item "C:\Program Files\7-Zip\7z.exe" "$assemblingDir\" -Force
        Copy-Item "C:\Program Files\7-Zip\7z.dll" "$assemblingDir\" -Force
    }
}
$sevenZip = "$assemblingDir\7z.exe"

# K-10: Locate MSVC CRT/OpenMP redistributables dynamically via vswhere.exe
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vsInstallDir = $null
if (Test-Path $vswhere) {
    $vsInstallDir = (& $vswhere -prerelease -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    if (-not $vsInstallDir) {
        $vsInstallDir = (& $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    }
}
if ($vsInstallDir) {
    $redistParent = Join-Path $vsInstallDir "VC\Redist\MSVC"
    $latestRedist = Get-ChildItem -Path $redistParent -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path (Join-Path $_.FullName "x64") } |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($latestRedist) {
        $crtDir = Get-ChildItem -Path (Join-Path $latestRedist.FullName "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue | Select-Object -First 1
        $ompDir = Get-ChildItem -Path (Join-Path $latestRedist.FullName "x64") -Directory -Filter "Microsoft.VC*.OpenMP" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($crtDir) { Copy-Item "$($crtDir.FullName)\*.dll" "$assemblingDir\" -Force }
        if ($ompDir) { Copy-Item "$($ompDir.FullName)\*.dll" "$assemblingDir\" -Force }
    }
}

$userDirs = @(
    "user\cache",
    "user\config",
    "user\config\custom",
    "user\keys",
    "user\load",
    "user\nand",
    "user\screenshots",
    "user\sdmc",
    "user\shader"
)
foreach ($d in $userDirs) {
    $fullPath = Join-Path $assemblingDir $d
    if (-not (Test-Path $fullPath)) { New-Item -ItemType Directory -Path $fullPath -Force | Out-Null }
}

$stagingRoot = Join-Path $env:TEMP "STORM_SWITCH_Release_Staging"
if (Test-Path $stagingRoot) { Remove-Item $stagingRoot -Recurse -Force }
New-Item -ItemType Directory -Path $stagingRoot -Force | Out-Null

$commonFiles = @("STORM_SWITCH.exe", "STORM_SWITCH-cli.exe", "STORM_SWITCH-room.exe")
$crtDlls = @(
    "concrt140.dll",
    "msvcp140.dll",
    "msvcp140_1.dll",
    "msvcp140_2.dll",
    "msvcp140_atomic_wait.dll",
    "msvcp140_codecvt_ids.dll",
    "vccorlib140.dll",
    "vcomp140.dll",
    "vcruntime140.dll",
    "vcruntime140_1.dll",
    "vcruntime140_threads.dll"
)

# Staging Windows 10
$stageWin10 = Join-Path $stagingRoot "win10"
New-Item -ItemType Directory -Path $stageWin10 -Force | Out-Null
foreach ($f in $commonFiles) {
    Copy-Item "$assemblingDir\$f" "$stageWin10\" -Force
}
foreach ($f in $crtDlls) {
    if (Test-Path "$assemblingDir\$f") {
        Copy-Item "$assemblingDir\$f" "$stageWin10\" -Force
    }
}
New-Item -ItemType Directory -Path (Join-Path $stageWin10 "user") -Force | Out-Null
if (Test-Path (Join-Path $assemblingDir "cheats\cheats_bundle.szb")) {
    New-Item -ItemType Directory -Path (Join-Path $stageWin10 "cheats") -Force | Out-Null
    Copy-Item (Join-Path $assemblingDir "cheats\cheats_bundle.szb") (Join-Path $stageWin10 "cheats\cheats_bundle.szb") -Force
}

# Staging Windows 11
$stageWin11 = Join-Path $stagingRoot "win11"
New-Item -ItemType Directory -Path $stageWin11 -Force | Out-Null
foreach ($f in $commonFiles) {
    Copy-Item "$assemblingDir\$f" "$stageWin11\" -Force
}
foreach ($f in $crtDlls) {
    if (Test-Path "$assemblingDir\$f") {
        Copy-Item "$assemblingDir\$f" "$stageWin11\" -Force
    }
}
New-Item -ItemType Directory -Path (Join-Path $stageWin11 "user") -Force | Out-Null
if (Test-Path (Join-Path $assemblingDir "cheats\cheats_bundle.szb")) {
    New-Item -ItemType Directory -Path (Join-Path $stageWin11 "cheats") -Force | Out-Null
    Copy-Item (Join-Path $assemblingDir "cheats\cheats_bundle.szb") (Join-Path $stageWin11 "cheats\cheats_bundle.szb") -Force
}

# Zip Windows 10
$zipWin10 = Join-Path $filesDir "STORM_SWITCH_${version}_Windows10.zip"
if (Test-Path $zipWin10) { Remove-Item $zipWin10 -Force }
Write-Host "Creating $zipWin10..."
Push-Location $stageWin10
if (Test-Path $sevenZip) { & $sevenZip a -tzip -mx=7 -mmt=4 "$zipWin10" * } else { & tar.exe -a -c -f "$zipWin10" * }
$rc10 = $LASTEXITCODE
Pop-Location
if ($rc10 -ne 0 -or -not (Test-Path $zipWin10)) { throw "FATAL: Failed to create $zipWin10 (exit=$rc10)" }

# Zip Windows 11
$zipWin11 = Join-Path $filesDir "STORM_SWITCH_${version}_Windows11.zip"
if (Test-Path $zipWin11) { Remove-Item $zipWin11 -Force }
Write-Host "Creating $zipWin11..."
Push-Location $stageWin11
if (Test-Path $sevenZip) { & $sevenZip a -tzip -mx=7 -mmt=4 "$zipWin11" * } else { & tar.exe -a -c -f "$zipWin11" * }
$rc11 = $LASTEXITCODE
Pop-Location
if ($rc11 -ne 0 -or -not (Test-Path $zipWin11)) { throw "FATAL: Failed to create $zipWin11 (exit=$rc11)" }

# K-03: Separate x86-64-v3 (AVX2) artifact when build_ninja_avx2 has been compiled
$buildNinjaAvx2Bin = Join-Path $PSScriptRoot "build_ninja_avx2\bin"
if (Test-Path "$buildNinjaAvx2Bin\STORM_SWITCH.exe") {
    $stageAvx2 = Join-Path $stagingRoot "win_avx2"
    New-Item -ItemType Directory -Path $stageAvx2 -Force | Out-Null
    foreach ($f in $commonFiles) {
        if (Test-Path "$buildNinjaAvx2Bin\$f") {
            Copy-Item "$buildNinjaAvx2Bin\$f" "$stageAvx2\" -Force
        }
    }
    foreach ($f in $crtDlls) {
        if (Test-Path "$assemblingDir\$f") {
            Copy-Item "$assemblingDir\$f" "$stageAvx2\" -Force
        }
    }
    Set-Content -Path (Join-Path $stageAvx2 "STORM_ARCH.txt") -Value "x86-64-v3 (AVX2/FMA/BMI1/BMI2/F16C)" -Encoding UTF8
    New-Item -ItemType Directory -Path (Join-Path $stageAvx2 "user") -Force | Out-Null
if (Test-Path (Join-Path $assemblingDir "cheats\cheats_bundle.szb")) {
    New-Item -ItemType Directory -Path (Join-Path $stageAvx2 "cheats") -Force | Out-Null
    Copy-Item (Join-Path $assemblingDir "cheats\cheats_bundle.szb") (Join-Path $stageAvx2 "cheats\cheats_bundle.szb") -Force
}

    $zipAvx2 = Join-Path $filesDir "STORM_SWITCH_${version}_Windows_AVX2.zip"
    if (Test-Path $zipAvx2) { Remove-Item $zipAvx2 -Force }
    Write-Host "Creating AVX2 artifact $zipAvx2..."
    Push-Location $stageAvx2
    if (Test-Path $sevenZip) { & $sevenZip a -tzip -mx=7 -mmt=4 "$zipAvx2" * } else { & tar.exe -a -c -f "$zipAvx2" * }
    Pop-Location
}

Remove-Item $stagingRoot -Recurse -Force -ErrorAction SilentlyContinue

Get-ChildItem -Path $filesDir | Unblock-File -ErrorAction SilentlyContinue
Get-ChildItem -Path $assemblingDir | Unblock-File -ErrorAction SilentlyContinue

$mTargetDir = if ($env:STORM_LOCAL_DEPLOY_DIR) { $env:STORM_LOCAL_DEPLOY_DIR } else { "M:\CONSOLES\Nintendo Switch\STORM SWITCH" }
if ($mTargetDir -and (Test-Path $mTargetDir)) {
    Get-ChildItem -Path $mTargetDir -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -in @('.dmp', '.log', '.tmp', '.old', '.pdb') } |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Write-Host "Syncing executables to $mTargetDir..."
    if (Test-Path (Join-Path $assemblingDir "cheats\cheats_bundle.szb")) {
        $mCheatsDir = Join-Path $mTargetDir "cheats"
        if (-not (Test-Path $mCheatsDir)) { New-Item -ItemType Directory -Path $mCheatsDir -Force | Out-Null }
        Copy-Item (Join-Path $assemblingDir "cheats\cheats_bundle.szb") (Join-Path $mCheatsDir "cheats_bundle.szb") -Force -ErrorAction SilentlyContinue
    }
    foreach ($exe in @("STORM_SWITCH.exe", "STORM_SWITCH-cli.exe", "STORM_SWITCH-room.exe")) {
        $srcExe = Join-Path $assemblingDir $exe
        $dstExe = Join-Path $mTargetDir $exe
        if (Test-Path $srcExe) {
            try {
                Copy-Item $srcExe $dstExe -Force -ErrorAction Stop
            } catch {
                $oldExe = "$dstExe.old"
                Remove-Item $oldExe -Force -ErrorAction SilentlyContinue
                Move-Item $dstExe $oldExe -Force -ErrorAction SilentlyContinue
                Copy-Item $srcExe $dstExe -Force
                Remove-Item $oldExe -Force -ErrorAction SilentlyContinue
            }
        }
    }
}

# K-09: Enforce 2-version artifact retention in Assembling/ and Files/
$cleanupTool = Join-Path $PSScriptRoot "tools\storm_workspace_cleanup.py"
if ((Test-Path $cleanupTool) -and (Get-Command python -ErrorAction SilentlyContinue)) {
    & python $cleanupTool --apply --keep-versions 2
}

$shaPath = Join-Path $filesDir "SHA256SUMS.txt"
$shaLines = Get-ChildItem -Path $filesDir -File |
    Where-Object { $_.Name -like "STORM_SWITCH_${version}*" } |
    Sort-Object Name |
    ForEach-Object { "$((Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant())  $($_.Name)" }
Set-Content -Path $shaPath -Value $shaLines -Encoding UTF8

Write-Host "Packaging complete for $version!"
