# A-Lang GC Memory Verification Suite (PowerShell)
# Runs each test pattern with Python monitor, reports memory release verification.

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $scriptDir))
$alangBin = if ($env:ALANG_BIN) { $env:ALANG_BIN } else { Join-Path $projectRoot "output\bin\al.exe" }
$monitor = Join-Path $scriptDir "mem_monitor.py"
$srcDir = Join-Path $scriptDir "src"
$resultsDir = Join-Path $scriptDir "results"
$interval = 0.002

New-Item -ItemType Directory -Path $resultsDir -Force | Out-Null

$tests = @(
    @{ Name = "control";          Source = "mem_control.al";          Env = @{} }
    @{ Name = "rc_release";       Source = "mem_rc_release.al";       Env = @{} }
    @{ Name = "rc_loop";          Source = "mem_rc_loop.al";          Env = @{} }
    @{ Name = "rc_string";        Source = "mem_rc_string.al";        Env = @{} }
    @{ Name = "dict_str_leak";    Source = "mem_dict_str_leak.al";    Env = @{} }
    @{ Name = "rc_nested";        Source = "mem_rc_nested.al";        Env = @{} }
    @{ Name = "gc_cycle_basic";   Source = "mem_gc_cycle_basic.al";   Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_self";    Source = "mem_gc_cycle_self.al";    Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_mixed";   Source = "mem_gc_cycle_mixed.al";   Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "stress_heavy";     Source = "mem_stress_heavy.al";     Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "edge";             Source = "mem_edge.al";             Env = @{} }
    @{ Name = "coro_lifecycle";   Source = "mem_coro_lifecycle.al";   Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "coro_abandon";     Source = "mem_coro_abandon.al";     Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "exception_churn";  Source = "mem_exception_churn.al";  Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "closure_capture";  Source = "mem_closure_capture.al";  Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_container"; Source = "mem_gc_cycle_container.al"; Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "gc_cycle_key_member"; Source = "mem_gc_cycle_key_member.al"; Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "rc_large_string";  Source = "mem_rc_large_string.al";  Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "rc_grow_drop";     Source = "mem_rc_grow_drop.al";     Env = @{ ALANG_GC_THRESHOLD = "5000" } }
    @{ Name = "fs_finalize";      Source = "mem_fs_finalize.al";      Env = @{ ALANG_GC_THRESHOLD = "5000" } }
)

Write-Host "================================================"
Write-Host "  A-Lang GC Memory Verification Suite"
Write-Host "================================================"
Write-Host "Binary: $alangBin"
Write-Host "Monitor: $monitor"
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
    if ($t.Env.Count -gt 0) {
        foreach ($kv in $t.Env.GetEnumerator()) {
            $envBlock[$kv.Key] = $kv.Value
        }
    }

    $output = & python $monitor --label $t.Name --interval $interval --output $jsonOut -- $alangBin $alangSrc 2>$null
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
    $matplotlibOk = & python -c "import matplotlib" 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host ""
        Write-Host "Generating memory curves plot ..."
        & python $plotScript $resultsDir (Join-Path $resultsDir "mem_curves.png")
    } else {
        Write-Host ""
        Write-Host "Skipping memory curves plot (matplotlib not installed)"
    }
}

exit 0
