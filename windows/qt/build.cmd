@echo off
setlocal

set "config=%~1"
if not defined config set "config=Debug"
set "build_dir=%~dp0..\..\build\qt-msvc2017"
rem The Makefile project passes its requested build, rebuild, or clean operation here.
if /i "%~2"=="clean" goto clean

rem Match the Qt kit to the generator architecture and make Qt build tools available.
set "qt_dir=%QTDIR%"
if not defined qt_dir set "qt_dir=C:\Qt\Qt5.14.2\5.14.2\msvc2017_64"
if not exist "%qt_dir%\lib\cmake\Qt5\Qt5Config.cmake" (
    echo Set QTDIR to the path of the Qt MSVC 2017 x64 kit. 1>&2
    exit /b 1
)
set "PATH=%qt_dir%\bin;%PATH%"

rem Configure a separate CMake build tree so generated files stay out of the sources.
cmake.exe -S "%~dp0." -B "%build_dir%" -G "Visual Studio 15 2017" -A x64 -T host=x64 "-DCMAKE_PREFIX_PATH=%qt_dir%"
if errorlevel 1 exit /b 1

if /i "%~2"=="rebuild" (
    cmake.exe --build "%build_dir%" --config "%config%" --target ContainerAddQt --clean-first
) else (
    cmake.exe --build "%build_dir%" --config "%config%" --target ContainerAddQt
)
exit /b %errorlevel%

:clean
if not exist "%build_dir%\CMakeCache.txt" exit /b 0
cmake.exe --build "%build_dir%" --config "%config%" --target clean
exit /b %errorlevel%
