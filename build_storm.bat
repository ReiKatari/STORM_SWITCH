@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul

echo ===================================================
echo STORM SWITCH - Low-Load Automated Build Script
echo ===================================================

powershell -NoProfile -Command "try { $ppid = (Get-CimInstance Win32_Process -Filter \"ProcessId=$PID\").ParentProcessId; (Get-Process -Id $ppid).PriorityClass = 'BelowNormal' } catch {}" 2>nul

powershell -NoProfile -Command "Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Where-Object { $_.ExecutablePath -like (Join-Path (Split-Path -Parent (Get-Location).Path) '*') } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }" 2>nul

set "CMAKE_BUILD_PARALLEL_LEVEL=4"
set "VSLANG=1033"

REM K-10: Locate Visual Studio dynamically via vswhere (no hardcoded VS version paths)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS_INSTALL_DIR="
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -prerelease -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        set "VS_INSTALL_DIR=%%i"
    )
    if "!VS_INSTALL_DIR!"=="" (
        for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
            set "VS_INSTALL_DIR=%%i"
        )
    )
)
if "!VS_INSTALL_DIR!"=="" (
    echo [ERROR] Visual Studio with MSVC x64 tools not found via vswhere.exe.
    exit /b 1
)
echo [TOOLCHAIN] Visual Studio: !VS_INSTALL_DIR!
call "!VS_INSTALL_DIR!\VC\Auxiliary\Build\vcvarsall.bat" amd64
if %ERRORLEVEL% neq 0 (
    echo [ERROR] Failed to set up Visual Studio environment.
    exit /b 1
)

set "VS_CMAKE_DIR=!VS_INSTALL_DIR!\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%~dp0tools\glslang\bin;%PATH%;!VS_CMAKE_DIR!\CMake\bin;!VS_CMAKE_DIR!\Ninja"

set "SRC_DIR=%~dp0"
if "%SRC_DIR:~-1%"=="\" set "SRC_DIR=%SRC_DIR:~0,-1%"
set "ARCH_PRESET=%~1"
if "%ARCH_PRESET%"=="" set "ARCH_PRESET=%STORM_ARCH%"
if "%ARCH_PRESET%"=="" set "ARCH_PRESET=baseline"
if /I "%ARCH_PRESET%"=="avx2" (
    set "BUILD_DIR=%SRC_DIR%\build_ninja_avx2"
    set "OUTPUT_DIR=%SRC_DIR%\..\Assembling_AVX2"
    set "ARCH_CMAKE_ARGS=-DSTORM_MSVC_ARCH_PRESET=avx2"
    echo [ISA] Building x86-64-v3 ^(AVX2^) variant in %BUILD_DIR%
) else (
    set "BUILD_DIR=%SRC_DIR%\build_ninja"
    set "OUTPUT_DIR=%SRC_DIR%\..\Assembling"
    set "ARCH_CMAKE_ARGS=-DSTORM_MSVC_ARCH_PRESET=baseline"
    echo [ISA] Building baseline x86-64 variant in %BUILD_DIR%
)
set "Qt6_DIR=%SRC_DIR%\.cache\cpm\qt6\6.11.1-windows-amd64\lib\cmake\Qt6"
set "CPM_SOURCE_CACHE=%SRC_DIR%\.cache\cpm"

set "CMAKE=!VS_CMAKE_DIR!\CMake\bin\cmake.exe"
if not exist "!CMAKE!" (
    for /f "delims=" %%i in ('where cmake.exe 2^>nul') do if not defined CMAKE_FOUND (
        set "CMAKE=%%i"
        set "CMAKE_FOUND=1"
    )
)
set "NINJA=!VS_CMAKE_DIR!\Ninja\ninja.exe"
if not exist "!NINJA!" (
    for /f "delims=" %%i in ('where ninja.exe 2^>nul') do if not defined NINJA_FOUND (
        set "NINJA=%%i"
        set "NINJA_FOUND=1"
    )
)

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"
cd /d "%BUILD_DIR%"

set "STORM_VER="
if exist "%SRC_DIR%\GIT-TAG" (
    set /p STORM_VER=<"%SRC_DIR%\GIT-TAG"
)
if "%STORM_VER%"=="" (
    echo [ERROR] Single version source GIT-TAG is missing or empty in %SRC_DIR%.
    exit /b 1
)
echo [VERSION] Single source GIT-TAG = %STORM_VER%

set "PGO_CMAKE_ARGS="
if /I not "%STORM_DISABLE_PGO%"=="1" (
    if exist "%SRC_DIR%\pgo\windows\STORM_SWITCH.pgd" (
        echo [PGO] Using merged MSVC PGO database: %SRC_DIR%\pgo\windows\STORM_SWITCH.pgd
        set "PGO_CMAKE_ARGS=-DYUZU_ENABLE_PGO_USE=ON"
    )
)

if not exist "%BUILD_DIR%\build.ninja" (
    echo [1/3] Running CMake configuration...
    "%CMAKE%" -G "Ninja" -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
        -DCMAKE_BUILD_TYPE=Release ^
        -DCMAKE_CXX_FLAGS_RELEASE="/MD /O2 /Ob3 /Oi /Ot /Gw /Gy /Zc:inline /DNDEBUG" ^
        -DCMAKE_C_FLAGS_RELEASE="/MD /O2 /Ob3 /Oi /Ot /Gw /Gy /Zc:inline /DNDEBUG" ^
        -DGIT_TAG="%STORM_VER%" ^
        -DGIT_RELEASE="%STORM_VER%" ^
        -DBUILD_VERSION="%STORM_VER%" ^
        -DENABLE_QT=ON ^
        -DENABLE_QT_TRANSLATION=ON ^
        -DYUZU_USE_BUNDLED_QT=ON ^
        -DQt6_DIR="%Qt6_DIR%" ^
        -DCPM_SOURCE_CACHE="%CPM_SOURCE_CACHE%" ^
        -DYUZU_CMD=ON ^
        -DYUZU_ROOM=ON ^
        -DYUZU_ROOM_STANDALONE=ON ^
        -DENABLE_WEB_SERVICE=ON ^
        -DBUILD_TESTING=OFF ^
        %ARCH_CMAKE_ARGS% ^
        %PGO_CMAKE_ARGS% ^
        "%SRC_DIR%"
    if %ERRORLEVEL% neq 0 (
        echo [ERROR] CMake configuration failed.
        exit /b 1
    )
) else (
    echo [1/3] Updating SCM revision for %STORM_VER%...
    "%CMAKE%" -DGIT_TAG="%STORM_VER%" -DGIT_RELEASE="%STORM_VER%" -DBUILD_VERSION="%STORM_VER%" -DSRC_DIR="%SRC_DIR%" -P "%SRC_DIR%\CMakeModules\GenerateSCMRev.cmake" 2>nul
)

echo [2/3] Compiling STORM SWITCH with Low-Load Ninja (-j 4, BelowNormal)...
"%NINJA%" -j 4
if %ERRORLEVEL% neq 0 (
    echo [ERROR] Compilation failed.
    exit /b 1
)

echo [3/3] Packaging into %OUTPUT_DIR%...
if not exist "%OUTPUT_DIR%" mkdir "%OUTPUT_DIR%"
xcopy /E /Y /I bin\* "%OUTPUT_DIR%\"

copy /Y "C:\Program Files\7-Zip\7z.exe" "%OUTPUT_DIR%\" 2>nul
copy /Y "C:\Program Files\7-Zip\7z.dll" "%OUTPUT_DIR%\" 2>nul
if not exist "%OUTPUT_DIR%\7z.exe" (
    if defined SEVENZIP_DIR copy /Y "%SEVENZIP_DIR%\7z.*" "%OUTPUT_DIR%\" 2>nul
)

echo Bundling MSVC CRT and OpenMP redistributable libraries for universal Windows 10/11 launch...
set "CRT_REDIST_ROOT=%VCToolsRedistDir%x64"
if not exist "!CRT_REDIST_ROOT!" (
    for /f "delims=" %%d in ('dir /b /ad /o-n "!VS_INSTALL_DIR!\VC\Redist\MSVC" 2^>nul') do (
        if not defined CRT_VER_FOUND if exist "!VS_INSTALL_DIR!\VC\Redist\MSVC\%%d\x64" (
            set "CRT_REDIST_ROOT=!VS_INSTALL_DIR!\VC\Redist\MSVC\%%d\x64"
            set "CRT_VER_FOUND=1"
        )
    )
)
if exist "!CRT_REDIST_ROOT!" (
    for /d %%c in ("!CRT_REDIST_ROOT!\Microsoft.VC*.CRT") do copy /Y "%%c\*.dll" "%OUTPUT_DIR%\" 2>nul
    for /d %%o in ("!CRT_REDIST_ROOT!\Microsoft.VC*.OpenMP") do copy /Y "%%o\*.dll" "%OUTPUT_DIR%\" 2>nul
)

if not exist "%OUTPUT_DIR%\user" (
    mkdir "%OUTPUT_DIR%\user"
    mkdir "%OUTPUT_DIR%\user\config"
    mkdir "%OUTPUT_DIR%\user\config\custom"
    mkdir "%OUTPUT_DIR%\user\keys"
    mkdir "%OUTPUT_DIR%\user\nand"
    mkdir "%OUTPUT_DIR%\user\load"
    mkdir "%OUTPUT_DIR%\user\screenshots"
    mkdir "%OUTPUT_DIR%\user\sdmc"
    mkdir "%OUTPUT_DIR%\user\shader"
    mkdir "%OUTPUT_DIR%\user\cache"
)

if defined STORM_LOCAL_DEPLOY_DIR if exist "%STORM_LOCAL_DEPLOY_DIR%" (
    echo Syncing executables to %STORM_LOCAL_DEPLOY_DIR%...
    copy /Y "%OUTPUT_DIR%\STORM_SWITCH*.exe" "%STORM_LOCAL_DEPLOY_DIR%\" >nul 2>nul
)

echo ===================================================
echo STORM SWITCH build and assembly completed successfully!
echo ===================================================
