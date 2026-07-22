param(
    [switch]$alOnly,
    [switch]$cOnly
)

# A-Lang Performance Benchmark Suite (Windows)
# Runs A-Lang benchmarks only (no C/C++/Java/Go/Python/Bun reference compilers).

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir
$alangBin = Join-Path $projectRoot "output\bin\al.exe"
if (-not (Test-Path $alangBin)) {
    $alangBin = Join-Path $projectRoot "output\bin\alang.exe"
}

$warmup = 3
$runs = 7

# Discover benchmarks
$allBenches = @()
Get-ChildItem "$scriptDir\*" -Directory | ForEach-Object {
    $dir = $_.FullName
    Get-ChildItem "$dir\*.al" -ErrorAction SilentlyContinue | ForEach-Object {
        $rel = $_.FullName.Substring($scriptDir.Length + 1)
        $subdir = Split-Path $rel -Parent
        $base = [System.IO.Path]::GetFileNameWithoutExtension($_.Name)
        if ($base -eq "bench_module_lib") { return }
        $allBenches += "$subdir/$base"
    }
}

Write-Host "==============================================="
Write-Host "  A-Lang Performance Benchmark Suite (Windows)"
Write-Host "==============================================="
Write-Host "Date: $(Get-Date)"
Write-Host "A-Lang binary: $alangBin"
Write-Host "Warmup: $warmup runs, Measured: $runs runs (median reported)"
Write-Host ""

if (-not (Test-Path $alangBin)) {
    Write-Host "ERROR: alang binary not found at $alangBin"
    Write-Host "Please run '.\build.ps1' first."
    exit 1
}

function RunBench {
    param([string]$label, [string]$cmd, [int]$timeoutSec)

    $times = @()

    # Warmup
    for ($i = 0; $i -lt $warmup; $i++) {
        $proc = Start-Process -FilePath "cmd.exe" -ArgumentList "/c $cmd" -NoNewWindow -RedirectStandardOutput "nul" -PassThru
        $completed = $proc.WaitForExit($timeoutSec * 1000)
        if (-not $completed) { $proc.Kill() }
    }

    # Measured runs
    for ($i = 0; $i -lt $runs; $i++) {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $proc = Start-Process -FilePath "cmd.exe" -ArgumentList "/c $cmd" -NoNewWindow -RedirectStandardOutput "nul" -PassThru
        $completed = $proc.WaitForExit($timeoutSec * 1000)
        if (-not $completed) { $proc.Kill() }
        $sw.Stop()
        $times += [math]::Round($sw.Elapsed.TotalMilliseconds)
    }

    # Median
    $sorted = $times | Sort-Object
    $mid = [math]::Floor($runs / 2)
    return $sorted[$mid]
}

function GetTimeout {
    param([string]$bench)
    if ($bench -match "^recursion/" -or $bench -match "^gc/" -or $bench -match "^exception/") {
        return 120
    }
    if ($bench -match "^oop/") { return 90 }
    if ($bench -match "^micro/") { return 60 }
    return 60
}

Write-Host "Running benchmarks ($warmup warmup + $runs measured, reporting median)..."
Write-Host ""

$results = @{}

foreach ($bench in $allBenches) {
    $subdir = $bench -replace "/.*$", ""
    $name = $bench -replace "^.*/", ""
    $tout = GetTimeout $bench
    $cmd = "`"$alangBin`" --bytecode-cache=disable `"$scriptDir\$subdir\$name.al`""

    Write-Host "  $bench... " -NoNewline
    $ms = RunBench "$bench" $cmd $tout
    $results[$bench] = $ms
    Write-Host "${ms} ms"
}

Write-Host ""
Write-Host "==============================================="
Write-Host "  A-Lang Performance Results"
Write-Host "==============================================="
Write-Host ""

foreach ($bench in $allBenches) {
    $ms = $results[$bench]
    Write-Host "  $bench : ${ms} ms"
}

Write-Host ""
Write-Host "Benchmark completed at $(Get-Date)"
