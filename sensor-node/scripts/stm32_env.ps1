# =============================================================================
#  Localiza las herramientas instaladas por la extensión "STM32Cube for VS Code"
#  (bundles en %LOCALAPPDATA%\stm32cube\bundles) y las antepone al PATH.
#  Uso:  . .\scripts\stm32_env.ps1
# =============================================================================
$ErrorActionPreference = 'Stop'
$bundles = Join-Path $env:LOCALAPPDATA 'stm32cube\bundles'
if (-not (Test-Path $bundles)) {
    throw "No se encontró $bundles. Instale la extensión 'STM32Cube for VS Code' y abra el proyecto una vez."
}

function Get-LatestBundleBin([string]$name, [string]$exe) {
    $root = Join-Path $bundles $name
    if (-not (Test-Path $root)) { return $null }
    $hit = Get-ChildItem $root -Recurse -Filter $exe -File -ErrorAction SilentlyContinue |
           Sort-Object FullName -Descending | Select-Object -First 1
    if ($hit) { return $hit.DirectoryName }
    return $null
}

$tools = [ordered]@{
    'arm-none-eabi-gcc'    = Get-LatestBundleBin 'gnu-tools-for-stm32' 'arm-none-eabi-gcc.exe'
    'cmake'                = Get-LatestBundleBin 'cmake'               'cmake.exe'
    'ninja'                = Get-LatestBundleBin 'ninja'               'ninja.exe'
    'STM32_Programmer_CLI' = Get-LatestBundleBin 'programmer'          'STM32_Programmer_CLI.exe'
    'ST-LINK_gdbserver'    = Get-LatestBundleBin 'stlink-gdbserver'    'ST-LINK_gdbserver.exe'
    'arm-none-eabi-gdb'    = Get-LatestBundleBin 'gnu-gdb-for-stm32'   'arm-none-eabi-gdb.exe'
}

$missing = @()
foreach ($k in $tools.Keys) {
    if ($tools[$k]) {
        if (($env:Path -split ';') -notcontains $tools[$k]) { $env:Path = "$($tools[$k]);$env:Path" }
    } else {
        $missing += $k
    }
}
if ($missing.Count -gt 0) {
    Write-Warning ("Faltan bundles: " + ($missing -join ', ') +
        ". En VS Code: STM32Cube > 'Bundles Manager' > instalar.")
}
$global:GG_STM32_TOOLS = $tools
