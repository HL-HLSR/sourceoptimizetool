@echo off
setlocal
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
call "%SGT_VCVARS%" x86
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0"
if not exist out mkdir out
cl /nologo /O2 /EHsc /MT /W4 /WX /DWIN32 /D_WINDOWS /D_CRT_SECURE_NO_WARNINGS hitch_tests.cpp ..\..\src\hitch\hitch_profiler.cpp /Foout\ /Feout\hitch_tests.exe /link /MACHINE:X86 /MANIFESTUAC:level=asInvoker
if errorlevel 1 exit /b %errorlevel%
out\hitch_tests.exe %*
exit /b %errorlevel%
