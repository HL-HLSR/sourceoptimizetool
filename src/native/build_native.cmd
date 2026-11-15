@echo off
setlocal
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
if not defined SGT_SDK set "SGT_SDK=%~dp0..\..\..\audit\sourceghostingtool-night-2026-10-28\checkout\sp\src"
call "%SGT_VCVARS%" x86 >nul
if errorlevel 1 exit /b 3
pushd "%~dp0..\.."
if not exist out\native mkdir out\native
set "SGT_NATIVE_FLAGS=/nologo /O2 /EHsc /MT /W4 /WX /DWIN32 /D_WINDOWS /DCOMPILER_MSVC /DCOMPILER_MSVC32 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Isrc\native"
cl %SGT_NATIVE_FLAGS% tests\native\bsp_profile_tests.cpp /Foout\native\bsp_profile_tests.obj /Feout\native\bsp_profile_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\bsp_profile_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\map_catalog_tests.cpp /Foout\native\map_catalog_tests.obj /Feout\native\map_catalog_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\map_catalog_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\map_binding_tests.cpp /Foout\native\map_binding_tests.obj /Feout\native\map_binding_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\map_binding_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\rejected_world_retry_tests.cpp /Foout\native\rejected_world_retry_tests.obj /Feout\native\rejected_world_retry_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\rejected_world_retry_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\profile_reader_tests.cpp /Foout\native\profile_reader_tests.obj /Feout\native\profile_reader_tests.exe advapi32.lib /link /MACHINE:X86
if errorlevel 1 goto error
out\native\profile_reader_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\ambient_core_tests.cpp /Foout\native\ambient_core_tests.obj /Feout\native\ambient_core_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\ambient_core_tests.exe tests\native\ambient_fixture.bin
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\lightstyle_reuse_tests.cpp /Foout\native\lightstyle_reuse_tests.obj /Feout\native\lightstyle_reuse_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\lightstyle_reuse_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\native_policy_tests.cpp /Foout\native\native_policy_tests.obj /Feout\native\native_policy_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\native_policy_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\idle_detour_tests.cpp /Foout\native\idle_detour_tests.obj /Feout\native\idle_detour_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\idle_detour_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\read_locked_map_tests.cpp /Foout\native\read_locked_map_tests.obj /Feout\native\read_locked_map_tests.exe advapi32.lib /link /MACHINE:X86
if errorlevel 1 goto error
out\native\read_locked_map_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\native_safety_tests.cpp /Foout\native\native_safety_tests.obj /Feout\native\native_safety_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\native_safety_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\writable_range_tests.cpp /Foout\native\writable_range_tests.obj /Feout\native\writable_range_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\writable_range_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\ambient_fp_tests.cpp /Foout\native\ambient_fp_tests.obj /Feout\native\ambient_fp_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\ambient_fp_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\native_fp_tests.cpp /Foout\native\native_fp_tests.obj /Feout\native\native_fp_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\native_fp_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% tests\native\ambient_context_tests.cpp /Foout\native\ambient_context_tests.obj /Feout\native\ambient_context_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\ambient_context_tests.exe
if errorlevel 1 goto error
cl %SGT_NATIVE_FLAGS% /c /I"%SGT_SDK%\public" /I"%SGT_SDK%\public\tier0" /I"%SGT_SDK%\public\tier1" /I"%SGT_SDK%\common" /I"%SGT_SDK%\game\shared" src\native\native_runtime.cpp /Foout\native\native_runtime.obj
if errorlevel 1 goto error
if not defined SGT_NATIVE_ENGINE goto success
cl %SGT_NATIVE_FLAGS% /DSGT_PURE_TEST tests\native\native_manifest_tests.cpp src\loaded_image_guard.cpp src\engine_patches.cpp /Foout\native\ /Feout\native\native_manifest_tests.exe /link /MACHINE:X86
if errorlevel 1 goto error
out\native\native_manifest_tests.exe "%SGT_NATIVE_ENGINE%"
if errorlevel 1 goto error
:success
popd
exit /b 0
:error
set "SGT_NATIVE_EXIT=%errorlevel%"
popd
exit /b %SGT_NATIVE_EXIT%
