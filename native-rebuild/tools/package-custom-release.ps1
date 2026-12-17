param(
    [string]$Version = '1.1.6',
    [string]$OutputDirectory = ''
)
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$releaseRoot = Join-Path $repoRoot 'build-artifacts\native-rebuild\release'
$stageRoot = Join-Path $repoRoot 'build-artifacts\native-rebuild\custom-stage'
$appStage = Join-Path $stageRoot 'app'
$outDir = if ($OutputDirectory) { $OutputDirectory } else { Join-Path $repoRoot 'build-artifacts\release-packages' }

$iscc = @(
    $env:LUME_ISCC,
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
    'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
) | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1

if (-not $iscc) {
    throw 'Inno Setup 6 (ISCC.exe) is required to build the Windows installer.'
}

$requiredFiles = @(
    'LumeShell.exe',
    'LumeGlass.dll',
    'LumeGlass.NOTICE',
    'LumeMinimizeHost32.exe',
    'LumeMinimizeHost64.exe',
    'LumeMinimizeHook32.dll',
    'LumeMinimizeHook64.dll',
    'LumeMinimize.NOTICE.md',
    'LumeMinimize.SOURCES.md',
    'WebView2Loader.dll',
    'WebView2-LICENSE.txt',
    'WebView2-NOTICE.txt',
    'LumeSetupShutdown.exe'
)

foreach ($file in $requiredFiles) {
    $path = Join-Path $releaseRoot $file
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing built runtime file: $path"
    }
}
foreach ($dir in @('ui', 'taskbar-runtime', 'Assets')) {
    $path = Join-Path $releaseRoot $dir
    if (-not (Test-Path -LiteralPath $path -PathType Container)) {
        throw "Missing built runtime directory: $path"
    }
}

if (Test-Path -LiteralPath $stageRoot) {
    Remove-Item -LiteralPath $stageRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $appStage, $outDir | Out-Null

foreach ($file in $requiredFiles) {
    if ($file -eq 'LumeSetupShutdown.exe') {
        Copy-Item -LiteralPath (Join-Path $releaseRoot $file) -Destination (Join-Path $stageRoot $file) -Force
    } else {
        Copy-Item -LiteralPath (Join-Path $releaseRoot $file) -Destination (Join-Path $appStage $file) -Force
    }
}

Copy-Item -LiteralPath (Join-Path $releaseRoot 'ui') -Destination (Join-Path $appStage 'ui') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $releaseRoot 'taskbar-runtime') -Destination (Join-Path $appStage 'taskbar-runtime') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $releaseRoot 'Assets') -Destination (Join-Path $appStage 'Assets') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'native-rebuild\licenses') -Destination (Join-Path $appStage 'licenses') -Recurse -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination (Join-Path $appStage 'LICENSE') -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'THIRD-PARTY.md') -Destination (Join-Path $appStage 'THIRD-PARTY.md') -Force

$portableZip = Join-Path $outDir "LumeCustom-$Version-Portable-win64.zip"
if (Test-Path -LiteralPath $portableZip) {
    Remove-Item -LiteralPath $portableZip -Force
}
Compress-Archive -Path (Join-Path $appStage '*') -DestinationPath $portableZip -CompressionLevel Optimal

$issPath = Join-Path $repoRoot 'native-rebuild\packaging\LumeCustomSetup.iss'
$iconPath = Join-Path $repoRoot 'native-rebuild\packaging\lume.ico'
$setupBase = "LumeCustomSetup-$Version-win64"

& $iscc `
    "/DStageDir=$stageRoot" `
    "/DAppStageDir=$appStage" `
    "/DOutputDir=$outDir" `
    "/DOutputBaseFilename=$setupBase" `
    "/DIconFile=$iconPath" `
    $issPath

if ($LASTEXITCODE -ne 0) {
    throw "ISCC failed with exit code $LASTEXITCODE"
}

$setupExe = Join-Path $outDir "$setupBase.exe"
Get-Item -LiteralPath $setupExe, $portableZip | Select-Object FullName, Length
