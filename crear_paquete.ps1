# EVOLUTION-593: builds the DLL and the installer and puts the package together in x64\paquete.
#
#   powershell -ExecutionPolicy Bypass -File crear_paquete.ps1
#
# Result: x64\paquete\EVOLUTION-593-<version>\ and its .zip. The third-party runtime files (FidelityFX, XeSS) are
# taken from the submodules; the DLL, the installer and the default OptiScaler.ini come from this build.

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$version = (Select-String -Path "$root\OptiScaler\resource.h" -Pattern 'EVO_VERSION_STR "([^"]+)"').Matches[0].Groups[1].Value

$vs = & "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
$msbuild = Join-Path $vs "MSBuild\Current\Bin\MSBuild.exe"
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"

Write-Host "Compilando EVOLUTION-593 $version..."
& $msbuild "$root\OptiScaler.sln" /t:OptiScaler /p:Configuration=Release /p:Platform=x64 /m /v:minimal /nologo
if ($LASTEXITCODE -ne 0) { throw "La DLL no compila" }
if ([Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes("$root\x64\Release\a\OptiScaler.dll")).Contains("EVOLUTION-593 bench")) { throw "Esta DLL lleva el grabador del banco: es solo nuestra" }

cmd /c "`"$root\tools\compilar_quitar_reshade.bat`""
if ($LASTEXITCODE -ne 0) { throw "DESINSTALAR-RESHADE no compila" }
cmd /c "`"$root\tools\compilar_instalador.bat`""
if ($LASTEXITCODE -ne 0) { throw "El instalador no compila" }
$tools = "$root\x64\instalador"

$name = "EVOLUTION-593-$version"
$package = "$root\x64\paquete\$name"
$files = "$package\EVOLUTION-593-archivos"
if (Test-Path $package) { Remove-Item -Recurse -Force $package }
New-Item -ItemType Directory -Force "$files\Licenses" | Out-Null

Copy-Item "$tools\INSTALAR-EVOLUTION-593.exe" $package
Copy-Item "$root\x64\Release\a\OptiScaler.dll", "$root\x64\Release\a\OptiScaler.ini", "$root\x64\Release\a\DESINSTALAR-RESHADE.exe" $files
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
    "external\freetype\docs\FTL.TXT", "OptiScaler\menu\font\LICENSE.md")
$texts = $inside | ForEach-Object { "==== $_ ====`r`n`r`n" + (Get-Content -Raw -Encoding utf8 "$root\$_") + "`r`n" }
$mit = (Get-Content -Raw -Encoding utf8 "$root\external\MFG-Unlocker\LICENSE.txt") -replace "(?s)^.*?(?=Permission is hereby)", ""
$texts += "==== JSON for Modern C++ (https://github.com/nlohmann/json) ====`r`n`r`nMIT License`r`nCopyright (c) 2013-2025 Niels Lohmann`r`n`r`n$mit"
$texts += "==== AMD Anti-Lag 2 SDK ====`r`n`r`nCopyright (c) 2024 Advanced Micro Devices, Inc. All rights reserved.`r`n`r`n$mit"
$texts += "==== AMD FidelityFX FSR 2 ====`r`n`r`nCopyright (c) 2022-2023 Advanced Micro Devices, Inc. All rights reserved.`r`n`r`n$mit"
$texts += "==== stb_image ====`r`n`r`nCopyright (c) 2017 Sean Barrett`r`n`r`n$mit"
Set-Content -Encoding utf8 "$files\Licenses\LICENCIAS_DE_TERCEROS.txt" $texts
Copy-Item "$root\LICENSE" "$files\Licenses\EVOLUTION-593_GPL-3.0.txt"
Copy-Item "$root\OptiScaler\menu\font\Apache-PermanentMarker.txt" "$files\Licenses\PermanentMarker_Apache-2.0.txt"
Copy-Item "$root\THIRD_PARTY_NOTICES.md", "$root\CREDITS.md" "$files\Licenses\"

@"
EVOLUTION-593 $version
=======================

Instalar
--------
1. Cierra el juego.
2. Abre INSTALAR-EVOLUTION-593.exe y escribe el nombre del juego, o elígelo en la lista. Si no sale, arrastra a la ventana
   el .exe del juego o elige su carpeta.
3. El instalador mira qué tipo de juego es, copia solo lo necesario y te dice qué activar en el juego.
4. Abre el juego y pulsa Insert.
Si ya tenías una versión anterior, se actualiza y tus ajustes se conservan.

Qué juegos valen
----------------
- DirectX 12 con DLSS, FSR o XeSS en sus opciones gráficas.
- DirectX 11 y Vulkan con DLSS, FSR o XeSS: en pruebas.
- DirectX 12 y 11 sin ninguno de los tres: modo SIN ESCALADOR, en pruebas. Descarga MFG Unlocker de la página de su autor.
- En los de DirectX 11 sin escalador puedes poner solo el SUAVIZADOR (tecla Supr).
No valen los de 32 bits, ni los que llevan antitrampas. No lo uses en juegos en línea.

Tarjetas gráficas
-----------------
NVIDIA RTX: probado. AMD Radeon: en pruebas. Intel Arc: sin probar.
Va mejor cuantos más fotogramas reales dé el juego: por debajo de 40 es normal notar retraso.

Quitar
------
Con el juego cerrado, abre evolution-593-desinstalar.exe en la carpeta del juego.
Se quita todo y se devuelven los archivos que había antes. Si pusiste ReShade desde el mod, también se quita.
Si un juego no abre por culpa de ReShade, DESINSTALAR-RESHADE.exe quita solo ReShade.

English
-------
Close the game, open INSTALAR-EVOLUTION-593.exe and drop the game's .exe on its window. It is in English too: the switch
is at the top right. In the game, press Insert. To remove it, open evolution-593-desinstalar.exe in the game's folder.
Single player, 64-bit games only. Never use it in online games or with anti-cheat.

Licencias
---------
GPL-3.0, sin garantía. Es una modificación de OptiScaler, no una versión oficial suya. Quién hizo cada cosa y las licencias
de los componentes de terceros: EVOLUTION-593-archivos\Licenses.
El código fuente está en la misma página de GitHub de la que bajaste esto.
"@ | Set-Content -Encoding utf8 "$package\LEEME.txt"

$zip = "$root\x64\paquete\$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $package -DestinationPath $zip
Write-Host "Paquete listo: $zip"

# The package for Radeon RX 7000 and 9000: the same plus Neural Rendering (DLSSNR-AMD, mochizuki0323, MIT), without any of
# NVIDIA's data: the installer makes it from the user's own nvngx_dlssnr.dll. Its zip is not in git: download it from
# https://gitlab.com/mochizuki0323/DLSSNR-AMD/-/releases into external\Mochizuki
$nrZip = "$root\external\Mochizuki\DLSSNR-AMD-Vulkan-Windows-0.1.2-alpha-hotfix-x86_64.zip"
$nrSha = "B0A6B4714DA50F367F9DE18B35E219D39232ED944244121FE0DA7692B120993D"
if (-not (Test-Path $nrZip)) { Write-Host "Sin $nrZip : no se hace el paquete para Radeon"; return }
if ((Get-FileHash $nrZip -Algorithm SHA256).Hash -ne $nrSha) { throw "El zip de DLSSNR-AMD no es el esperado" }
$from = "$root\x64\mochizuki"
if (-not (Test-Path "$from\listo.txt")) {
    if (Test-Path $from) { Remove-Item -Recurse -Force $from }
    New-Item -ItemType Directory -Force $from | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xf $nrZip -C $from
    if ($LASTEXITCODE -ne 0) { throw "El zip de DLSSNR-AMD no se pudo abrir" }
    Set-Content "$from\listo.txt" $nrSha
}
$amd = "$root\x64\paquete\$name-Radeon"
if (Test-Path $amd) { Remove-Item -Recurse -Force $amd }
Copy-Item -Recurse $package $amd
$nr = "$amd\EVOLUTION-593-archivos\NR-AMD"
New-Item -ItemType Directory -Force "$nr\Licencias" | Out-Null
Copy-Item -Recurse "$from\dlssnr-amd", "$from\CC_SMALL_FP8_OPTIMIZED", "$from\CC_SILVER_AARDWOLD_OPTIMIZED", "$from\model-tools" $nr
Move-Item "$nr\model-tools\gpu-ids.txt" $nr
Copy-Item "$from\optiscaler\asi\dlssnr-amd.asi" $nr
Copy-Item "$from\optiscaler\asi\nr_present_probe.exe" "$nr\dlssnr-amd"
Copy-Item "$from\ini\dlssnr-amd-optiscaler-renodx.ini" "$nr\dlssnr-amd.ini"
Copy-Item "$from\optiscaler\asi\*LICENSE.txt" "$nr\Licencias"
Copy-Item "$root\external\Mochizuki\LICENSE.txt" "$nr\Licencias\DLSSNR-AMD_MIT.txt"
Copy-Item "$root\external\Mochizuki\THIRD_PARTY.md" "$nr\Licencias\DLSSNR-AMD_THIRD_PARTY.md"
if (Get-ChildItem -Recurse -File $nr | Where-Object { $_.Name -like "nvngx*" -or $_.Name -like "CC_*.bin" }) { throw "El paquete lleva datos de NVIDIA" }
@"

Neural Rendering en Radeon RX 7000 y 9000 (en pruebas)
------------------------------------------------------
Este paquete lo incluye: en el instalador, enciende su interruptor.
Hace falta el archivo nvngx_dlssnr.dll, que es de NVIDIA y no puede ir aquí. El instalador lo busca en tus juegos de Steam;
si no lo encuentra, te deja elegirlo. Sirven la versión 310.9.16 (la mejor: trae también la red rápida) y la 310.8.0.
En el juego: Insert, placa Neural Rendering, o la tecla F6. La primera vez tarda alrededor de un minuto en prepararse.
Si no funciona, manda los archivos dlssnr-amd.log y OptiScaler.log de la carpeta del juego.
Lo hace mochizuki0323 (DLSSNR-AMD, licencia MIT): https://gitlab.com/mochizuki0323/DLSSNR-AMD
"@ | Add-Content -Encoding utf8 "$amd\LEEME.txt"
$amdZip = "$amd.zip"
if (Test-Path $amdZip) { Remove-Item -Force $amdZip }
Compress-Archive -Path $amd -DestinationPath $amdZip
Write-Host "Paquete para Radeon listo: $amdZip"
