<#
.SYNOPSIS
  DarkSouls3DS build for Windows PowerShell 5.1 / PowerShell 7. Thin launcher for tools/build_system.
.EXAMPLE
  .\build.ps1 "D:\SteamLibrary\steamapps\common\DARK SOULS REMASTERED"
.EXAMPLE
  .\build.ps1 --check-dependencies
#>
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Orchestrator = Join-Path $Root 'tools\build_system'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$env:PYTHONIOENCODING = 'utf-8'
$env:PYTHONUTF8 = '1'

if ($env:DS3DS_PYTHON) { & $env:DS3DS_PYTHON $Orchestrator @args; exit $LASTEXITCODE }

$uv = Get-Command uv -ErrorAction SilentlyContinue
if (-not $uv) {
    foreach ($candidate in @("$env:USERPROFILE\.local\bin\uv.exe", "$env:USERPROFILE\.cargo\bin\uv.exe")) {
        if (Test-Path $candidate) { $uv = Get-Item $candidate; break }
    }
}
if ($uv) {
    $uvPath = if ($uv.Source) { $uv.Source } else { $uv.FullName }
    & $uvPath run --no-project --python 3.13 -- python $Orchestrator @args
    exit $LASTEXITCODE
}

$py = Get-Command py -ErrorAction SilentlyContinue
if ($py) {
    & $py.Source -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)" 2>$null
    if ($LASTEXITCODE -eq 0) { & $py.Source -3 $Orchestrator @args; exit $LASTEXITCODE }
}
foreach ($name in @('python3', 'python')) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    # Skip the Microsoft Store alias (WindowsApps\python.exe opens the Store instead of running).
    if ($cmd -and $cmd.Source -notlike '*\WindowsApps\*') {
        & $cmd.Source -c "import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)" 2>$null
        if ($LASTEXITCODE -eq 0) { & $cmd.Source $Orchestrator @args; exit $LASTEXITCODE }
    }
}
Write-Host 'error: neither uv nor Python 3.10+ was found.' -ForegroundColor Red
Write-Host '       Install uv:  powershell -ExecutionPolicy ByPass -c "irm https://astral.sh/uv/install.ps1 | iex"'
Write-Host '       then open a new terminal (see docs\BUILD_WINDOWS.md).'
exit 2
