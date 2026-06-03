@echo off
setlocal
rem --- Toolchain: set the WATCOM env var to your Open Watcom V2 install, or
rem     vendor it under ..\tools\OW (gitignored). Win16 target.
if not defined WATCOM set WATCOM=%~dp0..\tools\OW
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h;%WATCOM%\h\win
set EDPATH=%WATCOM%\eddat
set WIPFC=%WATCOM%\wipfc

cd /d "%~dp0"
if not exist ..\build mkdir ..\build

echo === Compiling viewer.c (Win16, large model) ===
wcc -zq -bt=windows -ml -ox -s -fo=..\build\viewer.obj viewer.c
if errorlevel 1 goto :fail

echo === Linking VIEWER.EXE ===
wlink @link_viewer.lnk
if errorlevel 1 goto :fail

echo === Staging VIEWER.EXE into cd_root ===
copy /y ..\build\VIEWER.EXE ..\cd_root\VIEWER.EXE >nul
if errorlevel 1 goto :fail

echo.
echo BUILD OK
dir ..\build\VIEWER.EXE
exit /b 0

:fail
echo BUILD FAILED
exit /b 1
