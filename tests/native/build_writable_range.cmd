@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat" x86 >nul
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0..\.."
if not exist out\native mkdir out\native
cl /nologo /O2 /EHsc /MT /W4 /WX tests\native\writable_range_tests.cpp /Foout\native\writable_range_tests.obj /Feout\native\writable_range_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\writable_range_tests.exe
:error
set "SGT_RESULT=%errorlevel%"
popd
exit /b %SGT_RESULT%
