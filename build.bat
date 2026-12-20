@echo off
rem Builds build\Zanzo.asi with the Visual Studio C++ build tools (2019 or later, x64).
rem   build.bat        the mod, and the black mist's images (mist\Zanzo_*.png) next to it
rem   build.bat test   also the tests listed in tests\tests.txt, then runs them (static_scan reads the game exe on
rem                    disk, and is skipped when the game is not installed)
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo error: Visual Studio Build Tools not found ^(no vswhere.exe^) & exit /b 1)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo error: no Visual Studio with the C++ x64 build tools & exit /b 1)
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build\obj mkdir build\obj
rem C++20, standard conformance, security checks (/sdl), Control Flow Guard; the linker marks the images CET (shadow
rem stack) compatible, ASLR and DEP are on by default. /FS: the compilers that write one PDB go through mspdbsrv (the
rem C1041 "cannot open program database" seen at times without it).
set "CFLAGS=/nologo /std:c++20 /permissive- /Zc:__cplusplus /utf-8 /O2 /MT /EHsc /W4 /WX /sdl /guard:cf /Zi /FS /DNDEBUG /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX"
set "LFLAGS=/INCREMENTAL:NO /guard:cf /CETCOMPAT"
rc /nologo /fo build\obj\Zanzo.res src\Zanzo.rc || exit /b 1
cl %CFLAGS% /Fo:build\obj\ /Fd:build\obj\ src\*.cpp build\obj\Zanzo.res /LD /Fe:build\Zanzo.asi ^
   /link %LFLAGS% /DEBUG /OPT:REF /OPT:ICF /PDB:build\Zanzo.pdb kernel32.lib || exit /b 1
echo built %CD%\build\Zanzo.asi
rem The black mist's images (tools\make_mist.py's, in mist\), next to the .asi: copy them with it into the game's
rem Win64 folder (Zanzo.ini's ghost_texture names them).
copy /y mist\Zanzo_*.png build\ >nul || exit /b 1
echo copied the mist's images to %CD%\build (Zanzo_*.png: copy them next to Zanzo.asi)
if /i not "%~1"=="test" exit /b 0
if not exist build\test mkdir build\test
for /f "usebackq eol=# tokens=1,* delims=: " %%a in ("tests\tests.txt") do (
   cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\%%a.cpp %%b /Fe:build\%%a.exe /link %LFLAGS% kernel32.lib || exit /b 1
)
echo built the tests in %CD%\build
set "FAILED="
for /f "usebackq eol=# tokens=1 delims=: " %%a in ("tests\tests.txt") do call :run %%a
if defined FAILED (echo TESTS FAILED & exit /b 1)
echo all tests passed
exit /b 0

rem One test: 0 passed, 77 skipped, anything else failed. A failed test's exit code (and in hex) and its last line are
rem also written as a GitHub annotation, which the run's page shows without signing in.
:run
echo --- %1
build\%1.exe > build\test\%1.out 2>&1
set "RC=%ERRORLEVEL%"
type build\test\%1.out
if "%RC%"=="77" (echo %1 skipped& exit /b 0)
if "%RC%"=="0" exit /b 0
set "FAILED=1"
cmd /c exit %RC%
set "HEX=%=ExitCode%"
set "LAST=(nothing printed)"
for /f "usebackq delims=" %%l in ("build\test\%1.out") do set "LAST=%%l"
setlocal EnableDelayedExpansion
echo %1 FAILED: exit code %RC% (0x!HEX!), last line: !LAST!
echo ::error title=%1 failed::exit code %RC% (0x!HEX!), last line: !LAST!
endlocal
exit /b 0
