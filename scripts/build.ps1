param(
    [ValidateSet('debug', 'release')]
    [string]$Preset = 'debug'
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'config.ps1')

if (-not (Test-Path $VcpkgExe)) {
    throw "vcpkg is missing at $VcpkgExe. Run .\scripts\setup-machine.ps1 first."
}

Import-VsDevEnvironment

$cmake = Get-CMakePath
$ninja = Get-NinjaPath
if (-not $cmake) { throw 'CMake not found. Run .\scripts\setup-machine.ps1 first.' }
if (-not $ninja) { throw 'Ninja not found. Run .\scripts\setup-machine.ps1 first.' }

$env:PATH = "$(Split-Path $cmake);$(Split-Path $ninja);$env:PATH"
$env:CC = 'cl'
$env:CXX = 'cl'

# Ninja finds the headers a file depends on by the compiler's localized messages. In a console with
# another code page than at the first configure it does not recognise them, and an edited header
# rebuilds nothing.
& (Join-Path $env:SystemRoot 'System32\chcp.com') 866 | Out-Null

Set-Location $VisionRoot
& $cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build --preset $Preset
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$outDir = Join-Path $VisionRoot "out\$Preset"
Write-Host "Built vision-host.exe and vision-client.exe in $outDir"
