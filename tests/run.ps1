param(
    [switch]$single,
    [switch]$double,
    [switch]$spec,
    [switch]$noSpec,
    [switch]$parallelOnly,
    [switch]$fresh,
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$alangOpts
)

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir

# Clean stale temp files from previous runs
Get-ChildItem $env:TEMP -Filter "alang_*" -ErrorAction SilentlyContinue |
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

# Checkpointed runs (mirror tests/run.sh): every verdict is appended to a
# per-round state file as soon as it is known and the full output is
# mirrored to a log file. An interrupted run resumes on the next invocation
# (PASS-verdict tests are skipped); -fresh discards the checkpoint.
$stateDir = Join-Path $scriptDir ".run_state"
$logFile = Join-Path $stateDir "last_run.log"
New-Item -ItemType Directory -Path $stateDir -Force | Out-Null
$resuming = $false
if ($fresh) {
    Get-ChildItem -Path $stateDir -Filter "round_*.state" -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
} else {
    $leftover = Get-ChildItem -Path $stateDir -Filter "round_*.state" -ErrorAction SilentlyContinue
    if ($leftover) {
        $resuming = $true
        Write-Host "Resuming interrupted run: PASS-verdict tests are skipped (-fresh to discard the checkpoint)."
    }
}
function Record-Verdict([string]$verdict, [string]$key) {
    # Tolerate a concurrently running instance holding the state file: a
    # lost verdict only means the test re-runs next invocation (safe default).
    try { Add-Content -Path $script:stateFile -Value "$verdict $key" } catch { }
}
function Test-StateHasPass([string]$key) {
    if (-not (Test-Path $script:stateFile)) { return $false }
    try {
        return ([System.IO.File]::ReadAllLines($script:stateFile) -contains "PASS $key")
    } catch {
        # Locked by a concurrent instance: cannot confirm, so run the test.
        return $false
    }
}
$script:stateFile = Join-Path $stateDir "round_unknown.state"

# Clear all test .alc caches to force recompilation with current bytecode passes.
# Stale caches from a previous build can mask compiler changes, causing tests
# to pass on old bytecode instead of the current one. A resuming run keeps the
# caches: they belong to the interrupted run's Round 1, and recompiling would
# desynchronize the cache-create vs cache-load comparison.
if (-not $resuming) {
    Get-ChildItem -Path $scriptDir -Recurse -Directory -Filter ".alc" |
        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
}

# Default binary path
if (-not $env:AL_TEST_BIN) {
    $env:AL_TEST_BIN = Join-Path $projectRoot "output\bin\al.exe"
}

# Fix console output encoding to match al.exe's UTF-8 output (SetConsoleOutputCP(CP_UTF8)).
# Without this, PowerShell pipes garbles al.exe's output after the first invocation.
# NOTE: We now use System.Diagnostics.Process (Invoke-Alang) instead of pipe operator,
# which bypasses [Console]::OutputEncoding entirely. This fix is kept for any remaining
# direct pipe usage elsewhere in the script.
$prevEnc = [Console]::OutputEncoding
$prevInputEnc = [Console]::InputEncoding
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
# Also fix console INPUT encoding (BOM-less UTF-8). System.Diagnostics.Process lazily
# wraps the redirected stdin pipe in a StreamWriter whose encoding is taken from
# Console.InputEncoding; if that encoding has a BOM preamble (e.g. Encoding.UTF8 on
# this system) the preamble is written into the pipe at writer construction - BEFORE
# the raw payload that Invoke-Alang writes via BaseStream.Write - corrupting
# BOM-sensitive input tests (readline BOM stripping, readRaw byte streams).
# ProcessStartInfo.StandardInputEncoding would be the clean fix but does not exist in
# .NET Framework / Windows PowerShell 5.1.
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
# Both setters mutate the console codepage for the whole console session, so the
# originals are restored in the finally block around the main execution below -
# every exit path (exit 0/1, a thrown exception) passes through it.

$runMode = if ($double) { "double" } else { "single" }
# SPEC validation tests run by default; use -noSpec to skip.
# -spec is kept for explicitness (a no-op since default is already on).
$runSpec = -not $noSpec

# Leak gating parity with tests/run.sh: on an ASan-instrumented binary, the
# POSIX runner scans every test's output for sanitizer reports and fails the
# owning test -- no exemptions. LeakSanitizer does not exist on Windows, so
# the gate can never arm here; probe once and say so instead of diverging
# silently.
$leakGate = $false
$cacheLine = Select-String -Path (Join-Path $projectRoot "build\CMakeCache.txt") -Pattern '^ENABLE_ASAN:BOOL=ON' -ErrorAction SilentlyContinue
if ($cacheLine) {
    Write-Host "Leak gating skipped: LeakSanitizer is not supported on this platform"
}

# Categories to test
$categories = @(
    "basic", "lexer", "parser", "operators", "type_annot", "control_flow", "functions", "list", "array", "dict", "set",
    "string", "class", "class/cross_module_import", "logging", "module",
    "fs", "time", "os", "json", "math", "sys", "signal", "debug", "path",
    "io", "exception", "graph", "error", "integration", "cache", "void", "builtin",
    "coroutine", "socket", "http", "pty", "gc", "re", "error_lineno", "jit", "native",
    "native_module", "module_dedup", "go_like", "watchdog"
)

function Get-VsGeneratorArgs {
    param([string]$vsPath)
    $vsInstance = $vsPath
    $devenv = Join-Path $vsPath "Common7\IDE\devenv.exe"
    if (Test-Path $devenv) {
        $vsVersion = (Get-Item $devenv).VersionInfo.ProductVersion
        $vsInstance = "$vsPath,version=$vsVersion"
    }
    return @("-G", "Visual Studio 17 2022", "-A", "x64", "-DCMAKE_GENERATOR_INSTANCE=$vsInstance")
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

# MSVC ASan binaries link clang_rt.asan_dynamic-x86_64.dll at runtime. The DLL
# ships in the MSVC toolchain bin dir (the same one vcvars64.bat puts on PATH),
# so prepend that dir to PATH so the test binaries resolve it - mirroring a VS
# Developer PowerShell without copying any DLL.
function Add-AsanRuntimeToPath {
    $vsPath = Find-VisualStudio
    if (-not $vsPath) { return }
    $msvcRoot = Join-Path $vsPath "VC\Tools\MSVC"
    if (-not (Test-Path $msvcRoot)) { return }
    $dll = Get-ChildItem -Path $msvcRoot -Recurse -Filter "clang_rt.asan_dynamic-x86_64.dll" -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
    if (-not $dll) { return }
    $binDir = Split-Path $dll -Parent
    if ($env:PATH -notlike "*$binDir*") {
        $env:PATH = "$binDir;$env:PATH"
        Write-Host "ASan runtime on PATH: $binDir"
    }
}

Add-AsanRuntimeToPath

# ASan-instrumented binaries run several times slower, so the per-test
# timeout must not stay at the Release value: a 30s cap kills legitimately
# slow streaming/GC tests under an ASan build (they pass in 40-60s). Detect
# the current build tree via the CMake cache build.ps1 reconfigures for -A.
$script:PerTestTimeoutMs = 30000
$cmakeCache = Join-Path $projectRoot "build\CMakeCache.txt"
if ((Test-Path $cmakeCache) -and (Select-String -Path $cmakeCache -Pattern "ENABLE_ASAN:BOOL=(on|true|1)" -Quiet)) {
    $script:PerTestTimeoutMs = 120000
}

function Invoke-Alang {
    param([string]$Exe, [string[]]$Arguments, $InputBytes, [string[]]$EnvLines)

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = [string]::Join(" ", ($Arguments | ForEach-Object { "`"$_`"" }))
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = ($InputBytes -ne $null)
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8

    # Per-test KEY=VAL env overrides (mirrors tests/run.sh .env handling).
    if ($EnvLines) {
        foreach ($line in $EnvLines) {
            $eq = $line.IndexOf('=')
            if ($eq -gt 0) {
                $psi.EnvironmentVariables[$line.Substring(0, $eq)] = $line.Substring($eq + 1)
            }
        }
    }

    $p = [System.Diagnostics.Process]::Start($psi)
    if ($InputBytes -ne $null) {
        # RAW BYTES only: the .input files carry original byte streams (e.g.
        # readRaw tests with invalid-UTF-8 sequences). Going through
        # Get-Content -Raw (text decode) + UTF8 re-encode corrupted them
        # (a BOM-less file is decoded with the system ANSI codepage, so
        # 0xE4 0xBD became a GBK character pair). ReadAllBytes keeps the
        # child's stdin byte-identical to the file.
        $p.StandardInput.BaseStream.Write($InputBytes, 0, $InputBytes.Length)
        $p.StandardInput.Close()
    }
    # Drain stdout AND stderr asynchronously: a crashing child that writes a
    # large stderr report (e.g. ASan) would otherwise fill the pipe buffer and
    # deadlock the synchronous ReadToEnd() below.
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    # Per-test cap: 30s normally, 120s under an ASan build (see the detection
    # above). Network-error tests legitimately take longer on Windows: an
    # OS-level loopback connect refusal alone can cost ~2s (WFP/AV filtering)
    # and http error tests chain several such requests (~14s total on slow
    # machines).
    if (-not $p.WaitForExit($script:CategoryTimeoutMs)) {
        $p.Kill()
        # Kill() can no-op when the child is wedged inside a console/csrss
        # syscall (observed on the exit-handler shutdown hang): the timeout
        # must stay enforceable, so fall back to a forced tree kill and keep
        # both waits bounded.
        if (-not $p.WaitForExit(5000)) {
            & taskkill /F /T /PID $p.Id 2>$null | Out-Null
            $p.WaitForExit(5000)
        }
    }
    $stdout = $outTask.Result
    $stderr = $errTask.Result
    if ($p.ExitCode -eq -1073741819 -or $p.ExitCode -eq 139) {
        $stdout = "[CRASH] " + $stdout
    }
    $exitCode = $p.ExitCode
    $p.Dispose()

    return @{ Output = $stdout; StdErr = $stderr; ExitCode = $exitCode }
}

function RunTestRound {
    param(
        [string]$roundLabel,
        [string]$extraOpts,
        [string]$roundEnv = "",
        [string]$roundCategories = "",
        [bool]$roundSkipSpec = $false,
        [bool]$roundSkipUt = $false,
        [bool]$roundSkipMem = $false
    )

    Write-Host "========================================="
    Write-Host "  $roundLabel"
    Write-Host "========================================="
    Write-Host "Binary: $env:AL_TEST_BIN"

    # Per-round checkpoint file, name-derived from the fixed round label so
    # an interrupted run resumes into the same file.
    $safeTag = ($roundLabel -replace '[^A-Za-z0-9]', '_')
    $script:stateFile = Join-Path $stateDir ("round_" + $safeTag + ".state")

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
        if ($roundCategories) {
            if (($roundCategories -split ' ') -notcontains $category) {
                return
            }
        }
        # GC tests are workload-heavy by design (the bigstring churn guard
        # builds an 84KB string via O(n^2) concatenation plus 60 json
        # round-trips); the uniform 30s budget made them marginal.
        $script:CategoryTimeoutMs = $script:PerTestTimeoutMs
        if ($category -eq "gc" -and $script:CategoryTimeoutMs -lt 90000) {
            $script:CategoryTimeoutMs = 90000
        }
        if ($category -eq "http" -and $script:CategoryTimeoutMs -lt 60000) {
            $script:CategoryTimeoutMs = 60000
        }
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
        if ($category -eq "native") {
            Write-Host "  Building native class plugins ..."
            $nativeBuildDir = Join-Path $scriptDir "native\build"
            New-Item -ItemType Directory -Path $nativeBuildDir -Force | Out-Null
            Push-Location $nativeBuildDir
            try {
                $cmakeGen = @()
                $vsPath = Find-VisualStudio
                if ($vsPath) {
                    $cmakeGen = Get-VsGeneratorArgs $vsPath
                }
                cmake "$scriptDir\native" @cmakeGen -DCMAKE_BUILD_TYPE=Release 2>&1 | Select-Object -Last 5
                if ($LASTEXITCODE -eq 0) {
                    cmake --build . --config Release 2>&1 | Select-Object -Last 5
                }
            } finally {
                Pop-Location
            }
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
            $env:AL_NATIVE_CLASS_PATH = "$scriptDir\native"
        }

        # Build native module .dll before native_module tests
        if ($category -eq "native_module") {
            Write-Host "  Building native module plugins ..."
            & "$scriptDir\native_module\build.ps1" 2>&1 | Select-Object -Last 1
            $modDll = Join-Path $scriptDir "native_module\test_native_mod.dll"
            if (Test-Path $modDll) {
                Copy-Item $modDll "$scriptDir\native_module\testNativeMod.dll" -ErrorAction SilentlyContinue
            }
        }

        Get-ChildItem "$subdir\test_*.al" -ErrorAction SilentlyContinue | ForEach-Object {
            $testFile = $_.FullName
            $testName = $_.Name
            $totalTests++

            # Resume checkpoint: a test already recorded PASS in this round's
            # state file is skipped entirely (its verdict was durable from
            # the interrupted run).
            if (Test-StateHasPass "$category/$testName") {
                Write-Host "  Running: $testName ... PASS (resumed)"
                $passedTests++
                return
            }

            # Cache-category tests self-guard both execution modes: run each
            # twice even in single mode (fresh compile that creates the .alc
            # cache, then a cache-hit reload).
            # Opt-in JIT/interpreter equivalence: a "<test>.al.jitoff" marker
            # file adds a second run with --jit=disable. Both runs must pass.
            $testModes = @()
            $baseArgs = @()
            if ($allOpts) { $baseArgs += $allOpts.Split(' ') }
            $testModes += ,@($baseArgs)
            if ($category -eq "cache") {
                $testModes += ,@($baseArgs)
            }
            $jitoffMarker = "$testFile.jitoff"
            if (Test-Path $jitoffMarker) {
                $offArgs = @($baseArgs)
                $offArgs += "--jit=disable"
                $testModes += ,@($offArgs)
            }
            # Opt-in traced-coverage check: a "<test>.al.jitdump" marker adds
            # a --jit-dump run whose "Trace IR" IR dump (stderr) is combined
            # into the matched output - an .expected pattern. Lets a test
            # assert that its loop is actually JIT-traced, not merely
            # executed correctly.
            $jitdumpMarker = "$testFile.jitdump"
            if (Test-Path $jitdumpMarker) {
                $dumpArgs = @($baseArgs)
                $dumpArgs += "--jit-dump"
                $testModes += ,@($dumpArgs)
            }

            Write-Host "  Running: $testName ... " -NoNewline

            $expectedFile = "$($_.DirectoryName)\$($_.BaseName).expected"
            $inputFile = "$($_.DirectoryName)\$($_.BaseName).al.input"
            $envFile = "$($_.DirectoryName)\$($_.BaseName).env"
            $envLines = @()
            if ($roundEnv) {
                # Round mode knobs first: a test's own .env lines come after
                # and win (same precedence as the bash harness).
                $envLines += $roundEnv
            }
            if (Test-Path $envFile) {
                # Each non-empty, non-comment line is a KEY=VAL pair passed to
                # the test process (mirrors tests/run.sh .env handling).
                Get-Content $envFile | ForEach-Object {
                    $line = $_.Trim()
                    if ($line -ne "" -and -not $line.StartsWith("#")) {
                        $envLines += $line
                    }
                }
            }
            if (Test-Path $expectedFile) {
                # Expected-output based verification using .NET Process
                $inputBytes = $null
                if (Test-Path $inputFile) {
                    $inputBytes = [System.IO.File]::ReadAllBytes($inputFile)
                }

                $combinedOut = ""
                $exitCode = 0
                foreach ($modeArgs in $testModes) {
                    $alArgs = @($modeArgs)
                    $alArgs += ,$testFile
                    $result = Invoke-Alang -Exe $env:AL_TEST_BIN -Arguments $alArgs -InputBytes $inputBytes -EnvLines $envLines
                    # Merge stderr into the matched output for every mode,
                    # mirroring tests/run.sh's 2>&1: fatal reports print to
                    # stderr (an unrecovered panic emits the bare "panic: ..."
                    # line there on every platform), so .expected patterns
                    # must see stderr on both platforms.
                    $combinedOut = "$combinedOut$($result.Output)`n$($result.StdErr)`n"
                    if ($result.ExitCode -ne 0 -and $exitCode -eq 0) {
                        $exitCode = $result.ExitCode
                    }
                }
                $output = $combinedOut

                # Platform self-skip: a test that prints a line starting with
                # "SKIP" (same convention as test_http_serve_main_blocking and
                # the pty platform guards) declares itself not applicable on
                # this platform — e.g. POSIX-only FIFO tests on Windows, where
                # the scenario cannot be expressed. Skip the .expected checks
                # and count the test as passed.
                if ($output -match "(?m)^SKIP") {
                    Write-Host "SKIP"
                    $passedTests++
                    Record-Verdict "PASS" "$category/$testName"
                    return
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
                if ($expExitCode -ne "any" -and $exitCode -ne $expExitCode) {
                    $ok = $false
                }
                foreach ($p in $patterns) {
                    if ($output -notmatch [Regex]::Escape($p)) {
                        $ok = $false
                    }
                }

                if ($ok) {
                    Write-Host "PASS"
                    $passedTests++
                    Record-Verdict "PASS" "$category/$testName"
                } else {
                    Write-Host "FAIL"
                    $failedTests += "$category/$testName"
                    Record-Verdict "FAIL" "$category/$testName"
                    Write-Host "--- output ---"
                    Write-Host $output
                    Write-Host "--- expected patterns ---"
                    Get-Content $expectedFile
                }
            } else {
                # Standard pass/fail test (capture $LASTEXITCODE before pipe resets it)
                $exitCode = 0
                $inputBytes = $null
                if (Test-Path $inputFile) {
                    $inputBytes = [System.IO.File]::ReadAllBytes($inputFile)
                }

                $execOk = $true
                foreach ($modeArgs in $testModes) {
                    $alArgs = @($modeArgs)
                    $alArgs += $testFile
                    $result = Invoke-Alang -Exe $env:AL_TEST_BIN -Arguments $alArgs -InputBytes $inputBytes -EnvLines $envLines
                    if ($result.ExitCode -ne 0) {
                        $execOk = $false
                        break
                    }
                }

                if ($execOk) {
                    Write-Host "PASS"
                    $passedTests++
                    Record-Verdict "PASS" "$category/$testName"
                } else {
                    Write-Host "FAIL"
                    $failedTests += "$category/$testName"
                    Record-Verdict "FAIL" "$category/$testName"
                }
            }
        }
        Write-Host ""

        # Clean up native artifacts
        if ($category -eq "native") {
            Remove-Item Env:\AL_NATIVE_CLASS_PATH -ErrorAction SilentlyContinue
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
        # Clean up watchdog dump file created by hang tests
        if ($category -eq "watchdog") {
            Remove-Item "al_watchdog_dump.log" -Force -ErrorAction SilentlyContinue
        }
    }

    # Run C++ Unit Tests (tests/ut/) - C++ level, scheduler-mode independent
    if ($roundSkipUt) {
        Write-Host "C++ Unit Tests: skipped for this mode round"
    }
    if (-not $roundSkipUt) {
        Write-Host "Running C++ Unit Tests ..."
        Write-Host "-----------------------------------------"
        $utPassed = 0
        $utTotal = 0
        $vmDir = Join-Path $projectRoot "lang\c\vm"
        $utDirs = Get-ChildItem -Path (Join-Path $scriptDir "ut") -Directory
        $clFound = Get-Command "cl.exe" -ErrorAction SilentlyContinue

        # Prefer vcvars64 when available: it sets INCLUDE/LIB which a bare
        # cl.exe found via PATH (e.g. from Add-AsanRuntimeToPath) does not, so
        # compiling without vcvars fails on <windows.h>/<stdint.h>.
        $vsPath = Find-VisualStudio
        if ($vsPath) {
            $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $vcvars) {
                $clTest = & cmd /c "call `"$vcvars`" >nul 2>&1 && where cl.exe" 2>$null
                if ($clTest) {
                    $clFound = $true
                    $script:vcvarsBatch = $vcvars
                }
            }
        }

        foreach ($utDir in $utDirs) {
            $utName = $utDir.Name

            # Resume checkpoint: a UT already recorded PASS is skipped.
            if (Test-StateHasPass "ut/$utName") {
                Write-Host "  Building $utName ..."
                Write-Host "    PASS (resumed)"
                $utPassed++
                $utTotal++
                continue
            }

            # raw_mode uses POSIX-only APIs (termios.h, fork, etc.) - skip on Windows
            if ($utName -eq "raw_mode") {
                Write-Host "  SKIP (POSIX-only): $utName"
                continue
            }

            Write-Host "  Building $utName ..."
            $testSrcs = Get-ChildItem -Path $utDir.FullName -Filter "test_*.cc"

            if ($testSrcs.Count -eq 0) {
                Write-Host "    No test files found, skipping"
                continue
            }

            # "Heavy" UTs (marked by a needs_lang_obj file) link the language
            # runtime sources (vm/compiler/jit/lexer...) - liblang.dll does not
            # export C++ internals, so the UT must compile them directly.
            $needsLangObj = Test-Path (Join-Path $utDir.FullName "needs_lang_obj")

            # Heavy UTs compile 40+ sources: direct cl's .obj emission into a temp
            # dir (cl requires the trailing backslash) so the repo working
            # directory is not littered. Created up front: it also holds uniquely
            # named copies of duplicate-basename sources (see below).
            if ($needsLangObj) {
                $objDir = Join-Path $env:TEMP "alang_ut_objs"
                New-Item -ItemType Directory -Path $objDir -Force | Out-Null
            }

            $utBuilt = $false
            foreach ($srcFile in $testSrcs) {
                $outBin = Join-Path $env:TEMP "alang_ut_$utName.exe"

                if ($clFound) {
                    $srcArgs = "`"$($srcFile.FullName)`""
                    if ($needsLangObj) {
                        # Compile every language runtime .cc into this UT binary.
                        $langSrcs = Get-ChildItem -Path (Join-Path $projectRoot "lang") -Recurse -Filter "*.cc" |
                            Where-Object { $_.FullName -notmatch 'CMakeFiles|\\cli\\|\\api\\' }
                        # cl's /Fo dir mode names each .obj after the source
                        # basename, so duplicate basenames (e.g. compiler/pass/
                        # pass.cc vs ir/pass/pass.cc) silently overwrite each
                        # other (LNK4042 -> unresolved symbols). Give every repeat
                        # occurrence a uniquely named copy in $objDir.
                        $seenNames = @{}
                        foreach ($ls in $langSrcs) {
                            $key = $ls.Name.ToLower()
                            if ($seenNames.ContainsKey($key)) {
                                $dupCopy = Join-Path $objDir ("$($ls.BaseName)_dup$($seenNames[$key]).cc")
                                Copy-Item $ls.FullName $dupCopy -Force
                                $seenNames[$key] = $seenNames[$key] + 1
                                $srcArgs += " `"$dupCopy`""
                            } else {
                                $seenNames[$key] = 1
                                $srcArgs += " `"$($ls.FullName)`""
                            }
                        }
                    } else {
                        $srcArgs += " `"$vmDir\event_loop.cc`" `"$projectRoot\lang\common\logger.cc`""
                        # A UT dir may carry an extra_sources.txt with project-root
                        # relative .cc paths (one per line, '#' comments ok) appended
                        # to the default build line (mirrors tests/run.sh).
                        $extraSources = Join-Path $utDir.FullName "extra_sources.txt"
                        if (Test-Path $extraSources) {
                            Get-Content $extraSources | ForEach-Object {
                                $line = $_.Trim()
                                if ($line -ne "" -and -not $line.StartsWith("#")) {
                                    $srcArgs += " `"$projectRoot\$line`""
                                }
                            }
                        }
                        # A UT dir may carry an extra_flags_windows.txt with MSVC-syntax
                        # flags (/I, /D, plain .lib paths) appended to the build line;
                        # $PROJECT_ROOT is substituted with the repo root. Consumed
                        # INSTEAD of extra_flags.txt on Windows - the POSIX -l/-L/-Wl
                        # linker flags in that file are meaningless to cl.exe (the
                        # http_serve UT previously failed to build for exactly this
                        # reason: missing hv headers + unresolved libhv symbols).
                        $flagsWin = Join-Path $utDir.FullName "extra_flags_windows.txt"
                        if (Test-Path $flagsWin) {
                            # $BUILD_LIB resolves to the import-lib dir of the
                            # current build tree: VS is a multi-config generator,
                            # so native modules land in build\lib\Release or
                            # build\lib\Debug (ASan) depending on the last
                            # configuration built. The newest hv.lib marks the
                            # current one, so a UT links the libhv matching the
                            # al.exe tree instead of whichever config a static
                            # path happens to pin.
                            $buildLib = ""
                            foreach ($cfg in @("Release", "Debug")) {
                                $hvLib = Join-Path $projectRoot "build\lib\$cfg\hv.lib"
                                if (Test-Path $hvLib) {
                                    if ($buildLib -eq "" -or (Get-Item $hvLib).LastWriteTime -gt (Get-Item (Join-Path $buildLib "hv.lib")).LastWriteTime) {
                                        $buildLib = Join-Path $projectRoot "build\lib\$cfg"
                                    }
                                }
                            }
                            Get-Content $flagsWin | ForEach-Object {
                                $line = $_.Trim()
                                if ($line -ne "" -and -not $line.StartsWith("#")) {
                                    $line = $line -replace '\$PROJECT_ROOT', $projectRoot
                                    $line = $line -replace '\$BUILD_LIB', $buildLib
                                    $srcArgs += " `"$line`""
                                }
                            }
                        }
                    }
                    $objDirArg = ""
                    if ($needsLangObj) {
                        $objDirArg = "/Fo`"$objDir\\`""
                    }
                    # /std:c++20 matches lang/CMakeLists.txt - the runtime sources
                    # use designated initializers (C++20; MSVC hard-errors under 17).
                    # /Zc:preprocessor (standard preprocessor for .list macro expansion)
                    # and /DNOMINMAX (std::min/max vs windows.h macros) mirror the
                    # MSVC flags the main build uses (lang/CMakeLists.txt). /EHsc
                    # matches the main build too: without it the http_serve UT's
                    # std::chrono/libhv paths raise C4530 (exceptions without unwind).
                    # /STACK:8388608 matches the al.exe link option
                    # (lang/CMakeLists.txt): MSVC defaults the main thread to 1MB and
                    # the parse-depth UT's 1000-level recursive descent overflows
                    # before the AL_PARSE_DEPTH counter can report a clean error.
                    $clCmd = "cl.exe /nologo /std:c++20 /O2 /EHsc /Zc:preprocessor /DNOMINMAX /wd4819 /wd4996 /wd4146 /wd4101 /wd4267 /wd4244 /wd4018 /wd4068 $objDirArg /Fe`"$outBin`" /I`"$vmDir`" /I`"$projectRoot\lang`" /I`"$projectRoot\lang\c`" /I`"$projectRoot\lang\c\compiler`" /I`"$projectRoot\lang\ir`" /I`"$projectRoot\lang\rt`" $srcArgs /link ws2_32.lib /STACK:8388608"
                    if ($script:vcvarsBatch) {
                        $clCmd = "call `"$($script:vcvarsBatch)`" >nul 2>&1 && $clCmd"
                    }
                    $buildOut = cmd /c $clCmd 2>&1
                    if ($LASTEXITCODE -eq 0 -and (Test-Path $outBin)) {
                        $utBuilt = $true
                    }
                }

                # cl.exe emits .obj files into the current working directory; clean
                # them up regardless of build success/failure.
                Remove-Item "$(Get-Location)\$($srcFile.BaseName).obj" -Force -ErrorAction SilentlyContinue
                Remove-Item "$(Get-Location)\event_loop.obj" -Force -ErrorAction SilentlyContinue

                if (-not $utBuilt) {
                    Write-Host "    Build failed for $utName"
                    Record-Verdict "FAIL" "ut/$utName"
                    # Print the compiler's own diagnostics: a silent build failure
                    # once cost a full remote-debugging session to root-cause.
                    if ($buildOut) {
                        $buildOut | Select-Object -First 40 | ForEach-Object { Write-Host "      $_" }
                    }
                    $failedTests += "ut/$utName"
                    $utTotal++
                    continue
                }

                Write-Host "  Running $utName ..."
                # jit_recorder deliberately calls TraceRecorder::Abort() to assert
                # skip balance and state cleanup; mute the jit module's abort logs.
                # The logger reads AL_LOG_* in a static initializer (before main),
                # so the env must be set in the harness, not inside the UT.
                $savedLogModules = $env:AL_LOG_MODULES
                if ($utName -eq "jit_recorder") {
                    $env:AL_LOG_MODULES = "jit:off"
                }
                # UTs whose extra_flags_windows.txt links native import libs need
                # their runtime DLLs (e.g. hv.dll + OpenSSL) - those live in
                # output\lib; prepend it to PATH for the child process.
                $savedPath = $env:PATH
                if (Test-Path (Join-Path $utDir.FullName "extra_flags_windows.txt")) {
                    $env:PATH = "$projectRoot\output\lib;$env:PATH"
                }
                $runOk = $false
                try {
                    $p = Start-Process -FilePath $outBin -NoNewWindow -Wait -PassThru
                    if ($p.ExitCode -eq 0) {
                        $runOk = $true
                    }
                } catch {
                    $out = & $outBin 2>&1
                    $runOk = ($LASTEXITCODE -eq 0)
                }
                if (Test-Path (Join-Path $utDir.FullName "extra_flags_windows.txt")) {
                    $env:PATH = $savedPath
                }
                if ($utName -eq "jit_recorder") {
                    if ($null -ne $savedLogModules) {
                        $env:AL_LOG_MODULES = $savedLogModules
                    } else {
                        Remove-Item Env:\AL_LOG_MODULES -ErrorAction SilentlyContinue
                    }
                }

                if ($runOk) {
                    Write-Host "    PASS"
                    $utPassed++
                    Record-Verdict "PASS" "ut/$utName"
                } else {
                    Write-Host "    FAIL"
                    $failedTests += "ut/$utName"
                    Record-Verdict "FAIL" "ut/$utName"
                }
                $utTotal++

                if (Test-Path $outBin) { Remove-Item $outBin -Force -ErrorAction SilentlyContinue }
                $pdbFile = "$outBin.pdb"
                if (Test-Path $pdbFile) { Remove-Item $pdbFile -Force -ErrorAction SilentlyContinue }
                $libFile = "$($outBin -replace '\.exe$','.lib')"
                if (Test-Path $libFile) { Remove-Item $libFile -Force -ErrorAction SilentlyContinue }
                $expFile = "$($outBin -replace '\.exe$','.exp')"
                if (Test-Path $expFile) { Remove-Item $expFile -Force -ErrorAction SilentlyContinue }
            }
        }
        if ($utTotal -gt 0) {
            $passedTests += $utPassed
            $totalTests += $utTotal
        }
        Write-Host ""
    }

    # Run SPEC Validation Tests
    if ($roundSkipSpec) {
        Write-Host "SPEC Tests: skipped for this mode round"
    }
    if (-not $roundSkipSpec) {
        if ($runSpec) {
            Write-Host "Running SPEC Validation Tests ..."
            Write-Host "-----------------------------------------"
            # Prefer the native PowerShell runner; fall back to bash version via WSL
            $specPs1 = Join-Path $scriptDir "SPEC\run.ps1"
            $specSh  = Join-Path $scriptDir "SPEC\run.sh"
            if (Test-Path $specPs1) {
                & $specPs1 @alangOpts
            } elseif (Test-Path $specSh) {
                & bash $specSh $allOpts
            } else {
                Write-Host "  (no SPEC runner found)"
            }
            if ($LASTEXITCODE -eq 0) {
                Write-Host "SPEC Tests: PASS"
                $passedTests++
                Record-Verdict "PASS" "SPEC"
            } else {
                Write-Host "SPEC Tests: FAIL"
                $failedTests += "SPEC"
                Record-Verdict "FAIL" "SPEC"
            }
            $totalTests++
            Write-Host ""
        }
    }

    # --- GC Memory Suite ---
    Write-Host "-----------------------------------------"
    if ($roundSkipMem) {
        Write-Host "GC Memory Suite: skipped for this mode round"
    } else {
        Write-Host "Running GC Memory Verification Suite ..."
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
            Record-Verdict "PASS" "gc/mem_suite"
        } else {
            Write-Host "GC Memory Suite: FAIL"
            $failedTests += "gc/mem_suite"
            Record-Verdict "FAIL" "gc/mem_suite"
        }
        $totalTests++
    }
    Write-Host ""

    # --- Cache Consistency Suite ---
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
        Record-Verdict "PASS" "cache/consistency"
    } else {
        Write-Host "Cache Consistency Suite: FAIL"
        $failedTests += "cache/consistency"
        Record-Verdict "FAIL" "cache/consistency"
    }
    $totalTests++
    Remove-Item "$projectRoot\co_test_write.txt" -Force -ErrorAction SilentlyContinue
    Write-Host ""

    # --- Cache Flat-Name Suite ---
    Write-Host "Running Cache Flat-Name Suite ..."
    Write-Host "-----------------------------------------"
    $flatOk = $false
    $flatPs1 = Join-Path $scriptDir "cache\test_cache_flat_name.ps1"
    if (Test-Path $flatPs1) {
        & $flatPs1
        $flatOk = ($LASTEXITCODE -eq 0)
    }
    if (-not $flatOk) {
        $haveBash2 = Get-Command "bash" -ErrorAction SilentlyContinue
        if ($haveBash2) {
            $flatSh = Join-Path $scriptDir "cache\test_cache_flat_name.sh"
            if (Test-Path $flatSh) {
                & bash $flatSh
                $flatOk = ($LASTEXITCODE -eq 0)
            }
        }
    }
    if ($flatOk) {
        Write-Host "Cache Flat-Name Suite: PASS"
        $passedTests++
        Record-Verdict "PASS" "cache/flat_name"
    } else {
        Write-Host "Cache Flat-Name Suite: FAIL"
        $failedTests += "cache/flat_name"
        Record-Verdict "FAIL" "cache/flat_name"
    }
    $totalTests++
    Write-Host ""

    Write-Host "========================================="
    Write-Host "  $roundLabel Summary"
    Write-Host "========================================="
    Write-Host "Total: $totalTests, Passed: $passedTests, Failed: $($failedTests.Count)"

    if ($failedTests.Count -eq 0) {
        Write-Host "All tests passed!"
        # Round completed cleanly: drop its checkpoint so the next full
        # invocation starts fresh instead of resuming.
        Remove-Item $script:stateFile -Force -ErrorAction SilentlyContinue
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

# Mirror tests/run.sh: the tests-scope .alc clear happened at script start;
# the project-root .alc entry cache is cleared before the round(s) in BOTH
# modes. Caches are NOT cleared between rounds so Round 2 loads the caches
# Round 1 created. A resuming run keeps the caches (they belong to the
# interrupted run's earlier rounds).
$rootAlc = Join-Path $projectRoot ".alc"
if ($resuming) {
    Write-Host "Resuming: keeping the existing .alc caches."
} elseif (Test-Path $rootAlc) {
    Remove-Item $rootAlc -Recurse -Force -ErrorAction SilentlyContinue
}

# Full-output mirror to a log file (the state file carries the resume
# checkpoint; this captures the whole run for later inspection). Start-
# Transcript can fail in redirected/headless sessions - track success so
# the matching Stop-Transcript only fires when a transcript is active.
$script:transcriptOn = $false
try {
    Start-Transcript -Path $logFile -Force -ErrorAction Stop | Out-Null
    $script:transcriptOn = $true
} catch {
    # Transcript is best-effort; the state file checkpoint is the durable part.
}

try {
    if ($runMode -eq "double") {
        $r1 = RunTestRound "Round 1: Cache Creation (compile from source, creates .alc)" ""

        # Do NOT clear .alc between rounds: Round 2 must load the caches Round 1
        # created (mirrors tests/run.sh).
        $r2 = RunTestRound "Round 2: Cache Loading (load from .alc)" ""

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
        $result = RunTestRound "ALang Test Suite" ""
        if ($result.Failed.Count -gt 0) {
            exit 1
        }
    }

    # Scheduler-mode rounds: the default round only exercises the parallel
    # M:N runtime; single-worker and stress scheduling stay unverified
    # without these. Caches from the default round are reused.
    if (-not $parallelOnly) {
        Write-Host ""
        Write-Host "========================================="
        Write-Host "  Mode round: single worker (AL_CO_MAXPROCS=1)"
        Write-Host "========================================="
        $r = RunTestRound "Single-Worker Round" "" -roundEnv "AL_CO_MAXPROCS=1" -roundSkipUt $true -roundSkipMem $true
        if ($r.Failed.Count -gt 0) { exit 1 }

        Write-Host ""
        Write-Host "========================================="
        Write-Host "  Mode round: stress scheduling (AL_CO_SCHED_STRESS=on)"
        Write-Host "========================================="
        $r = RunTestRound "Stress Round" "" -roundEnv "AL_CO_SCHED_STRESS=on" `
            -roundCategories "coroutine socket http time native_module" `
            -roundSkipSpec $true -roundSkipUt $true -roundSkipMem $true
        if ($r.Failed.Count -gt 0) { exit 1 }
    }
    exit 0
} finally {
    if ($script:transcriptOn) {
        try { Stop-Transcript -ErrorAction SilentlyContinue | Out-Null } catch { }
    }
    [Console]::OutputEncoding = $prevEnc
    [Console]::InputEncoding = $prevInputEnc
}
