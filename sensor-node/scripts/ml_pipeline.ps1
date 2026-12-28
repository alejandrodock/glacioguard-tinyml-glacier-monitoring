# =============================================================================
#  Pipeline ML completo: (opcional fetch La Paz) -> 4 modelos -> INT8 -> C
#  Uso:  .\scripts\ml_pipeline.ps1 [-FetchLaPaz] [-Placeholder] [-EmbedTflite] [-Build]
# =============================================================================
param([switch]$FetchLaPaz, [switch]$Placeholder, [switch]$EmbedTflite, [switch]$Build)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$ml   = Join-Path $root 'ml_pipeline'
$venv = Join-Path $ml '.venv\Scripts\python.exe'

if (-not (Test-Path $venv)) {
    $py = Get-ChildItem "$env:LOCALAPPDATA\Programs\Python\Python31*\python.exe" -ErrorAction SilentlyContinue |
          Sort-Object FullName -Descending | Select-Object -First 1
    if (-not $py) { throw "Python 3.10-3.12 no encontrado. Instale con: winget install Python.Python.3.12" }
    & $py.FullName -m venv (Join-Path $ml '.venv')
    if ($LASTEXITCODE) { throw 'creación de venv falló' }
    & $venv -m pip install --upgrade pip
    if ($LASTEXITCODE) { throw 'actualización de pip falló' }
    & $venv -m pip install -r (Join-Path $ml 'requirements.txt')
    if ($LASTEXITCODE) { throw 'pip install falló' }
}

Push-Location $ml
try {
    if ($FetchLaPaz) {
        & $venv fetch_lapaz_data.py
        if ($LASTEXITCODE) { throw 'fetch_lapaz_data falló' }
    }
    if ($Placeholder) {
        & $venv tflite_to_c_array.py --placeholder
        if ($LASTEXITCODE) { throw 'export placeholder falló' }
    } else {
        & $venv train_autoencoder.py;  if ($LASTEXITCODE) { throw 'train falló' }
        & $venv quantize_tflite.py;    if ($LASTEXITCODE) { throw 'quantize falló' }
        $args_ = @(); if ($EmbedTflite) { $args_ += '--embed-tflite' }
        & $venv tflite_to_c_array.py @args_; if ($LASTEXITCODE) { throw 'export falló' }
    }
} finally { Pop-Location }

if ($Build) { & (Join-Path $PSScriptRoot 'build.ps1') -Preset Release }
