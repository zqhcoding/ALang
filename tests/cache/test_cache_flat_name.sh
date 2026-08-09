#!/bin/bash
# BytecodeCache Flat-Name Regression Suite
#
# Reproduces / regression-guards the module-identity bug in the bytecode cache.
#
# Root cause: the canonical module name is derived relative to the ENTRY
# script's directory (compiler.cc Compiler::CompileImport). For modules whose
# source file is NOT under the entry directory, the name falls back to the
# module basename only, dropping path segments:
#
#   import ../../agent/core  (entry in tests/unit/)  -> canonical name "core"
#
# The same physical file gets a different identity depending on which entry
# imports it, and the name is persisted in the .alc cache header, emitted into
# Inst_ImportModule bytecode, and used by the VM to re-resolve modules at
# runtime. Once the main .alc cache is hit on a later run, the flattened name
# cannot be resolved back to a file, producing "module '...' not found".
#
# Expected (correct) behaviour asserted here:
#   - A nested entry importing a module from outside its directory tree must
#     produce the same output on a cache-hit re-run as on the first run.
#   - A second entry in the same directory reusing a cached shared module must
#     still resolve that module's transitive dependencies.
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"

if [ -z "${ALANG_BIN:-}" ]; then
    ALANG_BIN="$PROJECT_ROOT/output/bin/alang"
fi
if [ ! -x "$ALANG_BIN" ]; then
    ALANG_BIN="$PROJECT_ROOT/output/bin/al"
fi
if [ ! -x "$ALANG_BIN" ]; then
    echo "error: alang binary not found (set ALANG_BIN)"
    exit 1
fi

TEST_DIR=$(mktemp -d)
trap "rm -rf $TEST_DIR" EXIT

cp -r "$SCRIPT_DIR/flat_name/." "$TEST_DIR/"

PASS=0
FAIL=0

check() {
    local label="$1"
    local expected="$2"
    local actual="$3"
    if [ "$expected" = "$actual" ]; then
        echo "  PASS  $label"
        PASS=$((PASS + 1))
    else
        echo "  FAIL  $label"
        echo "    expected: |$expected|"
        echo "    actual:   |$actual|"
        FAIL=$((FAIL + 1))
    fi
}

run_entry() {
    local dir="$1"
    local file="$2"
    (cd "$dir" && "$ALANG_BIN" "$file" 2>&1)
}

# =====================================================================
# Scenario 1: root-level entry (identity keeps the "agent/core" prefix)
# =====================================================================
echo "Scenario 1: root-level entry (canonical name 'agent/core')"
OUT_ROOT_1=$(run_entry "$TEST_DIR" "root_main.al")
OUT_ROOT_2=$(run_entry "$TEST_DIR" "root_main.al")
check "root entry fresh run" "root:7:7" "$OUT_ROOT_1"
check "root entry cache-hit re-run" "$OUT_ROOT_1" "$OUT_ROOT_2"

# =====================================================================
# Scenario 2: nested entry (identity flattened to "core")
# =====================================================================
echo ""
echo "Scenario 2: nested entry 'tests/unit' importing ../../agent/core"
OUT_NESTED_1=$(run_entry "$TEST_DIR/tests/unit" "main.al")
check "nested entry fresh run" "nested:7:7" "$OUT_NESTED_1"
OUT_NESTED_2=$(run_entry "$TEST_DIR/tests/unit" "main.al")
check "nested entry cache-hit re-run matches" "$OUT_NESTED_1" "$OUT_NESTED_2"

# =====================================================================
# Scenario 3: same-dir second entry (transitive dep of cached module)
# =====================================================================
echo ""
echo "Scenario 3: second entry in same dir reusing cached shared module"
cat > "$TEST_DIR/tests/unit/other.al" <<'EOF'
import ../../agent/core

<: "other:" + str(core.get() + 1)
<: "\n"
EOF
OUT_OTHER=$(run_entry "$TEST_DIR/tests/unit" "other.al")
check "second entry output" "other:8" "$OUT_OTHER"

# =====================================================================
# Summary
# =====================================================================
echo ""
echo "========================================="
echo "  Cache Flat-Name Summary"
echo "========================================="
echo "Passed: $PASS, Failed: $FAIL"

if [ $FAIL -eq 0 ]; then
    exit 0
else
    exit 1
fi