@echo off
rem DESINSTALAR-RESHADE.exe, junto a la dll compilada
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do call "%%v\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0.."
cl /nologo /utf-8 /std:c++20 /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE OptiScaler\misc\renegado\instalador\quitar_reshade.cpp /Fo"%TEMP%\quitar_reshade.obj" /Fe:x64\Release\a\DESINSTALAR-RESHADE.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTUAC:"level='asInvoker' uiAccess='false'"
