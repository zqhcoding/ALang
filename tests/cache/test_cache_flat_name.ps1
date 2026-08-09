# BytecodeCache Flat-Name Regression suite (PowerShell)
#
# Mirrors test_cache_flat_name.sh. Regression-guards the module identity bug:
# when a module is imported from outside the entry script's directory tree,
# the compiler-derived canonical name is flattened to the basename (losing
# path segments), which breaks re-resolution once the .alc main cache is hit
# on a later run ("module '...' not found").
#
# Expected (correct) behaviour asserted here:
#   - A nested entry importing a module from outside its directory tree
#     produces the same output on a cache-hit re-run as on the first run.
#   - A second entry in the same directory reusing a cached shared module
#     still resolves that module's transitive dependencies.

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent $scriptDir)

$alangBin = if ($env:ALANG_BIN) { $env:ALANG_BIN } else { Join-Path $projectRoot "build\Release\bin\lang.exe" }
if (-not (Test-Path $alangBin)) {
    $alangBin = Join-Path $projectRoot "output\bin\al.exe"
}
if (-not (Test-Path $alangBin)) {
    Write-Host "error: alang binary not found (set ALANG_BIN)"
    exit 1
}

$tmpDir = Join-Path $env:TEMP "alang_flat_cache_$([System.IO.Path]::GetRandomFileName())"
New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null

$global:pass = 0
$global:fail = 0

function check($label, $expected, $actual) {
    if ($expected -ceq $actual) {
        Write-Host "  PASS  $label"
        $global:pass++
    } else {
        Write-Host "  FAIL  $label"
        Write-Host "    expected: |$expected|"
        Write-Host "    actual:   |$actual|"
        $global:fail++
    }
}

function run_entry([string]$dir, [string]$file) {
    Push-Location $dir
    try {
        $output = & $alangBin $file 2>&1 | Out-String
    } finally {
        Pop-Location
    }
    $output = $output -replace "`r`n", "`n" -replace "`r", "`n"
    return $output.TrimEnd("`n")
}

try {
    # Copy fixture module tree into the temp dir.
    Copy-Item -Recurse "$scriptDir\flat_name\*" $tmpDir

    # =====================================================================
    # Scenario 1: root-level entry (identity keeps the "agent/core" prefix)
    # =====================================================================
    Write-Host "Scenario 1: root-level entry (canonical identity 'agent/core')"
    $root1 = run_entry $tmpDir "root_main.al"
    $root2 = run_entry $tmpDir "root_main.al"
    check "root entry fresh run" "root:7:7" $root1
    check "root entry cache-hit re-run" $root1 $root2

    # =====================================================================
    # Scenario 2: nested entry (identity flattened to "core")
    # =====================================================================
    Write-Host ""
    Write-Host "Scenario 2: nested entry 'tests/unit' importing ../../agent/core"
    $nested1 = run_entry (Join-Path $tmpDir "tests\unit") "main.al"
    check "nested entry fresh run" "nested:7:7" $nested1
    $nested2 = run_entry (Join-Path $tmpDir "tests\unit") "main.al"
    check "nested entry cache-hit re-run matches" $nested1 $nested2

    # =====================================================================
    # Scenario 3: same-dir second entry (transitive dep of cached module)
    # =====================================================================
    Write-Host ""
    Write-Host "Scenario 3: second entry in same dir reusing cached shared module"
    $other = @'
import ../../agent/core

<: "other:" + str(core.get() + 1)
<: "
"
'@
    Set-Content -LiteralPath (Join-Path $tmpDir "tests\unit\other.al") -NoNewline -Value $other
    $otherOut = run_entry (Join-Path $tmpDir "tests\unit") "other.al"
    check "second entry output" "other:8" $otherOut
} finally {
    Remove-Item $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
}

# =====================================================================
# Summary
# =====================================================================
Write-Host ""
Write-Host "========================================="
Write-Host "  Cache Flat-Name Summary"
Write-Host "========================================="
Write-Host "Passed: $global:pass, Failed: $global:fail"

if ($global:fail -eq 0) {
    exit 0
} else {
    exit 1
}