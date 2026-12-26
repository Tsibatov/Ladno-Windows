@echo off
setlocal
cd /d "%~dp0"
if not exist ..\dist mkdir ..\dist
if not exist ..\.build\windows mkdir ..\.build\windows
where swiftc.exe >nul 2>nul || (echo Install Swift for Windows x64 and open a fresh x64 VS developer prompt. & exit /b 1)
where python.exe >nul 2>nul || (echo Python 3 is required to stage the application. & exit /b 1)
python -B tools\icons.py || exit /b 1
rc /nologo /fo ..\.build\windows\Ladno.res Ladno.rc || exit /b 1
swiftc -O -whole-module-optimization -emit-library -module-name LadnoCore ^
  ..\Sources\LadnoCore\Correction.swift CoreBridge.swift CommonWords.swift ^
  -o ..\dist\LadnoCore.dll -Xlinker /IMPLIB:..\.build\windows\LadnoCore.lib || exit /b 1
cl /nologo /std:c++20 /utf-8 /EHsc /MT /O2 /W4 /MP2 /DUNICODE /D_UNICODE ^
  /Fo..\.build\windows\ /Fe..\dist\Ladno.exe Ladno.cpp browser.cpp panel.cpp ^
  ..\.build\windows\LadnoCore.lib ..\.build\windows\Ladno.res ^
  /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /DELAYLOAD:gdiplus.dll /DELAYLOAD:oleaut32.dll user32.lib shell32.lib ^
  gdi32.lib gdiplus.lib advapi32.lib ole32.lib oleaut32.lib delayimp.lib || exit /b 1
python -B stage-runtime.py || exit /b 1
