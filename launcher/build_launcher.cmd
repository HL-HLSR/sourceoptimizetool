@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat" x86
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0.."
if not exist out mkdir out
cl /nologo /O2 /EHsc /MT /W4 /WX /D_WIN32_WINNT=0x0601 /D_CRT_SECURE_NO_WARNINGS launcher\injector.cpp /Foout\injector.obj /Feout\sourceoptimizetool_launcher.exe /link user32.lib /MACHINE:X86 /MANIFESTUAC:level=asInvoker
set "SGT_EXIT=%errorlevel%"
popd
exit /b %SGT_EXIT%
