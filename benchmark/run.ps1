param(
    [switch]$alOnly,
    [switch]$cOnly
)

# A-Lang Performance Benchmark Suite (Windows)
# Compares A-Lang performance against C and Python.
# Usage: powershell -File benchmark\run.ps1 [-alOnly] [-cOnly]

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent $scriptDir

# Clean stale temp files from previous runs
Get-ChildItem $env:TEMP -Filter "alang_*" -ErrorAction SilentlyContinue |
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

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

$AL_ONLY = $alOnly
$C_ONLY = $cOnly
if (-not $AL_ONLY -and -not $C_ONLY) {
    $RUN_ALL = $true
} else {
    $RUN_ALL = $false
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
# so prepend that dir to PATH so the benchmark binaries resolve it — mirroring
# a VS Developer PowerShell without copying any DLL.
function Add-AsanRuntimeToPath {
    $vs = Find-VisualStudio
    if (-not $vs) { return }
    $msvcRoot = Join-Path $vs "VC\Tools\MSVC"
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

# Find MSVC compiler
$clCmd = $null
$vsPath = Find-VisualStudio
if ($vsPath) {
    $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
    if (Test-Path $vcvars) {
        $clCmd = "call `"$vcvars`" >nul 2>&1 && cl.exe /nologo /std:c++17 /O2"
    }
}
$C_AVAILABLE = ($clCmd -ne $null)

# Temp directory for compiled C binaries
$buildTmp = Join-Path $env:TEMP "alang_bench_$(Get-Random)"
New-Item -ItemType Directory -Path $buildTmp -Force | Out-Null

# Get command for a given benchmark and language
function Get-Cmd {
    param([string]$bench, [string]$lang)
    $subdir = $bench -replace "/.*$", ""
    $name = $bench -replace "^.*/", ""
    switch ($lang) {
        "C"      { return @{prog="$buildTmp\${subdir}_${name}.exe"; args=@()} }
        "Python" { return @{prog="python"; args=@("$scriptDir\$subdir\${name}.py")} }
        "A-Lang" { return @{prog=$alangBin; args=@("--bytecode-cache=disable", "$scriptDir\$subdir\${name}.al")} }
    }
}

function Start-WithTimeout {
    param([string]$prog, [string]$arguments, [int]$timeoutSec, [switch]$redirectOutput)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $prog
    $psi.Arguments = $arguments
    $psi.WorkingDirectory = (Get-Location).Path
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $completed = $proc.WaitForExit($timeoutSec * 1000)
    if (-not $completed) { $proc.Kill(); $proc.Dispose(); return $null }
    $out = $proc.StandardOutput.ReadToEnd()
    $proc.Dispose()
    if (-not $redirectOutput) { return "" }
    return $out
}

function Run-Verify {
    param([hashtable]$cmd, [int]$timeoutSec)
    $out = Start-WithTimeout $cmd.prog ($cmd.args -join " ") $timeoutSec -redirectOutput
    if ($out -eq $null) { return $null }
    return $out.Trim()
}

function Run-Bench {
    param([hashtable]$cmd, [int]$timeoutSec)
    $times = @()
    for ($i = 0; $i -lt $warmup; $i++) {
        $null = Start-WithTimeout $cmd.prog ($cmd.args -join " ") $timeoutSec
    }
    for ($i = 0; $i -lt $runs; $i++) {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $null = Start-WithTimeout $cmd.prog ($cmd.args -join " ") $timeoutSec
        $sw.Stop()
        $times += [math]::Round($sw.Elapsed.TotalMilliseconds)
    }
    $sorted = $times | Sort-Object
    $mid = [math]::Floor($runs / 2)
    return $sorted[$mid]
}

function Get-Timeout {
    param([string]$bench)
    if ($bench -match "^recursion/" -or $bench -match "^gc/" -or $bench -match "^exception/") { return 120 }
    if ($bench -match "^oop/") { return 90 }
    if ($bench -match "^micro/") { return 60 }
    return 60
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

# Compile C benchmarks
if ($RUN_ALL -or $C_ONLY) {
    if (-not $C_AVAILABLE) {
        Write-Host "WARNING: MSVC compiler not found. C benchmarks will be skipped."
    } else {
        Write-Host "Compiling C benchmarks..."
        foreach ($bench in $allBenches) {
            $subdir = $bench -replace "/.*$", ""
            $name = $bench -replace "^.*/", ""
            $src = "$scriptDir\$subdir\${name}.c"
            $out = "$buildTmp\${subdir}_${name}.exe"
            if (Test-Path $src) {
                cmd /c "$clCmd /Fe`"$out`" `"$src`" 2>&1" | Out-Null
            }
        }
        Write-Host "Done."
    }
}

# --- Verification phase ---
if ($C_AVAILABLE -and ($RUN_ALL -or ($AL_ONLY -and $C_ONLY))) {
    $allCorrect = $true
    foreach ($bench in $allBenches) {
        $tout = Get-Timeout $bench
        $refCmd = Get-Cmd $bench "C"
        $ref = Run-Verify $refCmd $tout
        if ($ref -eq $null) { $ref = "" }
        $alCmd = Get-Cmd $bench "A-Lang"
        $output = Run-Verify $alCmd $tout
        if ($output -eq $null) { $output = "" }
        if ([string]::IsNullOrEmpty($output)) {
            Write-Host "  FAIL: $bench (no output)"
            $allCorrect = $false
        } elseif ($bench -eq "arithmetic/heavy" -or $bench -eq "micro/binop_float") {
            $diff = [math]::Abs([double]$output - [double]$ref)
            if ($diff -gt 0.001) {
                Write-Host "  FAIL: $bench ($output != $ref)"
                $allCorrect = $false
            }
        } else {
            if ($output -ne $ref) {
                Write-Host "  FAIL: $bench ($output != $ref)"
                $allCorrect = $false
            }
        }
    }
    if (-not $allCorrect) {
        Write-Host ""
        Write-Host "ERROR: Some benchmarks produced incorrect output."
        Remove-Item $buildTmp -Recurse -Force -ErrorAction SilentlyContinue
        exit 1
    }
}

Write-Host ""

# --- Performance measurement phase ---
Write-Host "==============================================="
Write-Host "  Running Performance Measurements"
Write-Host "==============================================="
Write-Host ""

$results = @{}
Write-Host "Running benchmarks ($warmup warmup + $runs measured, reporting median)..."
Write-Host ""

foreach ($bench in $allBenches) {
    $tout = Get-Timeout $bench
    if ($RUN_ALL) {
        $langs = @("C", "Python", "A-Lang")
    } else {
        $langs = @()
        if ($C_ONLY -and $C_AVAILABLE) { $langs += "C" }
        if ($AL_ONLY) { $langs += "A-Lang" }
        if ($langs.Count -eq 0) { $langs = @("A-Lang") }
    }
    foreach ($lang in $langs) {
        Write-Host "  $bench/$lang... " -NoNewline
        $cmd = Get-Cmd $bench $lang
        $ms = Run-Bench $cmd $tout
        $results["$bench,$lang"] = $ms
        Write-Host "${ms} ms"
    }
}

Write-Host ""
Write-Host "==============================================="
Write-Host "  Performance Comparison Results"
Write-Host "==============================================="
Write-Host ""

if ($RUN_ALL) {
    Write-Host ("{0,-20} | {1,-10} | {2,-10} | {3,-10} | {4,-10} | {5,-10}" -f "Benchmark", "C(ms)", "Python(ms)", "AL(ms)", "AL/C", "AL/Py")
    Write-Host ("-" * 85)

    foreach ($bench in $allBenches) {
        $c_ms = $results["$bench,C"]
        $py_ms = $results["$bench,Python"]
        $al_ms = $results["$bench,A-Lang"]

        if ($c_ms -and $c_ms -gt 0 -and $al_ms -and $al_ms -gt 0) {
            $al_c = "{0:N2}x" -f ($al_ms / $c_ms)
        } else { $al_c = "N/A" }

        if ($py_ms -and $py_ms -gt 0 -and $al_ms -and $al_ms -gt 0) {
            $al_py = "{0:N2}x" -f ($al_ms / $py_ms)
        } else { $al_py = "N/A" }

        Write-Host ("{0,-20} | {1,-10} | {2,-10} | {3,-10} | {4,-10} | {5,-10}" -f $bench, $c_ms, $py_ms, $al_ms, $al_c, $al_py)
    }
} elseif ($AL_ONLY -and $C_ONLY -and $C_AVAILABLE) {
    Write-Host ("{0,-20} | {1,-10} | {2,-10} | {3,-10}" -f "Benchmark", "C(ms)", "AL(ms)", "AL/C")
    Write-Host ("-" * 55)
    foreach ($bench in $allBenches) {
        $c_ms = $results["$bench,C"]
        $al_ms = $results["$bench,A-Lang"]
        if ($c_ms -and $c_ms -gt 0 -and $al_ms -and $al_ms -gt 0) {
            $al_c = "{0:N2}x" -f ($al_ms / $c_ms)
        } else { $al_c = "N/A" }
        Write-Host ("{0,-20} | {1,-10} | {2,-10} | {3,-10}" -f $bench, $c_ms, $al_ms, $al_c)
    }
} else {
    Write-Host "A-Lang Performance:"
    Write-Host ""
    foreach ($bench in $allBenches) {
        $al_ms = $results["$bench,A-Lang"]
        Write-Host "  $bench : ${al_ms} ms"
    }
}

Write-Host ""

# Cleanup
Remove-Item $buildTmp -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item "$projectRoot\*.obj" -Force -ErrorAction SilentlyContinue
Remove-Item "$projectRoot\*.lib" -Force -ErrorAction SilentlyContinue
Remove-Item "$projectRoot\*.exp" -Force -ErrorAction SilentlyContinue

Write-Host "Benchmark completed at $(Get-Date)"
