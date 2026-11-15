@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat" x86
if errorlevel 1 exit /b %errorlevel%
cl /nologo /O2 /EHsc /MT /W4 /WX /D_CRT_SECURE_NO_WARNINGS tests\loaded_image_guard_tests.cpp src\loaded_image_guard.cpp src\engine_patches.cpp /Foout\ /Feout\loaded_image_guard_tests.exe /link advapi32.lib
if errorlevel 1 exit /b %errorlevel%
out\loaded_image_guard_tests.exe
