@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat" x86
if errorlevel 1 exit /b %errorlevel%
cl /nologo /O2 /EHsc /MT /W4 /WX /D_WIN32_WINNT=0x0601 /D_CRT_SECURE_NO_WARNINGS tests\launcher_tests.cpp /Foout\launcher_tests.obj /Feout\launcher_tests.exe /link user32.lib
if errorlevel 1 exit /b %errorlevel%
out\launcher_tests.exe
