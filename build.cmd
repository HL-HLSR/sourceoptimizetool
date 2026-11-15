@echo off
setlocal
rem Outputs stay in this project. Override SGT_SDK and SGT_VCVARS to relocate.
if not defined SGT_SDK set "SGT_SDK=C:\Games\gh2013\sp\src"
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
if not exist "%SGT_SDK%\public\engine\iserverplugin.h" exit /b 2
if not exist "%SGT_VCVARS%" exit /b 3
call "%SGT_VCVARS%" x86
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0"
if not exist out mkdir out
set "SGT_CFLAGS=/nologo /O2 /Zi /Fdout\sourceoptimizetool-compiler.pdb /EHsc /MT /W4 /WX /DWIN32 /D_WINDOWS /DCOMPILER_MSVC /DCOMPILER_MSVC32 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS"
if /i "%~1"=="red" goto red
if /i "%~1"=="contract" goto contract
cl %SGT_CFLAGS% tests\controller_tests.cpp src\config_controller.cpp /Foout\ /Feout\controller_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\controller_tests.exe
if errorlevel 1 goto error
cl %SGT_CFLAGS% /DSGT_PURE_TEST tests\patch_tests.cpp src\engine_patches.cpp /Foout\ /Feout\guarded_bytes_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\guarded_bytes_tests.exe
if errorlevel 1 goto error
cl %SGT_CFLAGS% /UNDEBUG tests\level_mode_tests.cpp /Foout\ /Feout\level_mode_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\level_mode_tests.exe
if errorlevel 1 goto error
cl %SGT_CFLAGS% /UNDEBUG /Isrc\native tests\native\idle_detour_tests.cpp /Foout\ /Feout\idle_detour_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\idle_detour_tests.exe
if errorlevel 1 goto error
cl %SGT_CFLAGS% tests\native\restore_memory_gate_tests.cpp src\restore_memory_gate.cpp /Foout\ /Feout\restore_memory_gate_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\restore_memory_gate_tests.exe
if errorlevel 1 goto error
cl %SGT_CFLAGS% tests\demo_clock_tests.cpp /Foout\ /Feout\demo_clock_tests.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\demo_clock_tests.exe
if errorlevel 1 goto error
if /i "%~1"=="test" goto success
cl %SGT_CFLAGS% /LD /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" /I"%SGT_SDK%\game\shared" src\plugin.cpp src\hitch_adapter.cpp src\hitch\hitch_profiler.cpp src\config_controller.cpp src\engine_patches.cpp src\restore_memory_gate.cpp src\loaded_image_guard.cpp src\demo\demo_recorder.cpp src\demo\recording_clock.cpp src\native\native_runtime.cpp src\shader_reset\shader_reset.cpp src\shader_reset\scheduler.cpp src\shader_reset\boundary_guard.cpp /Foout\ /Feout\sourceoptimizetool.dll "%SGT_SDK%\lib\public\tier1.lib" "%SGT_SDK%\lib\public\tier0.lib" advapi32.lib user32.lib /link /MACHINE:X86 /DEBUG /PDB:out\sourceoptimizetool.pdb /INCREMENTAL:NO /OPT:REF /OPT:ICF /DEF:sourceoptimizetool.def /MAP:out\sourceoptimizetool.map /IMPLIB:out\sourceoptimizetool.lib
if errorlevel 1 goto error
dumpbin /exports out\sourceoptimizetool.dll > out\exports.txt
if errorlevel 1 goto error
dumpbin /dependents out\sourceoptimizetool.dll > out\dependents.txt
if errorlevel 1 goto error
goto success
:contract
cl %SGT_CFLAGS% /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" tests\plugin_contract_tests.cpp /Foout\ /Feout\plugin_contract_tests.exe "%SGT_SDK%\lib\public\tier1.lib" "%SGT_SDK%\lib\public\tier0.lib" /link /MACHINE:X86 /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
if not defined SGT_RUNTIME set "SGT_RUNTIME=%~dp0..\audit\demo-recording-delivery\tests\native"
if not exist "%SGT_RUNTIME%\tier0.dll" exit /b 11
set "PATH=%SGT_RUNTIME%;%PATH%"
for %%S in (success owners proxy collision busy) do (
  out\plugin_contract_tests.exe "%~dp0out\sourceoptimizetool.dll" %%S
  if errorlevel 1 goto error
)
goto success
:red
cl %SGT_CFLAGS% /I"%SGT_SDK%\game\server" tests\materials_stale_red.cpp /Foout\ /Feout\materials_stale_red.exe /link /MANIFESTUAC:level=asInvoker
if errorlevel 1 goto error
out\materials_stale_red.exe
set "SGT_EXIT=%errorlevel%"
popd
exit /b %SGT_EXIT%
:error
set "SGT_EXIT=%errorlevel%"
popd
exit /b %SGT_EXIT%
:success
popd
exit /b 0
