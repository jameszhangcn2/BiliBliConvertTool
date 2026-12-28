@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
rc M4SMerge.rc
cl M4SMergeWin32.cpp M4SMerge.res /Fe:M4SMerge.exe /link /SUBSYSTEM:WINDOWS /std:c++17
if %errorlevel% equ 0 echo ✅ 编译成功：M4SMerge.exe
pause
