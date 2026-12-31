@echo off
rem Loads the Visual Studio x64 C/C++ environment plus its bundled CMake/Ninja.
where cl >nul 2>nul && where cmake >nul 2>nul && where ninja >nul 2>nul && exit /b 0
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="
rem 2022 first: a newer one needs a newer Clang too.
set "FIND=-latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -version "[17.0,18.0)" %FIND%`) do set "VS=%%i"
if not defined VS if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`call "%VSWHERE%" %FIND%`) do set "VS=%%i"
if not defined VS set "VS=C:\Program Files\Microsoft Visual Studio\2022\Community"
if not exist "%VS%\VC\Auxiliary\Build\vcvars64.bat" (
  echo Visual Studio 2022 with "Desktop development with C++" is required.
  exit /b 3
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 3
set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
exit /b 0
