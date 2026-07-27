# BytecodeCache Consistency Test Suite (PowerShell)
# Tests that cache invalidation and reload produces correct output.

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent $scriptDir)

$alangBin = if ($env:ALANG_BIN) { $env:ALANG_BIN } else { Join-Path $projectRoot "build\Release\bin\lang.exe" }
if (-not (Test-Path $alangBin)) {
    Write-Host "error: alang binary not found at $alangBin"
    exit 1
}

# Temp directory for test modules
$tmpDir = Join-Path $env:TEMP "alang_cache_test_$([System.IO.Path]::GetRandomFileName())"
New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null

$global:pass = 0
$global:fail = 0

function assert_output($label, $expected, $actual) {
    if ($expected -ceq $actual) {
        Write-Host "  PASS $label"
        $global:pass++
    } else {
        Write-Host "  FAIL $label"
        Write-Host "    expected: |$expected|"
        Write-Host "    actual:   |$actual|"
        $global:fail++
    }
}

function run_alang($file) {
    $output = & $alangBin $file 2>&1 | Out-String
    $output = $output -replace "`r`n", "`n" -replace "`r", "`n" -replace "`n$", ""
    return $output
}

function clear_cache {
    $alcDir = Join-Path $projectRoot ".alc"
    if (Test-Path $alcDir) { Remove-Item $alcDir -Recurse -Force }
}

try {
    # =====================================================================
    # Test 1: Basic cache lifecycle
    # =====================================================================
    Write-Host "Test 1: Basic cache lifecycle"

    Set-Content -LiteralPath (Join-Path $tmpDir "t1_main.al") -NoNewline -Value @'
import t1_helper
<: t1_helper.msg
<: t1_helper.val
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t1_helper.al") -NoNewline -Value @'
msg = "hello"
val = 42
'@

    clear_cache

    $outFresh = run_alang (Join-Path $tmpDir "t1_main.al")
    $outCreate = run_alang (Join-Path $tmpDir "t1_main.al")
    $outLoad = run_alang (Join-Path $tmpDir "t1_main.al")

    assert_output "Fresh run output" "hello42`n" $outFresh
    assert_output "Cache create matches fresh" $outFresh $outCreate
    assert_output "Cache load matches fresh" $outFresh $outLoad

    # =====================================================================
    # Test 2: Cache invalidation — modify module string constant
    # =====================================================================
    Write-Host "Test 2: Cache invalidation — modify module string constant"

    Set-Content -LiteralPath (Join-Path $tmpDir "t2_main.al") -NoNewline -Value @'
import t2_helper
<: t2_helper.msg
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t2_helper.al") -NoNewline -Value @'
msg = "original"
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t2_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t2_helper.al") -NoNewline -Value @'
msg = "modified"
'@

    $outAfter = run_alang (Join-Path $tmpDir "t2_main.al")
    $outNewCache = run_alang (Join-Path $tmpDir "t2_main.al")

    assert_output "Before modification" "original`n" $outBefore
    assert_output "After cache invalidation" "modified`n" $outAfter
    assert_output "New cache load" "modified`n" $outNewCache

    # =====================================================================
    # Test 3: Cache invalidation — modify module numeric constant
    # =====================================================================
    Write-Host "Test 3: Cache invalidation — modify module numeric constant"

    Set-Content -LiteralPath (Join-Path $tmpDir "t3_main.al") -NoNewline -Value @'
import t3_helper
<: t3_helper.val
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t3_helper.al") -NoNewline -Value @'
val = 100
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t3_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t3_helper.al") -NoNewline -Value @'
val = 200
'@

    $outAfter = run_alang (Join-Path $tmpDir "t3_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t3_main.al")

    assert_output "Before modification" "100`n" $outBefore
    assert_output "After invalidation" "200`n" $outAfter
    assert_output "New cache load" "200`n" $outCache

    # =====================================================================
    # Test 4: Cache invalidation — modify module function body
    # =====================================================================
    Write-Host "Test 4: Cache invalidation — modify module function body"

    Set-Content -LiteralPath (Join-Path $tmpDir "t4_main.al") -NoNewline -Value @'
import t4_helper
<: t4_helper.compute(5)
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t4_helper.al") -NoNewline -Value @'
function compute(x) {
    return x * 2
}
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t4_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t4_helper.al") -NoNewline -Value @'
function compute(x) {
    return x * 3
}
'@

    $outAfter = run_alang (Join-Path $tmpDir "t4_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t4_main.al")

    assert_output "Before modification" "10`n" $outBefore
    assert_output "After invalidation" "15`n" $outAfter
    assert_output "New cache load" "15`n" $outCache

    # =====================================================================
    # Test 5: Repeated invalidation cycles
    # =====================================================================
    Write-Host "Test 5: Repeated invalidation cycles"

    Set-Content -LiteralPath (Join-Path $tmpDir "t5_main.al") -NoNewline -Value @'
import t5_helper
<: t5_helper.label
<: "
"
'@

    clear_cache

    for ($i = 1; $i -le 5; $i++) {
        Set-Content -LiteralPath (Join-Path $tmpDir "t5_helper.al") -NoNewline -Value @"
label = "cycle$i"
"@
        $out = run_alang (Join-Path $tmpDir "t5_main.al")
        assert_output "Cycle $i" "cycle$i`n" $out
    }

    # =====================================================================
    # Test 6: Multiple imported modules — invalidate one
    # =====================================================================
    Write-Host "Test 6: Multiple modules — invalidate one"

    Set-Content -LiteralPath (Join-Path $tmpDir "t6_main.al") -NoNewline -Value @'
import t6_mod_a
import t6_mod_b
<: t6_mod_a.name
<: t6_mod_b.value
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t6_mod_a.al") -NoNewline -Value @'
name = "alpha"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t6_mod_b.al") -NoNewline -Value @'
value = 99
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t6_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t6_mod_a.al") -NoNewline -Value @'
name = "beta"
'@

    $outAfter = run_alang (Join-Path $tmpDir "t6_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t6_main.al")

    assert_output "Before modification" "alpha99`n" $outBefore
    assert_output "After invalidation (mod_a only)" "beta99`n" $outAfter
    assert_output "New cache load" "beta99`n" $outCache

    # =====================================================================
    # Test 7: Module with chr() and string concatenation
    # =====================================================================
    Write-Host "Test 7: Module with chr() and string concatenation"

    Set-Content -LiteralPath (Join-Path $tmpDir "t7_main.al") -NoNewline -Value @'
import t7_helper
<: t7_helper.prefix
<: t7_helper.body
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t7_helper.al") -NoNewline -Value @'
ESC = chr(27)
prefix = ESC + "[31m"
body = "RedText"
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t7_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t7_helper.al") -NoNewline -Value @'
ESC = chr(27)
prefix = ESC + "[32m"
body = "GreenText"
'@

    $outAfter = run_alang (Join-Path $tmpDir "t7_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t7_main.al")

    $hasRedBefore = if ($outBefore.Contains("RedText")) { 1 } else { 0 }
    $hasGreenAfter = if ($outAfter.Contains("GreenText")) { 1 } else { 0 }
    $hasRedAfter = if ($outAfter.Contains("RedText")) { 0 } else { 1 }
    $hasGreenCache = if ($outCache.Contains("GreenText")) { 1 } else { 0 }

    assert_output "Contains RedText before" "1" $hasRedBefore
    assert_output "Contains GreenText after" "1" $hasGreenAfter
    assert_output "No RedText after" "1" $hasRedAfter
    assert_output "Contains GreenText on cache load" "1" $hasGreenCache

    # =====================================================================
    # Test 8: Invalidate main module (not imported module)
    # =====================================================================
    Write-Host "Test 8: Invalidate main module"

    Set-Content -LiteralPath (Join-Path $tmpDir "t8_main.al") -NoNewline -Value @'
<: "version1"
<: "
"
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t8_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t8_main.al") -NoNewline -Value @'
<: "version2"
<: "
"
'@

    $outAfter = run_alang (Join-Path $tmpDir "t8_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t8_main.al")

    assert_output "Before modification" "version1`n" $outBefore
    assert_output "After invalidation" "version2`n" $outAfter
    assert_output "New cache load" "version2`n" $outCache

    # =====================================================================
    # Test 9: Both main and imported module invalidated
    # =====================================================================
    Write-Host "Test 9: Both main and imported module invalidated"

    Set-Content -LiteralPath (Join-Path $tmpDir "t9_main.al") -NoNewline -Value @'
import t9_helper
<: "main_v1_"
<: t9_helper.tag
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t9_helper.al") -NoNewline -Value @'
tag = "mod_v1"
'@

    clear_cache

    $outBefore = run_alang (Join-Path $tmpDir "t9_main.al")

    Set-Content -LiteralPath (Join-Path $tmpDir "t9_main.al") -NoNewline -Value @'
import t9_helper
<: "main_v2_"
<: t9_helper.tag
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t9_helper.al") -NoNewline -Value @'
tag = "mod_v2"
'@

    $outAfter = run_alang (Join-Path $tmpDir "t9_main.al")
    $outCache = run_alang (Join-Path $tmpDir "t9_main.al")

    assert_output "Before modification" "main_v1_mod_v1`n" $outBefore
    assert_output "After both invalidated" "main_v2_mod_v2`n" $outAfter
    assert_output "New cache load" "main_v2_mod_v2`n" $outCache

    # =====================================================================
    # Test 10: Standalone .alc execution — simple module import
    # =====================================================================
    Write-Host "Test 10: Standalone .alc execution — simple module import"

    Set-Content -LiteralPath (Join-Path $tmpDir "t10_main.al") -NoNewline -Value @'
import t10_helper
<: t10_helper.msg
<: t10_helper.val
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t10_helper.al") -NoNewline -Value @'
msg = "alc_works"
val = 123
'@

    clear_cache

    $outAl = run_alang (Join-Path $tmpDir "t10_main.al")
    assert_output "t10 .al run" "alc_works123`n" $outAl

    Move-Item (Join-Path $tmpDir "t10_main.al") (Join-Path $tmpDir "t10_main.al.bak") -Force
    Move-Item (Join-Path $tmpDir "t10_helper.al") (Join-Path $tmpDir "t10_helper.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t10_main.alc")

    Move-Item (Join-Path $tmpDir "t10_main.al.bak") (Join-Path $tmpDir "t10_main.al") -Force
    Move-Item (Join-Path $tmpDir "t10_helper.al.bak") (Join-Path $tmpDir "t10_helper.al") -Force

    assert_output "t10 standalone .alc" "alc_works123`n" $outAlc

    # =====================================================================
    # Test 11: Standalone .alc execution — hierarchical module import
    # =====================================================================
    Write-Host "Test 11: Standalone .alc execution — hierarchical module import"

    $subDir = Join-Path $tmpDir "subpkg"
    New-Item -ItemType Directory -Path $subDir -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $tmpDir "t11_main.al") -NoNewline -Value @'
import subpkg/t11_helper
<: t11_helper.greet
<: t11_helper.num
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $subDir "t11_helper.al") -NoNewline -Value @'
greet = "hi_from_sub"
num = 456
'@

    clear_cache

    $outAl = run_alang (Join-Path $tmpDir "t11_main.al")
    assert_output "t11 .al run" "hi_from_sub456`n" $outAl

    Move-Item (Join-Path $tmpDir "t11_main.al") (Join-Path $tmpDir "t11_main.al.bak") -Force
    Move-Item (Join-Path $subDir "t11_helper.al") (Join-Path $subDir "t11_helper.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t11_main.alc")

    Move-Item (Join-Path $tmpDir "t11_main.al.bak") (Join-Path $tmpDir "t11_main.al") -Force
    Move-Item (Join-Path $subDir "t11_helper.al.bak") (Join-Path $subDir "t11_helper.al") -Force
    Remove-Item $subDir -Recurse -Force -ErrorAction SilentlyContinue

    assert_output "t11 standalone .alc (hierarchical)" "hi_from_sub456`n" $outAlc

    # =====================================================================
    # Test 12: Standalone .alc execution — transitive dependencies
    # =====================================================================
    Write-Host "Test 12: Standalone .alc execution — transitive dependencies"

    $libDir = Join-Path $tmpDir "lib"
    New-Item -ItemType Directory -Path $libDir -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $tmpDir "t12_main.al") -NoNewline -Value @'
import lib/t12_mid
<: t12_mid.getVal()
<: "
"
'@

    Set-Content -LiteralPath (Join-Path $libDir "t12_mid.al") -NoNewline -Value @'
import lib/t12_deep
function getVal() {
    return t12_deep.deepVal
}
'@

    Set-Content -LiteralPath (Join-Path $libDir "t12_deep.al") -NoNewline -Value @'
deepVal = 789
'@

    clear_cache

    $outAl = run_alang (Join-Path $tmpDir "t12_main.al")
    assert_output "t12 .al run" "789`n" $outAl

    Move-Item (Join-Path $tmpDir "t12_main.al") (Join-Path $tmpDir "t12_main.al.bak") -Force
    Move-Item (Join-Path $libDir "t12_mid.al") (Join-Path $libDir "t12_mid.al.bak") -Force
    Move-Item (Join-Path $libDir "t12_deep.al") (Join-Path $libDir "t12_deep.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t12_main.alc")

    Move-Item (Join-Path $tmpDir "t12_main.al.bak") (Join-Path $tmpDir "t12_main.al") -Force
    Move-Item (Join-Path $libDir "t12_mid.al.bak") (Join-Path $libDir "t12_mid.al") -Force
    Move-Item (Join-Path $libDir "t12_deep.al.bak") (Join-Path $libDir "t12_deep.al") -Force
    Remove-Item $libDir -Recurse -Force -ErrorAction SilentlyContinue

    assert_output "t12 standalone .alc (transitive)" "789`n" $outAlc

    # =====================================================================
    # Summary
    # =====================================================================
    Write-Host ""
    Write-Host "========================================="
    Write-Host "  Cache Consistency Test Summary"
    Write-Host "========================================="
    Write-Host "Passed: $global:pass, Failed: $global:fail"

    if ($global:fail -eq 0) {
        Write-Host "All cache consistency tests passed!"
        exit 0
    } else {
        Write-Host "Some tests failed!"
        exit 1
    }
} finally {
    Remove-Item $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
}
