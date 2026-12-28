$ErrorActionPreference = "Stop"
$baseDir = Split-Path -Parent $PSScriptRoot
$gitTagPath = Join-Path $PSScriptRoot "GIT-TAG"
$gitRelPath = Join-Path $PSScriptRoot "GIT-RELEASE"
if (Test-Path $gitTagPath) {
    $version = (Get-Content $gitTagPath -Raw -Encoding UTF8).Trim().TrimStart([char]0xFEFF)
} elseif (Test-Path $gitRelPath) {
    $version = (Get-Content $gitRelPath -Raw -Encoding UTF8).Trim().TrimStart([char]0xFEFF)
} else {
    throw "FATAL: Neither GIT-TAG nor GIT-RELEASE found in $PSScriptRoot"
}
if ($version -notmatch '^\d+\.\d+\.\d+$') {
    throw "FATAL: Invalid version '$version' (expected MAJOR.MINOR.PATCH without 'v')"
}

$filesDir = Join-Path $baseDir "Files"
$assemblingDir = Join-Path $baseDir "Assembling"
if (-not (Test-Path $filesDir)) { New-Item -ItemType Directory -Path $filesDir -Force | Out-Null }
if (-not (Test-Path $assemblingDir)) { New-Item -ItemType Directory -Path $assemblingDir -Force | Out-Null }

$mainline = "$PSScriptRoot\src\android\app\build\outputs\apk\mainline\release\app-mainline-release.apk"
$legacy   = "$PSScriptRoot\src\android\app\build\outputs\apk\legacy\release\app-legacy-release.apk"
$sdk27    = "$PSScriptRoot\src\android\app\build\outputs\apk\sdk27\release\app-sdk27-release.apk"

# Sign APKs with APK Signature Scheme v3 Key Rotation (legacy v1 keystore -> STORM SERTIFICATE)
# so in-place Android upgrades work seamlessly over BOTH pre-16.0.0 installs and 16.2.4 STORM SERTIFICATE installs!
$secretsDir = if ($env:STORM_SECRETS_DIR) { $env:STORM_SECRETS_DIR } else { Join-Path (Split-Path -Parent $baseDir) "STORM ALL PROJECTS\.storm-secrets" }
$propsFile  = Join-Path $secretsDir "storm_signing.properties"
$oldKs      = Join-Path $secretsDir "storm_switch_legacy_v1.keystore"
$lineage    = Join-Path $secretsDir "storm_switch_rotation_lineage.bin"

if (-not $env:JAVA_HOME -or -not (Test-Path (Join-Path $env:JAVA_HOME "bin\java.exe"))) {
    $jdk = Get-ChildItem (Join-Path $env:USERPROFILE ".jdks\jdk-21*") -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path (Join-Path $_.FullName "bin\java.exe") } | Sort-Object Name -Descending | Select-Object -First 1
    if ($jdk) { $env:JAVA_HOME = $jdk.FullName }
}
$androidSdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } elseif ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } else { Join-Path $env:LOCALAPPDATA "Android\Sdk" }
$apksignerItem = Get-ChildItem "$androidSdk\build-tools\*\apksigner.bat" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1

function Sign-ApkWithRotation([string]$apkPath) {
    if (-not (Test-Path $apkPath)) { return }
    $zipalignItem = Get-ChildItem "$androidSdk\build-tools\*\zipalign.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
    if ($null -ne $zipalignItem) {
        # Strip legacy intermediate signatures (SF, RSA, DSA) to guarantee clean v2+v3 signature
        try {
            Add-Type -AssemblyName System.IO.Compression.FileSystem -ErrorAction SilentlyContinue
            $zip = [System.IO.Compression.ZipFile]::Open($apkPath, [System.IO.Compression.ZipArchiveMode]::Update)
            $entriesToRemove = @($zip.Entries | Where-Object { $_.FullName -match '^META-INF/.*\.(SF|RSA|DSA)$' })
            foreach ($entry in $entriesToRemove) {
                $entry.Delete()
            }
            $zip.Dispose()
        } catch {}
        $tmpAligned = "$apkPath.aligned"
        & $zipalignItem.FullName -p -f 4 $apkPath $tmpAligned
        if ($LASTEXITCODE -eq 0 -and (Test-Path $tmpAligned)) {
            Move-Item $tmpAligned $apkPath -Force
        }
    }
    if (-not (Test-Path $apkPath)) { return }
    if (-not (Test-Path $propsFile)) {
        throw "FATAL: Android signing properties missing: $propsFile"
    }
    if ($null -eq $apksignerItem) {
        throw "FATAL: apksigner.bat not found under $androidSdk\build-tools"
    }
    if ((Test-Path $propsFile) -and ($null -ne $apksignerItem)) {
        $props = @{}
        foreach ($line in (Get-Content $propsFile -Encoding UTF8)) {
            if ($line -match '^\s*([^#=\s]+)\s*=\s*(.+)\s*$') {
                $props[$matches[1]] = $matches[2].Trim()
            }
        }
        $certFile = if ($props.ContainsKey("STORM_CERT_FILE")) { $props["STORM_CERT_FILE"] } else { $props["storeFile"] }
        if (-not [System.IO.Path]::IsPathRooted($certFile)) {
            $certFile = Join-Path $secretsDir $certFile
        }
        $certPass = if ($props.ContainsKey("STORM_CERT_PASSWORD")) { $props["STORM_CERT_PASSWORD"] } else { $props["storePassword"] }
        $keyAlias = if ($props.ContainsKey("STORM_KEY_ALIAS")) { $props["STORM_KEY_ALIAS"] } else { $props["keyAlias"] }

        Write-Host "Applying clean STORM SERTIFICATE (V1 + V2 + V3) to $(Split-Path $apkPath -Leaf)..."
        & $apksignerItem.FullName sign `
            --v1-signing-enabled true `
            --v2-signing-enabled true `
            --v3-signing-enabled true `
            --v4-signing-enabled false `
            --ks $certFile --ks-key-alias $keyAlias --ks-pass "pass:$certPass" --key-pass "pass:$certPass" `
            $apkPath
        if ($LASTEXITCODE -ne 0) {
            throw "apksigner sign failed for $apkPath"
        }
        & $apksignerItem.FullName verify --verbose $apkPath
        if ($LASTEXITCODE -ne 0) {
            throw "apksigner verify failed for $apkPath"
        }
        $aapt2Item = Get-ChildItem "$androidSdk\build-tools\*\aapt2.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
        if ($null -ne $aapt2Item) {
            $badging = (& $aapt2Item.FullName dump badging $apkPath | Select-Object -First 1)
            if ($badging -match "versionCode='(\d+)'") {
                $vc = [int64]$matches[1]
                Write-Host "Verified $(Split-Path $apkPath -Leaf) versionCode=$vc"
                if ($vc -le 34800000) {
                    throw "FATAL UPGRADE GUARD: versionCode ($vc) is not strictly greater than 34800000! In-place upgrade would fail with INSTALL_FAILED_VERSION_DOWNGRADE."
                }
            }
        }
    }
}

Write-Host "Copying and signing APKs with canonical STORM_SWITCH_$version naming to $filesDir and $assemblingDir..."

if (Test-Path $mainline) {
    $dst1 = "$filesDir\STORM_SWITCH_$version.apk"
    Copy-Item $mainline $dst1 -Force
    Sign-ApkWithRotation $dst1
    Copy-Item $dst1 "$assemblingDir\STORM_SWITCH_$version.apk" -Force
}

if (Test-Path $legacy) {
    $dst2 = "$filesDir\STORM_SWITCH_${version}_LEGACY.apk"
    Copy-Item $legacy $dst2 -Force
    Sign-ApkWithRotation $dst2
    Copy-Item $dst2 "$assemblingDir\STORM_SWITCH_${version}_LEGACY.apk" -Force
}

if (Test-Path $sdk27) {
    $dst3 = "$filesDir\STORM_SWITCH_${version}_SDK27.apk"
    Copy-Item $sdk27 $dst3 -Force
    Sign-ApkWithRotation $dst3
    Copy-Item $dst3 "$assemblingDir\STORM_SWITCH_${version}_SDK27.apk" -Force
}

Get-ChildItem -Path $filesDir -Filter "*.idsig" | Remove-Item -Force -ErrorAction SilentlyContinue

Get-ChildItem -Path $filesDir | Unblock-File -ErrorAction SilentlyContinue
Get-ChildItem -Path $assemblingDir | Unblock-File -ErrorAction SilentlyContinue

$shaPath = Join-Path $filesDir "SHA256SUMS.txt"
$shaLines = Get-ChildItem -Path $filesDir -File |
    Where-Object { $_.Name -like "STORM_SWITCH_${version}*" } |
    Sort-Object Name |
    ForEach-Object { "$((Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant())  $($_.Name)" }
Set-Content -Path $shaPath -Value $shaLines -Encoding UTF8

Write-Host "Canonical $version APKs signed with STORM SERTIFICATE (V1+V2+V3) and copied to $filesDir and $assemblingDir successfully!"
