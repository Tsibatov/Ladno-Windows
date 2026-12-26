@echo off
setlocal
cd /d "%~dp0.."
if not exist ".build\windows\LadnoCore.lib" (echo Run windows\build.cmd first. & exit /b 1)
python -B windows\stage-runtime.py --tests || exit /b 1
pushd .build\windows
if not exist native-tests mkdir native-tests
cl /nologo /std:c++20 /utf-8 /EHsc /MT /O2 /W4 /WX /DUNICODE /D_UNICODE ^
   /Fo.\native-tests\ /I..\..\windows ..\..\windows\tests.cpp ..\..\windows\browser.cpp ^
   LadnoCore.lib Ladno.res /Fetest-bin\LadnoNativeTests.exe ^
   /link user32.lib shell32.lib gdi32.lib ole32.lib oleaut32.lib || (popd & exit /b 1)
popd
if /i "%~1"=="--build-only" exit /b 0
.build\windows\test-bin\LadnoNativeTests.exe %*
exit /b %errorlevel%
