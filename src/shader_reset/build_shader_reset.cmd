@echo off
setlocal
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
if not defined SGT_SDK set "SGT_SDK=%~dp0..\..\..\audit\sourceghostingtool-night-2026-10-28\checkout\sp\src"
call "%SGT_VCVARS%" x86 >nul
if errorlevel 1 exit /b 3
pushd "%~dp0..\.."
if not exist out\shader_reset mkdir out\shader_reset
set "SGT_SHADER_FLAGS=/nologo /O2 /EHsc /MT /W4 /WX /DWIN32 /D_WINDOWS /DCOMPILER_MSVC /DCOMPILER_MSVC32 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Isrc\shader_reset"
if /i "%~1"=="red" goto red
cl %SGT_SHADER_FLAGS% src\shader_reset\scheduler_tests.cpp src\shader_reset\scheduler.cpp /Foout\shader_reset\ /Feout\shader_reset\scheduler_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\shader_reset\scheduler_tests.exe
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% /c /FAs /Faout\shader_reset\shader_reset.asm /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" src\shader_reset\shader_reset.cpp /Foout\shader_reset\shader_reset.obj
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% /c /FAs /Faout\shader_reset\boundary_guard.asm /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" src\shader_reset\boundary_guard.cpp /Foout\shader_reset\boundary_guard.obj
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% /DSGT_SHADER_RESET_TEST /c /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" src\shader_reset\shader_reset.cpp /Foout\shader_reset\shader_reset_fixture.obj
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% /DSGT_SHADER_RESET_TEST /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" src\shader_reset\facade_tests.cpp out\shader_reset\scheduler.obj out\shader_reset\shader_reset_fixture.obj out\shader_reset\boundary_guard.obj advapi32.lib /Foout\shader_reset\ /Feout\shader_reset\facade_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\shader_reset\facade_tests.exe
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% src\shader_reset\guard_tests.cpp out\shader_reset\boundary_guard.obj advapi32.lib /Foout\shader_reset\ /Feout\shader_reset\guard_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\shader_reset\guard_tests.exe
if errorlevel 1 goto error
goto success
:red
rem Mutation fixture only in out/: removing stability/unwind guards must make
rem the SAME scheduler tests fail. Never compile this file into the product.
powershell -NoProfile -Command "$p='src/shader_reset/scheduler.cpp'; $s=[IO.File]::ReadAllText($p); $s=$s.Replace('static const unsigned kStableFrames = 3;','static const unsigned kStableFrames = 1;').Replace('pending_frame_ = state_.frame_starts;','pending_frame_ = 0;').Replace('Defer(\"deferred: confirmed resize; wait for next frame start\"); return;','/* intentionally broken immediate mutation */'); [IO.File]::WriteAllText('out/shader_reset/red_scheduler.cpp',$s)"
if errorlevel 1 goto error
cl %SGT_SHADER_FLAGS% src\shader_reset\scheduler_tests.cpp out\shader_reset\red_scheduler.cpp /Foout\shader_reset\ /Feout\shader_reset\scheduler_red_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\shader_reset\scheduler_red_tests.exe
goto error
:success
popd
exit /b 0
:error
set "SGT_SHADER_EXIT=%errorlevel%"
popd
exit /b %SGT_SHADER_EXIT%
