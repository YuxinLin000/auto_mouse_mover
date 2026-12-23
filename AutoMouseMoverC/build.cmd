@echo off
rem Builds AutoMouseMover.exe (x64, no runtime dependencies) with Visual Studio's C compiler.
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Visual Studio C++ tools not found & exit /b 1
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist obj mkdir obj
rc /nologo /fo obj\app.res app.rc || exit /b 1
cl /nologo /W4 /WX /O1 /MT /GS /utf-8 /DUNICODE /D_UNICODE /Foobj\ /FeAutoMouseMover.exe main.c mover.c obj\app.res ^
  /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /DYNAMICBASE /NXCOMPAT user32.lib gdi32.lib shell32.lib comctl32.lib uxtheme.lib || exit /b 1
