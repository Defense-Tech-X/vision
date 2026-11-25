$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'config.ps1')

function Ensure-Msvc {
    if (Get-VsDevCmdPath) {
        Write-Host "MSVC: $(Get-VsInstallPath)"
        return
    }

    Write-Host 'MSVC Build Tools with C++ workload not found. Installing via winget...'
    $override = @(
        '--wait',
        '--passive',
        '--add', 'Microsoft.VisualStudio.Workload.VCTools',
        '--add', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '--includeRecommended'
    ) -join ' '
    try {
        Invoke-WingetInstall 'Microsoft.VisualStudio.BuildTools' $override
    } catch {
        Write-Host "Visual Studio 2026 Build Tools failed ($($_.Exception.Message)). Trying 2022..."
        Invoke-WingetInstall 'Microsoft.VisualStudio.2022.BuildTools' $override
    }

    if (-not (Get-VsDevCmdPath)) {
        throw 'MSVC Build Tools installed, but vswhere still cannot find VC tools. Reopen the terminal and rerun setup-machine.ps1.'
    }
    Write-Host "MSVC: $(Get-VsInstallPath)"
}

function Ensure-CMake {
    $cmake = Get-CMakePath
    if ($cmake) {
        Write-Host "CMake: $cmake"
        return
    }
    Write-Host 'CMake not found. Installing via winget...'
    Invoke-WingetInstall 'Kitware.CMake' $null
    $cmake = Get-CMakePath
    if (-not $cmake) {
        throw 'CMake was installed but is not on PATH. Reopen the terminal and rerun setup-machine.ps1.'
    }
    Write-Host "CMake: $cmake"
}

function Ensure-Ninja {
    $ninja = Get-NinjaPath
    if ($ninja) {
        Write-Host "Ninja: $ninja"
        return
    }
    Write-Host 'Ninja not found. Installing via winget...'
    Invoke-WingetInstall 'Ninja-build.Ninja' $null
    $ninja = Get-NinjaPath
    if (-not $ninja) {
        throw 'Ninja was installed but is not on PATH. Reopen the terminal and rerun setup-machine.ps1.'
    }
    Write-Host "Ninja: $ninja"
}

function Ensure-Git {
    $git = Get-Command git -ErrorAction SilentlyContinue
    if ($git) {
        Write-Host "Git: $($git.Source)"
        return
    }
    Write-Host 'Git not found. Installing via winget...'
    Invoke-WingetInstall 'Git.Git' $null
    $git = Get-Command git -ErrorAction SilentlyContinue
    if (-not $git) {
        throw 'Git was installed but is not on PATH. Reopen the terminal and rerun setup-machine.ps1.'
    }
    Write-Host "Git: $($git.Source)"
}

function Ensure-Vcpkg {
    if (-not (Test-Path $VcpkgExe)) {
        Write-Host "Cloning vcpkg into $VcpkgRoot"
        New-Item -ItemType Directory -Force (Split-Path $VcpkgRoot) | Out-Null
        git clone --depth 1 https://github.com/microsoft/vcpkg.git $VcpkgRoot
        & (Join-Path $VcpkgRoot 'bootstrap-vcpkg.bat') -disableMetrics
        if ($LASTEXITCODE -ne 0) { throw "vcpkg bootstrap failed with exit code $LASTEXITCODE" }
    }
    if (-not (Test-Path $VcpkgExe)) {
        throw "vcpkg.exe was not created at $VcpkgExe"
    }
    Write-Host "vcpkg: $VcpkgExe"
}

Ensure-Msvc
Ensure-CMake
Ensure-Ninja
Ensure-Git
Ensure-Vcpkg
Write-Host 'Vision toolchain is ready. Next: .\scripts\build.ps1'
