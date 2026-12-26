@echo off
setlocal
cd /d "%~dp0.."
if not exist ".build\windows\LadnoCore.lib" (echo Run windows\build.cmd first. & exit /b 1)
python -B windows\stage-runtime.py --tests || exit /b 1
pushd .build\windows
if not exist web-tests mkdir web-tests
cl /nologo /std:c++20 /utf-8 /EHsc /MT /O2 /W4 /WX /DUNICODE /D_UNICODE /DLADNO_WEB_FIXTURE ^
   /Fo.\web-tests\ /I..\..\windows ..\..\windows\tests\editor.cpp ..\..\windows\browser.cpp ^
   LadnoCore.lib Ladno.res /Fetest-bin\LadnoWebTests.exe ^
   /link user32.lib shell32.lib gdi32.lib ole32.lib oleaut32.lib || (popd & exit /b 1)
popd
.build\windows\test-bin\LadnoWebTests.exe %*
exit /b %errorlevel%
