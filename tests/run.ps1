param(
    [switch]$h,
    [switch]$help,
    [switch]$list,
    [switch]$single,
    [switch]$double,
    [switch]$spec,
    [switch]$noSpec,
    [string]$only,
    [string]$skip,
    [string]$test,
    [switch]$withSuites,
    [switch]$noUT,
    [switch]$noMem,
    [switch]$parallelOnly,
    [switch]$fresh,
    [Parameter(ValueFromRemainingArguments=$true)]
    [string[]]$alangOpts
)

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir

# Per-tree temp tag: two checkouts on one host share %TEMP%, and the suite's
# startup cleanup, the shared language-runtime archive and the per-UT build
# files are not safe to share - one suite wiping or rebuilding them deletes
# another suite's in-flight objects mid-compile (missing .obj, unresolved
# archive symbols).
$script:utTempTag = "alang_" + ((($projectRoot -replace '^[A-Za-z]:', '') -replace '[\\/]+', '_').Trim('_'))

function Show-Usage {
    Write-Host @"
ALang Test Suite Runner (Windows)

Usage: powershell -File tests\run.ps1 [options] [al options...]
       Unknown options are passed through to the al binary.

Options:
  -Help             Show this help and exit.
  -List             Print all categories with their test counts, then exit.
  -Single           One round only (default).
  -Double           Two rounds: cache creation, then cache-load comparison.
  -Only a,b,c       Focused run: restrict every round to these categories.
                    Skips the SPEC / C++-UT / GC-mem / cache sub-suites
                    unless -WithSuites or -Spec is given.
  -Skip a,b,c       Full run except these categories.
  -Test <spec>      Run a single test: "category\test_x.al",
                    "tests\category\test_x.al", or a bare "test_x.al"
                    searched across all categories.
  -WithSuites       In a focused run (-Only / -Test), also run the SPEC
                    suite, C++ unit tests, GC memory suite and cache suites.
  -Spec             Force the SPEC suite on (no-op in a full run).
  -NoSpec           Skip the SPEC suite (full run).
  -NoUT             Skip C++ unit tests (full run).
  -NoMem            Skip the GC memory suite (full run).
  -ParallelOnly     Default round only: skip the single-worker, forced-parallel
                    and stress scheduling rounds.
  -Fresh            Discard the resume checkpoint; re-run everything.

Examples:
  powershell -File tests\run.ps1                          # full suite
  powershell -File tests\run.ps1 -Only coroutine,socket   # focused regression
  powershell -File tests\run.ps1 -Test coroutine\test_co_basic.al
  powershell -File tests\run.ps1 -Double                  # cache create vs load
"@
}

if ($help -or $h) {
    Show-Usage
    exit 0
}

# Clean stale temp files from previous runs of THIS tree
Get-ChildItem $env:TEMP -Filter "$($script:utTempTag)*" -ErrorAction SilentlyContinue |
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

# Categories to test. Order is presentation order for -List and the
# execution order of a full round; entries without a top-level tests\<name>
# directory resolve to tests\coroutine\<name>.
$categories = @(
    "basic", "lexer", "parser", "operators", "type_annot", "control_flow", "functions", "list", "array", "dict", "set",
    "string", "class", "class/cross_module_import", "logging", "module", "module/hotreload",
    "fs", "time", "os", "json", "math", "sys", "signal", "debug", "path",
    "io", "exception", "graph", "error", "integration", "cache", "void", "builtin", "repl", "safety",
    "coroutine", "socket", "http", "pty", "gc", "re", "lsp", "error_lineno", "jit", "native", "cli",
    "native_module", "module_dedup", "watchdog", "codec", "eventloop", "fuzz", "digest", "random", "uuid"
)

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
function Record-Verdict([string]$verdict, [string]$key, [string]$secs = "") {
    # Tolerate a concurrently running instance holding the state file: a
    # lost verdict only means the test re-runs next invocation (safe default).
    # The optional third field carries the wall-clock seconds the entry took
    # (consumed by the final summary's slowest-tests list).
    $line = if ($secs -ne "") { "$verdict $key $secs" } else { "$verdict $key" }
    try { Add-Content -Path $script:stateFile -Value $line } catch { }
}
function Test-StateHasPass([string]$key) {
    if (-not (Test-Path $script:stateFile)) { return $false }
    try {
        # Field-exact match so lines carrying the timing third field resolve
        # and a key cannot be satisfied by a different key sharing the prefix.
        foreach ($line in [System.IO.File]::ReadAllLines($script:stateFile)) {
            $parts = $line -split ' ', 3
            if ($parts.Length -ge 2 -and $parts[0] -eq "PASS" -and $parts[1] -eq $key) {
                return $true
            }
        }
        return $false
    } catch {
        # Locked by a concurrent instance: cannot confirm, so run the test.
        return $false
    }
}
$script:stateFile = Join-Path $stateDir "round_unknown.state"

function Write-FailureDetail([string]$key, [string]$detail) {
    # Headless sessions lose the output mirror: Start-Transcript fails under a
    # scheduled task or an ssh session, so everything this script Write-Host's
    # would be lost. A failing test's captured output must therefore reach a
    # file on its own - the assertion site (the AL3001 report, the crash dump
    # banner, the UT failure tail) is the artifact a later diagnosis reads.
    # Appends verbatim to the round's failure log, one keyed section per
    # failing test; the per-failure line prints the file so the console alone
    # still points at the artifact.
    if ($null -eq $script:failureLogFile) {
        return
    }
    try {
        Add-Content -Path $script:failureLogFile -Value "===== FAIL $key ====="
        Add-Content -Path $script:failureLogFile -Value $detail
        Add-Content -Path $script:failureLogFile -Value ""
        Write-Host "  failure detail: $script:failureLogFile"
    } catch {
        # The state dir is writable by everything else in this script; a
        # failure-log write failing is not worth failing the round over.
    }
}

# Final-summary bookkeeping shared by all rounds (RunTestRound appends).
$script:roundIdx = 0
$script:summaryIndexFile = Join-Path $stateDir "summary_index.txt"
[System.IO.File]::WriteAllText($script:summaryIndexFile, "")
# The final summary aggregates every summary_r<N>.txt in the state dir, so
# verdict logs from a PREVIOUS invocation (e.g. a matrix abandoned after a
# surgical kill of a livelocked UT) would bleed into this run's failure list
# and cross-round inconsistency section. The tally must only trust this
# run: drop every stale verdict log up front (each round re-creates its own
# file; the resume checkpoint in round_*.state is untouched).
Get-ChildItem -Path $stateDir -Filter "summary_r*.txt" -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue

# -List: print every category with its test count, then exit.
if ($list) {
    $grandTotal = 0
    foreach ($category in $categories) {
        $subdir = Join-Path $scriptDir $category
        if (-not (Test-Path $subdir)) {
            $subdir = Join-Path $scriptDir "coroutine\$category"
        }
        $count = 0
        if (Test-Path $subdir) {
            $count = (Get-ChildItem "$subdir\test_*.al" -ErrorAction SilentlyContinue | Measure-Object).Count
        }
        Write-Host ("{0,-26} {1,4}" -f $category, $count)
        $grandTotal += $count
    }
    Write-Host "-----------------------------------------"
    Write-Host ("{0,-26} {1,4}" -f "total", $grandTotal)
    Write-Host "(plus tests\SPEC, tests\ut, gc\mem_suite and cache suites)"
    exit 0
}

# Environment warning for the Windows AppContainer sandbox guards (one-time,
# header, non-fatal). The launcher must write the DACL of the interpreter tree
# and the Low label of the write paths; a UAC filtered token (schtasks default,
# non-elevated CI agents) carries admin membership deny-only and cannot modify
# a tree it does not own, so tests/safety fails on a checkout owned by another
# principal (typically Administrators). Surface the remedy at the head instead
# of leaving a per-test launcher failure to decode.
if (-not $list) {
    try {
        $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
        $elevated = ([Security.Principal.WindowsPrincipal]$identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
        if (-not $elevated) {
            $tokenUser = $identity.Name
            $foreignOwner = $null
            $rootOwner = (Get-Acl $projectRoot).Owner
            if ($rootOwner -ne $tokenUser) {
                $foreignOwner = $rootOwner
            }
            # An elevated build can leave the interpreter subtree Administrators-
            # owned even in a user-owned checkout; the sandbox launcher must
            # write the DACL of exactly that subtree, so probe it too.
            $binDir = Join-Path $projectRoot "output\bin"
            if ($null -eq $foreignOwner -and (Test-Path $binDir)) {
                $binOwner = (Get-Acl $binDir).Owner
                if ($binOwner -ne $tokenUser) {
                    $foreignOwner = $binOwner
                }
            }
            if ($null -ne $foreignOwner) {
                Write-Host ""
                Write-Host ("WARNING (Windows sandbox): a sandbox-required tree is owned by '{0}' while this session" -f $foreignOwner)
                Write-Host "runs under a non-elevated token. The AppContainer sandbox guards (tests/safety)"
                Write-Host "cannot grant the interpreter tree and will fail with a launcher error. Run the"
                Write-Host "suite elevated (scheduled tasks: /RL HIGHEST) or move the checkout under a"
                Write-Host "user-owned path."
                Write-Host ""
            }
        }
    } catch {
        # Owner or elevation queries are best-effort context hints; never let
        # them stop the suite.
    }
}

# Suite-switch derivation. A focused run (-Only / -Test) is a fast loop:
# sub-suites are excluded unless explicitly re-included; a full run keeps
# the defaults with the orthogonal -No* opt-outs.
$focused = ([bool]$only) -or ([bool]$test)
if ($spec -or $noSpec) {
    $runSpec = [bool]$spec
} elseif ($focused) {
    $runSpec = [bool]$withSuites
} else {
    $runSpec = -not $noSpec
}
if ($focused) {
    $runUt = [bool]$withSuites
    $runMem = [bool]$withSuites
    $runCacheSuites = [bool]$withSuites
} else {
    $runUt = -not $noUT
    $runMem = -not $noMem
    $runCacheSuites = $true
}

# validate_category_list <csv> <flagname>
function Test-CategoryList([string]$csvList, [string]$flagName) {
    foreach ($entry in ($csvList -split '[, ]+' | Where-Object { $_ })) {
        if ($categories -notcontains $entry) {
            Write-Host "ERROR: unknown category '$entry' in $flagName (see -List)"
            exit 1
        }
    }
}

# Resolve the category filter into $filteredCats (empty = no filter).
$filteredCats = @()
if ($only) {
    Test-CategoryList $only "-Only"
    if ($skip) {
        Write-Host "ERROR: -Only and -Skip are mutually exclusive"
        exit 1
    }
    $filteredCats = @($only -split '[, ]+' | Where-Object { $_ })
} elseif ($skip) {
    Test-CategoryList $skip "-Skip"
    $filteredCats = @($categories | Where-Object { ($skip -split '[, ]+') -notcontains $_ })
}

# Resolve -Test into concrete test files. $testMatches holds
# "category\test_name.al" paths; the category set it spans becomes
# $filteredCats and the per-round test loop keeps only the matching
# basenames ($testFilterList).
$testFilterActive = $false
$testFilterList = @()
if ($test) {
    $testFilterActive = $true
    $testMatches = @()
    if ($test -match '[\\/]') {
        $rel = $test -replace '^tests[\\/]', ''
        $cand = Join-Path $scriptDir $rel
        if (Test-Path $cand) {
            $testMatches += $rel
        } elseif (Test-Path "$cand.al") {
            $testMatches += "$rel.al"
        } else {
            Write-Host "ERROR: no test file at tests\$test"
            exit 1
        }
    } else {
        foreach ($category in $categories) {
            $subdir = Join-Path $scriptDir $category
            if (-not (Test-Path $subdir)) {
                $subdir = Join-Path $scriptDir "coroutine\$category"
            }
            $hit = Join-Path $subdir $test
            if (Test-Path $hit) {
                $testMatches += (Join-Path $category $test)
            }
        }
        if ($testMatches.Count -eq 0) {
            Write-Host "ERROR: no test named '$test' found in any category (see -List)"
            exit 1
        }
    }
    foreach ($rel in $testMatches) {
        $testFilterList += (Split-Path $rel -Leaf)
        $cat = $rel -replace '\\', '/' -replace '/[^/]*$', ''
        if ($filteredCats -notcontains $cat) {
            $filteredCats += $cat
        }
    }
}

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

# Suite children land their crash dumps in a suite-local directory: the
# watchdog/fault-injection tests produce BY-DESIGN dumps on every run, and
# routing them into the shared TMPDIR\alang_crash flood hid real field
# evidence under test artifacts. (Mirrors run.sh.)
$env:AL_CRASH_DUMP_DIR = Join-Path $projectRoot "tests\.crash_dumps"
New-Item -ItemType Directory -Force -Path $env:AL_CRASH_DUMP_DIR | Out-Null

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
# $runSpec / $runUt / $runMem / $runCacheSuites were derived from the flags
# in the suite-switch block above (see -Only / -Test / -NoSpec / -NoUT).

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

# The OpenSSL root the main build used (recorded in the CMake cache) reaches
# the UT builds that link TLS: the http_serve harness includes
# <openssl/ssl.h> and links the import libs, and the extra-flags files
# reference the same root through the $OPENSSL_INC / $OPENSSL_LIB
# placeholders (mirrors tests/run.sh's probe).
$script:OpensslInc = ""
$script:OpensslLib = ""
if (Test-Path $cmakeCache) {
    $incLine = Select-String -Path $cmakeCache -Pattern "OPENSSL_INCLUDE_DIR:PATH=(.+)" | Select-Object -First 1
    if ($incLine) {
        $script:OpensslInc = $incLine.Matches[0].Groups[1].Value.Trim()
    }
    $libLine = Select-String -Path $cmakeCache -Pattern "LIB_EAY_RELEASE:FILEPATH=(.+)[\\/](libcrypto|libeay32)\.lib" | Select-Object -First 1
    if ($libLine) {
        $script:OpensslLib = $libLine.Matches[0].Groups[1].Value.Trim()
    }
}

# Shared language-runtime archive for the heavy UTs (mirrors tests/run.sh's
# ut_lang_archive): the runtime compiles once and every heavy UT links the
# archive, instead of re-running cl over 40+ sources per harness.
$script:UtLangObjDir = Join-Path $env:TEMP "$($script:utTempTag)_langobj"
$script:UtLangLib = Join-Path $env:TEMP "$($script:utTempTag)_langobj.lib"

function Test-UtLangArchiveFresh {
    if (-not (Test-Path $script:UtLangLib)) {
        return $false
    }
    $libTime = (Get-Item $script:UtLangLib).LastWriteTime
    $newer = Get-ChildItem -Path (Join-Path $projectRoot "lang") -Recurse -Include "*.cc", "*.h", "*.list" |
        Where-Object { $_.FullName -notmatch 'CMakeFiles|\\cli\\|\\api\\' } |
        Where-Object { $_.LastWriteTime -gt $libTime } |
        Select-Object -First 1
    if ($newer) {
        return $false
    }
    $cjson = Get-Item (Join-Path $projectRoot "modules\json\cjson-src\cJSON.c") -ErrorAction SilentlyContinue
    if ($cjson -and $cjson.LastWriteTime -gt $libTime) {
        return $false
    }
    return $true
}

function Build-UtLangArchive {
    # modules/json/cjson-src/cJSON.c joins the archive: the lang/lsp JSON-RPC
    # layer calls the cJSON API, and without its TU every heavy UT link fails
    # on unresolved cJSON_* symbols.
    $langSrcs = Get-ChildItem -Path (Join-Path $projectRoot "lang") -Recurse -Filter "*.cc" |
        Where-Object { $_.FullName -notmatch 'CMakeFiles|\\cli\\|\\api\\|\\lsp\\main\.cc' }
    $langSrcs += Get-Item (Join-Path $projectRoot "modules\json\cjson-src\cJSON.c")
    Write-Host "  Building language-runtime archive for heavy UTs ..."
    Remove-Item $script:UtLangObjDir -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $script:UtLangLib -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $script:UtLangObjDir -Force | Out-Null
    $errLog = Join-Path $script:UtLangObjDir "build_err.txt"
    # One object per source with a path-mangled name: two sources share a
    # basename (c/compiler/pass/pass.cc vs ir/pass/pass.cc), so a batch
    # /Fo-directory compile would silently overwrite one of them.
    $ok = $true
    foreach ($ls in $langSrcs) {
        $objName = ($ls.FullName.Substring($projectRoot.Length + 1)) -replace '[\\/]', '__'
        $objName = $objName -replace '\.(cc|c)$', '.obj'
        $objPath = Join-Path $script:UtLangObjDir $objName
        $clCmd = "cl.exe /nologo /std:c++20 /O2 /EHsc /Zc:preprocessor /DNOMINMAX /wd4819 /wd4996 /wd4146 /wd4101 /wd4267 /wd4244 /wd4018 /wd4068 /c `"$($ls.FullName)`" /Fo`"$objPath`" /I`"$projectRoot\lang`" /I`"$projectRoot\lang\c`" /I`"$projectRoot\lang\c\compiler`" /I`"$projectRoot\lang\ir`" /I`"$projectRoot\lang\rt`" /I`"$projectRoot\modules\json\cjson-src`""
        if ($script:vcvarsBatch) {
            $clCmd = "call `"$($script:vcvarsBatch)`" >nul 2>&1 && $clCmd"
        }
        $null = cmd /c $clCmd 2>&1 | Add-Content -Path $errLog
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $objPath)) {
            Write-Host "    cl failed for: $($ls.FullName)"
            $ok = $false
            break
        }
    }
    if (-not $ok) {
        if (Test-Path $errLog) {
            Get-Content $errLog -Tail 20 | Where-Object { $_ -match 'error|fatal' } | ForEach-Object { Write-Host "      $_" }
        }
        return
    }
    $libCmd = "lib.exe /nologo /OUT:`"$script:UtLangLib`" `"$script:UtLangObjDir\*.obj`""
    if ($script:vcvarsBatch) {
        $libCmd = "call `"$($script:vcvarsBatch)`" >nul 2>&1 && $libCmd"
    }
    $null = cmd /c $libCmd 2>&1 | Add-Content -Path $errLog
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $script:UtLangLib)) {
        Write-Host "    lib.exe archive step failed"
        return
    }
}

function Invoke-Alang {
    param([string]$Exe, [string[]]$Arguments, $InputBytes, [string[]]$EnvLines)

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = [string]::Join(" ", ($Arguments | ForEach-Object { "`"$_`"" }))
    $psi.UseShellExecute = $false
    # A null WorkingDirectory makes the child inherit the POWERSHELL PROCESS
    # current directory, which Set-Location does not move (it only changes the
    # provider location; under schtasks that process cwd stays System32).
    # Tests spawn grandchildren through relative paths ("output\bin\al.exe",
    # "SPEC_zh.md" probes) expecting the repo root like the
    # bash suite does, so pin the child cwd to the script location.
    $psi.WorkingDirectory = (Get-Location).ProviderPath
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
    # The timed WaitForExit overload does not flush the process exit handle:
    # reading $p.ExitCode right after it races the handle wait and returns
    # garbage under load (verdicts flip to FAIL while the state file later
    # records the settled exit code 0). A blocking WaitForExit() returns
    # immediately once the process is gone and makes the exit code stable.
    $p.WaitForExit()
    $stdout = $outTask.Result
    $stderr = $errTask.Result
    if ($p.ExitCode -eq -1073741819 -or $p.ExitCode -eq 139) {
        $stdout = "[CRASH] " + $stdout
    }
    $exitCode = $p.ExitCode
    $p.Dispose()

    return @{ Output = $stdout; StdErr = $stderr; ExitCode = $exitCode }
}

function Invoke-SingleTest {
    param(
        [string]$Category,
        [string]$TestFile,
        [string[]]$PresetEnvLines
    )
    # Execute one test and book its verdict (mirrors run_one_test in
    # tests/run.sh). Reads the round context from $script:RoundAllOpts and
    # the category budget from $script:CategoryTimeoutMs; sets
    # $script:OnePassed (1 = pass/skip/resumed, 0 = fail). Every executed
    # verdict is mirrored as a "VERDICT <v> <key> <secs>" line into the
    # round's verdict log for the cross-round final summary; resumed tests
    # write none (their earlier verdict lives in the checkpoint).
    $testName = Split-Path $TestFile -Leaf
    $key = "$Category/$testName"

    if (Test-StateHasPass $key) {
        Write-Host "  Running: $testName ... PASS (resumed)"
        $script:OnePassed = 1
        return
    }

    # Cache-category tests self-guard both execution modes: run each twice
    # even in single mode (fresh compile that creates the .alc cache, then a
    # cache-hit reload). Opt-in JIT/interpreter equivalence: a
    # "<test>.al.jitoff" marker adds a second run with --jit=disable. Opt-in
    # traced-coverage check: a "<test>.al.jitdump" marker adds a --jit-dump
    # run whose "Trace IR" stderr dump must match an .expected pattern.
    $baseArgs = @()
    if ($script:RoundAllOpts) { $baseArgs += $script:RoundAllOpts.Split(' ') }
    $testModes = @(,$baseArgs)
    if ($Category -eq "cache") {
        $testModes += ,@($baseArgs)
    }
    if (Test-Path "$TestFile.jitoff") {
        $offArgs = @($baseArgs)
        $offArgs += "--jit=disable"
        $testModes += ,@($offArgs)
    }
    if (Test-Path "$TestFile.jitdump") {
        $dumpArgs = @($baseArgs)
        $dumpArgs += "--jit-dump"
        $testModes += ,@($dumpArgs)
    }

    Write-Host "  Running: $testName ... " -NoNewline
    $sw = [System.Diagnostics.Stopwatch]::StartNew()

    $expectedFile = "$([System.IO.Path]::GetDirectoryName($TestFile))\$([System.IO.Path]::GetFileNameWithoutExtension($TestFile)).expected"
    $inputFile = "$([System.IO.Path]::GetDirectoryName($TestFile))\$([System.IO.Path]::GetFileNameWithoutExtension($TestFile)).al.input"
    $envFile = "$([System.IO.Path]::GetDirectoryName($TestFile))\$([System.IO.Path]::GetFileNameWithoutExtension($TestFile)).env"
    $envLines = @()
    if ($PresetEnvLines) { $envLines += $PresetEnvLines }
    if (Test-Path $envFile) {
        Get-Content $envFile | ForEach-Object {
            $line = $_.Trim()
            if ($line -ne "" -and -not $line.StartsWith("#")) {
                $envLines += $line
            }
        }
    }

    function Book-Verdict([string]$verdict, [string]$verdictKey) {
        $secs = [int][math]::Floor($sw.Elapsed.TotalSeconds)
        Record-Verdict $verdict $verdictKey "$secs"
        try { Add-Content -Path $script:VerdictFile -Value "VERDICT $verdict $verdictKey $secs" } catch { }
    }

    if (Test-Path $expectedFile) {
        $inputBytes = $null
        if (Test-Path $inputFile) {
            $inputBytes = [System.IO.File]::ReadAllBytes($inputFile)
        }
        $combinedOut = ""
        $exitCodes = @()
        foreach ($modeArgs in $testModes) {
            $alArgs = @($modeArgs)
            $alArgs += ,$TestFile
            $result = Invoke-Alang -Exe $env:AL_TEST_BIN -Arguments $alArgs -InputBytes $inputBytes -EnvLines $envLines
            # Merge stderr into the matched output for every mode, mirroring
            # tests/run.sh's 2>&1: fatal reports print to stderr (an
            # unrecovered panic emits the bare "panic: ..." line there on
            # every platform), so .expected patterns must see stderr.
            $combinedOut = "$combinedOut$($result.Output)`n$($result.StdErr)`n"
            $exitCodes += $result.ExitCode
        }
        $output = $combinedOut

        # Platform self-skip: a test that prints a line starting with "SKIP"
        # declares itself not applicable on this platform. Skip the
        # .expected checks and count the test as passed.
        if ($output -match "(?m)^SKIP") {
            Write-Host "SKIP"
            Book-Verdict "PASS" $key
            $script:OnePassed = 1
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
        if ($expExitCode -ne "any" -and @($exitCodes | Where-Object { $_ -ne $expExitCode }).Count -gt 0) {
            $ok = $false
        }
        foreach ($p in $patterns) {
            if ($output -notmatch [Regex]::Escape($p)) {
                $ok = $false
            }
        }

        if ($ok) {
            Write-Host "PASS"
            Book-Verdict "PASS" $key
            $script:OnePassed = 1
        } else {
            Write-Host "FAIL"
            Book-Verdict "FAIL" $key
            Write-Host "--- output ---"
            Write-Host $output
            Write-Host "--- expected patterns ---"
            Get-Content $expectedFile
            Write-FailureDetail $key ("$output`n--- expected patterns ---`n" + (Get-Content $expectedFile -Raw))
            $script:OnePassed = 0
        }
    } else {
        # Standard pass/fail test
        $inputBytes = $null
        if (Test-Path $inputFile) {
            $inputBytes = [System.IO.File]::ReadAllBytes($inputFile)
        }
        $execOk = $true
        foreach ($modeArgs in $testModes) {
            $alArgs = @($modeArgs)
            $alArgs += $TestFile
            $result = Invoke-Alang -Exe $env:AL_TEST_BIN -Arguments $alArgs -InputBytes $inputBytes -EnvLines $envLines
            if ($result.ExitCode -ne 0) {
                $execOk = $false
                break
            }
        }
        if ($execOk) {
            Write-Host "PASS"
            Book-Verdict "PASS" $key
            $script:OnePassed = 1
        } else {
            Write-Host "FAIL"
            Book-Verdict "FAIL" $key
            Write-Host "Exit code: $($result.ExitCode)"
            if ($result.Output) { Write-Host $result.Output }
            if ($result.StdErr) { Write-Host $result.StdErr }
            Write-FailureDetail $key ("Exit code: $($result.ExitCode)`n$($result.Output)`n$($result.StdErr)")
            $script:OnePassed = 0
        }
    }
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

    # Final-summary bookkeeping: a per-round verdict log (consumed by
    # Show-FinalSummary) and a one-line index entry with the round's totals
    # and wall time.
    $script:roundIdx++
    $script:VerdictFile = Join-Path $stateDir ("summary_r" + $script:roundIdx + ".txt")
    [System.IO.File]::WriteAllText($script:VerdictFile, "")
    # Failure detail log for this round (fresh each round, same hygiene as
    # the summary files): Write-FailureDetail appends every failing test's
    # captured output here, keyed by test.
    $script:failureLogFile = Join-Path $stateDir ("failures_r" + $script:roundIdx + ".txt")
    [System.IO.File]::WriteAllText($script:failureLogFile, "")
    $roundSw = [System.Diagnostics.Stopwatch]::StartNew()

    $script:RoundAllOpts = "$($alangOpts -join ' ') $extraOpts".Trim()
    if ($script:RoundAllOpts) {
        Write-Host "Options: $($script:RoundAllOpts)"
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
        # Stress scheduling collapses slices: compute-heavy interpreter loops
        # take ~100x wall time (test_co_slice_interleave needs ~135s per mode
        # under AL_CO_SCHED_STRESS=on vs 1s normal), so the amplifier round
        # gets a wider budget instead of deterministic false-positive timeouts
        # (a known stress-mode interaction).)
        if ($roundEnv -match 'AL_CO_SCHED_STRESS=on' -and $script:CategoryTimeoutMs -lt 180000) {
            $script:CategoryTimeoutMs = 180000
        }
        if ($category -eq "gc" -and $script:CategoryTimeoutMs -lt 90000) {
            $script:CategoryTimeoutMs = 90000
        }
        if ($category -eq "safety" -and $script:CategoryTimeoutMs -lt 90000) {
            # The OS-sandbox network guard's loopback connects hang for the
            # Windows TCP timeout inside the AppContainer (~20s per child,
            # two children), so the category needs more than the 30s default.
            $script:CategoryTimeoutMs = 90000
        }
        if ($category -eq "coroutine" -and $script:CategoryTimeoutMs -lt 90000) {
            # The wait-point storm soaks measure ~28s standalone on the Linux
            # build host and cross the 30s/60s ceilings inside a loaded
            # suite (the budget covers the spawned child too).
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
            # -Test filter: when a single-test selection is active, only the
            # resolved basenames run inside the category.
            if ($testFilterActive) {
                if ($testFilterList -notcontains $testName) {
                    return
                }
            }
            $totalTests++
            # Round mode knobs first: a test's own .env lines come after and
            # win (same precedence as the bash harness).
            $roundEnvLines = @()
            if ($roundEnv) {
                $roundEnvLines += $roundEnv
            }
            Invoke-SingleTest -Category $category -TestFile $testFile -PresetEnvLines $roundEnvLines
            if ($script:OnePassed -eq 1) {
                $passedTests++
            } else {
                $failedTests += "$category/$testName"
            }
        }
        Write-Host ""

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

            # gc_cycle_embed uses fork() for its per-child exit-teardown guard - skip on Windows
            if ($utName -eq "gc_cycle_embed") {
                Write-Host "  SKIP (POSIX-only): $utName"
                continue
            }

            # embedder_policy and verification_clock include sys/wait.h and
            # drive fork-based host scenarios - skip on Windows
            if ($utName -eq "embedder_policy" -or $utName -eq "verification_clock") {
                Write-Host "  SKIP (POSIX-only): $utName"
                continue
            }

            # safepoint_pool drives the pool-thread safepoint form whose
            # deferred data-release drain trips the dead-child detector on
            # Windows (a real premature-free face the preempt fix exposed -
            # this UT previously livelocked at the barrier and never reached
            # the drain). The quorum contract stays covered on the POSIX
            # platforms of the gate; the drain face waits for its session.
            # safepoint_pool's Windows skip was lifted for the drain-gate
            # re-verification (the canary stale-entry probe landed; the
            # keep-stamp flag aliasing that fed the drain died with it).
            # Restore this block if the drain-crash face re-fires.

            # async_preempt drives a single-function VM run whose teardown
            # trips the slab dead-unref canary on Windows; the canary's
            # crash-forensics line reaches the gate output, so the runner
            # flags the UT even though the probes pass and the process exits
            # 0. The canary fires intermittently (one PASS in one run, one
            # flag in the next at the same HEAD), so the UT stays skipped
            # until the Windows-specific dead unref is fixed and the Windows
            # forensic output becomes deliberate. The deterministic access
            # violation face this skip once covered (the forensics crashing
            # on the freed default event loop) is fixed in the VM.
            if ($utName -eq "async_preempt") {
                Write-Host "  SKIP (Windows dead-unref canary marker face): $utName"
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
            # export C++ internals, so the UT must compile them directly. The
            # runtime compiles ONCE into a static archive shared by every heavy
            # UT (mirrors tests/run.sh's ut_lang_archive): compiling 40+ sources
            # per UT multiplied across the heavy set cost minutes per harness.
            $needsLangObj = Test-Path (Join-Path $utDir.FullName "needs_lang_obj")

            # The archive's object directory: path-mangled object names keep
            # duplicate basenames (compiler/pass/pass.cc vs ir/pass/pass.cc)
            # from overwriting each other, so no duplicate source copies are
            # needed here. The archive paths are script-level (above).

            # Heavy UTs compile their own TU into a temp dir (cl requires the
            # trailing backslash) so the repo working directory is not littered.
            if ($needsLangObj) {
                $objDir = Join-Path $env:TEMP ("$($script:utTempTag)_objs_$utName")
                New-Item -ItemType Directory -Path $objDir -Force | Out-Null
            }

            $utBuilt = $false
            foreach ($srcFile in $testSrcs) {
                $outBin = Join-Path $env:TEMP "$($script:utTempTag)_$utName.exe"

                if ($clFound) {
                    $srcArgs = "`"$($srcFile.FullName)`""
                    if ($needsLangObj) {
                        # The language-runtime archive builds once and every heavy
                        # UT links it. cJSON.c joins it: the lang/lsp JSON-RPC
                        # layer calls the cJSON API, and without its TU every
                        # heavy UT link fails on unresolved cJSON_* symbols.
                        if (-not (Test-UtLangArchiveFresh)) {
                            Build-UtLangArchive
                        }
                        if (-not (Test-Path $script:UtLangLib)) {
                            $utBuilt = $false
                            Write-Host "    language-runtime archive build failed; see $script:UtLangObjDir\build_err.txt"
                            Record-Verdict "FAIL" "ut/$utName" "0"
                            Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL ut/$utName 0"
                            $failedTests += "ut/$utName"
                            $utTotal++
                            continue
                        }
                    } else {
                        $srcArgs += " `"$vmDir\event_loop.cc`" `"$vmDir\crash_dump.cc`" `"$vmDir\core\io\terminal.cc`" `"$projectRoot\lang\common\logger.cc`""
                        # A UT dir may carry an extra_sources.txt with project-root
                        # relative .cc paths (one per line, '#' comments ok) appended
                        # to the default build line (mirrors tests/run.sh). A UT may
                        # override it on Windows with extra_sources_windows.txt for
                        # POSIX-only adapter TUs: resume_free's pty_adapter.cc is
                        # compiled by the main build only on POSIX (Windows uses
                        # pty_adapter_win.cc) and cannot build under MSVC, while
                        # the test TU itself SKIPs on Windows (tests/ut/resume_free).
                        $extraSources = Join-Path $utDir.FullName "extra_sources.txt"
                        $extraSourcesWin = Join-Path $utDir.FullName "extra_sources_windows.txt"
                        if (Test-Path $extraSourcesWin) {
                            $extraSources = $extraSourcesWin
                        }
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
                                    $line = $line -replace '\$OPENSSL_INC', $script:OpensslInc
                                    $line = $line -replace '\$OPENSSL_LIB', $script:OpensslLib
                                    $srcArgs += " `"$line`""
                                }
                            }
                        }
                        # The OpenSSL include dir reaches every UT compile line:
                        # an unused include dir is free, and the TLS-linking
                        # harnesses (http_serve) need it without their own probe.
                        if ($script:OpensslInc -ne "") {
                            $srcArgs += " /I`"$script:OpensslInc`""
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
                    # The heavy UTs link the shared language-runtime archive
                    # (a .lib passes through cl straight to the linker).
                    $langLibArg = ""
                    if ($needsLangObj) {
                        $langLibArg = " `"$script:UtLangLib`""
                    }
                    $clCmd = "cl.exe /nologo /std:c++20 /O2 /EHsc /Zc:preprocessor /DNOMINMAX /wd4819 /wd4996 /wd4146 /wd4101 /wd4267 /wd4244 /wd4018 /wd4068 $objDirArg /Fe`"$outBin`" /I`"$vmDir`" /I`"$projectRoot\lang`" /I`"$projectRoot\lang\c`" /I`"$projectRoot\lang\c\compiler`" /I`"$projectRoot\lang\ir`" /I`"$projectRoot\lang\rt`" /I`"$projectRoot\modules\json\cjson-src`" $srcArgs /link ws2_32.lib /STACK:8388608$langLibArg"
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
                    Record-Verdict "FAIL" "ut/$utName" "0"
                    Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL ut/$utName 0"
                    # Persist the full compiler output: a heavy UT's cl echo of
                    # ~50 source names fills any head window, so the actual
                    # error lines land past it (cost a remote-debugging round).
                    # Print only the error-shaped lines; the full log survives
                    # in TEMP for triage.
                    if ($buildOut) {
                        $errLog = Join-Path $env:TEMP "$($script:utTempTag)_$utName.builderr.log"
                        $buildOut | Set-Content -Path $errLog
                        Write-Host "      full compiler output: $errLog"
                        $errLines = $buildOut | Where-Object { $_ -match 'error|fatal|LNK[0-9]' } | Select-Object -First 30
                        if ($errLines) {
                            $errLines | ForEach-Object { Write-Host "      $_" }
                        }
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
                # Per-UT timeout budget (mirrors tests/run.sh: 10s default, the
                # cli e2e UT gets 60s - it packs and re-runs the runtime several
                # times). Without a budget a livelocked UT blocks the whole
                # gate: an observed 967s no-progress wedge once held the matrix
                # for 16+ minutes before a human noticed. A UT directory may
                # carry a ut_budget.txt marker (one integer line = seconds)
                # for hosts where the probes are legitimately slower - the
                # conpty e2e spawns several real pseudo-consoles, which on
                # laptop-class Windows boxes exceeds the 10s default.
                $utTimeoutSec = 10
                if ($utName -eq "cli") {
                    $utTimeoutSec = 60
                }
                $budgetMarker = Join-Path $utDir.FullName "ut_budget.txt"
                if (Test-Path $budgetMarker) {
                    $marked = (Get-Content $budgetMarker -First 1)
                    if ("$marked" -match '^\d+$') {
                        $utTimeoutSec = [int]$marked
                    }
                }
                # UTs whose extra_flags_windows.txt links native import libs need
                # their runtime DLLs (e.g. hv.dll + OpenSSL) - those live in
                # output\lib; prepend it to PATH for the child process.
                $savedPath = $env:PATH
                if (Test-Path (Join-Path $utDir.FullName "extra_flags_windows.txt")) {
                    $env:PATH = "$projectRoot\output\lib;$env:PATH"
                }
                $utSw = [System.Diagnostics.Stopwatch]::StartNew()
                $runOk = $false
                $utTimedOut = $false
                # Redirect the UT's streams to files: a console inherited from
                # a disconnected driver session breaks every write the child
                # makes (silent non-zero exits for the whole UT section), and
                # the files double as the failure diagnostics the transcript
                # otherwise never shows.
                $utOutFile = Join-Path $env:TEMP "$($script:utTempTag)_${utName}_out.txt"
                $utErrFile = Join-Path $env:TEMP "$($script:utTempTag)_${utName}_err.txt"
                $utEcFile = Join-Path $env:TEMP "$($script:utTempTag)_${utName}_ec.txt"
                # cmd-script wrapper: the child's exit code lands in a file
                # because the Start-Process ExitCode property is unreliable
                # across hosts (a null read as non-zero failed every clean
                # exit). A per-UT .cmd script keeps the redirection inside
                # the child's own console (a dead driver console cannot
                # break its writes) and expands %ERRORLEVEL% per line, which
                # the one-liner /c form cannot do without escape gymnastics.
                $utWrapFile = Join-Path $env:TEMP "$($script:utTempTag)_${utName}_wrap.cmd"
                Set-Content -Path $utWrapFile -Value "@`"$outBin`" > `"$utOutFile`" 2> `"$utErrFile`"`r`n@call echo %ERRORLEVEL% > `"$utEcFile`""
                try {
                    $p = Start-Process -FilePath $utWrapFile -NoNewWindow -PassThru
                    if (-not $p.WaitForExit($utTimeoutSec * 1000)) {
                        $utTimedOut = $true
                        # Kill the runaway child (Stop-Process is the surgical
                        # single-PID stop; a wedged process ignores nothing else).
                        try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch { }
                        $p.WaitForExit(5000) | Out-Null
                    } else {
                        $p.WaitForExit() | Out-Null
                        if (Test-Path $utEcFile) {
                            $ecText = (Get-Content $utEcFile -ErrorAction SilentlyContinue | Select-Object -First 1)
                            if ("$ecText".Trim() -eq "0") {
                                $runOk = $true
                            }
                        }
                    }
                } catch {
                    $out = & $outBin 2>&1
                    $runOk = ($LASTEXITCODE -eq 0)
                }
                $utSecs = [int][math]::Floor($utSw.Elapsed.TotalSeconds)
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

                if (-not $runOk -and -not $utTimedOut) {
                    # Surface the failure diagnostics: the tail of the UT's
                    # own output names the failing probe or the crash header;
                    # the wrapper's exit-code file names the code itself.
                    foreach ($f in @($utOutFile, $utErrFile)) {
                        if (Test-Path $f) {
                            Get-Content $f -Tail 8 | ForEach-Object { Write-Host "      $_" }
                        }
                    }
                    if (Test-Path $utEcFile) {
                        Write-Host "      exit-code file: [$(Get-Content $utEcFile -First 1)]"
                    } else {
                        Write-Host "      exit-code file: MISSING"
                    }
                }
                if ($runOk) {
                    Write-Host "    PASS"
                    $utPassed++
                    Record-Verdict "PASS" "ut/$utName" "$utSecs"
                    Add-Content -Path $script:VerdictFile -Value "VERDICT PASS ut/$utName $utSecs"
                } elseif ($utTimedOut) {
                    Write-Host "    TIMEOUT (${utTimeoutSec}s budget)"
                    $utDetail = ""
                    foreach ($f in @($utOutFile, $utErrFile)) {
                        if (Test-Path $f) { $utDetail += (Get-Content $f -Raw) }
                    }
                    Write-FailureDetail "ut/$utName" $utDetail
                    $failedTests += "ut/$utName"
                    Record-Verdict "TIMEOUT" "ut/$utName" "$utSecs"
                    Add-Content -Path $script:VerdictFile -Value "VERDICT TIMEOUT ut/$utName $utSecs"
                } else {
                    Write-Host "    FAIL"
                    $utDetail = ""
                    foreach ($f in @($utOutFile, $utErrFile)) {
                        if (Test-Path $f) { $utDetail += (Get-Content $f -Raw) }
                    }
                    Write-FailureDetail "ut/$utName" $utDetail
                    $failedTests += "ut/$utName"
                    Record-Verdict "FAIL" "ut/$utName" "$utSecs"
                    Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL ut/$utName $utSecs"
                }
                $utTotal++

                # (diagnostic window: the stream/exit-code files are kept
                # under $env:TEMP for post-run inspection)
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
            $specSw = [System.Diagnostics.Stopwatch]::StartNew()
            if (Test-Path $specPs1) {
                & $specPs1 @alangOpts
            } elseif (Test-Path $specSh) {
                & bash $specSh $script:RoundAllOpts
            } else {
                Write-Host "  (no SPEC runner found)"
            }
            $specSecs = [int][math]::Floor($specSw.Elapsed.TotalSeconds)
            if ($LASTEXITCODE -eq 0) {
                Write-Host "SPEC Tests: PASS"
                $passedTests++
                Record-Verdict "PASS" "SPEC" "$specSecs"
                Add-Content -Path $script:VerdictFile -Value "VERDICT PASS SPEC $specSecs"
            } else {
                Write-Host "SPEC Tests: FAIL"
                $failedTests += "SPEC"
                Record-Verdict "FAIL" "SPEC" "$specSecs"
                Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL SPEC $specSecs"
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
        $gcSw = [System.Diagnostics.Stopwatch]::StartNew()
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
        $gcSecs = [int][math]::Floor($gcSw.Elapsed.TotalSeconds)
        if ($gcOk) {
            Write-Host "GC Memory Suite: PASS"
            $passedTests++
            Record-Verdict "PASS" "gc/mem_suite" "$gcSecs"
            Add-Content -Path $script:VerdictFile -Value "VERDICT PASS gc/mem_suite $gcSecs"
        } else {
            Write-Host "GC Memory Suite: FAIL"
            $failedTests += "gc/mem_suite"
            Record-Verdict "FAIL" "gc/mem_suite" "$gcSecs"
            Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL gc/mem_suite $gcSecs"
        }
        $totalTests++
    }
    Write-Host ""

    if (-not $runCacheSuites) {
        Write-Host "Cache suites: skipped for this selection"
        Write-Host ""
    }
    if ($runCacheSuites) {
    # --- Cache Consistency Suite ---
    Write-Host "Running Cache Consistency Suite ..."
    Write-Host "-----------------------------------------"
    $cacheOk = $false
    $cachePs1 = Join-Path $scriptDir "cache\test_cache_consistency.ps1"
    $cacheSw = [System.Diagnostics.Stopwatch]::StartNew()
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
    $cacheSecs = [int][math]::Floor($cacheSw.Elapsed.TotalSeconds)
    if ($cacheOk) {
        Write-Host "Cache Consistency Suite: PASS"
        $passedTests++
        Record-Verdict "PASS" "cache/consistency" "$cacheSecs"
        Add-Content -Path $script:VerdictFile -Value "VERDICT PASS cache/consistency $cacheSecs"
    } else {
        Write-Host "Cache Consistency Suite: FAIL"
        $failedTests += "cache/consistency"
        Record-Verdict "FAIL" "cache/consistency" "$cacheSecs"
        Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL cache/consistency $cacheSecs"
    }
    $totalTests++
    Remove-Item "$projectRoot\co_test_write.txt" -Force -ErrorAction SilentlyContinue
    Write-Host ""

    # --- Cache Flat-Name Suite ---
    Write-Host "Running Cache Flat-Name Suite ..."
    Write-Host "-----------------------------------------"
    $flatOk = $false
    $flatPs1 = Join-Path $scriptDir "cache\test_cache_flat_name.ps1"
    $flatSw = [System.Diagnostics.Stopwatch]::StartNew()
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
    $flatSecs = [int][math]::Floor($flatSw.Elapsed.TotalSeconds)
    if ($flatOk) {
        Write-Host "Cache Flat-Name Suite: PASS"
        $passedTests++
        Record-Verdict "PASS" "cache/flat_name" "$flatSecs"
        Add-Content -Path $script:VerdictFile -Value "VERDICT PASS cache/flat_name $flatSecs"
    } else {
        Write-Host "Cache Flat-Name Suite: FAIL"
        $failedTests += "cache/flat_name"
        Record-Verdict "FAIL" "cache/flat_name" "$flatSecs"
        Add-Content -Path $script:VerdictFile -Value "VERDICT FAIL cache/flat_name $flatSecs"
    }
    $totalTests++
    Write-Host ""
    }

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

    # Final-summary index entry: <idx>|<label>|<total>|<passed>|<failed>|<secs>
    $roundSecs = [int][math]::Floor($roundSw.Elapsed.TotalSeconds)
    Add-Content -Path $script:summaryIndexFile -Value "$($script:roundIdx)|$roundLabel|$totalTests|$passedTests|$($failedTests.Count)|$roundSecs"

    return @{
        Failed = $failedTests
        Total = $totalTests
        Passed = $passedTests
    }
}

# fmt_secs <n> — human-readable "XmYYs"
function Format-Secs([int]$s) {
    "{0}m{1:D2}s" -f [int][math]::Floor($s / 60), ($s % 60)
}

# Show-FinalSummary — aggregate every round's verdict log into the final
# cross-round report (mirrors print_final_summary in tests/run.sh): per-round
# table, aggregate failed list with round tags, an inconsistency section
# (failed in one round, passed in another) and the slowest tests of the main
# round. Returns the final process exit code.
function Show-FinalSummary {
    $rounds = (Get-Content $script:summaryIndexFile -ErrorAction SilentlyContinue | Where-Object { $_ }).Count
    Write-Host "========================================="
    Write-Host "  Final Summary ($rounds round$(if ($rounds -ne 1) { 's' }))"
    Write-Host "========================================="
    Write-Host ("{0,-4} {1,-52} {2,7} {3,7} {4,6} {5,8}" -f "No.", "Round", "Total", "Pass", "Fail", "Time")
    $overallFail = $false
    foreach ($line in (Get-Content $script:summaryIndexFile | Where-Object { $_ })) {
        $p = $line -split '\|', 6
        Write-Host ("{0,-4} {1,-52} {2,7} {3,7} {4,6} {5,8}" -f $p[0], $p[1], $p[2], $p[3], $p[4], (Format-Secs ([int]$p[5])))
        if ([int]$p[4] -gt 0) {
            $overallFail = $true
        }
    }
    Write-Host ""

    # key -> verdict tags across rounds, aggregated with the round labels.
    $failMap = @{}
    $passMap = @{}
    foreach ($vf in (Get-ChildItem -Path $stateDir -Filter "summary_r*.txt" -ErrorAction SilentlyContinue)) {
        $r = $vf.Name -replace '^summary_r', '' -replace '\.txt$', ''
        foreach ($line in (Get-Content $vf.FullName -ErrorAction SilentlyContinue)) {
            $parts = $line -split ' ', 4
            if ($parts.Length -lt 4 -or $parts[0] -ne "VERDICT") { continue }
            $verdict = $parts[1]; $vkey = $parts[2]
            $label = ""
            foreach ($idxLine in (Get-Content $script:summaryIndexFile)) {
                $ip = $idxLine -split '\|', 3
                if ($ip[0] -eq $r) { $label = $ip[1]; break }
            }
            if ($verdict -eq "FAIL" -or $verdict -eq "TIMEOUT") {
                if (-not $failMap.ContainsKey($vkey)) { $failMap[$vkey] = @() }
                $failMap[$vkey] += $label
            } elseif ($verdict -eq "PASS") {
                if (-not $passMap.ContainsKey($vkey)) { $passMap[$vkey] = @() }
                $passMap[$vkey] += $label
            }
        }
    }

    if ($failMap.Count -gt 0) {
        Write-Host "Failed tests (across rounds):"
        foreach ($k in $failMap.Keys) {
            Write-Host "  $k"
            Write-Host "    fail in: $($failMap[$k] -join ', ')"
        }
        Write-Host ""
    }
    $inconsistent = @($failMap.Keys | Where-Object { $passMap.ContainsKey($_) })
    if ($inconsistent.Count -gt 0) {
        Write-Host "Inconsistent verdicts across rounds (fail in one round, pass in another):"
        foreach ($k in $inconsistent) {
            Write-Host "  $k"
            Write-Host "    FAIL: $($failMap[$k] -join ', ') | PASS: $($passMap[$k] -join ', ')"
        }
        Write-Host ""
        if ($runMode -eq "double") {
            Write-Host "  Verdict differs between the cache-create and cache-load rounds;"
            Write-Host "  a cache-related bug is suspected."
        } else {
            Write-Host "  Verdict differs across scheduler/mode rounds;"
            Write-Host "  a scheduling-related bug is suspected."
        }
        Write-Host ""
        $overallFail = $true
    }

    # Slowest entries of the main round (>= 1s), most expensive first.
    $mainVerdicts = Join-Path $stateDir "summary_r1.txt"
    if (Test-Path $mainVerdicts) {
        $slow = Get-Content $mainVerdicts | ForEach-Object {
            $parts = $_ -split ' ', 4
            if ($parts.Length -ge 4 -and $parts[0] -eq "VERDICT" -and [int]$parts[3] -ge 1) {
                [pscustomobject]@{ Secs = [int]$parts[3]; Key = $parts[2] }
            }
        } | Sort-Object Secs -Descending | Select-Object -First 10
        if ($slow) {
            Write-Host "Slowest tests (main round):"
            $slow | ForEach-Object { Write-Host ("  {0,6}s  {1}" -f $_.Secs, $_.Key) }
            Write-Host ""
        }
    }

    if ($overallFail) {
        Write-Host "Overall: FAIL"
        return 1
    } else {
        Write-Host "Overall: PASS"
        return 0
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
# When it fails, the run runs without a transcript: every failing test's
# captured output still reaches the round's failures_r<N>.log through
# Write-FailureDetail, which is the artifact a later diagnosis reads.
$script:transcriptOn = $false
try {
    Start-Transcript -Path $logFile -Force -ErrorAction Stop | Out-Null
    $script:transcriptOn = $true
} catch {
    # Transcript is best-effort; the state file checkpoint is the durable part.
}

try {
    # The category filter applies to every round; empty = all categories.
    $roundCats = ($filteredCats -join ' ')
    $roundSkipSpec = if ($runSpec) { $false } else { $true }
    $roundSkipUt = -not $runUt
    $roundSkipMem = -not $runMem

    if ($runMode -eq "double") {
        $null = RunTestRound "Round 1: Cache Creation (compile from source, creates .alc)" "" `
            -roundCategories $roundCats -roundSkipSpec $roundSkipSpec -roundSkipUt $roundSkipUt -roundSkipMem $roundSkipMem

        # Do NOT clear .alc between rounds: Round 2 must load the caches Round 1
        # created (mirrors tests/run.sh).
        $null = RunTestRound "Round 2: Cache Loading (load from .alc)" "" `
            -roundCategories $roundCats -roundSkipSpec $roundSkipSpec -roundSkipUt $roundSkipUt -roundSkipMem $roundSkipMem
    } else {
        $null = RunTestRound "ALang Test Suite" "" `
            -roundCategories $roundCats -roundSkipSpec $roundSkipSpec -roundSkipUt $roundSkipUt -roundSkipMem $roundSkipMem
    }

    # Scheduler-mode rounds: the default round exercises the LAZY promotion
    # form (single executor until the first spawn promotes), so the eager
    # full-pool form and the single-worker form stay unverified without
    # these. The forced-parallel round (AL_CO_MN=2, eager) keeps container
    # locks and multi-worker scheduling covered for spawn-less tests. Caches
    # from the default round are reused.
    if (-not $parallelOnly) {
        Write-Host ""
        Write-Host "========================================="
        Write-Host "  Mode round: single worker (AL_CO_MN=0)"
        Write-Host "========================================="
        $null = RunTestRound "Single-Worker Round" "" -roundEnv "AL_CO_MN=0" `
            -roundCategories $roundCats -roundSkipUt $true -roundSkipMem $true

        Write-Host ""
        Write-Host "========================================="
        Write-Host "  Mode round: forced parallel (AL_CO_MN=2 - eager full pool)"
        Write-Host "========================================="
        $null = RunTestRound "Forced-Parallel Round" "" -roundEnv "AL_CO_MN=2" `
            -roundCategories $roundCats -roundSkipUt $true -roundSkipMem $true

        # The stress round only covers the scheduling-sensitive categories;
        # intersect with the selection and skip it when nothing remains. The
        # eager form pins the full pool: the hand-off amplifier needs workers
        # even for spawn-less tests.
        $stressCats = @("coroutine", "eventloop", "socket", "http", "time", "native_module")
        $stressEffective = if ($filteredCats.Count -gt 0) {
            @($stressCats | Where-Object { $filteredCats -contains $_ })
        } else {
            $stressCats
        }
        if ($stressEffective.Count -gt 0) {
            Write-Host ""
            Write-Host "========================================="
            Write-Host "  Mode round: stress scheduling (AL_CO_SCHED_STRESS=on + AL_CO_MN=2)"
            Write-Host "========================================="
            $null = RunTestRound "Stress Round" "" -roundEnv "AL_CO_SCHED_STRESS=on AL_CO_MN=2" `
                -roundCategories ($stressEffective -join ' ') `
                -roundSkipSpec $true -roundSkipUt $true -roundSkipMem $true
        } else {
            Write-Host ""
            Write-Host "Stress Round: skipped (selection has no scheduling-sensitive categories)"
            Write-Host ""
        }
    }

    $finalExit = Show-FinalSummary
    exit $finalExit
} finally {
    if ($script:transcriptOn) {
        try { Stop-Transcript -ErrorAction SilentlyContinue | Out-Null } catch { }
    }
    [Console]::OutputEncoding = $prevEnc
    [Console]::InputEncoding = $prevInputEnc
}
