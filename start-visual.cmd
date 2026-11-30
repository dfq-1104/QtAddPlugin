@echo off
setlocal

pushd "%~dp0linux" || exit /b 1
set "mode=rebuild"
if /i "%~1"=="/follow" set "mode=follow"
rem Pass the Windows copy of add.c to the Linux compiler through standard input.
wsl.exe -d Ubuntu -u root --exec bash ./start-visual.sh "%mode%" < add.c
set "build_status=%errorlevel%"
popd
exit /b %build_status%
