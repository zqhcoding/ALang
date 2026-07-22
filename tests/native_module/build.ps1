# Build the test native module (.dll) for A-Lang on Windows
# Usage: .\build.ps1

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$alangRoot = Split-Path -Parent (Split-Path -Parent $scriptDir)
$apiDir = Join-Path $alangRoot "lang\api"

$outFile = Join-Path $scriptDir "test_native_mod.dll"
$srcFile = Join-Path $scriptDir "test_native_mod.cc"

Write-Host "Building test_native_mod.dll..."

if (-not (Test-Path $srcFile)) {
    Write-Host "ERROR: Source file not found: $srcFile"
    exit 1
}

# Use MSVC compiler (cl.exe) via environment, or fallback to g++ if available
$compiler = ""
if (Get-Command "cl.exe" -ErrorAction SilentlyContinue) {
    $compiler = "cl.exe"
} elseif (Get-Command "g++" -ErrorAction SilentlyContinue) {
    $compiler = "g++"
} else {
    Write-Host "ERROR: Neither MSVC (cl.exe) nor g++ found. Install Visual Studio Build Tools or MinGW."
    exit 1
}

if ($compiler -eq "cl.exe") {
    # MSVC
    & $compiler "/LD" "/I`"$apiDir`"" "/Fe`"$outFile`"" "`"$srcFile`"" "/WX" "/EHsc"
} else {
    # MinGW / cross-compiler
    & $compiler "-shared" "-fPIC" "-o" "`"$outFile`"" "-I`"$apiDir`"" "`"$srcFile`"" "-Wall" "-Werror"
}

if ($LASTEXITCODE -eq 0) {
    Write-Host "Success: $outFile"
} else {
    Write-Host "Failed to build test_native_mod.dll"
    exit 1
}
