param(
    [string]$Cmake = "cmake"
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$corehost = Join-Path $root "external\console\corehost"

if (-not (Test-Path (Join-Path $corehost "CMakeLists.txt"))) {
    throw "corehost submodule is not checked out; run: git submodule update --init --recursive"
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "Visual Studio with MSVC toolchain not found"
}
$vsPath = $vsPath.Trim()

$dxc = Get-ChildItem (Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin\*\x64\dxc.exe") -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1
if (-not $dxc) {
    throw "dxc.exe not found in Windows SDK"
}

$cmakeExe = $Cmake
if (-not (Test-Path $cmakeExe)) {
    $cmd = Get-Command $Cmake -ErrorAction SilentlyContinue
    if (-not $cmd) { throw "cmake not found: $Cmake" }
    $cmakeExe = $cmd.Source
}

$binDir = (Join-Path $root "bin") -replace '\\', '/'
$dxcPath = $dxc.FullName -replace '\\', '/'
$buildDir = Join-Path $corehost "build"
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"

$cmdLine = 'call "' + $vcvars + '" && "' + $cmakeExe + '" -S "' + $corehost + '" -B "' + $buildDir + '"' +
    ' -G "Visual Studio 17 2022" -A x64' +
    ' -DPRETTYTEXT_BIN_DIR="' + $binDir + '"' +
    ' -DBUILD_TESTS=ON' +
    ' -DDXC_EXECUTABLE="' + $dxcPath + '"'
& cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    throw "corehost CMake configure failed with exit code $LASTEXITCODE"
}
Write-Host "[OK] corehost CMake projects generated in $buildDir"
