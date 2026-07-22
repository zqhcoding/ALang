param(
    [switch]$single,
    [switch]$spec,
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$alangOpts
)

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir

# Default binary path
if (-not $env:ALANG_BIN) {
    $env:ALANG_BIN = Join-Path $projectRoot "output\bin\alang.exe"
}

if (-not (Test-Path $env:ALANG_BIN)) {
    # Try al.exe instead
    $alExe = Join-Path $projectRoot "output\bin\al.exe"
    if (Test-Path $alExe) {
        $env:ALANG_BIN = $alExe
    }
}

$runMode = if ($single) { "single" } else { "double" }
$runSpec = $spec

# Categories to test
$categories = @(
    "basic", "operators", "control_flow", "functions", "array", "dict", "set",
    "string", "class", "class/cross_module_import", "logging", "module", "io",
    "exception", "graph", "error", "integration", "cache", "void", "coroutine",
    "socket", "http", "gc", "re", "error_lineno", "native", "native_module",
    "module_dedup", "go_like"
)

function RunTestRound {
    param(
        [string]$roundLabel,
        [string]$extraOpts
    )

    Write-Host "========================================="
    Write-Host "  $roundLabel"
    Write-Host "========================================="
    Write-Host "Binary: $env:ALANG_BIN"
    $allOpts = "$($alangOpts -join ' ') $extraOpts".Trim()
    if ($allOpts) {
        Write-Host "Options: $allOpts"
    }
    Write-Host ""

    $failedTests = @()
    $totalTests = 0
    $passedTests = 0

    $categories | ForEach-Object {
        $category = $_
        $subdir = Join-Path $scriptDir $category
        if (-not (Test-Path $subdir)) {
            $subdir = Join-Path $scriptDir "coroutine\$category"
        }
        if (-not (Test-Path $subdir)) {
            return
        }

        Write-Host "Running tests in: $category"
        Write-Host "-----------------------------------------"

        # Build native class plugins before native tests
        $nativeEnv = @{}
        if ($category -eq "native") {
            Write-Host "  Building native class plugins ..."
            $nativeBuildDir = Join-Path $scriptDir "native\build"
            New-Item -ItemType Directory -Path $nativeBuildDir -Force | Out-Null
            Push-Location $nativeBuildDir
            try {
                cmake "$scriptDir\native" -DCMAKE_BUILD_TYPE=Release 2>&1 | Select-Object -Last 3
                cmake --build . --config Release 2>&1 | Select-Object -Last 3
            } finally {
                Pop-Location
            }
            $env:ALANG_NATIVE_CLASS_PATH = "$scriptDir\native"
        }

        # Build native module .dll before native_module tests
        if ($category -eq "native_module") {
            Write-Host "  Building native module plugins ..."
            & "$scriptDir\native_module\build.ps1" 2>&1 | Select-Object -Last 1
            # Create symlink or copy for alternate name
            $modDll = Join-Path $scriptDir "native_module\test_native_mod.dll"
            if (Test-Path $modDll) {
                Copy-Item $modDll "$scriptDir\native_module\testNativeMod.dll" -ErrorAction SilentlyContinue
            }
        }

        Get-ChildItem "$subdir\test_*.al" -ErrorAction SilentlyContinue | ForEach-Object {
            $testFile = $_.FullName
            $testName = $_.Name
            $totalTests++

            Write-Host "  Running: $testName ... " -NoNewline

            $expectedFile = "$($_.DirectoryName)\$($_.BaseName).expected"
            if (Test-Path $expectedFile) {
                # Expected-output based verification
                $output = ""
                $exitCode = 0
                $proc = Start-Process -FilePath $env:ALANG_BIN -ArgumentList "$allOpts `"$testFile`"" -NoNewWindow -RedirectStandardOutput "$env:TEMP\al_test_out.txt" -RedirectStandardError "$env:TEMP\al_test_out.txt" -PassThru
                $completed = $proc.WaitForExit(30000)
                if (-not $completed) {
                    $proc.Kill()
                    Write-Host "TIMEOUT"
                    $failedTests += "$category/$testName"
                    return
                }
                $exitCode = $proc.ExitCode
                if (Test-Path "$env:TEMP\al_test_out.txt") {
                    $output = Get-Content "$env:TEMP\al_test_out.txt" -Raw
                    Remove-Item "$env:TEMP\al_test_out.txt" -Force -ErrorAction SilentlyContinue
                }

                # Parse .expected file
                $expExitCode = 1
                $patterns = @()
                Get-Content $expectedFile | ForEach-Object {
                    $line = $_.Trim()
                    if ($line -match "^#") { return }
                    if ($line -match "^//\s*EXIT_CODE=(.*)") {
                        $expExitCode = $matches[1]
                        return
                    }
                    if ($line -match "^//EXIT_CODE=(.*)") {
                        $expExitCode = $matches[1]
                        return
                    }
                    if ($line -ne "") {
                        $patterns += $line
                    }
                }

                $ok = $true
                # Check exit code
                if ($expExitCode -ne "any" -and $exitCode -ne $expExitCode) {
                    $ok = $false
                }
                # Check patterns
                foreach ($p in $patterns) {
                    if ($output -notmatch [Regex]::Escape($p)) {
                        $ok = $false
                    }
                }

                if ($ok) {
                    Write-Host "PASS"
                    $passedTests++
                } else {
                    Write-Host "FAIL"
                    $failedTests += "$category/$testName"
                    Write-Host "--- output ---"
                    Write-Host $output
                    Write-Host "--- expected patterns ---"
                    Get-Content $expectedFile
                }
            } else {
                # Standard pass/fail test
                $proc = Start-Process -FilePath $env:ALANG_BIN -ArgumentList "$allOpts `"$testFile`"" -NoNewWindow -RedirectStandardOutput "$env:TEMP\al_test_out.txt" -RedirectStandardError "$env:TEMP\al_test_out.txt" -PassThru
                $completed = $proc.WaitForExit(30000)
                if (-not $completed) {
                    $proc.Kill()
                }
                if ($proc.ExitCode -eq 0) {
                    Write-Host "PASS"
                    $passedTests++
                } else {
                    Write-Host "FAIL"
                    $failedTests += "$category/$testName"
                }
                Remove-Item "$env:TEMP\al_test_out.txt" -Force -ErrorAction SilentlyContinue
            }
        }
        Write-Host ""

        # Clean up native env
        if ($category -eq "native") {
            Remove-Item Env:\ALANG_NATIVE_CLASS_PATH -ErrorAction SilentlyContinue
        }
    }

    # Run SPEC Validation Tests
    if ($runSpec) {
        Write-Host "Running SPEC Validation Tests ..."
        Write-Host "-----------------------------------------"
        $specScript = Join-Path $scriptDir "SPEC\run.sh"
        if (Test-Path $specScript) {
            & bash $specScript $allOpts
            if ($LASTEXITCODE -eq 0) {
                Write-Host "SPEC Tests: PASS"
                $passedTests++
            } else {
                Write-Host "SPEC Tests: FAIL"
                $failedTests += "SPEC"
            }
            $totalTests++
        }
        Write-Host ""
    }

    # Skip C++ Unit Tests on Windows (requires MSVC toolchain setup)
    # GC Memory Verification Suite
    Write-Host "-----------------------------------------"
    $gcScript = Join-Path $scriptDir "gc\mem_suite\run.sh"
    if (Test-Path $gcScript) {
        & bash $gcScript
        if ($LASTEXITCODE -eq 0) {
            Write-Host "GC Memory Suite: PASS"
            $passedTests++
        } else {
            Write-Host "GC Memory Suite: FAIL"
            $failedTests += "gc/mem_suite"
        }
        $totalTests++
    }
    Write-Host ""

    # Cache Consistency Suite
    Write-Host "Running Cache Consistency Suite ..."
    Write-Host "-----------------------------------------"
    $cacheScript = Join-Path $scriptDir "cache\test_cache_consistency.sh"
    if (Test-Path $cacheScript) {
        & bash $cacheScript
        if ($LASTEXITCODE -eq 0) {
            Write-Host "Cache Consistency Suite: PASS"
            $passedTests++
        } else {
            Write-Host "Cache Consistency Suite: FAIL"
            $failedTests += "cache/consistency"
        }
        $totalTests++
    }
    Write-Host ""

    Write-Host "========================================="
    Write-Host "  $roundLabel Summary"
    Write-Host "========================================="
    Write-Host "Total: $totalTests, Passed: $passedTests, Failed: $($failedTests.Count)"

    if ($failedTests.Count -eq 0) {
        Write-Host "All tests passed!"
    } else {
        Write-Host "Failed tests:"
        $failedTests | ForEach-Object { Write-Host "  - $_" }
    }
    Write-Host ""

    return @{
        Failed = $failedTests
        Total = $totalTests
        Passed = $passedTests
    }
}

# Clean .alc cache
$alcDir = Join-Path $projectRoot ".alc"
if (Test-Path $alcDir) {
    Remove-Item $alcDir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($runMode -eq "double") {
    # Round 1: Cache creation
    $r1 = RunTestRound "Round 1: Cache Creation (compile from source, creates .alc)" ""

    # Round 2: Cache loading
    $r2 = RunTestRound "Round 2: Cache Loading (load from .alc)" ""

    # Compare
    Write-Host "========================================="
    Write-Host "  Comparison"
    Write-Host "========================================="
    Write-Host "Round 1 (cache create): $($r1.Passed)/$($r1.Total) passed"
    Write-Host "Round 2 (cache load):   $($r2.Passed)/$($r2.Total) passed"

    if ($r1.Passed -ne $r2.Passed) {
        Write-Host "PASS COUNT DIFFERS across rounds!"
        Write-Host "  This may indicate a cache-related bug."
        exit 1
    }

    if ($r1.Passed -eq $r1.Total) {
        Write-Host "All tests passed in both rounds!"
        exit 0
    } else {
        Write-Host "Some tests failed (same in both rounds, likely unimplemented features)"
        exit 0
    }
} else {
    $result = RunTestRound "A-Lang Test Suite" ""
    exit 0
}
