<#
.SYNOPSIS
    Verify the PrettyText tree-sitter plugin layout after a Min/Full install.

.DESCRIPTION
    Checks that the grammar DLLs in <InstallDir>\tree-sitter-plugin match the
    installer package type recorded in the registry:

      Min  -> only the baseline grammars (json / xml / yaml / markdown)
      Full -> all 17 grammars

    It also reports downloaded plugins (<id>\<version>\*.ok) and confirms the
    tree-sitter runtime sits at the install root.

    Typical overwrite test:
      1. Install the Full package, run:  .\verify_syntax_plugins.ps1 -ExpectedPackType Full
      2. Install the Min package,  run:  .\verify_syntax_plugins.ps1 -ExpectedPackType Min
    The second run must fail if a Full-only DLL survived the Min overwrite.

.PARAMETER InstallDir
    Install directory. Defaults to the registry InstallDir, then to
    %LOCALAPPDATA%\PrettyText.

.PARAMETER ExpectedPackType
    "Min" or "Full". When given, the registry PackType must match.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\verify_syntax_plugins.ps1 -ExpectedPackType Min
#>
[CmdletBinding()]
param(
    [string]$InstallDir,
    [ValidateSet("Min", "Full")]
    [string]$ExpectedPackType
)

$ErrorActionPreference = "Stop"

$RegRoot = "HKCU:\Software\Microsoft\Windows\CurrentVersion\PrettyText"

$BaselineDlls = @(
    "TreeSitterJson.dll",
    "TreeSitterXml.dll",
    "TreeSitterMarkdown.dll"
)
$AllDlls = @(
    "TreeSitterC.dll",
    "TreeSitterCmake.dll",
    "TreeSitterCpp.dll",
    "TreeSitterRust.dll",
    "TreeSitterJson.dll",
    "TreeSitterXml.dll",
    "TreeSitterJavascript.dll",
    "TreeSitterTypescript.dll",
    "TreeSitterTsx.dll",
    "TreeSitterVue.dll",
    "TreeSitterHtml.dll",
    "TreeSitterCss.dll",
    "TreeSitterPython.dll",
    "TreeSitterBash.dll",
    "TreeSitterSql.dll",
    "TreeSitterPowershell.dll",
    "TreeSitterBatch.dll",
    "TreeSitterProto.dll",
    "TreeSitterMarkdown.dll",
    "TreeSitterYaml.dll"
)

$problems = New-Object System.Collections.Generic.List[string]

function Add-Problem([string]$message) {
    $problems.Add($message) | Out-Null
    Write-Host "[FAIL] $message" -ForegroundColor Red
}

function Add-Ok([string]$message) {
    Write-Host "[ OK ] $message" -ForegroundColor Green
}

# Resolve the install directory.
if (-not $InstallDir) {
    $InstallDir = (Get-ItemProperty -Path $RegRoot -Name InstallDir -ErrorAction SilentlyContinue).InstallDir
}
if (-not $InstallDir) {
    $InstallDir = Join-Path $env:LOCALAPPDATA "PrettyText"
}

# Resolve the package type.
$packType = (Get-ItemProperty -Path $RegRoot -Name PackType -ErrorAction SilentlyContinue).PackType
if (-not $packType) { $packType = "(unset)" }

$pluginDir = Join-Path $InstallDir "tree-sitter-plugin"
$corePath = Join-Path $InstallDir "TreeSitterCore.dll"
$exePath = Join-Path $InstallDir "PrettyText.exe"

Write-Host "PrettyText syntax plugin check" -ForegroundColor Cyan
Write-Host "  InstallDir : $InstallDir"
Write-Host "  PackType   : $packType"
Write-Host "  Plugin dir : $pluginDir"
Write-Host ""

if (-not (Test-Path -LiteralPath $exePath)) { Add-Problem "PrettyText.exe not found: $exePath" }
if (-not (Test-Path -LiteralPath $corePath)) { Add-Problem "TreeSitterCore.dll not found: $corePath" }
else { Add-Ok "TreeSitterCore.dll" }

# Grammar DLLs must live in tree-sitter-plugin\, never at the install root.
$rootGrammar = @(Get-ChildItem -LiteralPath $InstallDir -File -Filter "TreeSitter*.dll" -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -ne "TreeSitterCore.dll" })
foreach ($file in $rootGrammar) {
    Add-Problem "stale grammar DLL at install root: $($file.Name) (should be in tree-sitter-plugin\)"
}
if ($rootGrammar.Count -eq 0) { Add-Ok "no grammar DLLs at install root" }

if (-not (Test-Path -LiteralPath $pluginDir)) {
    Add-Problem "plugin directory not found: $pluginDir"
} else {
    $present = @(Get-ChildItem -LiteralPath $pluginDir -File -Filter *.dll -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty Name)

    if ($ExpectedPackType -and $packType -in @("Min", "Full") -and $ExpectedPackType -ne $packType) {
        Add-Problem "registry PackType '$packType' does not match expected '$ExpectedPackType'"
    } elseif ($ExpectedPackType -and $packType -notin @("Min", "Full")) {
        Write-Host "[INFO] registry PackType is not set (dev/unpacked install); checking as '$ExpectedPackType'" -ForegroundColor DarkGray
    }

    $effective = if ($ExpectedPackType) { $ExpectedPackType } elseif ($packType -in @("Min", "Full")) { $packType } else { $null }
    if (-not $effective) {
        Add-Problem "cannot determine the package type (registry PackType missing); pass -ExpectedPackType"
    }

    # Baseline DLLs must always be present.
    foreach ($dll in $BaselineDlls) {
        if ($present -contains $dll) { Add-Ok "tree-sitter-plugin\$dll" }
        else { Add-Problem "missing baseline grammar: tree-sitter-plugin\$dll" }
    }

    if ($effective -eq "Full") {
        $missingFull = @($AllDlls | Where-Object { $present -notcontains $_ })
        foreach ($dll in $missingFull) {
            Add-Problem "missing Full grammar: tree-sitter-plugin\$dll"
        }
        if ($missingFull.Count -eq 0) {
            Add-Ok "all $($AllDlls.Count) Full grammars present"
        }
    } elseif ($effective -eq "Min") {
        $extra = @($present | Where-Object { $BaselineDlls -notcontains $_ })
        if ($extra.Count -gt 0) {
            foreach ($dll in $extra) {
                Add-Problem "unexpected non-baseline grammar in Min install: tree-sitter-plugin\$dll"
            }
        } else {
            Add-Ok "no non-baseline grammar DLLs (Min is clean)"
        }
    }

    # Downloaded plugins live in <id>\<version>\ and are complete when the
    # extracted manifest.json is present (installs are published by an atomic
    # directory rename).
    $downloaded = @()
    foreach ($idDir in @(Get-ChildItem -LiteralPath $pluginDir -Directory -ErrorAction SilentlyContinue)) {
        foreach ($verDir in @(Get-ChildItem -LiteralPath $idDir.FullName -Directory -ErrorAction SilentlyContinue)) {
            $complete = Test-Path -LiteralPath (Join-Path $verDir.FullName "manifest.json")
            $downloaded += [pscustomobject]@{
                Id       = $idDir.Name
                Version  = $verDir.Name
                Complete = $complete
            }
        }
    }

    Write-Host ""
    if ($downloaded.Count -eq 0) {
        Write-Host "Downloaded plugins: none" -ForegroundColor DarkGray
    } else {
        Write-Host "Downloaded plugins:" -ForegroundColor Cyan
        foreach ($item in $downloaded) {
            if ($item.Complete) {
                Write-Host ("  {0}\{1} (ok)" -f $item.Id, $item.Version)
            } else {
                Write-Host ("  {0}\{1} (missing manifest.json)" -f $item.Id, $item.Version) -ForegroundColor Yellow
                Add-Problem "incomplete downloaded plugin: $($item.Id)\$($item.Version)"
            }
        }
    }
}

Write-Host ""
if ($problems.Count -eq 0) {
    Write-Host "Result: PASS" -ForegroundColor Green
    exit 0
} else {
    Write-Host ("Result: FAIL ({0} problem(s))" -f $problems.Count) -ForegroundColor Red
    exit 1
}
