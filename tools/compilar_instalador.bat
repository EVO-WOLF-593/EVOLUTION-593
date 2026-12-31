@echo off
rem INSTALAR-EVOLUTION-593.exe, junto a la dll compilada. Con "fotos", ademas el que hace fotos de sus pantallas (x64\instalador)
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do call "%%v\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0..\OptiScaler\misc\renegado\instalador"
set OUT=%~dp0..\x64\instalador
if not exist "%OUT%" mkdir "%OUT%"
rc /nologo /fo "%OUT%\instalador.res" instalador.rc || exit /b 1
set LIBS="%OUT%\instalador.res" normaliz.lib ole32.lib shell32.lib user32.lib gdi32.lib gdiplus.lib dwmapi.lib version.lib bcrypt.lib urlmon.lib comdlg32.lib advapi32.lib
set HOW=/nologo /utf-8 /std:c++20 /EHsc /O2 /MT /W3 /DUNICODE /D_UNICODE
set LINK_HOW=/SUBSYSTEM:WINDOWS /DEPENDENTLOADFLAG:0x800 /MANIFEST:EMBED /MANIFESTUAC:"level='asInvoker' uiAccess='false'"
cl %HOW% instalador.cpp /Fo"%OUT%\instalador.obj" /Fe:"%OUT%\INSTALAR-EVOLUTION-593.exe" %LIBS% /link %LINK_HOW% || exit /b 1
if "%1"=="fotos" cl %HOW% /DEVO_FOTOS instalador.cpp /Fo"%OUT%\fotos.obj" /Fe:"%OUT%\fotos.exe" %LIBS% /link %LINK_HOW% || exit /b 1
