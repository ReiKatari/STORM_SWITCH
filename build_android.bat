@echo off
setlocal enabledelayedexpansion
powershell -NoProfile -Command "try { $ppid = (Get-CimInstance Win32_Process -Filter \"ProcessId=$PID\").ParentProcessId; (Get-Process -Id $ppid).PriorityClass = 'BelowNormal'; Get-Process java -ErrorAction SilentlyContinue | ForEach-Object { try { $_.PriorityClass = 'BelowNormal' } catch {} } } catch {}" 2>nul

if defined JAVA_HOME (
    if not exist "%JAVA_HOME%\bin\java.exe" set "JAVA_HOME="
)
if not defined JAVA_HOME (
    for /d %%d in ("%USERPROFILE%\.jdks\jdk-21*") do if not defined JAVA_HOME if exist "%%d\bin\java.exe" set "JAVA_HOME=%%d"
)
if not defined JAVA_HOME (
    for /d %%d in ("%ProgramFiles%\Eclipse Adoptium\jdk-21*" "%ProgramFiles%\Java\jdk-21*" "%ProgramFiles%\Microsoft\jdk-21*") do if not defined JAVA_HOME if exist "%%d\bin\java.exe" set "JAVA_HOME=%%d"
)
if not defined JAVA_HOME (
    echo [ERROR] JAVA_HOME is not set and JDK 21 was not auto-detected.
    exit /b 1
)
set "PATH=%JAVA_HOME%\bin;%PATH%"

if not defined ANDROID_HOME (
    if defined ANDROID_SDK_ROOT (
        set "ANDROID_HOME=%ANDROID_SDK_ROOT%"
    ) else if exist "%LOCALAPPDATA%\Android\Sdk" (
        set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
    )
)
set "ANDROID_SDK_ROOT=%ANDROID_HOME%"
set "CMAKE_BUILD_PARALLEL_LEVEL=4"

cd /d "%~dp0src\android"
call gradlew.bat assembleMainlineRelease --max-workers=2 -Dorg.gradle.priority=low -Dorg.gradle.jvmargs="-Xmx4g -XX:MaxMetaspaceSize=1g" -Dorg.gradle.java.home="%JAVA_HOME%"
if errorlevel 1 (
    echo Android Mainline build failed
    exit /b 1
)
call gradlew.bat assembleLegacyRelease --max-workers=2 -Dorg.gradle.priority=low -Dorg.gradle.jvmargs="-Xmx4g -XX:MaxMetaspaceSize=1g" -Dorg.gradle.java.home="%JAVA_HOME%"
if errorlevel 1 (
    echo Android Legacy build failed
    exit /b 1
)
call gradlew.bat assembleSdk27Release --max-workers=2 -Dorg.gradle.priority=low -Dorg.gradle.jvmargs="-Xmx4g -XX:MaxMetaspaceSize=1g" -Dorg.gradle.java.home="%JAVA_HOME%"
if errorlevel 1 (
    echo Android Sdk27 build failed
    exit /b 1
)
echo Android build completed successfully!
powershell -ExecutionPolicy Bypass -File "%~dp0copy_apks.ps1"
