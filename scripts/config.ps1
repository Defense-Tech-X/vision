$ErrorActionPreference = 'Stop'

$VisionRoot = Split-Path -Parent $PSScriptRoot
$VcpkgRoot  = Join-Path $VisionRoot 'tools\vcpkg'
$VcpkgExe   = Join-Path $VcpkgRoot 'vcpkg.exe'
$VswhereExe = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'

function Get-VsInstallPath {
    if (-not (Test-Path $VswhereExe)) { return $null }
    $path = & $VswhereExe -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath 2>$null
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($path)) { return $null }
    return $path.Trim()
}

function Get-VsDevCmdPath {
    $install = Get-VsInstallPath
    if (-not $install) { return $null }
    $bat = Join-Path $install 'Common7\Tools\VsDevCmd.bat'
    if (Test-Path $bat) { return $bat }
    return $null
}

function Find-Tool([string]$Name, [string[]]$ExtraPaths) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($path in $ExtraPaths) {
        if ($path -and (Test-Path $path)) { return $path }
    }
    return $null
}

function Get-VsCMakePath {
    $install = Get-VsInstallPath
    if (-not $install) { return $null }
    $candidate = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (Test-Path $candidate) { return $candidate }
    return $null
}

function Get-VsNinjaPath {
    $install = Get-VsInstallPath
    if (-not $install) { return $null }
    $candidate = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    if (Test-Path $candidate) { return $candidate }
    return $null
}

function Get-CMakePath {
    Find-Tool 'cmake.exe' @(
        (Get-VsCMakePath),
        'C:\Program Files\CMake\bin\cmake.exe'
    )
}

function Get-NinjaPath {
    Find-Tool 'ninja.exe' @(
        (Get-VsNinjaPath),
        (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links\ninja.exe')
    )
}

function Import-VsDevEnvironment {
    $vsdevcmd = Get-VsDevCmdPath
    if (-not $vsdevcmd) {
        throw 'MSVC Build Tools not found. Run .\scripts\setup-machine.ps1 first.'
    }

    $marker = '__VSDEVCMD_ENV_START__'
    $output = & cmd.exe /c "call `"$vsdevcmd`" -arch=amd64 -host_arch=amd64 -no_logo && echo $marker && set"
    if ($LASTEXITCODE -ne 0) {
        throw "VsDevCmd failed with exit code $LASTEXITCODE"
    }

    $dump = $false
    $lastName = $null
    foreach ($raw in $output) {
        $line = [string]$raw
        if (-not $dump) {
            if ($line.Trim() -eq $marker) { $dump = $true }
            continue
        }
        if ($line -match '^([A-Za-z0-9_().]+)=(.*)$') {
            $lastName = $matches[1]
            [System.Environment]::SetEnvironmentVariable($lastName, $matches[2], 'Process')
        } elseif ($lastName) {
            $previous = [System.Environment]::GetEnvironmentVariable($lastName, 'Process')
            [System.Environment]::SetEnvironmentVariable($lastName, "$previous$line", 'Process')
        }
    }
}

function Invoke-WingetInstall([string]$PackageId, [string]$OverrideArgs) {
    $winget = Get-Command winget -ErrorAction SilentlyContinue
    if (-not $winget) {
        throw "winget is not available. Install '$PackageId' manually."
    }
    $args = @(
        'install', '--id', $PackageId, '-e', '--accept-package-agreements', '--accept-source-agreements'
    )
    if ($OverrideArgs) {
        $args += @('--disable-interactivity', '--override', $OverrideArgs)
    } else {
        $args += @('--disable-interactivity')
    }
    & $winget.Source @args
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne -1978335189) {
        throw "winget install $PackageId failed with exit code $LASTEXITCODE"
    }
}
