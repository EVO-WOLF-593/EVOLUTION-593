# EVOLUTION-593: builds the DLL and the installer and puts the package together in x64\paquete.
#
#   powershell -ExecutionPolicy Bypass -File crear_paquete.ps1
#
# Result: x64\paquete\EVOLUTION-593-<version>\ and its .zip. The third-party runtime files (FidelityFX, XeSS) are
# taken from the submodules; the DLL, the installer and the default OptiScaler.ini come from this build.

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$version = (Select-String -Path "$root\OptiScaler\resource.h" -Pattern 'ILION_VERSION_STR "([^"]+)"').Matches[0].Groups[1].Value

$vs = & "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
$msbuild = Join-Path $vs "MSBuild\Current\Bin\MSBuild.exe"
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"

Write-Host "Compilando EVOLUTION-593 $version..."
& $msbuild "$root\OptiScaler.sln" /p:Configuration=Release /p:Platform=x64 /m /v:minimal /nologo
if ($LASTEXITCODE -ne 0) { throw "La DLL no compila" }

$tools = "$root\x64\instalador"
New-Item -ItemType Directory -Force $tools | Out-Null
cmd /c "`"$vcvars`" >nul 2>&1 && cd /d `"$tools`" && cl /nologo /EHsc /O2 /std:c++20 /utf-8 /W3 /DUNICODE /D_UNICODE `"$root\OptiScaler\misc\renegado\instalador\instalador.cpp`" /Fe:INSTALAR-EVOLUTION-593.exe ole32.lib shell32.lib user32.lib version.lib bcrypt.lib urlmon.lib comdlg32.lib advapi32.lib /link /SUBSYSTEM:CONSOLE /DEPENDENTLOADFLAG:0x800"
if ($LASTEXITCODE -ne 0) { throw "El instalador no compila" }

$name = "EVOLUTION-593-$version"
$package = "$root\x64\paquete\$name"
$files = "$package\EVOLUTION-593-archivos"
if (Test-Path $package) { Remove-Item -Recurse -Force $package }
New-Item -ItemType Directory -Force "$files\Licenses" | Out-Null

Copy-Item "$tools\INSTALAR-EVOLUTION-593.exe" $package
Copy-Item "$root\x64\Release\a\OptiScaler.dll", "$root\x64\Release\a\OptiScaler.ini" $files
New-Item -ItemType Directory -Force "$files\OptiScaler" | Out-Null
$amdFiles = "$root\external\FidelityFX-SDK-v2"
$intel = "$root\external\xess"
Copy-Item ("framegeneration", "loader", "upscaler" | ForEach-Object { $k = $_; "dx12", "vk" | ForEach-Object { "$amdFiles\Kits\FidelityFX\signedbin\amd_fidelityfx_${k}_$_.dll" } }) "$files\OptiScaler"
Copy-Item ("libxell", "libxess", "libxess_dx11", "libxess_fg" | ForEach-Object { "$intel\bin\$_.dll" }) "$files\OptiScaler"
Copy-Item "$amdFiles\docs\license.md" "$files\Licenses\FidelityFX_v2_LICENSE.md"
Copy-Item "$amdFiles\3rdpartynotice.md" "$files\Licenses\FidelityFX_v2_3rdpartynotice.md"
Copy-Item "$intel\LICENSE.txt" "$files\Licenses\XeSS_LICENSE.txt"
Copy-Item "$intel\third-party-programs.txt" "$files\Licenses\XeSS_third-party-programs.txt"
# Only for the games without an upscaler: the installer leaves it out of the others, and gets MFG Unlocker by itself
New-Item -ItemType Directory -Force "$files\MFG-Unlocker" | Out-Null
Copy-Item "$root\external\MFG-Unlocker\RTX40MFG-UI.ini" "$files\MFG-Unlocker"
Copy-Item "$root\external\MFG-Unlocker\LICENSE.txt" "$files\Licenses\MFG-Unlocker_MIT.txt"
# The licences of what is compiled into the DLL
$inside = @("OptiScaler\include\imgui\LICENSE.txt", "OptiScaler\include\detours\LICENSE.md", "OptiScaler\include\flag-set-cpp\LICENCE",
    "external\spdlog\LICENSE", "external\simpleini\LICENCE.txt", "external\magic_enum\LICENSE", "external\unordered_dense\LICENSE",
    "external\nvapi\License.txt", "external\vulkan\LICENSE.md", "OptiScaler\library\vulkan\LICENSE.txt", "external\FidelityFX-SDK\LICENSE.txt",
    "external\streamline\license.txt", "external\latencyflex\LICENSE", "external\reshade\LICENSE.md", "external\freetype\LICENSE.TXT",
    "external\freetype\docs\FTL.TXT", "OptiScaler\menu\font\LICENSE.md", "OptiScaler\menu\font\OFL-RussoOne.txt", "OptiScaler\menu\font\OFL-ShareTechMono.txt")
$texts = $inside | ForEach-Object { "==== $_ ====`r`n`r`n" + (Get-Content -Raw -Encoding utf8 "$root\$_") + "`r`n" }
$mit = (Get-Content -Raw -Encoding utf8 "$root\external\MFG-Unlocker\LICENSE.txt") -replace "(?s)^.*?(?=Permission is hereby)", ""
$texts += "==== JSON for Modern C++ (https://github.com/nlohmann/json) ====`r`n`r`nMIT License`r`nCopyright (c) 2013-2025 Niels Lohmann`r`n`r`n$mit"
$texts += "==== AMD Anti-Lag 2 SDK ====`r`n`r`nCopyright (c) 2024 Advanced Micro Devices, Inc. All rights reserved.`r`n`r`n$mit"
$texts += "==== AMD FidelityFX FSR 2 ====`r`n`r`nCopyright (c) 2022-2023 Advanced Micro Devices, Inc. All rights reserved.`r`n`r`n$mit"
$texts += "==== stb_image ====`r`n`r`nCopyright (c) 2017 Sean Barrett`r`n`r`n$mit"
Set-Content -Encoding utf8 "$files\Licenses\LICENCIAS_DE_TERCEROS.txt" $texts
Copy-Item "$root\LICENSE" "$files\Licenses\EVOLUTION-593_GPL-3.0.txt"
Copy-Item "$root\OptiScaler\menu\font\Apache-PermanentMarker.txt" "$files\Licenses\PermanentMarker_Apache-2.0.txt"
Copy-Item "$root\THIRD_PARTY_NOTICES.md" "$files\Licenses\"

@"
EVOLUTION-593 $version
=======================

Instalar
--------
1. Cierra el juego.
2. Abre INSTALAR-EVOLUTION-593.exe y elige la carpeta del juego.
   (Tambien puedes arrastrar el .exe del juego encima del instalador.)
3. El instalador mira que tipo de juego es, copia solo lo necesario, deja puestos
   los ajustes y te dice que activar en el juego.
4. Abre el juego y pulsa Insert.

Que juegos valen
----------------
Los de DirectX 12 que tengan DLSS, FSR o XeSS en sus opciones graficas, aunque no
traigan generacion de fotogramas propia. Los de DirectX 11 con DLSS, FSR o XeSS
tambien, pero todavia en pruebas.
Los que no tienen ninguno de los tres tambien, con el modo SIN ESCALADOR (en pruebas):
el instalador te lo pregunta y, si dices que si, descarga MFG Unlocker de la pagina de su
autor. Probado en Assassin's Creed Odyssey con una tarjeta NVIDIA.
En los de DirectX 11 tambien puedes instalar solo el SUAVIZADOR: quita los dientes de
sierra y da nitidez, sin generar fotogramas. La tecla Supr lo pone y lo quita.
Los de Vulkan con DLSS, FSR o XeSS tambien, en pruebas. Probado en Indiana Jones y el Gran
Circulo. Sin escalador, los de Vulkan no valen.
No valen los de 32 bits, ni los que llevan antitrampas. No lo uses en juegos en linea.

Tarjetas graficas
-----------------
NVIDIA RTX: probado. AMD Radeon: en pruebas. Intel Arc: sin probar.
Va mejor cuanto mas fotogramas reales de el juego: por debajo de 40 es normal notar retraso.

Si ya tenias una version anterior de EVOLUTION-593 en ese juego, se actualiza
y tus ajustes (OptiScaler.ini) se conservan.

Quitar
------
Con el juego cerrado, abre evolution-593-desinstalar.exe en la carpeta del juego y escribe S.
Se devuelven los archivos que habia antes. Tu carpeta EVOLUTION-593 (perfiles, capturas,
versiones de FSR) se conserva.

Licencias
---------
GPL-3.0, sin garantia. Es una modificacion de ILION (de ENE4S), que lo es de OptiScaler.
No es una version oficial de ninguno de los dos.
El codigo fuente esta en la misma pagina de GitHub de la que bajaste esto. Componentes de terceros en EVOLUTION-593-archivos\Licenses.
"@ | Set-Content -Encoding utf8 "$package\LEEME.txt"

$zip = "$root\x64\paquete\$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $package -DestinationPath $zip
Write-Host "Paquete listo: $zip"

# The package for Radeon RX 7000 and 9000: the same plus Neural Rendering (Mochizuki, DLSSNR-AMD, MIT), without any of
# NVIDIA's data: the installer makes it from the user's own nvngx_dlssnr.dll. Its zip is not in git: download it from
# https://gitlab.com/mochizuki0323/DLSSNR-AMD/-/releases into external\Mochizuki
$nrVersion = "0.1.2"
$nrZip = "$root\external\Mochizuki\DLSSNR-AMD-Vulkan-Windows-0.1.2-alpha-hotfix-x86_64.zip"
$nrSha = "B0A6B4714DA50F367F9DE18B35E219D39232ED944244121FE0DA7692B120993D"
if (-not (Test-Path $nrZip)) { Write-Host "Sin $nrZip : no se hace el paquete para AMD"; return }
if ((Get-FileHash $nrZip -Algorithm SHA256).Hash -ne $nrSha) { throw "El zip de Mochizuki no es el esperado" }
$nrFrom = "$root\x64\mochizuki"
if (Test-Path $nrFrom) { Remove-Item -Recurse -Force $nrFrom }
Expand-Archive -Path $nrZip -DestinationPath $nrFrom
$amd = "$root\x64\paquete-amd\$name-AMD"
if (Test-Path $amd) { Remove-Item -Recurse -Force $amd }
New-Item -ItemType Directory -Force "$root\x64\paquete-amd" | Out-Null
Copy-Item -Recurse $package $amd
$nr = "$amd\EVOLUTION-593-archivos\NR-AMD"
New-Item -ItemType Directory -Force "$nr\model-tools", "$nr\Licencias" | Out-Null
Copy-Item -Recurse "$nrFrom\dlssnr-amd", "$nrFrom\CC_SMALL_FP8_OPTIMIZED", "$nrFrom\CC_SILVER_AARDWOLD_OPTIMIZED" $nr
Copy-Item "$nrFrom\model-tools\dlssnr_extract_model.exe" "$nr\model-tools"
Copy-Item "$nrFrom\model-tools\gpu-ids.txt", "$nrFrom\optiscaler\asi\dlssnr-amd.asi" $nr
Copy-Item "$nrFrom\optiscaler\asi\nr_present_probe.exe" "$nr\dlssnr-amd"
Copy-Item "$nrFrom\ini\dlssnr-amd-optiscaler.ini" "$nr\dlssnr-amd.ini"
Copy-Item "$nrFrom\optiscaler\asi\*LICENSE.txt" "$nr\Licencias"
Copy-Item "$root\external\Mochizuki\LICENSE.txt" "$nr\Licencias\DLSSNR-AMD_MIT.txt"
Copy-Item "$root\external\Mochizuki\THIRD_PARTY.md" "$nr\Licencias\DLSSNR-AMD_THIRD_PARTY.md"
Set-Content -Encoding ascii "$nr\version.txt" $nrVersion
if (Get-ChildItem -Recurse $nr -Include "nvngx*", "CC_*.bin") { throw "El paquete lleva datos de NVIDIA" }
@"

Neural Rendering en Radeon RX 7000 y 9000 (en pruebas)
------------------------------------------------------
Este paquete lo incluye. El instalador pregunta si lo quieres: contesta S.
Hace falta el archivo nvngx_dlssnr.dll, que es de NVIDIA y no puede ir aqui. El
instalador lo busca en tus juegos de Steam; si no lo encuentra, te deja elegirlo.
Sirven la version 310.9.16 (la mejor: trae tambien la red rapida) y la 310.8.0.
Lo hace Mochizuki (DLSSNR-AMD, licencia MIT): https://gitlab.com/mochizuki0323/DLSSNR-AMD
En el juego: Insert, Mejoras, Neural Rendering, o la tecla F6.
"@ | Add-Content -Encoding utf8 "$amd\LEEME.txt"
$amdZip = "$amd.zip"
if (Test-Path $amdZip) { Remove-Item -Force $amdZip }
Compress-Archive -Path $amd -DestinationPath $amdZip
Remove-Item -Recurse -Force $nrFrom
Write-Host "Paquete para AMD listo: $amdZip"
