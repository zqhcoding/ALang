# Build the test native module (.dll) for A-Lang on Windows
# Usage: .\build.ps1

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$apiDir = Resolve-Path "$scriptDir\..\..\lang\api"
$outFile = Join-Path $scriptDir "test_native_mod.dll"

Write-Host "Building test_native_mod.dll..."

if (-not (Test-Path (Join-Path $scriptDir "test_native_mod.cc"))) {
    Write-Host "ERROR: Source file not found"
    exit 1
}

# Find Visual Studio installation via vswhere
$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -property installationPath 2>$null
}

if (-not $vsPath) {
    Write-Host "ERROR: Visual Studio not found"
    exit 1
}

# Run vcvars64.bat to set up MSVC environment, then compile the DLL
$vcvars = "$vsPath\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    Write-Host "ERROR: vcvars64.bat not found at $vcvars"
    exit 1
}

# Use cmd /c to run vcvars64.bat then cl.exe
$srcFile = Join-Path $scriptDir "test_native_mod.cc"
$cmd = "`"$vcvars`" >nul 2>&1 && cl.exe /nologo /LD /Fe:`"$outFile`" `"$srcFile`" /I`"$apiDir`""
$result = cmd /c "$cmd"
if ($LASTEXITCODE -ne 0) {
    Write-Host "Failed to compile: $result"
    exit 1
}

if (Test-Path $outFile) {
    Write-Host "Success: $outFile"
} else {
    Write-Host "ERROR: DLL not produced"
    exit 1
}
