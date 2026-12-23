@echo off
setlocal
cd /d "%~dp0.."
for /f "tokens=3" %%v in ('findstr /R "^#define PPTCOUNTDOWN_VERSION_STRING " src\version.h') do set VERSION=%%~v
for /f "tokens=3" %%n in ('findstr /R "^#define PPTCOUNTDOWN_APP_NAME " src\version.h') do set APP_NAME=%%~n
if "%VERSION%"=="" (
  echo error: cannot read version from src\version.h
  exit /b 1
)
if "%APP_NAME%"=="" (
  echo error: cannot read app name from src\version.h
  exit /b 1
)
if "%PT_OUT%"=="" set PT_OUT=%TEMP%\pptcountdown-build
powershell -NoProfile -Command "Compress-Archive -Force -Path '%PT_OUT%\%APP_NAME%.exe' -DestinationPath '%PT_OUT%\%APP_NAME%_win_%VERSION%.zip'"
echo Packed %PT_OUT%\%APP_NAME%_win_%VERSION%.zip
endlocal
