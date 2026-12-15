@echo off
rem Compila o projeto em 32-bit (Win32). Uso: scripts\build.bat [Release|Debug]
setlocal
set CFG=%1
if "%CFG%"=="" set CFG=Release
set VS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
set CMAKE=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe
set NINJA=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe
cd /d %~dp0..
"%CMAKE%" -S . -B build -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" -DCMAKE_BUILD_TYPE=%CFG% || exit /b 1
"%CMAKE%" --build build || exit /b 1
