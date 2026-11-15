@echo off
setlocal
if not defined SGT_SDK exit /b 2
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
call "%SGT_VCVARS%" x86 >nul
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0"
if not exist out mkdir out
cl /nologo /EHsc /MT /W4 /WX /D_CRT_SECURE_NO_WARNINGS /I"%SGT_SDK%\game\client" /I"%SGT_SDK%\game\shared" viewer_tests.cpp /Foout\ /Feout\viewer_tests.exe
if errorlevel 1 goto failed
out\viewer_tests.exe
if errorlevel 1 goto failed
popd
exit /b 0
:failed
set "VIEWER_EXIT=%errorlevel%"
popd
exit /b %VIEWER_EXIT%
