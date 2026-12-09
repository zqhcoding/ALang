#!/bin/bash
# BytecodeCache Consistency Test Suite
#
# Tests that cache invalidation and reload produces correct output,
# verifying the lifetime safety of string constant pointers across
# all cache scenarios.
#
# Scenarios:
#   1. Basic cache lifecycle (fresh → create → load)
#   2. Cache invalidation — modify module string constant
#   3. Cache invalidation — modify module numeric constant
#   4. Cache invalidation — modify module function body
#   5. Repeated invalidation cycles
#   6. Multiple imported modules — invalidate one
#   7. Module with chr() and string concatenation (ANSI/Unicode-like)
#   8. Invalidate main module (not imported module)
#   9. Both main and imported module invalidated
#
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"

if [ -z "$AL_TEST_BIN" ]; then
    AL_TEST_BIN="$PROJECT_ROOT/output/bin/al"
fi

if [ ! -x "$AL_TEST_BIN" ]; then
    echo "error: alang binary not found at $AL_TEST_BIN"
    exit 1
fi

# Temp directory for test modules (isolated from real test files)
# Module files must be in the same directory as the main file for al's
# module resolution (it searches for moduleName.al relative to the main file)
TEST_DIR=$(mktemp -d)
trap "rm -rf $TEST_DIR" EXIT

PASS=0
FAIL=0

assert_output() {
    local label="$1"
    local expected="$2"
    local actual="$3"

    if [ "$expected" = "$actual" ]; then
        echo "  ✓ $label"
        PASS=$((PASS + 1))
    else
        echo "  ✗ $label"
        echo "    expected: |$expected|"
        echo "    actual:   |$actual|"
        FAIL=$((FAIL + 1))
    fi
}

run_alang() {
    local file="$1"
    $AL_TEST_BIN "$file" 2>/dev/null || true
}

clear_cache() {
    rm -rf "$PROJECT_ROOT/.alc"
}

# =====================================================================
# Test 1: Basic cache lifecycle (fresh → create → load)
# =====================================================================
echo "Test 1: Basic cache lifecycle"

cat > "$TEST_DIR/t1_main.al" <<'EOF'
import t1_helper
<: t1_helper.msg
<: t1_helper.val
<: "\n"
EOF

cat > "$TEST_DIR/t1_helper.al" <<'EOF'
msg = "hello"
val = 42
EOF

clear_cache

OUT_FRESH=$(run_alang "$TEST_DIR/t1_main.al")
OUT_CREATE=$(run_alang "$TEST_DIR/t1_main.al")
OUT_LOAD=$(run_alang "$TEST_DIR/t1_main.al")

assert_output "Fresh run output" "hello42" "$OUT_FRESH"
assert_output "Cache create matches fresh" "$OUT_FRESH" "$OUT_CREATE"
assert_output "Cache load matches fresh" "$OUT_FRESH" "$OUT_LOAD"

# =====================================================================
# Test 2: Cache invalidation — modify module string constant
# =====================================================================
echo "Test 2: Cache invalidation — modify module string constant"

cat > "$TEST_DIR/t2_main.al" <<'EOF'
import t2_helper
<: t2_helper.msg
<: "\n"
EOF

cat > "$TEST_DIR/t2_helper.al" <<'EOF'
msg = "original"
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t2_main.al")

# Modify the module source — cache invalid, recompile from source
# Before the fix, this produced garbled output because StabilizeConstants
# read dangling const char* pointers from a destroyed Compiler
cat > "$TEST_DIR/t2_helper.al" <<'EOF'
msg = "modified"
EOF

OUT_AFTER_INVALIDATE=$(run_alang "$TEST_DIR/t2_main.al")
OUT_NEW_CACHE=$(run_alang "$TEST_DIR/t2_main.al")

assert_output "Before modification" "original" "$OUT_BEFORE"
assert_output "After cache invalidation" "modified" "$OUT_AFTER_INVALIDATE"
assert_output "New cache load" "modified" "$OUT_NEW_CACHE"

# =====================================================================
# Test 3: Cache invalidation — modify module numeric constant
# =====================================================================
echo "Test 3: Cache invalidation — modify module numeric constant"

cat > "$TEST_DIR/t3_main.al" <<'EOF'
import t3_helper
<: t3_helper.val
<: "\n"
EOF

cat > "$TEST_DIR/t3_helper.al" <<'EOF'
val = 100
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t3_main.al")

cat > "$TEST_DIR/t3_helper.al" <<'EOF'
val = 200
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t3_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t3_main.al")

assert_output "Before modification" "100" "$OUT_BEFORE"
assert_output "After invalidation" "200" "$OUT_AFTER"
assert_output "New cache load" "200" "$OUT_CACHE"

# =====================================================================
# Test 4: Cache invalidation — modify module function body
# =====================================================================
echo "Test 4: Cache invalidation — modify module function body"

cat > "$TEST_DIR/t4_main.al" <<'EOF'
import t4_helper
<: t4_helper.compute(5)
<: "\n"
EOF

cat > "$TEST_DIR/t4_helper.al" <<'EOF'
function compute(x) {
    return x * 2
}
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t4_main.al")

cat > "$TEST_DIR/t4_helper.al" <<'EOF'
function compute(x) {
    return x * 3
}
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t4_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t4_main.al")

assert_output "Before modification" "10" "$OUT_BEFORE"
assert_output "After invalidation" "15" "$OUT_AFTER"
assert_output "New cache load" "15" "$OUT_CACHE"

# =====================================================================
# Test 5: Repeated invalidation cycles
# =====================================================================
echo "Test 5: Repeated invalidation cycles"

cat > "$TEST_DIR/t5_main.al" <<'EOF'
import t5_helper
<: t5_helper.label
<: "\n"
EOF

clear_cache

for i in 1 2 3 4 5; do
    cat > "$TEST_DIR/t5_helper.al" <<EOF
label = "cycle$i"
EOF
    OUT=$(run_alang "$TEST_DIR/t5_main.al")
    assert_output "Cycle $i" "cycle$i" "$OUT"
done

# =====================================================================
# Test 6: Multiple imported modules — invalidate one
# =====================================================================
echo "Test 6: Multiple modules — invalidate one"

cat > "$TEST_DIR/t6_main.al" <<'EOF'
import t6_mod_a
import t6_mod_b
<: t6_mod_a.name
<: t6_mod_b.value
<: "\n"
EOF

cat > "$TEST_DIR/t6_mod_a.al" <<'EOF'
name = "alpha"
EOF
cat > "$TEST_DIR/t6_mod_b.al" <<'EOF'
value = 99
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t6_main.al")

# Only modify t6_mod_a, t6_mod_b cache stays valid
cat > "$TEST_DIR/t6_mod_a.al" <<'EOF'
name = "beta"
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t6_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t6_main.al")

assert_output "Before modification" "alpha99" "$OUT_BEFORE"
assert_output "After invalidation (mod_a only)" "beta99" "$OUT_AFTER"
assert_output "New cache load" "beta99" "$OUT_CACHE"

# =====================================================================
# Test 7: Module with chr() and string concatenation (ANSI-like)
# =====================================================================
echo "Test 7: Module with chr() and string concatenation"

cat > "$TEST_DIR/t7_main.al" <<'EOF'
import t7_helper
<: t7_helper.prefix
<: t7_helper.body
<: "\n"
EOF

cat > "$TEST_DIR/t7_helper.al" <<'EOF'
ESC = chr(27)
prefix = ESC + "[31m"
body = "RedText"
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t7_main.al")

# Change color code from [31m (red) to [32m (green)
cat > "$TEST_DIR/t7_helper.al" <<'EOF'
ESC = chr(27)
prefix = ESC + "[32m"
body = "GreenText"
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t7_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t7_main.al")

# ANSI escape codes are non-printable, so we check text parts via grep
assert_output "Contains RedText before" "1" "$(echo "$OUT_BEFORE" | grep -c 'RedText')"
assert_output "Contains GreenText after" "1" "$(echo "$OUT_AFTER" | grep -c 'GreenText')"
assert_output "No RedText after" "0" "$(echo "$OUT_AFTER" | grep -c 'RedText')"
assert_output "Contains GreenText on cache load" "1" "$(echo "$OUT_CACHE" | grep -c 'GreenText')"

# =====================================================================
# Test 8: Invalidate main module (not imported module)
# =====================================================================
echo "Test 8: Invalidate main module"

cat > "$TEST_DIR/t8_main.al" <<'EOF'
<: "version1"
<: "\n"
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t8_main.al")

cat > "$TEST_DIR/t8_main.al" <<'EOF'
<: "version2"
<: "\n"
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t8_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t8_main.al")

assert_output "Before modification" "version1" "$OUT_BEFORE"
assert_output "After invalidation" "version2" "$OUT_AFTER"
assert_output "New cache load" "version2" "$OUT_CACHE"

# =====================================================================
# Test 9: Both main and imported module invalidated
# =====================================================================
echo "Test 9: Both main and imported module invalidated"

cat > "$TEST_DIR/t9_main.al" <<'EOF'
import t9_helper
<: "main_v1_"
<: t9_helper.tag
<: "\n"
EOF

cat > "$TEST_DIR/t9_helper.al" <<'EOF'
tag = "mod_v1"
EOF

clear_cache

OUT_BEFORE=$(run_alang "$TEST_DIR/t9_main.al")

# Modify both files
cat > "$TEST_DIR/t9_main.al" <<'EOF'
import t9_helper
<: "main_v2_"
<: t9_helper.tag
<: "\n"
EOF
cat > "$TEST_DIR/t9_helper.al" <<'EOF'
tag = "mod_v2"
EOF

OUT_AFTER=$(run_alang "$TEST_DIR/t9_main.al")
OUT_CACHE=$(run_alang "$TEST_DIR/t9_main.al")

assert_output "Before modification" "main_v1_mod_v1" "$OUT_BEFORE"
assert_output "After both invalidated" "main_v2_mod_v2" "$OUT_AFTER"
assert_output "New cache load" "main_v2_mod_v2" "$OUT_CACHE"

# =====================================================================
# Test 10: Standalone .alc execution — simple module import
# =====================================================================
echo "Test 10: Standalone .alc execution — simple module import"

cat > "$TEST_DIR/t10_main.al" <<'EOF'
import t10_helper
<: t10_helper.msg
<: t10_helper.val
<: "\n"
EOF

cat > "$TEST_DIR/t10_helper.al" <<'EOF'
msg = "alc_works"
val = 123
EOF

clear_cache

# Run .al first to create .alc cache
OUT_AL=$(run_alang "$TEST_DIR/t10_main.al")

# Verify .al run works
assert_output "t10 .al run" "alc_works123" "$OUT_AL"

# Now rename .al files to simulate .alc-only environment
mv "$TEST_DIR/t10_main.al" "$TEST_DIR/t10_main.al.bak"
mv "$TEST_DIR/t10_helper.al" "$TEST_DIR/t10_helper.al.bak"

# Run .alc file directly
OUT_ALC=$(run_alang "$TEST_DIR/.alc/t10_main.alc")

mv "$TEST_DIR/t10_main.al.bak" "$TEST_DIR/t10_main.al"
mv "$TEST_DIR/t10_helper.al.bak" "$TEST_DIR/t10_helper.al"

assert_output "t10 standalone .alc" "alc_works123" "$OUT_ALC"

# =====================================================================
# Test 11: Standalone .alc execution — hierarchical module import
# =====================================================================
echo "Test 11: Standalone .alc execution — hierarchical module import"

mkdir -p "$TEST_DIR/subpkg"

cat > "$TEST_DIR/t11_main.al" <<'EOF'
import subpkg/t11_helper
<: t11_helper.greet
<: t11_helper.num
<: "\n"
EOF

cat > "$TEST_DIR/subpkg/t11_helper.al" <<'EOF'
greet = "hi_from_sub"
num = 456
EOF

clear_cache

OUT_AL=$(run_alang "$TEST_DIR/t11_main.al")
assert_output "t11 .al run" "hi_from_sub456" "$OUT_AL"

mv "$TEST_DIR/t11_main.al" "$TEST_DIR/t11_main.al.bak"
mv "$TEST_DIR/subpkg/t11_helper.al" "$TEST_DIR/subpkg/t11_helper.al.bak"

OUT_ALC=$(run_alang "$TEST_DIR/.alc/t11_main.alc")

mv "$TEST_DIR/t11_main.al.bak" "$TEST_DIR/t11_main.al"
mv "$TEST_DIR/subpkg/t11_helper.al.bak" "$TEST_DIR/subpkg/t11_helper.al"
rmdir "$TEST_DIR/subpkg" 2>/dev/null || true

assert_output "t11 standalone .alc (hierarchical)" "hi_from_sub456" "$OUT_ALC"

# =====================================================================
# Test 12: Standalone .alc execution — transitive dependencies (A imports B, B imports C)
# =====================================================================
echo "Test 12: Standalone .alc execution — transitive dependencies"

mkdir -p "$TEST_DIR/lib"

cat > "$TEST_DIR/t12_main.al" <<'EOF'
import lib/t12_mid
<: t12_mid.getVal()
<: "\n"
EOF

cat > "$TEST_DIR/lib/t12_mid.al" <<'EOF'
import lib/t12_deep
function getVal() {
    return t12_deep.deepVal
}
EOF

cat > "$TEST_DIR/lib/t12_deep.al" <<'EOF'
deepVal = 789
EOF

clear_cache

OUT_AL=$(run_alang "$TEST_DIR/t12_main.al")
assert_output "t12 .al run" "789" "$OUT_AL"

mv "$TEST_DIR/t12_main.al" "$TEST_DIR/t12_main.al.bak"
mv "$TEST_DIR/lib/t12_mid.al" "$TEST_DIR/lib/t12_mid.al.bak"
mv "$TEST_DIR/lib/t12_deep.al" "$TEST_DIR/lib/t12_deep.al.bak"

OUT_ALC=$(run_alang "$TEST_DIR/.alc/t12_main.alc")

mv "$TEST_DIR/t12_main.al.bak" "$TEST_DIR/t12_main.al"
mv "$TEST_DIR/lib/t12_mid.al.bak" "$TEST_DIR/lib/t12_mid.al"
mv "$TEST_DIR/lib/t12_deep.al.bak" "$TEST_DIR/lib/t12_deep.al"
rmdir "$TEST_DIR/lib" 2>/dev/null || true

assert_output "t12 standalone .alc (transitive)" "789" "$OUT_ALC"

# =====================================================================
# Test 13: base class slot gain cascades through module-path imports
# =====================================================================
# A base class that GAINS a slot changes every subclass's instance
# layout, so the importer's cache dependency fingerprint must cover
# module-path imports (AL_MODULE_PATH resolution) exactly like
# entry-directory-relative ones. A stale subclass -- cached against the
# old base layout -- turns the fresh base method's bare attribute read
# into an AttributeError.

echo "Test 13: base class slot gain cascades through module-path imports"

mkdir -p "$TEST_DIR/t13_liba"

cat > "$TEST_DIR/t13_liba/base.al" <<'EOF'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
EOF

cat > "$TEST_DIR/t13_liba/child.al" <<'EOF'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
EOF

cat > "$TEST_DIR/t13_main.al" <<'EOF'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "\n"
EOF

rm -rf "$TEST_DIR/.alc"
OUT_BEFORE=$(AL_MODULE_PATH="$TEST_DIR/t13_liba" $AL_TEST_BIN "$TEST_DIR/t13_main.al" 2>/dev/null || true)
assert_output "Before base edit" "19" "$OUT_BEFORE"

# The base gains a slot and a method reading it; the child module is
# untouched. The child's cache must invalidate through the dependency
# fingerprint (the entry is recompiled because it changes, but the
# imported child rides its cache).
cat > "$TEST_DIR/t13_liba/base.al" <<'EOF'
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
EOF

cat > "$TEST_DIR/t13_main.al" <<'EOF'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: Child().Extra()
<: "\n"
EOF

OUT_AFTER=$(AL_MODULE_PATH="$TEST_DIR/t13_liba" $AL_TEST_BIN "$TEST_DIR/t13_main.al" 2>/dev/null || true)
OUT_CACHE=$(AL_MODULE_PATH="$TEST_DIR/t13_liba" $AL_TEST_BIN "$TEST_DIR/t13_main.al" 2>/dev/null || true)

assert_output "After base slot gain (module-path import)" "192" "$OUT_AFTER"
assert_output "Cache load after slot gain" "192" "$OUT_CACHE"

# =====================================================================
# Test 14: base class slot gain cascades for same-directory imports
# =====================================================================
# The control for Test 13: the identical edit cascades correctly when
# the imports resolve entry-directory-relative, pinning the gap to the
# module-path resolution shape.

echo "Test 14: base class slot gain cascades for same-directory imports"

mkdir -p "$TEST_DIR/t14"

cat > "$TEST_DIR/t14/base.al" <<'EOF'
class Base {
    a = 1
    function Describe() {
        return a
    }
}
EOF

cat > "$TEST_DIR/t14/child.al" <<'EOF'
import base.Base as Base

class Child(Base) {
    own = 9
    function OwnValue() {
        return own
    }
}
EOF

cat > "$TEST_DIR/t14/main.al" <<'EOF'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: "\n"
EOF

OUT_BEFORE14=$(run_alang "$TEST_DIR/t14/main.al")
assert_output "Before base edit" "19" "$OUT_BEFORE14"

cat > "$TEST_DIR/t14/base.al" <<'EOF'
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
EOF

cat > "$TEST_DIR/t14/main.al" <<'EOF'
import child.Child as Child

<: Child().Describe()
<: Child().OwnValue()
<: Child().Extra()
<: "\n"
EOF

OUT_AFTER14=$(run_alang "$TEST_DIR/t14/main.al")
OUT_CACHE14=$(run_alang "$TEST_DIR/t14/main.al")

assert_output "After base slot gain (same-directory import)" "192" "$OUT_AFTER14"
assert_output "Cache load after slot gain" "192" "$OUT_CACHE14"

# =====================================================================
# Summary
# =====================================================================
echo ""
echo "========================================="
echo "  Cache Consistency Test Summary"
echo "========================================="
echo "Passed: $PASS, Failed: $FAIL"

if [ $FAIL -eq 0 ]; then
    echo "✓ All cache consistency tests passed!"
    exit 0
else
    echo "✗ Some tests failed!"
    exit 1
fi