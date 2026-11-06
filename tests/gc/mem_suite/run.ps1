# ALang GC Memory Verification Suite (PowerShell)
# Runs each test pattern with the ALang monitor (mem_monitor.al), reports
# memory release verification.

# Force UTF-8 console output so redirected captures (CI logs, tee'd files)
# keep the PASS/FAIL markers readable instead of showing codepage mojibake.
try {
    [Console]::OutputEncoding = [System.Text.Encoding]::UTF8
} catch {
    # Older hosts may deny the encoding switch; markers may garble in
    # redirected captures but the run itself is unaffected.
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $scriptDir))
$alangBin = if ($env:AL_TEST_BIN) { $env:AL_TEST_BIN } else { Join-Path $projectRoot "output\bin\al.exe" }
$monitor = Join-Path $scriptDir "mem_monitor.al"
$srcDir = Join-Path $scriptDir "src"
$resultsDir = Join-Path $scriptDir "results"
$interval = 0.002

# Resolve a real Python interpreter. The Microsoft Store python.exe app-execution
# alias stub refuses to run when stdin is redirected (background/CI shells), so
# PATH order alone is not trustworthy: skip anything under WindowsApps and fall
# back to the py launcher, which is always a real interpreter.
$python = "python"
foreach ($cand in @("python", "python3")) {
    $resolved = Get-Command $cand -ErrorAction SilentlyContinue
    if ($resolved -and $resolved.Source -and ($resolved.Source -notlike "*WindowsApps*")) {
        $python = $resolved.Source
        break
    }
}
if ($python -eq "python") {
    $launcher = Get-Command py -ErrorAction SilentlyContinue
    if ($launcher -and $launcher.Source) {
        $python = $launcher.Source
    }
}

New-Item -ItemType Directory -Path $resultsDir -Force | Out-Null

# Under an ASan build the RSS-slope leak verdict is invalid: the ASan
# allocator quarantines freed chunks and adds redzones, so RSS climbs even
# when every allocation is released. Run the suite anyway with a verdict that
# holds under ASan: process exit status, ASan/LSan runtime error reports, and
# the slope of the GC heap's byte footprint (AL_GC_ALLOC_TRACE_MS makes the
# runtime emit SlabAllocator::ReservedBytes checkpoints; the monitor verifies
# the tail slope). Release trees keep the RSS leak verdict.
$cmakeCache = Join-Path $projectRoot "build\CMakeCache.txt"
$monitorArgs = @()
$script:asanBuild = (Test-Path $cmakeCache) -and (Select-String -Path $cmakeCache -Pattern "ENABLE_ASAN:BOOL=(on|true|1)" -Quiet)
if ($script:asanBuild) {
    $monitorArgs = @("--verdict-mode", "asan")
    Write-Host "ASan build: verdict = exit status + ASan reports + GC heap byte slope (AL_GC_ALLOC_TRACE_MS)."
    Write-Host ""
}
# Per-case wall budget: the monitor kills the child at the deadline and
# records FAIL_BUDGET, so a stuck or pathologically slow case fails its own
# run instead of blocking the whole suite. ASan runs get more headroom (the
# sanitizer multiplies the churn cases' cost). Windows hardware runs the
# heavy churn cases several-fold slower than the POSIX hosts (the historical
# full-suite wall here was ~12 minutes), so the Windows defaults are
# correspondingly wider. AL_MEM_SUITE_BUDGET overrides on every platform.
$caseBudget = if ($script:asanBuild) { "1800" } else { "900" }
if ($env:AL_MEM_SUITE_BUDGET) {
    $caseBudget = $env:AL_MEM_SUITE_BUDGET
}

$tests = @(
    @{ Name = "control";          Source = "mem_control.al";          Env = @{} }
    @{ Name = "rc_release";       Source = "mem_rc_release.al";       Env = @{} }
    @{ Name = "rc_loop";          Source = "mem_rc_loop.al";          Env = @{} }
    @{ Name = "rc_string";        Source = "mem_rc_string.al";        Env = @{} }
    @{ Name = "dict_str_leak";    Source = "mem_dict_str_leak.al";    Env = @{} }
    @{ Name = "rc_nested";        Source = "mem_rc_nested.al";        Env = @{} }
    @{ Name = "gc_cycle_basic";   Source = "mem_gc_cycle_basic.al";   Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_self";    Source = "mem_gc_cycle_self.al";    Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_mixed";   Source = "mem_gc_cycle_mixed.al";   Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "stress_heavy";     Source = "mem_stress_heavy.al";     Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "bigstring_container_churn"; Source = "mem_gc_bigstring_container_churn.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "edge";             Source = "mem_edge.al";             Env = @{} }
    @{ Name = "coro_lifecycle";   Source = "mem_coro_lifecycle.al";   Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "coro_abandon";     Source = "mem_coro_abandon.al";     Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "exception_churn";  Source = "mem_exception_churn.al";  Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "closure_capture";  Source = "mem_closure_capture.al";  Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_container"; Source = "mem_gc_cycle_container.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_key_member"; Source = "mem_gc_cycle_key_member.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "rc_large_string";  Source = "mem_rc_large_string.al";  Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "rc_grow_drop";     Source = "mem_rc_grow_drop.al";     Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "fs_finalize";      Source = "mem_fs_finalize.al";      Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "rc_intrinsic_churn"; Source = "mem_rc_intrinsic_churn.al"; Env = @{} }
    @{ Name = "gc_upvalue_cycle"; Source = "mem_gc_upvalue_cycle.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "exception_rethrow"; Source = "mem_gc_exception_rethrow.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "intern_key_escape"; Source = "mem_gc_intern_key_escape.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "deep_return_forest"; Source = "mem_gc_deep_return_forest.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "string_join";      Source = "mem_gc_string_join.al";   Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "cycle_string_leaves"; Source = "mem_gc_cycle_string_leaves.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
    @{ Name = "flatattrs_growth"; Source = "mem_gc_flatattrs_growth.al"; Env = @{ AL_GC_THRESHOLD = "5000" } }
)

Write-Host "================================================"
Write-Host "  ALang GC Memory Verification Suite"
Write-Host "================================================"
Write-Host "Binary: $alangBin"
Write-Host "Monitor: $monitor"
Write-Host "Python: $python"
Write-Host "Interval: ${interval}s"
Write-Host ""

$passed = 0
$failed = 0
$total = 0

foreach ($t in $tests) {
    $total++
    $jsonOut = Join-Path $resultsDir "$($t.Name).json"
    $alangSrc = Join-Path $srcDir $t.Source

    Write-Host -NoNewline "  [$($t.Name)] running ... "

    $envBlock = @{}
    # Leak verdicts run under the forensic full mark-sweep (mirroring run.sh):
    # the suite verifies the strictest global liveness semantics - root-
    # reachable objects survive, everything else reclaims. The gate moved back
    # to full mode now that the verdict-condemnation stale-slot defect is
    # fixed (reviews/issues/issue_266). AL_GC_STATS feeds the monitor's round
    # census.
    $envBlock["AL_GC_MODE"] = "full"
    $envBlock["AL_GC_STATS"] = "1"
    if ($script:asanBuild) {
        # 10ms keeps short tests (>0.1s) above the monitor's 10-sample floor
        # for the live-byte slope verdict.
        $envBlock["AL_GC_ALLOC_TRACE_MS"] = "10"
        # Bound the ASan quarantine: churn tests free multi-MB buffers every
        # iteration, and the default quarantine holds them until RSS climbs
        # past 700MB and the allocator throws bad_alloc (the VM then exits
        # with MemoryError). 32MB keeps use-after-free detection within a
        # recent window while capping the RSS inflation.
        if (-not $env:ASAN_OPTIONS) {
            $envBlock["ASAN_OPTIONS"] = "quarantine_size_mb=32"
        }
    }
    foreach ($kv in $t.Env.GetEnumerator()) {
        $envBlock[$kv.Key] = $kv.Value
    }
    # Apply the test's env vars to the monitored child (the monitor and the
    # alang process inherit them). Save/restore so nothing leaks across tests.
    $savedEnv = @{}
    foreach ($kv in $envBlock.GetEnumerator()) {
        $savedEnv[$kv.Key] = [Environment]::GetEnvironmentVariable($kv.Key)
        [Environment]::SetEnvironmentVariable($kv.Key, $kv.Value)
    }
    try {
        $output = & $alangBin $monitor @monitorArgs --label $t.Name --interval $interval --budget $caseBudget --output $jsonOut -- $alangBin $alangSrc 2>$null
    } finally {
        foreach ($kv in $savedEnv.GetEnumerator()) {
            [Environment]::SetEnvironmentVariable($kv.Key, $kv.Value)
        }
    }
    if ($LASTEXITCODE -ne 0) {
        Write-Host "✗ MONITOR_CRASH  (monitor failed)"
        $failed++
        continue
    }

    $jsonContent = Get-Content $jsonOut -Raw | ConvertFrom-Json
    $verdict = $jsonContent.verdict
    $msg = $jsonContent.verdict_msg
    $samples = $jsonContent.samples.Count

    if ($verdict -eq "PASS") {
        Write-Host "✓ PASS  ($msg, samples=$samples)"
        $passed++
    } else {
        Write-Host "✗ $verdict  ($msg, samples=$samples)"
        $failed++
    }
}

Write-Host ""
Write-Host "================================================"
Write-Host "  Summary: $passed/$total passed, $failed failed"
Write-Host "================================================"

if ($failed -gt 0) {
    Write-Host ""
    Write-Host "Failed tests:"
    foreach ($t in $tests) {
        $jsonOut = Join-Path $resultsDir "$($t.Name).json"
        if (Test-Path $jsonOut) {
            $d = Get-Content $jsonOut -Raw | ConvertFrom-Json
            if ($d.verdict -ne "PASS") {
                Write-Host "  - $($t.Name): $($d.verdict) ($($d.verdict_msg))"
            }
        }
    }
    exit 1
}

$plotScript = Join-Path $scriptDir "plot_mem.py"
if (Test-Path $plotScript) {
    $matplotlibOk = & $python -c "import matplotlib" 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host ""
        Write-Host "Generating memory curves plot ..."
        & $python $plotScript $resultsDir (Join-Path $resultsDir "mem_curves.png")
    } else {
        Write-Host ""
        Write-Host "Skipping memory curves plot (matplotlib not installed)"
    }
}

exit 0
