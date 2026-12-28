@echo off
setlocal
cd /d "%~dp0"
set PATH=C:\msys64\mingw64\bin;%PATH%
windres app.rc -O coff -o app.res || exit /b 1
g++ -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN loader.cpp app.res -o SilenzioLoader.exe -lgdiplus -luser32 -lgdi32 -lmsimg32 -lole32 -luuid -lshell32 -lwinmm -static -s || exit /b 1
echo Built SilenzioLoader.exe
