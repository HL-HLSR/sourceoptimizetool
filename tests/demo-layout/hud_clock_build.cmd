@echo off
setlocal
if not defined SGT_SDK (
  echo Set SGT_SDK to the Source SDK sp/src directory containing game/shared. 1>&2
  exit /b 2
)
if not defined SGT_VCVARS set "SGT_VCVARS=C:\Program Files (x86)\Microsoft Visual Studio 12.0\VC\vcvarsall.bat"
if not exist "%SGT_SDK%\game\shared\gh_demo_hud_clock.h" exit /b 2
if not exist "%SGT_VCVARS%" exit /b 3
call "%SGT_VCVARS%" x86 >nul
if not "%errorlevel%"=="0" exit /b %errorlevel%
pushd "%~dp0"
if not exist out mkdir out
cl /nologo /O2 /fp:fast /MT /EHsc /W4 /WX /I"%SGT_SDK%\game\shared" hud_clock_tests.cpp /Foout\ /Feout\hud_clock_tests.exe
if not "%errorlevel%"=="0" goto failed
out\hud_clock_tests.exe
if not "%errorlevel%"=="0" goto failed
popd
exit /b 0
:failed
set "CLOCK_EXIT=%errorlevel%"
popd
exit /b %CLOCK_EXIT%
