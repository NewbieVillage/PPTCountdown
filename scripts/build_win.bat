@echo off
setlocal
cd /d "%~dp0.."
for /f "tokens=3" %%n in ('findstr /C:"#define PPTCOUNTDOWN_APP_NAME " src\version.h') do set APP_NAME=%%~n
if "%APP_NAME%"=="" (
  echo error: cannot read app name from src\version.h
  exit /b 1
)
if "%PT_OUT%"=="" set PT_OUT=%TEMP%\pptcountdown-build
if not exist "%PT_OUT%" mkdir "%PT_OUT%"
rc /nologo /I src /fo "%PT_OUT%\pptcountdown.res" resources\pptcountdown.rc
if errorlevel 1 exit /b 1
cl /O2 /MT /W4 /DUNICODE /D_UNICODE /utf-8 ^
  src\core.c src\ui.c src\platform_win.c ^
  /link /SUBSYSTEM:WINDOWS ^
  user32.lib gdi32.lib ole32.lib oleaut32.lib uuid.lib shell32.lib advapi32.lib comdlg32.lib winmm.lib "%PT_OUT%\pptcountdown.res" /OUT:"%PT_OUT%\%APP_NAME%.exe"
endlocal
