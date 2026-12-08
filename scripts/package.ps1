param(
    [switch]$SkipBuild,
    [string]$PfxPath,
    [string]$CertificateThumbprint,
    [string]$TimestampUrl = 'http://timestamp.digicert.com',
    [string]$VsPath = $env:TOUCHWRITE_VS_PATH
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$app = Join-Path $dist 'TouchWriteLite.exe'
$version = '1.0.0'
$setupName = "TouchWriteLite-Setup-$version.exe"

if ($PfxPath -and $CertificateThumbprint) {
    throw 'Use either -PfxPath or -CertificateThumbprint, not both.'
}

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

function Get-SignTool {
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    if (-not (Test-Path -LiteralPath $kits)) { throw "Windows SDK bin directory not found: $kits" }
    $tool = Get-ChildItem -LiteralPath $kits -Directory |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64\signtool.exe' } |
        Where-Object { Test-Path -LiteralPath $_ } |
        Select-Object -First 1
    if (-not $tool) { throw 'signtool.exe was not found in the Windows SDK.' }
    return $tool
}

function Invoke-CodeSign([string]$filePath) {
    if (-not $PfxPath -and -not $CertificateThumbprint) { return }

    $signtool = Get-SignTool
    $common = @('sign', '/fd', 'SHA256', '/td', 'SHA256', '/tr', $TimestampUrl)
    if ($PfxPath) {
        $resolvedPfx = (Resolve-Path -LiteralPath $PfxPath).Path
        $securePassword = Read-Host '请输入代码签名 PFX 密码' -AsSecureString
        $passwordPtr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($securePassword)
        try {
            $plainPassword = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($passwordPtr)
            & $signtool @common /f $resolvedPfx /p $plainPassword $filePath
        }
        finally {
            if ($passwordPtr -ne [IntPtr]::Zero) {
                [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($passwordPtr)
            }
            $plainPassword = $null
        }
    }
    else {
        & $signtool @common /sha1 $CertificateThumbprint $filePath
    }
    if ($LASTEXITCODE -ne 0) { throw "Code signing failed: $filePath" }

    & $signtool verify /pa /v $filePath
    if ($LASTEXITCODE -ne 0) { throw "Signature verification failed: $filePath" }
    Write-Host "Signed: $filePath"
}

$running = Get-Process TouchWriteLite -ErrorAction SilentlyContinue
$wasRunning = $running -and ($running.Path -like "$dist*")
if (Test-Path -LiteralPath $app) {
    & $app --quit 2>$null
    Start-Sleep -Milliseconds 350
}

if (-not $SkipBuild) {
    $buildArgs = @{}
    if ($VsPath) { $buildArgs.VsPath = $VsPath }
    & (Join-Path $PSScriptRoot 'build.ps1') @buildArgs
}

if (-not (Test-Path -LiteralPath $app)) {
    throw "Application executable not found: $app"
}

# The application must be signed before it is embedded into the installer.
Invoke-CodeSign $app

$payloadDir = Join-Path $root 'installer\payload'
New-Item -ItemType Directory -Force -Path $payloadDir | Out-Null
Copy-Item -LiteralPath $app -Destination (Join-Path $payloadDir 'TouchWriteLite.exe') -Force

$toolchain = Resolve-TouchWriteToolchain -RequestedPath $VsPath
$build = Join-Path $root 'build'

& $toolchain.DevShell -VsInstallationPath $toolchain.Root -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
& $toolchain.CMake -S $root -B $build -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }

& $toolchain.CMake --build $build --config Release --target TouchWriteLiteSetup --parallel
if ($LASTEXITCODE -ne 0) { throw 'Installer build failed.' }

New-Item -ItemType Directory -Force -Path $dist | Out-Null
$stub = Join-Path $build 'Release\TouchWriteLiteSetup.exe'
$output = Join-Path $dist $setupName
Copy-Item -LiteralPath $stub -Destination $output -Force

# Sign the outer installer after its payload has been embedded.
Invoke-CodeSign $output

$hash = Get-FileHash -LiteralPath $output -Algorithm SHA256
$hashFile = "$output.sha256.txt"
Set-Content -LiteralPath $hashFile -Value ("{0}  {1}" -f $hash.Hash.ToLowerInvariant(), $setupName) -Encoding ascii

$item = Get-Item -LiteralPath $output
$signature = Get-AuthenticodeSignature -LiteralPath $output
Write-Host ("Installer: {0} ({1:N0} bytes)" -f $item.FullName, $item.Length)
Write-Host ("Signature: {0}" -f $signature.Status)
Write-Host ("SHA256:   {0}" -f $hash.Hash.ToLowerInvariant())

if ($wasRunning) {
    Start-Process -FilePath $app -WindowStyle Hidden
}