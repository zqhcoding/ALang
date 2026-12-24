# Build the test native module (.dll) for ALang on Windows
# Usage: .\build.ps1

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$apiDir = Resolve-Path "$scriptDir\..\..\lang\api"

function Build-TestModule {
    param([string]$Name, [string]$Ext = ".cc", [string]$ExtraFlags = "")
    $outFile = Join-Path $scriptDir "$Name.dll"
    $srcFile = Join-Path $scriptDir "$Name$Ext"
    Write-Host "Building $Name.dll..."

    if (-not (Test-Path $srcFile)) {
        Write-Host "ERROR: Source file not found: $srcFile"
        exit 1
    }

    # Use cmd /c to run vcvars64.bat then cl.exe
    $cmd = "`"$vcvars`" >nul 2>&1 && cl.exe /nologo /LD $ExtraFlags /Fe:`"$outFile`" `"$srcFile`" /I`"$apiDir`""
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
}

function Find-VisualStudio {
    $vsPath = $null
    $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -property installationPath 2>$null
    }
    if (-not $vsPath) {
        $candidates = @(
            "C:\Program Files\Microsoft Visual Studio\2022\Community",
            "C:\Program Files\Microsoft Visual Studio\2022\Professional",
            "C:\Program Files\Microsoft Visual Studio\2022\Enterprise",
            "C:\Program Files\Microsoft Visual Studio\2022\BuildTools",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
        )
        foreach ($c in $candidates) {
            if (Test-Path (Join-Path $c "VC\Auxiliary\Build\vcvars64.bat")) {
                $vsPath = $c
                break
            }
        }
    }
    return $vsPath
}

# Find Visual Studio installation (vswhere first, fallback to well-known paths)
$vsPath = Find-VisualStudio

if (-not $vsPath) {
    Write-Host "ERROR: Visual Studio not found"
    exit 1
}

# vcvars64.bat sets up the MSVC environment for the builds below
$vcvars = "$vsPath\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    Write-Host "ERROR: vcvars64.bat not found at $vcvars"
    exit 1
}

Build-TestModule -Name "test_native_mod"
Build-TestModule -Name "api_probe_mod"
# The C11 module compiles as C: the module API header is valid C11.
Build-TestModule -Name "c_probe_mod" -Ext ".c" -ExtraFlags "/TC /std:c11"
