@echo off
rem Builds build\Zanzo.asi with the Visual Studio C++ build tools (2019 or later, x64).
rem   build.bat        the mod
rem   build.bat test   also the tests, then runs them: build\static_scan.exe (the load-time pattern scans on the game
rem                    exe on disk), build\hook_test.exe (the vtable hook), build\rollback_test.exe (rollbacks),
rem                    build\datacheck_test.exe (the player data check of the safe mode), build\settings_test.exe (Zanzo.ini)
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
rem stack) compatible, ASLR and DEP are on by default.
set "CFLAGS=/nologo /std:c++20 /permissive- /Zc:__cplusplus /utf-8 /O2 /MT /EHsc /W4 /WX /sdl /guard:cf /Zi /DNDEBUG /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX"
set "LFLAGS=/INCREMENTAL:NO /guard:cf /CETCOMPAT"
rc /nologo /fo build\obj\Zanzo.res src\Zanzo.rc || exit /b 1
cl %CFLAGS% /Fo:build\obj\ /Fd:build\obj\ src\*.cpp build\obj\Zanzo.res /LD /Fe:build\Zanzo.asi ^
   /link %LFLAGS% /DEBUG /OPT:REF /OPT:ICF /PDB:build\Zanzo.pdb kernel32.lib version.lib || exit /b 1
echo built %CD%\build\Zanzo.asi
if /i not "%~1"=="test" exit /b 0
if not exist build\test mkdir build\test
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\static_scan.cpp src\mem.cpp src\ue.cpp src\game.cpp ^
   /Fe:build\static_scan.exe /link %LFLAGS% kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\hook_test.cpp src\hook.cpp src\mem.cpp ^
   /Fe:build\hook_test.exe /link %LFLAGS% kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\rollback_test.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\rollback_test.exe /link %LFLAGS% kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\datacheck_test.cpp src\track.cpp src\mem.cpp src\log.cpp ^
   /Fe:build\datacheck_test.exe /link %LFLAGS% kernel32.lib || exit /b 1
cl %CFLAGS% /Fo:build\test\ /Fd:build\test\ tests\settings_test.cpp src\settings.cpp ^
   /Fe:build\settings_test.exe /link %LFLAGS% kernel32.lib || exit /b 1
echo built the tests in %CD%\build
set "FAILED="
for %%t in (hook_test rollback_test datacheck_test settings_test) do (
   echo --- %%t
   build\%%t.exe || set "FAILED=1"
)
echo --- static_scan
build\static_scan.exe || set "FAILED=1"
if defined FAILED (echo TESTS FAILED & exit /b 1)
echo all tests passed
