# BytecodeCache Consistency Test Suite (PowerShell)
# Tests that cache invalidation and reload produces correct output.

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Split-Path -Parent (Split-Path -Parent $scriptDir)

$alangBin = if ($env:AL_TEST_BIN) { $env:AL_TEST_BIN } else { Join-Path $projectRoot "output\bin\al.exe" }
if (-not (Test-Path $alangBin)) {
    Write-Host "error: al binary not found at $alangBin"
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
    $output = $output -replace "`r`n", "`n" -replace "`r", "`n"
    # Strip trailing newlines: POSIX $( ) capture semantics (the sh suite
    # compares the same shape), so expectations carry no trailing newline.
    $output = $output.TrimEnd("`n")
    return $output
}


function run_alang_code($file) {
    $output = & $alangBin $file 2>&1 | Out-String
    $script:lastCode = $LASTEXITCODE
    $output = $output -replace "`r`n", "`n" -replace "`r", "`n"
    $output = $output.TrimEnd("`n")
    return $output
}

function mtime_of($path) {
    if (Test-Path $path) {
        return (Get-Item -LiteralPath $path).LastWriteTimeUtc.Ticks
    }
    return 0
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

    assert_output "Fresh run output" "hello42" $outFresh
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

    assert_output "Before modification" "original" $outBefore
    assert_output "After cache invalidation" "modified" $outAfter
    assert_output "New cache load" "modified" $outNewCache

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

    assert_output "Before modification" "100" $outBefore
    assert_output "After invalidation" "200" $outAfter
    assert_output "New cache load" "200" $outCache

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

    assert_output "Before modification" "10" $outBefore
    assert_output "After invalidation" "15" $outAfter
    assert_output "New cache load" "15" $outCache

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
        assert_output "Cycle $i" "cycle$i" $out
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

    assert_output "Before modification" "alpha99" $outBefore
    assert_output "After invalidation (mod_a only)" "beta99" $outAfter
    assert_output "New cache load" "beta99" $outCache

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

    assert_output "Before modification" "version1" $outBefore
    assert_output "After invalidation" "version2" $outAfter
    assert_output "New cache load" "version2" $outCache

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

    assert_output "Before modification" "main_v1_mod_v1" $outBefore
    assert_output "After both invalidated" "main_v2_mod_v2" $outAfter
    assert_output "New cache load" "main_v2_mod_v2" $outCache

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
    assert_output "t10 .al run" "alc_works123" $outAl

    Move-Item (Join-Path $tmpDir "t10_main.al") (Join-Path $tmpDir "t10_main.al.bak") -Force
    Move-Item (Join-Path $tmpDir "t10_helper.al") (Join-Path $tmpDir "t10_helper.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t10_main.alc")

    Move-Item (Join-Path $tmpDir "t10_main.al.bak") (Join-Path $tmpDir "t10_main.al") -Force
    Move-Item (Join-Path $tmpDir "t10_helper.al.bak") (Join-Path $tmpDir "t10_helper.al") -Force

    assert_output "t10 standalone .alc" "alc_works123" $outAlc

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
    assert_output "t11 .al run" "hi_from_sub456" $outAl

    Move-Item (Join-Path $tmpDir "t11_main.al") (Join-Path $tmpDir "t11_main.al.bak") -Force
    Move-Item (Join-Path $subDir "t11_helper.al") (Join-Path $subDir "t11_helper.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t11_main.alc")

    Move-Item (Join-Path $tmpDir "t11_main.al.bak") (Join-Path $tmpDir "t11_main.al") -Force
    Move-Item (Join-Path $subDir "t11_helper.al.bak") (Join-Path $subDir "t11_helper.al") -Force
    Remove-Item $subDir -Recurse -Force -ErrorAction SilentlyContinue

    assert_output "t11 standalone .alc (hierarchical)" "hi_from_sub456" $outAlc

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
    assert_output "t12 .al run" "789" $outAl

    Move-Item (Join-Path $tmpDir "t12_main.al") (Join-Path $tmpDir "t12_main.al.bak") -Force
    Move-Item (Join-Path $libDir "t12_mid.al") (Join-Path $libDir "t12_mid.al.bak") -Force
    Move-Item (Join-Path $libDir "t12_deep.al") (Join-Path $libDir "t12_deep.al.bak") -Force

    $outAlc = run_alang (Join-Path $tmpDir ".alc\t12_main.alc")

    Move-Item (Join-Path $tmpDir "t12_main.al.bak") (Join-Path $tmpDir "t12_main.al") -Force
    Move-Item (Join-Path $libDir "t12_mid.al.bak") (Join-Path $libDir "t12_mid.al") -Force
    Move-Item (Join-Path $libDir "t12_deep.al.bak") (Join-Path $libDir "t12_deep.al") -Force
    Remove-Item $libDir -Recurse -Force -ErrorAction SilentlyContinue

    assert_output "t12 standalone .alc (transitive)" "789" $outAlc


    # =====================================================================
    # Test 13: base class slot gain cascades through module-path imports
    # =====================================================================
    Write-Host "Test 13: base class slot gain cascades through module-path imports"

    $liba = Join-Path $tmpDir "t13_liba"
    New-Item -ItemType Directory -Path $liba -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $liba "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $liba "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t13_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $liba
    $outBefore13 = run_alang (Join-Path $tmpDir "t13_main.al")
    assert_output "Before base edit" "19" $outBefore13

    Set-Content -LiteralPath (Join-Path $liba "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t13_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: Child().Extra()
<: "
"
'@

    $outAfter13 = run_alang (Join-Path $tmpDir "t13_main.al")
    $outCache13 = run_alang (Join-Path $tmpDir "t13_main.al")
    assert_output "After base slot gain (module-path import)" "192" $outAfter13
    assert_output "Cache load after slot gain" "192" $outCache13
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 14: base class slot gain cascades for same-directory imports
    # =====================================================================
    Write-Host "Test 14: base class slot gain cascades for same-directory imports"

    $t14 = Join-Path $tmpDir "t14"
    New-Item -ItemType Directory -Path $t14 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $t14 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t14 "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t14 "main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $outBefore14 = run_alang (Join-Path $t14 "main.al")
    assert_output "Before base edit" "19" $outBefore14

    Set-Content -LiteralPath (Join-Path $t14 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t14 "main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: Child().Extra()
<: "
"
'@

    $outAfter14 = run_alang (Join-Path $t14 "main.al")
    $outCache14 = run_alang (Join-Path $t14 "main.al")
    assert_output "After base slot gain (same-directory import)" "192" $outAfter14
    assert_output "Cache load after slot gain" "192" $outCache14

    # =====================================================================
    # Test 15: transitive base-slot cascade through module-path imports
    # =====================================================================
    Write-Host "Test 15: transitive base-slot cascade through module-path imports"

    $t15lib = Join-Path $tmpDir "t15_lib"
    New-Item -ItemType Directory -Path $t15lib -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $t15lib "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t15lib "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 3
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t15_main.al") -NoNewline -Value @'
import child.Child as Child

class Sub(Child) {
    function ViaSub() {
        return Describe()
    }
}

<: Sub().ViaSub()
<: Sub().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $t15lib
    $outBefore15 = run_alang (Join-Path $tmpDir "t15_main.al")
    assert_output "Before base edit" "13" $outBefore15

    $childAlc15 = Join-Path $tmpDir ".alc\t15_lib\child.alc"
    $entryAlc15 = Join-Path $tmpDir ".alc\t15_main.alc"
    $mtChildBefore = mtime_of $childAlc15
    $mtEntryBefore = mtime_of $entryAlc15

    Set-Content -LiteralPath (Join-Path $t15lib "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a + b
    }
}
'@

    Start-Sleep -Seconds 1

    $outAfter15 = run_alang (Join-Path $tmpDir "t15_main.al")
    $outCache15 = run_alang (Join-Path $tmpDir "t15_main.al")
    assert_output "After transitive base slot gain" "33" $outAfter15
    assert_output "Cache load after transitive cascade" "33" $outCache15

    $mtChildAfter = mtime_of $childAlc15
    $mtEntryAfter = mtime_of $entryAlc15
    if ($mtChildAfter -gt $mtChildBefore) {
        Write-Host "  PASS Child cache refreshed"
        $global:pass++
    } else {
        Write-Host "  FAIL Child cache refreshed"
        Write-Host "    mtime before: $mtChildBefore after: $mtChildAfter"
        $global:fail++
    }
    if ($mtEntryAfter -gt $mtEntryBefore) {
        Write-Host "  PASS Entry cache refreshed via closure fingerprint"
        $global:pass++
    } else {
        Write-Host "  FAIL Entry cache refreshed via closure fingerprint"
        Write-Host "    mtime before: $mtEntryBefore after: $mtEntryAfter"
        $global:fail++
    }
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 16: transitive base-slot cascade for same-directory imports
    # =====================================================================
    Write-Host "Test 16: transitive base-slot cascade for same-directory imports"

    $t16 = Join-Path $tmpDir "t16"
    New-Item -ItemType Directory -Path $t16 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $t16 "deep.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t16 "mid.al") -NoNewline -Value @'
import deep.Base as Base

class Mid(Base) {
    own = 3
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t16 "main.al") -NoNewline -Value @'
import mid.Mid as Mid

<: Mid().Describe()
<: Mid().OwnValue()
<: "
"
'@

    $outBefore16 = run_alang (Join-Path $t16 "main.al")
    assert_output "Before base edit" "13" $outBefore16

    Set-Content -LiteralPath (Join-Path $t16 "deep.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $t16 "main.al") -NoNewline -Value @'
import mid.Mid as Mid

<: Mid().Describe()
<: Mid().OwnValue()
<: Mid().Extra()
<: "
"
'@

    $outAfter16 = run_alang (Join-Path $t16 "main.al")
    $outCache16 = run_alang (Join-Path $t16 "main.al")
    assert_output "After transitive base slot gain" "132" $outAfter16
    assert_output "Cache load after transitive cascade" "132" $outCache16

    # =====================================================================
    # Test 17: base slot removal cascades through module-path imports
    # =====================================================================
    Write-Host "Test 17: base slot removal cascades through module-path imports"

    $liba17 = Join-Path $tmpDir "t17_liba"
    New-Item -ItemType Directory -Path $liba17 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $liba17 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $liba17 "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnB() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t17_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnB()
<: "
"
'@

    $env:AL_MODULE_PATH = $liba17
    $outBefore17 = run_alang (Join-Path $tmpDir "t17_main.al")
    assert_output "Before base edit" "12" $outBefore17

    Set-Content -LiteralPath (Join-Path $liba17 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    $outAfter17 = run_alang_code (Join-Path $tmpDir "t17_main.al")
    if ($script:lastCode -ne 0) {
        Write-Host "  PASS Run fails after slot removal (no silent stale child)"
        $global:pass++
    } else {
        Write-Host "  FAIL Run fails after slot removal (no silent stale child)"
        Write-Host "    expected non-zero exit, got 0"
        $global:fail++
    }
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 18: base slot reorder (equal count) must not corrupt writes
    # =====================================================================
    Write-Host "Test 18: base slot reorder must not corrupt writes"

    $liba18 = Join-Path $tmpDir "t18_liba"
    New-Item -ItemType Directory -Path $liba18 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $liba18 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $liba18 "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t18_main.al") -NoNewline -Value @'
import child.Child as Child

c = Child()
c.a = 100
c.b = 200
<: c.Describe()
<: c.Extra()
<: c.OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $liba18
    $outBefore18 = run_alang (Join-Path $tmpDir "t18_main.al")
    assert_output "Before reorder" "1002009" $outBefore18

    Set-Content -LiteralPath (Join-Path $liba18 "base.al") -NoNewline -Value @'
class Base {
    b = 2
    a = 1
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    $outAfter18 = run_alang (Join-Path $tmpDir "t18_main.al")
    $outCache18 = run_alang (Join-Path $tmpDir "t18_main.al")
    assert_output "After slot reorder" "1002009" $outAfter18
    assert_output "Cache load after slot reorder" "1002009" $outCache18
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 19: base slot default literal change cascades
    # =====================================================================
    Write-Host "Test 19: base slot default literal change cascades"

    $liba19 = Join-Path $tmpDir "t19_liba"
    New-Item -ItemType Directory -Path $liba19 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $liba19 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $liba19 "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t19_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $liba19
    $outBefore19 = run_alang (Join-Path $tmpDir "t19_main.al")
    assert_output "Before default change" "19" $outBefore19

    Set-Content -LiteralPath (Join-Path $liba19 "base.al") -NoNewline -Value @'
class Base {
    a = 5
    function Describe() {
        return a
    }
}
'@

    $outAfter19 = run_alang (Join-Path $tmpDir "t19_main.al")
    $outCache19 = run_alang (Join-Path $tmpDir "t19_main.al")
    assert_output "After default change" "59" $outAfter19
    assert_output "Cache load after default change" "59" $outCache19
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 20: entry file unmodified while the base changes
    # =====================================================================
    Write-Host "Test 20: entry file unmodified while the base changes"

    $liba20 = Join-Path $tmpDir "t20_liba"
    New-Item -ItemType Directory -Path $liba20 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $liba20 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $liba20 "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t20_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $liba20
    $outBefore20 = run_alang (Join-Path $tmpDir "t20_main.al")
    assert_output "Before base edit" "19" $outBefore20

    Set-Content -LiteralPath (Join-Path $liba20 "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a + b
    }
}
'@

    $outAfter20 = run_alang (Join-Path $tmpDir "t20_main.al")
    $outCache20 = run_alang (Join-Path $tmpDir "t20_main.al")
    assert_output "After base change (entry untouched)" "39" $outAfter20
    assert_output "Cache load after base change" "39" $outCache20
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 21: canonical module ids pin the resolved file across env switches
    # =====================================================================
    Write-Host "Test 21: canonical module ids pin the resolved file across env switches"

    $root21a = Join-Path $tmpDir "t21_root1"
    $root21b = Join-Path $tmpDir "t21_root2"
    New-Item -ItemType Directory -Path $root21a -Force | Out-Null
    New-Item -ItemType Directory -Path $root21b -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $root21a "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $root21a "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $root21b "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a + b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $tmpDir "t21_main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = $root21a
    $outRoot1 = run_alang (Join-Path $tmpDir "t21_main.al")
    assert_output "Resolve from root1" "19" $outRoot1

    $env:AL_MODULE_PATH = $root21b
    $outRoot2 = run_alang (Join-Path $tmpDir "t21_main.al")
    $outRoot2Cache = run_alang (Join-Path $tmpDir "t21_main.al")
    assert_output "After root switch (id pins root1)" "19" $outRoot2
    assert_output "Cache load after root switch (id pins root1)" "19" $outRoot2Cache
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

    # =====================================================================
    # Test 22: native module dependency keeps the cache stable
    # =====================================================================
    Write-Host "Test 22: native module dependency keeps the cache stable"

    $t22 = Join-Path $tmpDir "t22"
    New-Item -ItemType Directory -Path $t22 -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $t22 "helper.al") -NoNewline -Value @'
import json

function encode(x) {
    return json.dumps(x)
}
'@

    Set-Content -LiteralPath (Join-Path $t22 "main.al") -NoNewline -Value @'
import helper

<: helper.encode([1, 2, 3])
<: "
"
'@

    $outFresh22 = run_alang (Join-Path $t22 "main.al")
    $outCached22 = run_alang (Join-Path $t22 "main.al")
    assert_output "Fresh run with native import" "[1,2,3]" $outFresh22
    assert_output "Cached run with native import" "[1,2,3]" $outCached22

    # =====================================================================
    # Test 23: multi-root module path cascade with entry-escaped ids
    # =====================================================================
    Write-Host "Test 23: multi-root module path cascade with entry-escaped ids"

    $app23 = Join-Path $tmpDir "app23"
    $r23a = Join-Path $tmpDir "t23_r1"
    $r23b = Join-Path $tmpDir "t23_r2"
    New-Item -ItemType Directory -Path $app23 -Force | Out-Null
    New-Item -ItemType Directory -Path $r23a -Force | Out-Null
    New-Item -ItemType Directory -Path $r23b -Force | Out-Null

    Set-Content -LiteralPath (Join-Path $r23b "base.al") -NoNewline -Value @'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
'@

    Set-Content -LiteralPath (Join-Path $r23a "child.al") -NoNewline -Value @'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
'@

    Set-Content -LiteralPath (Join-Path $app23 "main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "
"
'@

    $env:AL_MODULE_PATH = "$r23a;$r23b"
    $outBefore23 = run_alang (Join-Path $app23 "main.al")
    assert_output "Before base edit (multi-root)" "19" $outBefore23

    $childAlc23 = Join-Path $app23 ".alc\__alc_parent_dir__\t23_r1\child.alc"
    $mtChild23Before = mtime_of $childAlc23

    Set-Content -LiteralPath (Join-Path $r23b "base.al") -NoNewline -Value @'
class Base {
    a = 1
    b = 2
    function Describe() {
        return a
    }
    function Extra() {
        return b
    }
}
'@

    Set-Content -LiteralPath (Join-Path $app23 "main.al") -NoNewline -Value @'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: Child().Extra()
<: "
"
'@

    Start-Sleep -Seconds 1

    $outAfter23 = run_alang (Join-Path $app23 "main.al")
    $outCache23 = run_alang (Join-Path $app23 "main.al")
    assert_output "After base slot gain (multi-root)" "192" $outAfter23
    assert_output "Cache load after slot gain (multi-root)" "192" $outCache23

    $mtChild23After = mtime_of $childAlc23
    if ($mtChild23After -gt $mtChild23Before) {
        Write-Host "  PASS Marker-path child cache refreshed"
        $global:pass++
    } else {
        Write-Host "  FAIL Marker-path child cache refreshed"
        Write-Host "    mtime before: $mtChild23Before after: $mtChild23After"
        $global:fail++
    }
    Remove-Item Env:AL_MODULE_PATH -ErrorAction SilentlyContinue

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
