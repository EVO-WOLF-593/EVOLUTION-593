# Runs the test bench over every recording in a folder and prints one summary line each, plus the overall average.
#   powershell -ExecutionPolicy Bypass -File tools\banco\todas.ps1 -Banco <...\EVOLUTION-593\Banco> -Nombre v14 [-Hlsl x.hlsl] [-Define "A=1,B=2"]
param(
    [Parameter(Mandatory = $true)][string]$Banco,
    [string]$Nombre = "prueba",
    [string]$Hlsl = "",
    [string[]]$Define = @(),
    [string]$Salida = "$env:TEMP\evo-banco"
)
$exe = "$PSScriptRoot\..\..\x64\banco\banco.exe"
$all = @()
foreach ($dir in Get-ChildItem $Banco -Directory | Sort-Object Name) {
    $args = @($dir.FullName, "--out", (Join-Path $Salida "$Nombre\$($dir.Name)"), "--images", "2")
    if ($Hlsl) { $args += @("--hlsl", $Hlsl) }
    foreach ($d in ($Define -join ",").Split(",", [System.StringSplitOptions]::RemoveEmptyEntries)) { $args += @("--define", $d.Trim()) }
    $text = & $exe @args 2>&1 | Out-String
    $g = [regex]::Match($text, "generado\s+PSNR ([\d.]+) dB\s+SSIM ([\d.]+)")
    $r = [regex]::Match($text, "repetir\s+PSNR ([\d.]+) dB\s+SSIM ([\d.]+)")
    $m = [regex]::Match($text, "mezcla\s+PSNR ([\d.]+) dB\s+SSIM ([\d.]+)")
    $hu = [regex]::Match($text, "hud\s+generado ([\d.]+) dB\s+mezcla ([\d.]+)")
    $bo = [regex]::Match($text, "bordes\s+generado ([\d.]+) dB\s+mezcla ([\d.]+)")
    if ($g.Success) {
        $row = [pscustomobject]@{ Grabacion = $dir.Name; PSNR = [double]$g.Groups[1].Value; SSIM = [double]$g.Groups[2].Value;
            PSNR_repetir = [double]$r.Groups[1].Value; PSNR_mezcla = [double]$m.Groups[1].Value; SSIM_mezcla = [double]$m.Groups[2].Value;
            HUD = [double]$hu.Groups[1].Value; HUD_mezcla = [double]$hu.Groups[2].Value; Bordes = [double]$bo.Groups[1].Value; Bordes_mezcla = [double]$bo.Groups[2].Value }
        $all += $row
    } else { Write-Host "Sin resultado: $($dir.Name)`n$text" }
}
$all | Format-Table -AutoSize | Out-String | Write-Host
if ($all.Count -gt 0) {
    "MEDIA {0}: PSNR {1:N2}  SSIM {2:N4}  HUD {6:N2}  bordes {7:N2}   (repetir {3:N2}, mezcla {4:N2} / {5:N4}, HUD {8:N2}, bordes {9:N2})" -f $Nombre,
        ($all | Measure-Object PSNR -Average).Average, ($all | Measure-Object SSIM -Average).Average,
        ($all | Measure-Object PSNR_repetir -Average).Average, ($all | Measure-Object PSNR_mezcla -Average).Average,
        ($all | Measure-Object SSIM_mezcla -Average).Average,
        ($all | Measure-Object HUD -Average).Average, ($all | Measure-Object Bordes -Average).Average,
        ($all | Measure-Object HUD_mezcla -Average).Average, ($all | Measure-Object Bordes_mezcla -Average).Average
}
