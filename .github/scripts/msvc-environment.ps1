$ErrorActionPreference = 'Stop'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -latest -products '*' -version '[18.0,19.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $installation) {
    throw 'Visual Studio 2026 with the x64 C++ tools is required for C++26 CI.'
}

$previousEnvironment = @{}
$pinnedVcpkgRoot = $env:VCPKG_ROOT
Get-ChildItem Env: | ForEach-Object {
    $previousEnvironment[$_.Name] = $_.Value
}

. (Join-Path $installation 'Common7/Tools/Launch-VsDevShell.ps1') `
    -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null

if ($pinnedVcpkgRoot) {
    $env:VCPKG_ROOT = $pinnedVcpkgRoot
}

# Prefer Visual Studio's native Ninja over any unrelated MSYS/MinGW installation.
$ninjaDirectory = Join-Path $installation 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja'
if (-not (Test-Path -LiteralPath (Join-Path $ninjaDirectory 'ninja.exe'))) {
    throw "Visual Studio Ninja was not found at $ninjaDirectory"
}
$env:PATH = "$ninjaDirectory;$env:PATH"

# Shell changes do not otherwise survive the next Actions step. Export only
# changes introduced by the developer shell; do not dump the runner environment.
Get-ChildItem Env: | ForEach-Object {
    if (-not $previousEnvironment.ContainsKey($_.Name) -or $previousEnvironment[$_.Name] -ne $_.Value) {
        "$($_.Name)=$($_.Value)" | Out-File -LiteralPath $env:GITHUB_ENV -Encoding utf8 -Append
    }
}
