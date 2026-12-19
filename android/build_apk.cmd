@echo off
rem ====================================================================
rem  build_apk.cmd - builds the Nassar Car Android app  ->  android\NASSAR_CAR.apk
rem  Double-click it, or run it in a terminal from this folder.
rem  First run only: shows the Android SDK licence and asks you to accept it
rem  (type y and press Enter), then downloads the Android build tools once.
rem ====================================================================
setlocal EnableExtensions
cd /d "%~dp0"

rem ---- Java (JDK): the newest LTS found wins (25, else 21, else 17) ----
set "JDK="
for %%V in (17 21 25) do for /d %%J in ("%USERPROFILE%\.jdks\jdk-%%V*") do set "JDK=%%~fJ"
if not defined JDK if defined JAVA_HOME if exist "%JAVA_HOME%\bin\javac.exe" set "JDK=%JAVA_HOME%"
if not defined JDK (
  echo [X] Java JDK 17 or newer not found.
  echo     Install "Microsoft Build of OpenJDK 25" for Windows x64 from:
  echo     https://learn.microsoft.com/java/openjdk/download
  goto :fail
)
set "JAVA_HOME=%JDK%"
set "PATH=%JAVA_HOME%\bin;%PATH%"
echo Java: %JAVA_HOME%

rem ---- Android SDK ----
if not defined ANDROID_HOME set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
set "SDKMANAGER=%ANDROID_HOME%\cmdline-tools\latest\bin\sdkmanager.bat"
if exist "%ANDROID_HOME%\platforms\android-37.2\android.jar" if exist "%ANDROID_HOME%\build-tools\37.0.0\aapt2.exe" goto :sdk_ready
if not exist "%SDKMANAGER%" (
  echo [X] Android SDK command-line tools not found.
  echo     Download "Command line tools only" for Windows from:
  echo     https://developer.android.com/studio#command-line-tools-only
  echo     and unzip it so that this file exists:
  echo     %SDKMANAGER%
  goto :fail
)
echo.
echo === Android SDK licence (first time only) ===
echo Read each licence, then type y and press Enter to accept it.
echo.
call "%SDKMANAGER%" --sdk_root="%ANDROID_HOME%" --licenses
if errorlevel 1 goto :fail
echo.
echo === Downloading the Android build tools (first time only) ===
call "%SDKMANAGER%" --sdk_root="%ANDROID_HOME%" "platform-tools" "platforms;android-37.2" "build-tools;37.0.0"
if errorlevel 1 goto :fail
:sdk_ready

rem ---- tell Gradle where the SDK is: forward slashes, and the drive colon escaped as \: ----
set "SDKDIR=%ANDROID_HOME:\=/%"
> local.properties echo sdk.dir=%SDKDIR::=\:%

rem ---- build ----
call "%~dp0gradlew.bat" --no-daemon assembleRelease
if errorlevel 1 goto :fail
copy /y "app\build\outputs\apk\release\app-release.apk" "NASSAR_CAR.apk" >nul
if errorlevel 1 goto :fail
echo.
echo [OK] %CD%\NASSAR_CAR.apk
echo      Copy it to the phone and open it to install.
echo      Or, with the phone on USB debugging:
echo      "%ANDROID_HOME%\platform-tools\adb.exe" install -r NASSAR_CAR.apk
echo.
if "%~1"=="" pause
exit /b 0

:fail
echo.
echo [X] The build did not finish. See the messages above.
if "%~1"=="" pause
exit /b 1
