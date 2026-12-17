param(
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [ValidateSet('32','64','Both')][string]$Architecture = 'Both',
    [switch]$IncludeVerification
)
$ErrorActionPreference = 'Stop'
$output = [IO.Path]::GetFullPath($OutputDirectory)
$source = $PSScriptRoot
if ($output.Contains('"') -or $source.Contains('"')) { throw 'Build paths cannot contain double quotes.' }
New-Item -ItemType Directory -Force -Path $output | Out-Null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$install = if (Test-Path -LiteralPath $vswhere) {
    & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $install -and (Test-Path -LiteralPath 'C:\BuildTools\VC\Auxiliary\Build\vcvarsall.bat')) {
    $install = 'C:\BuildTools'
}
$vcvars = Join-Path $install 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { throw 'Existing MSVC x86/x64 build tools are required; this script does not install them.' }
$bitsList = if ($Architecture -eq 'Both') { @('32','64') } else { @($Architecture) }
$msvcRoot = Get-ChildItem (Join-Path $install 'VC\Tools\MSVC') -Directory | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
$kitsRoot = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' -ErrorAction SilentlyContinue).KitsRoot10
if (-not $kitsRoot) { $kitsRoot = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows Kits\Installed Roots' -ErrorAction SilentlyContinue).KitsRoot10 }
$sdkVer = Get-ChildItem (Join-Path $kitsRoot 'Include') -Directory | Where-Object { $_.Name -match '^10\.' } | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty Name
$cmakeDir = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$ninjaDir = Join-Path $install 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja'
foreach ($bits in $bitsList) {
    $build = Join-Path $output "minimize-host-build-$bits"
    $buildLog = Join-Path $output "minimize-host-build-$bits.log"
    $arch = if ($bits -eq '32') { 'x86' } else { 'x64' }
    $testing = if ($IncludeVerification) { 'ON' } else { 'OFF' }
    $oldInclude = $env:INCLUDE; $oldLib = $env:LIB; $oldPath = $env:PATH
    try {
        $env:VSLANG = '1033'
        $env:INCLUDE = "$msvcRoot\include;$kitsRoot\Include\$sdkVer\ucrt;$kitsRoot\Include\$sdkVer\shared;$kitsRoot\Include\$sdkVer\um;$kitsRoot\Include\$sdkVer\winrt;$kitsRoot\Include\$sdkVer\cppwinrt"
        $env:LIB = "$msvcRoot\lib\$arch;$kitsRoot\Lib\$sdkVer\ucrt\$arch;$kitsRoot\Lib\$sdkVer\um\$arch"
        $env:PATH = "$msvcRoot\bin\Hostx64\$arch;$cmakeDir;$ninjaDir;$kitsRoot\bin\$sdkVer\x64;$oldPath"
        $cmakeExe = Join-Path $cmakeDir 'cmake.exe'
        & $cmakeExe -S $source -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl "-DBUILD_TESTING=$testing" *> $buildLog
        if ($LASTEXITCODE -eq 0) {
            if ($IncludeVerification) {
                & $cmakeExe --build $build --target LumeMinimizeHost lume-minimize-animation-runtime-test --parallel 2 *>> $buildLog
            } else {
                & $cmakeExe --build $build --target LumeMinimizeHost --parallel 2 *>> $buildLog
            }
        }
    } finally {
        $env:INCLUDE = $oldInclude; $env:LIB = $oldLib; $env:PATH = $oldPath
    }
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $buildLog -Tail 50
        throw "Minimize animation $bits-bit build failed. Full log: $buildLog"
    }
    foreach ($file in @("LumeMinimizeHost$bits.exe","LumeMinimizeHook$bits.dll")) {
        $built = Join-Path $build $file
        if (-not (Test-Path -LiteralPath $built -PathType Leaf)) { throw "Missing build output: $built" }
        Copy-Item -LiteralPath $built -Destination (Join-Path $output $file) -Force
    }
    if ($IncludeVerification) {
        Copy-Item -LiteralPath (Join-Path $build 'lume-minimize-animation-runtime-test.exe') `
            -Destination (Join-Path $output "minimize-runtime-test$bits.exe") -Force
    }
    Write-Host "Built minimize animation $bits-bit Host/Hook. Log: $buildLog"
}
Copy-Item -LiteralPath (Join-Path $source 'NOTICE.md') -Destination (Join-Path $output 'LumeMinimize.NOTICE.md') -Force
Copy-Item -LiteralPath (Join-Path $source 'SOURCES.md') -Destination (Join-Path $output 'LumeMinimize.SOURCES.md') -Force
