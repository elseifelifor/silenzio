@echo off
setlocal
cd /d "%~dp0"
set PATH=C:\msys64\mingw64\bin;%PATH%
windres app.rc -O coff -o app.res || exit /b 1
g++ -std=c++20 -O2 -municode -mwindows -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 loader.cpp app.res -o SilenzioLoader.exe -ld2d1 -ldwrite -ld3d11 -ldxgi -ldcomp -lwindowscodecs -luser32 -lgdi32 -lshell32 -lole32 -ladvapi32 -static -s || exit /b 1
echo Built SilenzioLoader.exe
