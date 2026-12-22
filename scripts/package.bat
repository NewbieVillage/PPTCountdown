@echo off
setlocal
cd /d "%~dp0.."
for /f "tokens=3" %%v in ('findstr /R "PPTCOUNTDOWN_VERSION_STRING" src\version.h') do set VERSION=%%~v
if "%VERSION%"=="" (
  echo error: cannot read version from src\version.h
  exit /b 1
)
if "%PT_OUT%"=="" set PT_OUT=%TEMP%\pptcountdown-build
powershell -NoProfile -Command "Compress-Archive -Force -Path '%PT_OUT%\pptcountdown.exe' -DestinationPath '%PT_OUT%\pptcountdown_win_%VERSION%.zip'"
echo Packed %PT_OUT%\pptcountdown_win_%VERSION%.zip
endlocal
