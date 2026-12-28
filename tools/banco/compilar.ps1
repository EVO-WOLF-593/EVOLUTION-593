# Builds the test bench into x64\banco, with the generator's shader next to it.
#   powershell -ExecutionPolicy Bypass -File tools\banco\compilar.ps1
$ErrorActionPreference = "Stop"
$root = Resolve-Path "$PSScriptRoot\..\.."
$vs = & "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
$out = "$root\x64\banco"
New-Item -ItemType Directory -Force $out | Out-Null
cmd /c "`"$vcvars`" >nul 2>&1 && cd /d `"$out`" && cl /nologo /EHsc /O2 /arch:AVX2 /std:c++20 /utf-8 /W3 /DUNICODE /D_UNICODE `"$PSScriptRoot\banco.cpp`" /Fe:banco.exe d3d12.lib dxgi.lib d3dcompiler.lib"
if ($LASTEXITCODE -ne 0) { throw "El banco de pruebas no compila" }
Copy-Item "$root\OptiScaler\shaders\evo_fg\precompile\EvoFg.hlsl", "$root\OptiScaler\shaders\evo_fg\precompile\EvoFlow.hlsl", "$root\OptiScaler\shaders\evo_fg\precompile\EvoField.hlsl" $out -Force
Write-Host "Listo: $out\banco.exe"
