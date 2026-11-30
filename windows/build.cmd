@echo off
setlocal

rem Find the installed Visual Studio C++ toolchain and load its x64 environment.
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%I in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs=%%I"
if not defined vs (
    echo Visual Studio C++ x64 tools were not found. 1>&2
    exit /b 1
)
call "%vs%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

set "out=%~dp0..\build\windows"
if not exist "%out%" mkdir "%out%"
pushd "%out%" || exit /b 1

rem Build the WinHTTP DLL and import library before linking the command-line verifier.
cl /nologo /W4 /WX /O2 /MT /LD ..\..\windows\add_client.c /link /OUT:windows_add.dll /IMPLIB:windows_add.lib winhttp.lib
if not errorlevel 1 cl /nologo /W4 /WX /O2 /MT ..\..\windows\verify.c windows_add.lib /Fe:verify.exe
set "build_status=%errorlevel%"
popd
exit /b %build_status%
