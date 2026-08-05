# Run all SPEC validation tests (Windows native PowerShell version)
# Usage: .\tests\SPEC\run.ps1 [alang options]
#
# Mirrors tests/SPEC/run.sh behavior: discovers all test_*.al files
# under tests/SPEC/, runs each with the alang binary, and reports
# pass/fail counts. Only the exit code is checked (tests are expected
# to use assert() internally for validation).
param(
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$AlangOpts
)

$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent $scriptDir)

# Default binary path
if (-not $env:ALANG_BIN) {
    $env:ALANG_BIN = Join-Path $projectRoot "output\bin\alang.exe"
}
if (-not (Test-Path $env:ALANG_BIN)) {
    $alExe = Join-Path $projectRoot "output\bin\al.exe"
    if (Test-Path $alExe) {
        $env:ALANG_BIN = $alExe
    }
}

if (-not (Test-Path $env:ALANG_BIN)) {
    Write-Host "error: alang binary not found at $env:ALANG_BIN" -ForegroundColor Red
    Write-Host "Run .\build.ps1 first, or set ALANG_BIN env var to the binary path."
    exit 2
}

# Fix console output encoding to match al.exe's UTF-8 output.
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)

# Invoke alang with the given args; returns exit code (stdout/stderr discarded).
function Invoke-SpecTest {
    param([string]$TestFile, [string[]]$Arguments)

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $env:ALANG_BIN
    # Build argument list: alang opts + test file
    $allArgs = @($Arguments) + @($TestFile)
    $psi.Arguments = [string]::Join(" ", ($allArgs | ForEach-Object { "`"$_`"" }))
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8

    $p = [System.Diagnostics.Process]::Start($psi)
    # Close stdin immediately (equivalent to < /dev/null in bash)
    $p.StandardInput.Close()
    # Drain stdout/stderr to prevent pipe deadlock; discard content
    $p.StandardOutput.BaseStream.CopyTo([System.IO.Stream]::Null)
    $p.StandardError.BaseStream.CopyTo([System.IO.Stream]::Null)
    if (-not $p.WaitForExit(30000)) {
        $p.Kill()
        $p.WaitForExit()
        $p.Dispose()
        return 124  # timeout exit code (matches `timeout` behavior)
    }
    $exitCode = $p.ExitCode
    $p.Dispose()
    return $exitCode
}

$failedTests = @()
$totalTests = 0
$passedTests = 0

# Discover all test_*.al files, sorted (matches bash `find ... | sort`)
$testFiles = Get-ChildItem -Path $scriptDir -Recurse -Filter "test_*.al" -File |
    Sort-Object FullName

foreach ($testFile in $testFiles) {
    $testName = $testFile.FullName.Substring($scriptDir.Length + 1)
    $totalTests++
    Write-Host -NoNewline "  Running: $testName ... "

    $exitCode = Invoke-SpecTest -TestFile $testFile.FullName -Arguments $AlangOpts
    if ($exitCode -eq 0) {
        Write-Host "PASS" -ForegroundColor Green
        $passedTests++
    } else {
        Write-Host "FAIL" -ForegroundColor Red
        $failedTests += $testName
    }
}

Write-Host ""
Write-Host "========================================="
Write-Host "  SPEC Test Summary"
Write-Host "========================================="
Write-Host "Total: $totalTests, Passed: $passedTests, Failed: $($failedTests.Count)"

if ($failedTests.Count -eq 0) {
    Write-Host "All SPEC tests passed!" -ForegroundColor Green
    exit 0
} else {
    Write-Host "Failed tests:" -ForegroundColor Red
    foreach ($test in $failedTests) {
        Write-Host "  - $test" -ForegroundColor Red
    }
    exit 1
}
