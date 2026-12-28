# =============================================================================
#  Programa la NUCLEO-L432KC por ST-LINK (SWD) con STM32CubeProgrammer CLI.
#  "Connect under reset" + "hotplug": necesario porque el firmware pasa el 99 %
#  del tiempo en Stop 2 y el SWD no responde fuera del preset Debug.
#  Uso:  .\scripts\flash.ps1 [-Preset Debug|Release]
# =============================================================================
param([ValidateSet('Debug', 'Release')] [string]$Preset = 'Release')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'stm32_env.ps1')

$elf = Join-Path $root "build\$Preset\GlacioGuard_SensorNode.elf"
if (-not (Test-Path $elf)) { throw "No existe $elf. Ejecute primero .\scripts\build.ps1 -Preset $Preset" }

STM32_Programmer_CLI -c port=SWD mode=UR reset=HWrst freq=4000 -w "$elf" -v -rst
if ($LASTEXITCODE -ne 0) { throw "Programación fallida (¿NUCLEO conectada? ¿jumper JP1 IDD colocado?)" }
