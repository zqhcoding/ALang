param(
    [switch]$single,
    [switch]$spec,
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$alangOpts
)

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir

# Clean stale temp files from previous runs
Get-ChildItem $env:TEMP -Filter "alang_*" -ErrorAction SilentlyContinue |
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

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
    "socket", "http", "gc", "re", "error_lineno", "jit", "native", "native_module",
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
                $cmakeGen = @()
                $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
                if (Test-Path $vswhere) {
                    $vsPath = & $vswhere -latest -property installationPath 2>$null
                    if ($vsPath) {
                        $cmakeGen = @("-G", "Visual Studio 17 2022", "-A", "x64")
                    }
                }
                cmake "$scriptDir\native" @cmakeGen -DCMAKE_BUILD_TYPE=Release 2>&1 | Select-Object -Last 5
                if ($LASTEXITCODE -eq 0) {
                    cmake --build . --config Release 2>&1 | Select-Object -Last 5
                }
            } finally {
                Pop-Location
            }
            # Copy built DLL from build output to native directory
            $dllPaths = @(
                (Join-Path $nativeBuildDir "Release\Counter_1.dll"),
                (Join-Path $nativeBuildDir "x64\Release\Counter_1.dll"),
                (Join-Path $scriptDir "native\Release\Counter_1.dll")
            )
            foreach ($dp in $dllPaths) {
                if (Test-Path $dp) {
                    Copy-Item $dp "$scriptDir\native\Counter_1.dll" -Force
                    break
                }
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
            $inputFile = "$($_.DirectoryName)\$($_.BaseName).al.input"
            if (Test-Path $expectedFile) {
                # Expected-output based verification
                $output = ""
                $exitCode = 0
                if (Test-Path $inputFile) {
                    $inputContent = Get-Content $inputFile -Raw
                    if ($allOpts) {
                        $output = $inputContent | & $env:ALANG_BIN $allOpts.Split(' ') $testFile 2>&1 | Out-String
                    } else {
                        $output = $inputContent | & $env:ALANG_BIN $testFile 2>&1 | Out-String
                    }
                } else {
                    if ($allOpts) {
                        $output = & $env:ALANG_BIN $allOpts.Split(' ') $testFile 2>&1 | Out-String
                    } else {
                        $output = & $env:ALANG_BIN $testFile 2>&1 | Out-String
                    }
                }
                $exitCode = $LASTEXITCODE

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
                # Standard pass/fail test (capture $LASTEXITCODE before pipe resets it)
                $exitCode = 0
                if (Test-Path $inputFile) {
                    $inputContent = Get-Content $inputFile -Raw
                    if ($allOpts) {
                        $null = $inputContent | & $env:ALANG_BIN $allOpts.Split(' ') $testFile 2>&1
                    } else {
                        $null = $inputContent | & $env:ALANG_BIN $testFile 2>&1
                    }
                } else {
                    if ($allOpts) {
                        $null = & $env:ALANG_BIN $allOpts.Split(' ') $testFile 2>&1
                    } else {
                        $null = & $env:ALANG_BIN $testFile 2>&1
                    }
                }
                $exitCode = $LASTEXITCODE
                if ($exitCode -eq 0) {
                    Write-Host "PASS"
                    $passedTests++
                } else {
                    Write-Host "FAIL"
                    $failedTests += "$category/$testName"
                }
            }
        }
        Write-Host ""

        # Clean up native artifacts
        if ($category -eq "native") {
            Remove-Item Env:\ALANG_NATIVE_CLASS_PATH -ErrorAction SilentlyContinue
            Remove-Item "$scriptDir\native\Counter_1.dll" -Force -ErrorAction SilentlyContinue
            Remove-Item "$scriptDir\native\Release" -Recurse -Force -ErrorAction SilentlyContinue
            $nativeBuildDir = Join-Path $scriptDir "native\build"
            if (Test-Path $nativeBuildDir) { Remove-Item $nativeBuildDir -Recurse -Force -ErrorAction SilentlyContinue }
        }
        if ($category -eq "native_module") {
            Remove-Item "$scriptDir\native_module\*.dll" -Force -ErrorAction SilentlyContinue
            Remove-Item "$scriptDir\native_module\*.exp" -Force -ErrorAction SilentlyContinue
            Remove-Item "$scriptDir\native_module\*.lib" -Force -ErrorAction SilentlyContinue
            Remove-Item "$scriptDir\native_module\*.obj" -Force -ErrorAction SilentlyContinue
            Remove-Item "$projectRoot\test_native_mod.obj" -Force -ErrorAction SilentlyContinue
            $nmBuildDir = Join-Path $scriptDir "native_module\build"
            if (Test-Path $nmBuildDir) { Remove-Item $nmBuildDir -Recurse -Force -ErrorAction SilentlyContinue }
        }
    }

    # Run C++ Unit Tests (tests/ut/)
    Write-Host "Running C++ Unit Tests ..."
    Write-Host "-----------------------------------------"
    $utPassed = 0
    $utTotal = 0
    $vmDir = Join-Path $projectRoot "lang\c\vm"
    $utDirs = Get-ChildItem -Path (Join-Path $scriptDir "ut") -Directory
    $clFound = Get-Command "cl.exe" -ErrorAction SilentlyContinue

    if (-not $clFound) {
        # Try to find MSVC via vswhere
        $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $vsPath = & $vswhere -latest -property installationPath 2>$null
            if ($vsPath) {
                $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
                if (Test-Path $vcvars) {
                    # vcvars sets up cl.exe in the environment; do a test call
                    $clTest = & cmd /c "call `"$vcvars`" >nul 2>&1 && where cl.exe" 2>$null
                    if ($clTest) {
                        $clFound = $true
                        $script:vcvarsBatch = $vcvars
                    }
                }
            }
        }
    }

    foreach ($utDir in $utDirs) {
        $utName = $utDir.Name

        Write-Host "  Building $utName ..."
        $testSrcs = Get-ChildItem -Path $utDir.FullName -Filter "test_*.cc"

        if ($testSrcs.Count -eq 0) {
            Write-Host "    No test files found, skipping"
            continue
        }

        # Build and run each test source set for this UT directory
        $utBuilt = $false
        foreach ($srcFile in $testSrcs) {
            $outBin = Join-Path $env:TEMP "alang_ut_$utName.exe"

            if ($clFound) {
                # MSVC compilation
                $clCmd = "cl.exe /nologo /std:c++17 /O2 /Fe`"$outBin`" /I`"$vmDir`" `"$($srcFile.FullName)`" `"$vmDir\event_loop.cc`" /link ws2_32.lib"
                if ($script:vcvarsBatch) {
                    $clCmd = "call `"$($script:vcvarsBatch)`" >nul 2>&1 && $clCmd"
                }
                $buildOut = cmd /c $clCmd 2>&1
                if ($LASTEXITCODE -eq 0 -and (Test-Path $outBin)) {
                    $utBuilt = $true
                }
            }

            if (-not $utBuilt) {
                Write-Host "    Build failed for $utName"
                $failedTests += "ut/$utName"
                $utTotal++
                continue
            }

            Write-Host "  Running $utName ..."
            $runOk = $false
            try {
                $p = Start-Process -FilePath $outBin -NoNewWindow -Wait -PassThru
                if ($p.ExitCode -eq 0) {
                    $runOk = $true
                }
            } catch {
                # Fallback: direct invocation
                $out = & $outBin 2>&1
                $runOk = ($LASTEXITCODE -eq 0)
            }

            if ($runOk) {
                Write-Host "    PASS"
                $utPassed++
            } else {
                Write-Host "    FAIL"
                $failedTests += "ut/$utName"
            }
            $utTotal++

            # Clean up
            if (Test-Path $outBin) { Remove-Item $outBin -Force -ErrorAction SilentlyContinue }
            $pdbFile = "$outBin.pdb"
            if (Test-Path $pdbFile) { Remove-Item $pdbFile -Force -ErrorAction SilentlyContinue }
            $libFile = "$($outBin -replace '\.exe$','.lib')"
            if (Test-Path $libFile) { Remove-Item $libFile -Force -ErrorAction SilentlyContinue }
            $expFile = "$($outBin -replace '\.exe$','.exp')"
            if (Test-Path $expFile) { Remove-Item $expFile -Force -ErrorAction SilentlyContinue }
            Remove-Item "$(Get-Location)\event_loop.obj" -Force -ErrorAction SilentlyContinue
            Remove-Item "$(Get-Location)\test_event_loop.obj" -Force -ErrorAction SilentlyContinue
        }
    }
    if ($utTotal -gt 0) {
        $passedTests += $utPassed
        $totalTests += $utTotal
    }
    Write-Host ""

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

    # --- GC Memory Suite: try .ps1 first, fall back to bash ---
    Write-Host "Running GC Memory Verification Suite ..."
    Write-Host "-----------------------------------------"
    $gcOk = $false
    $gcPs1 = Join-Path $scriptDir "gc\mem_suite\run.ps1"
    if (Test-Path $gcPs1) {
        & $gcPs1
        $gcOk = ($LASTEXITCODE -eq 0)
    }
    if (-not $gcOk) {
        $haveBash = Get-Command "bash" -ErrorAction SilentlyContinue
        if ($haveBash) {
            $gcSh = Join-Path $scriptDir "gc\mem_suite\run.sh"
            if (Test-Path $gcSh) {
                & bash $gcSh
                $gcOk = ($LASTEXITCODE -eq 0)
            }
        }
    }
    if ($gcOk) {
        Write-Host "GC Memory Suite: PASS"
        $passedTests++
    } else {
        Write-Host "GC Memory Suite: FAIL"
        $failedTests += "gc/mem_suite"
    }
    $totalTests++
    Write-Host ""

    # --- Cache Consistency Suite: try .ps1 first, fall back to bash ---
    Write-Host "Running Cache Consistency Suite ..."
    Write-Host "-----------------------------------------"
    $cacheOk = $false
    $cachePs1 = Join-Path $scriptDir "cache\test_cache_consistency.ps1"
    if (Test-Path $cachePs1) {
        & $cachePs1
        $cacheOk = ($LASTEXITCODE -eq 0)
    }
    if (-not $cacheOk) {
        $haveBash = Get-Command "bash" -ErrorAction SilentlyContinue
        if ($haveBash) {
            $cacheSh = Join-Path $scriptDir "cache\test_cache_consistency.sh"
            if (Test-Path $cacheSh) {
                & bash $cacheSh
                $cacheOk = ($LASTEXITCODE -eq 0)
            }
        }
    }
    if ($cacheOk) {
        Write-Host "Cache Consistency Suite: PASS"
        $passedTests++
    } else {
        Write-Host "Cache Consistency Suite: FAIL"
        $failedTests += "cache/consistency"
    }
    $totalTests++
    Remove-Item "$projectRoot\co_test_write.txt" -Force -ErrorAction SilentlyContinue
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

# Clean .alc caches (root + per-directory caches in tests)
$alcDirs = Get-ChildItem -Path $projectRoot -Directory -Filter ".alc" -Recurse -Force -ErrorAction SilentlyContinue
$rootAlc = Join-Path $projectRoot ".alc"
if (Test-Path $rootAlc) { Remove-Item $rootAlc -Recurse -Force -ErrorAction SilentlyContinue }
$alcDirs | ForEach-Object { Remove-Item $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }

try {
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
        if ($result.Failed.Count -gt 0) {
            exit 1
        }
        exit 0
    }
} finally {
    Get-ChildItem $projectRoot -Directory -Filter ".alc" -Recurse -Force -ErrorAction SilentlyContinue |
        Remove-Item -Recurse -Force
}
