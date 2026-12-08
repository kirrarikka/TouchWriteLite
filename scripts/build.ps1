param(
    [switch]$Clean,
    [string]$VsPath = $env:TOUCHWRITE_VS_PATH
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'
$dist = Join-Path $root 'dist'

function Resolve-TouchWriteToolchain {
    param([string]$RequestedPath)

    $candidates = [System.Collections.Generic.List[string]]::new()
    if ($RequestedPath) { $candidates.Add($RequestedPath) }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $found = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($LASTEXITCODE -eq 0) {
            foreach ($path in @($found)) {
                if ($path -and $path.Trim()) { $candidates.Add($path.Trim()) }
            }
        }
    }

    foreach ($edition in @('Enterprise', 'Professional', 'Community', 'BuildTools')) {
        $candidates.Add((Join-Path $env:ProgramFiles "Microsoft Visual Studio\2022\$edition"))
    }

    foreach ($candidate in $candidates) {
        if (-not (Test-Path -LiteralPath $candidate)) { continue }
        $resolvedRoot = (Resolve-Path -LiteralPath $candidate).Path
        $devShell = Join-Path $resolvedRoot 'Common7\Tools\Launch-VsDevShell.ps1'
        $cmake = Join-Path $resolvedRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if ((Test-Path -LiteralPath $devShell) -and (Test-Path -LiteralPath $cmake)) {
            return [pscustomobject]@{
                Root = $resolvedRoot
                DevShell = $devShell
                CMake = $cmake
            }
        }
    }

    throw 'Visual Studio 2022 C++ Build Tools and CMake were not found. Install the Desktop development with C++ workload, or set TOUCHWRITE_VS_PATH.'
}

$toolchain = Resolve-TouchWriteToolchain -RequestedPath $VsPath

if ($Clean -and (Test-Path -LiteralPath $build)) {
    Remove-Item -LiteralPath $build -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $build | Out-Null
New-Item -ItemType Directory -Force -Path $dist | Out-Null

& $toolchain.DevShell -VsInstallationPath $toolchain.Root -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
& $toolchain.CMake -S $root -B $build -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }

& $toolchain.CMake --build $build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

$exe = Join-Path $build 'Release\TouchWriteLite.exe'
Copy-Item -LiteralPath $exe -Destination (Join-Path $dist 'TouchWriteLite.exe') -Force
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination $dist -Force -ErrorAction SilentlyContinue
Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination $dist -Force -ErrorAction SilentlyContinue

$item = Get-Item -LiteralPath (Join-Path $dist 'TouchWriteLite.exe')
Write-Host ("Built: {0} ({1:N0} bytes)" -f $item.FullName, $item.Length)