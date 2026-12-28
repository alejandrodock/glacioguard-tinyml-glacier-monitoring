# =============================================================================
#  Compila el firmware desde cualquier terminal (sin abrir VS Code).
#  Uso:  .\scripts\build.ps1 [-Preset Debug|Release] [-Clean]
# =============================================================================
param(
    [ValidateSet('Debug', 'Release')] [string]$Preset = 'Release',
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'stm32_env.ps1')

Push-Location $root
try {
    if ($Clean -and (Test-Path "build\$Preset")) { Remove-Item -Recurse -Force "build\$Preset" }
    cmake --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "cmake configure falló" }
    cmake --build --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "compilación falló" }
    Write-Host "`nOK -> build\$Preset\GlacioGuard_SensorNode.elf / .hex / .bin" -ForegroundColor Green
} finally {
    Pop-Location
}
