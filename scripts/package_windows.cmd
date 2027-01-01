@echo off
REM Delayed expansion stays OFF: it would eat a "!" in a password or a path.
setlocal disabledelayedexpansion

REM ============================================================
REM  Celestrian - Windows packaging (docs/tasks.md B8)
REM
REM  Signs the Release build and produces an installer with Inno Setup.
REM  Run AFTER scripts\full_build.cmd (Release).
REM
REM      scripts\package_windows.cmd            sign + installer
REM      scripts\package_windows.cmd --no-sign  installer only
REM
REM  The certificate, one of (never committed):
REM    Azure Artifact Signing (docs/release.md):
REM      CELESTRIAN_SIGN_METADATA   path to its metadata.json
REM      CELESTRIAN_SIGN_DLIB       path to x64\Azure.CodeSigning.Dlib.dll
REM    a certificate on a USB token, or in the Windows store:
REM      CELESTRIAN_SIGN_SHA1       its thumbprint
REM    a certificate in a file:
REM      CELESTRIAN_SIGN_PFX        path to the .pfx
REM      CELESTRIAN_SIGN_PASSWORD   its password
REM  Optional:
REM      CELESTRIAN_SIGNTOOL        full path to signtool.exe (else PATH)
REM      CELESTRIAN_ISCC            full path to ISCC.exe (Inno Setup 6)
REM
REM  Output: dist\Celestrian-<version>-windows-setup.exe
REM ============================================================

cd /d "%~dp0.."

set "EXE=build\Celestrian_artefacts\Release\Celestrian.exe"
set "UI_DIR=build\Celestrian_artefacts\Release\ui"
if not exist "%EXE%" (
    set "EXE=build\Celestrian_artefacts\Celestrian.exe"
    set "UI_DIR=build\Celestrian_artefacts\ui"
)
if not exist "%EXE%" (
    echo ERROR: no Release build at build\Celestrian_artefacts\Release\Celestrian.exe
    echo        run scripts\full_build.cmd first
    exit /b 1
)

for /f "tokens=4 delims=() " %%v in ('findstr /r /c:"^project(Celestrian VERSION " CMakeLists.txt') do set "VERSION=%%v"
if not defined VERSION (
    echo ERROR: no project^(Celestrian VERSION ...^) line in CMakeLists.txt
    exit /b 1
)
if not exist dist mkdir dist

if /i "%~1"=="--no-sign" goto :installer
set "TIMESTAMP=http://timestamp.digicert.com"
if defined CELESTRIAN_SIGN_METADATA (
    if not defined CELESTRIAN_SIGN_DLIB (
        echo ERROR: CELESTRIAN_SIGN_METADATA needs CELESTRIAN_SIGN_DLIB too
        exit /b 1
    )
    set "TIMESTAMP=http://timestamp.acs.microsoft.com"
    set SIGN_CERT=/dlib "%CELESTRIAN_SIGN_DLIB%" /dmdf "%CELESTRIAN_SIGN_METADATA%"
) else if defined CELESTRIAN_SIGN_SHA1 (
    set SIGN_CERT=/sha1 %CELESTRIAN_SIGN_SHA1%
) else if defined CELESTRIAN_SIGN_PFX (
    set SIGN_CERT=/f "%CELESTRIAN_SIGN_PFX%" /p "%CELESTRIAN_SIGN_PASSWORD%"
) else (
    echo ERROR: no certificate is set ^(see the top of this file, or pass --no-sign^)
    exit /b 1
)
set SIGN_ARGS=sign /fd SHA256 /tr %TIMESTAMP% /td SHA256 %SIGN_CERT%
REM Inno Setup's /S option spells a dollar $$ and a double quote $q. The
REM quotes go first, by way of a stand-in: while one is left, an "&" in a
REM password ends the command.
set "SIGN_ARGS_INNO=%SIGN_ARGS:"=@QUOTE@%"
set "SIGN_ARGS_INNO=%SIGN_ARGS_INNO:$=$$%"
set "SIGN_ARGS_INNO=%SIGN_ARGS_INNO:@QUOTE@=$q%"
set "SIGNTOOL=%CELESTRIAN_SIGNTOOL%"
if not defined SIGNTOOL set "SIGNTOOL=signtool"
echo === Signing %EXE% ===
"%SIGNTOOL%" %SIGN_ARGS% "%EXE%"
if errorlevel 1 exit /b 1

:installer
set "ISCC=%CELESTRIAN_ISCC%"
if not defined ISCC set "ISCC=ISCC"
REM Inno Setup signs the installer and its uninstaller itself (/S below).
echo === Building installer (Inno Setup) ===
if /i "%~1"=="--no-sign" (
    "%ISCC%" /DAppVersion=%VERSION% /DSourceExe="%CD%\%EXE%" /DSourceUiDir="%CD%\%UI_DIR%" scripts\celestrian.iss
) else (
    "%ISCC%" /DAppVersion=%VERSION% /DSourceExe="%CD%\%EXE%" /DSourceUiDir="%CD%\%UI_DIR%" ^
        /DSignBuild=1 "/Ssigntool=$q%SIGNTOOL%$q %SIGN_ARGS_INNO% $f" ^
        scripts\celestrian.iss
)
if errorlevel 1 exit /b 1

echo Installer: dist\Celestrian-%VERSION%-windows-setup.exe
endlocal
