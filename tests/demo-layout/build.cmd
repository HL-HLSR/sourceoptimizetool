@echo off
setlocal
if not defined SGT_SDK exit /b 2
set "LAYOUT_SDK=%SGT_SDK%"
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
call "%SGT_VCVARS%" x86 >nul
if errorlevel 1 exit /b %errorlevel%
pushd "%~dp0"
if not exist out mkdir out
set "LAYOUT_FLAGS=/nologo /O2 /EHsc /MT /W4 /WX /D_CRT_SECURE_NO_WARNINGS /I"%LAYOUT_SDK%\game\shared""
if /i "%~1"=="provideronly" goto provider
cl %LAYOUT_FLAGS% path_tests.cpp /Foout\ /Feout\path_tests.exe
if not "%errorlevel%"=="0" goto failed
out\path_tests.exe
if not "%errorlevel%"=="0" goto failed
if /i "%~1"=="paths" goto done
:provider
cl %LAYOUT_FLAGS% provider_tests.cpp ..\..\src\demo\demo_recorder.cpp ..\..\src\demo\recording_clock.cpp /Foout\ /Feout\provider_tests.exe
if not "%errorlevel%"=="0" goto failed
out\provider_tests.exe
if not "%errorlevel%"=="0" goto failed
if /i "%~1"=="provider" goto done
cl %LAYOUT_FLAGS% /I"%LAYOUT_SDK%\game\server" artifact_tests.cpp /Foout\ /Feout\artifact_tests.exe
if not "%errorlevel%"=="0" goto failed
out\artifact_tests.exe
if not "%errorlevel%"=="0" goto failed
cl %LAYOUT_FLAGS% ..\demo_contract_tests.cpp ..\..\src\demo\demo_recorder.cpp ..\..\src\demo\recording_clock.cpp /Foout\ /Feout\demo_contract_tests.exe
if not "%errorlevel%"=="0" goto failed
out\demo_contract_tests.exe
if not "%errorlevel%"=="0" goto failed
cl %LAYOUT_FLAGS% /c ..\demo_bridge_c_abi.c /Foout\demo_bridge_c_abi.obj
if not "%errorlevel%"=="0" goto failed
cl %LAYOUT_FLAGS% "%LAYOUT_SDK%\..\..\tools\demo-recording\playlist-tests.cpp" /Foout\ /Feout\playlist_tests.exe
if not "%errorlevel%"=="0" goto failed
out\playlist_tests.exe
if not "%errorlevel%"=="0" goto failed
:done
popd
exit /b 0
:failed
set "LAYOUT_EXIT=%errorlevel%"
popd
exit /b %LAYOUT_EXIT%

