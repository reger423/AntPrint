@echo off
setlocal
if "%~1"=="" (
    >&2 echo Usage: build-llvm.cmd PATH_TO_LLVM_MINGW [OUTPUT_EXE]
    exit /b 2
)

for %%I in ("%~dp0..") do set "root=%%~fI"
set "toolBin=%~f1\bin"
set "cxx=%toolBin%\x86_64-w64-mingw32-clang++.exe"
set "windres=%toolBin%\llvm-windres.exe"
set "buildDir=%root%\build-llvm"
set "resource=%buildDir%\AntPrint.res"
set "output=%root%\AntPrint.exe"
if not "%~2"=="" set "output=%~f2"

if not exist "%cxx%" goto toolchain_error
if not exist "%windres%" goto toolchain_error
if not exist "%buildDir%" mkdir "%buildDir%"
if errorlevel 1 exit /b 1

rem Resolve the icon and manifest from the source directory.
pushd "%root%\src" || exit /b 1
"%windres%" --target=pe-x86-64 -i AntPrint.rc -O res -o "%resource%"
if errorlevel 1 goto failed

"%cxx%" -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Wpedantic ^
    -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 ^
    -ffunction-sections -fdata-sections -static -municode -mwindows -Wl,--gc-sections -s ^
    main.cpp view.cpp colony.cpp demo.cpp imaging.cpp self_test.cpp "%resource%" ^
    -ld2d1 -ldwrite -ldwmapi -lwindowscodecs -lole32 -luuid -lshell32 -lgdi32 -luser32 -o "%output%"
if errorlevel 1 goto failed
popd
echo Built "%output%"
exit /b 0

:failed
set "result=%errorlevel%"
popd
exit /b %result%

:toolchain_error
>&2 echo Specify the root of an extracted x86_64 llvm-mingw toolchain.
exit /b 2
