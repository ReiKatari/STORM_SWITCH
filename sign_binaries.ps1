$ErrorActionPreference = "Stop"
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = [System.Diagnostics.ProcessPriorityClass]::BelowNormal
Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^(storm_eden|STORM_SWITCH)(-cli|-room)?\.exe$' -and $_.ExecutablePath -like (Join-Path (Split-Path -Parent $PSScriptRoot) '*') } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Milliseconds 500

$signtool = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $signtool) { $signtool = 'signtool.exe' }
$baseDir = Split-Path -Parent $PSScriptRoot
$assemblingDir = Join-Path $baseDir "Assembling"
$filesDir = Join-Path $baseDir "Files"

$secretsDir = if ($env:STORM_SECRETS_DIR) { $env:STORM_SECRETS_DIR } else { Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'STORM ALL PROJECTS\.storm-secrets' }
$propsPath = Join-Path $secretsDir 'storm_signing.properties'
$sha1 = $env:STORM_CERT_THUMBPRINT
if (-not $sha1 -and (Test-Path $propsPath)) {
    $propsLine = Get-Content $propsPath | Where-Object { $_ -match '^STORM_CERT_THUMBPRINT=' }
    if ($propsLine) { $sha1 = ($propsLine -split '=', 2)[1].Trim() }
}
if (-not $sha1) {
    $cert = Get-ChildItem Cert:\CurrentUser\My -ErrorAction SilentlyContinue | Where-Object { $_.Subject -match 'STORM SERTIFICATE' } | Select-Object -First 1
    if ($cert) { $sha1 = $cert.Thumbprint }
}

$gitTagPath = Join-Path $PSScriptRoot "GIT-TAG"
if (-not (Test-Path $gitTagPath)) { throw "K-07: Single version source '$gitTagPath' is missing." }
$version = (Get-Content $gitTagPath -Raw -Encoding UTF8).Trim().TrimStart([char]0xFEFF)

Write-Host "Bundling MSVC CRT libraries into Assembling..."
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vsInstallDir = $null
if (Test-Path $vswhere) {
    $vsInstallDir = (& $vswhere -prerelease -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    if (-not $vsInstallDir) {
        $vsInstallDir = (& $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    }
}
if ($vsInstallDir) {
    $latestRedist = Get-ChildItem -Path (Join-Path $vsInstallDir "VC\Redist\MSVC") -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path (Join-Path $_.FullName "x64") } |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($latestRedist) {
        $crtDir = Get-ChildItem -Path (Join-Path $latestRedist.FullName "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue | Select-Object -First 1
        $ompDir = Get-ChildItem -Path (Join-Path $latestRedist.FullName "x64") -Directory -Filter "Microsoft.VC*.OpenMP" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($crtDir) { Copy-Item "$($crtDir.FullName)\*.dll" "$assemblingDir\" -Force }
        if ($ompDir) { Copy-Item "$($ompDir.FullName)\*.dll" "$assemblingDir\" -Force }
    }
}

Get-ChildItem -Path $assemblingDir -File | Unblock-File -ErrorAction SilentlyContinue

Write-Host "Copying freshly compiled $version binaries from build_ninja\bin to Assembling..."
Copy-Item "$PSScriptRoot\build_ninja\bin\STORM_SWITCH*.exe" "$assemblingDir\" -Force
Remove-Item "$assemblingDir\*.pdb" -Force -ErrorAction SilentlyContinue
$cheatsBundleSrc = Join-Path $PSScriptRoot "dist\cheats\cheats_bundle.szb"
if (Test-Path $cheatsBundleSrc) {
    $assemblingCheatsDir = Join-Path $assemblingDir "cheats"
    if (-not (Test-Path $assemblingCheatsDir)) { New-Item -ItemType Directory -Path $assemblingCheatsDir -Force | Out-Null }
    Copy-Item $cheatsBundleSrc (Join-Path $assemblingCheatsDir "cheats_bundle.szb") -Force
}

function Sign-StormExe([string]$filePath) {
    if (-not (Test-Path $filePath)) { return }
    $tsaServers = @('http://time.certum.pl', 'http://timestamp.sectigo.com', 'http://timestamp.digicert.com')
    foreach ($tsa in $tsaServers) {
        & $signtool sign /sha1 $sha1 /fd SHA256 /d "STORM SWITCH" /tr $tsa /td SHA256 "$filePath"
        if ($LASTEXITCODE -eq 0) {
            return
        }
        Write-Warning "TSA $tsa failed for $filePath (rc=$LASTEXITCODE), trying next..."
    }
    throw "Failed to sign $filePath with any TSA server"
}

Write-Host "Signing Assembling executables with unified STORM SERTIFICATE..."
Sign-StormExe "$assemblingDir\STORM_SWITCH.exe"
Sign-StormExe "$assemblingDir\STORM_SWITCH-cli.exe"
Sign-StormExe "$assemblingDir\STORM_SWITCH-room.exe"

$sevenZip = "$assemblingDir\7z.exe"
if (-not (Test-Path $sevenZip)) {
    $sevenZip = 'C:\Program Files\7-Zip\7z.exe'
}

function Prepare-Staging($targetDir, $includeCrt) {
    if (Test-Path $targetDir) { Remove-Item $targetDir -Recurse -Force }
    New-Item -ItemType Directory -Path $targetDir -Force | Out-Null

    # 1. Copy Executables and 7z (strictly emulator binaries, never *_Setup.exe!)
    foreach ($binName in @("STORM_SWITCH.exe", "STORM_SWITCH-cli.exe", "STORM_SWITCH-room.exe")) {
        $binPath = Join-Path $assemblingDir $binName
        if (Test-Path $binPath) { Copy-Item $binPath $targetDir -Force }
    }
    if (Test-Path "$assemblingDir\7z.*") {
        Copy-Item "$assemblingDir\7z.*" $targetDir -Force
    }

    # 2. Bundle VC CRT dlls so both Windows 10 and clean Windows 11 run out-of-the-box
    if ($includeCrt) {
        Copy-Item "$assemblingDir\*.dll" $targetDir -Force
    }

    # 3. Create empty user directory and bundle offline cheats archive
    New-Item -ItemType Directory -Path "$targetDir\user" -Force | Out-Null
    $cheatsBundleAsm = Join-Path $assemblingDir "cheats\cheats_bundle.szb"
    if (Test-Path $cheatsBundleAsm) {
        New-Item -ItemType Directory -Path "$targetDir\cheats" -Force | Out-Null
        Copy-Item $cheatsBundleAsm "$targetDir\cheats\cheats_bundle.szb" -Force
    }
}

$mTargetDir = if ($env:STORM_LOCAL_DEPLOY_DIR) { $env:STORM_LOCAL_DEPLOY_DIR } else { "M:\CONSOLES\Nintendo Switch\STORM SWITCH" }
if ($mTargetDir -and (Test-Path $mTargetDir)) {
    # Clean stray dumps/logs/old backups in root while preserving user/ and custom cheats/
    Get-ChildItem -Path $mTargetDir -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -in @('.dmp', '.log', '.tmp', '.old', '.pdb') } |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Write-Host "Syncing signed executables and CRT DLLs to $mTargetDir..."
    $cheatsBundleAsm = Join-Path $assemblingDir "cheats\cheats_bundle.szb"
    if (Test-Path $cheatsBundleAsm) {
        $mCheatsDir = Join-Path $mTargetDir "cheats"
        if (-not (Test-Path $mCheatsDir)) { New-Item -ItemType Directory -Path $mCheatsDir -Force | Out-Null }
        Copy-Item $cheatsBundleAsm (Join-Path $mCheatsDir "cheats_bundle.szb") -Force -ErrorAction SilentlyContinue
    }
    Get-ChildItem "$assemblingDir\*.dll" | Where-Object { $_.Name -ne '7z.dll' } | Copy-Item -Destination $mTargetDir -Force -ErrorAction SilentlyContinue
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

Write-Host "Preparing Windows 11 staging (with VC CRT)..."
$stageWin11 = Join-Path $baseDir "Temp_Package_Win11"
Prepare-Staging $stageWin11 $true

$zipPathWin11 = Join-Path $filesDir "STORM_SWITCH_${version}_Windows11.zip"
if (Test-Path $zipPathWin11) { Remove-Item $zipPathWin11 -Force }
Push-Location $stageWin11
if (Test-Path $sevenZip) {
    & $sevenZip a -tzip $zipPathWin11 * -mx=7 -mmt=4
} else {
    & tar.exe -a -c -f $zipPathWin11 *
}
$zipRc = $LASTEXITCODE
Pop-Location
if ($zipRc -ne 0 -or -not (Test-Path $zipPathWin11)) {
    throw "FATAL: Failed to archive $zipPathWin11 (exit=$zipRc)"
}
Unblock-File $zipPathWin11 -ErrorAction SilentlyContinue
Remove-Item $stageWin11 -Recurse -Force

Write-Host "Creating Windows 10 package (identical universal CRT bundle)..."
$zipPathWin10 = Join-Path $filesDir "STORM_SWITCH_${version}_Windows10.zip"
Copy-Item $zipPathWin11 $zipPathWin10 -Force
Unblock-File $zipPathWin10 -ErrorAction SilentlyContinue

$installerDir = Join-Path $baseDir "installer"
$payloadZip = Join-Path $installerDir "Payload\Payload.zip"
if (Test-Path $installerDir) {
    Write-Host "Updating installer Payload.zip and publishing StormInstaller.csproj..."
    Copy-Item $zipPathWin11 $payloadZip -Force
    & dotnet publish "$installerDir\StormInstaller.csproj" -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:EnableCompressionInSingleFile=true -p:BuildInParallel=false -maxcpucount:2 -o "$filesDir"
    if ($LASTEXITCODE -ne 0) {
        throw "FATAL: dotnet publish StormInstaller.csproj failed (exit=$LASTEXITCODE)"
    }
    Remove-Item "$filesDir\*.pdb" -Force -ErrorAction SilentlyContinue
}

$setupExe = Join-Path $filesDir "STORM_SWITCH_${version}_Setup.exe"
if (Test-Path $setupExe) {
    Write-Host "Signing Installer Setup with unified STORM SERTIFICATE..."
    Sign-StormExe "$setupExe"
} else {
    throw "FATAL: Expected installer $setupExe was not produced!"
}

$shaPath = Join-Path $filesDir "SHA256SUMS.txt"
$shaLines = Get-ChildItem -Path $filesDir -File |
    Where-Object { $_.Name -like "STORM_SWITCH_${version}*" } |
    Sort-Object Name |
    ForEach-Object { "$((Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant())  $($_.Name)" }
Set-Content -Path $shaPath -Value $shaLines -Encoding UTF8

Write-Host "All Windows $version executables signed and packaged successfully into $filesDir!"
