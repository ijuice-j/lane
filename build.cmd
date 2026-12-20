@echo off
rem Builds Lane.exe with MinGW g++ (static, no extra DLLs needed).
cd /d "%~dp0"
set "PATH=%LOCALAPPDATA%\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin;%PATH%"
if not exist Lane.ico powershell -NoProfile -ExecutionPolicy Bypass -File make-icon.ps1
windres Lane.rc -O coff -o Lane.res || exit /b 1
g++ -O2 -s -static -municode -mwindows -fno-exceptions -fno-rtti -o Lane.exe Lane.cpp Lane.res -lole32 -loleaut32 -luuid -lshell32 -luser32 -lws2_32 -lbcrypt -lpropsys -lgdiplus -ldwmapi -lpsapi
