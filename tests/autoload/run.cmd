@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\bin\vcvars32.bat"
if errorlevel 1 exit /b 1
pushd "%~dp0"
if not exist build mkdir build
cl /nologo /EHsc /W4 /WX /MT /O2 /Fobuild\autoload_tests.obj /Febuild\autoload_tests.exe autoload_tests.cpp
if errorlevel 1 (popd & exit /b 1)
build\autoload_tests.exe
set "test_exit=%errorlevel%"
popd
exit /b %test_exit%
