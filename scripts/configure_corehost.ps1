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
# The solution uses the v143 (VS 2022) toolset, so prefer VS 2022 even when a
# newer Visual Studio is also installed on the machine/runner.
$vsPath = & $vswhere -latest -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
if (-not $vsPath) {
    throw "Visual Studio with MSVC toolchain not found"
}
$vsPath = ($vsPath | Select-Object -First 1).Trim()
$vsVersion = (& $vswhere -latest -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion)
if (-not $vsVersion) {
    $vsVersion = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion
}
$vsMajor = [int]((($vsVersion | Select-Object -First 1).Trim()) -split '\.')[0]
$generator = switch ($vsMajor) {
    17 { "Visual Studio 17 2022" }
    18 { "Visual Studio 18 2026" }
    default { throw "Unsupported Visual Studio major version: $vsMajor" }
}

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
    ' -G "' + $generator + '" -A x64' +
    ' -DPRETTYTEXT_BIN_DIR="' + $binDir + '"' +
    ' -DBUILD_TESTS=ON' +
    ' -DDXC_EXECUTABLE="' + $dxcPath + '"'
& cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    throw "corehost CMake configure failed with exit code $LASTEXITCODE"
}
Write-Host "[OK] corehost CMake projects generated in $buildDir"
