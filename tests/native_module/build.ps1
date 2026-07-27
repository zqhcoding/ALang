# Build the test native module (.dll) for A-Lang on Windows
# Usage: .\build.ps1

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $scriptDir "build"
$outFile = Join-Path $scriptDir "test_native_mod.dll"

Write-Host "Building test_native_mod.dll..."

if (-not (Test-Path (Join-Path $scriptDir "test_native_mod.cc"))) {
    Write-Host "ERROR: Source file not found"
    exit 1
}

$cmakeGen = @()
$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -property installationPath 2>$null
    if ($vsPath) {
        $cmakeGen = @("-G", "Visual Studio 17 2022", "-A", "x64")
    }
}

New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
Push-Location $buildDir
try {
    cmake "$scriptDir" @cmakeGen -DCMAKE_BUILD_TYPE=Release 2>&1 | Select-Object -Last 5
    if ($LASTEXITCODE -ne 0) {
        Write-Host "Failed to configure CMake"
        exit 1
    }
    cmake --build . --config Release 2>&1 | Select-Object -Last 5
    if ($LASTEXITCODE -ne 0) {
        Write-Host "Failed to build"
        exit 1
    }
    $dllPath = Join-Path $scriptDir "Release\test_native_mod.dll"
    if (-not (Test-Path $dllPath)) {
        $dllPath = Join-Path $buildDir "Release\test_native_mod.dll"
    }
    if (-not (Test-Path $dllPath)) {
        $dllPath = Join-Path $buildDir "test_native_mod.dll"
    }
    if (-not (Test-Path $dllPath)) {
        $dllPath = Join-Path $buildDir "x64\Release\test_native_mod.dll"
    }
    if (Test-Path $dllPath) {
        Copy-Item $dllPath $outFile -Force
        Write-Host "Success: $outFile"
    } else {
        Write-Host "ERROR: DLL not found after build"
        exit 1
    }
} finally {
    Pop-Location
}
