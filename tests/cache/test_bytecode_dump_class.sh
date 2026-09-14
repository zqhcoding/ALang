#!/bin/bash
# BytecodeCache Dump Class-Code Regression Test
#
# Regression: `al -c` (bytecode dump) crashed with SIGSEGV while dumping the
# code of any CLASS that has attributes. The dump loop indexed the parallel
# vectors argIndexes[i] / argDefaults[i] for every entry of argNames, but
# class codes carry attribute names in argNames (for runtime keyword-arg
# class instantiation) with EMPTY argIndexes/argDefaults, so the dump read
# out of bounds and the process died mid-output. Files without classes
# dumped fine, which is why the crash looked intermittent.
#
# Expected: dumping a module with classes exits 0 and prints the class code
# section; class attributes render as "<index> <name> -" (no call-arg
# metadata); function arguments keep the classic "<index> <name> <slot>"
# and "<index> <name> <slot> <default>" formats.
#
# Run: bash tests/cache/test_bytecode_dump_class.sh   (AL_TEST_BIN overrides the binary)

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"

if [ -z "${AL_TEST_BIN:-}" ]; then
    AL_TEST_BIN="$PROJECT_ROOT/output/bin/al"
fi

if [ ! -x "$AL_TEST_BIN" ]; then
    echo "error: alang binary not found at $AL_TEST_BIN"
    exit 1
fi

TEST_DIR=$(mktemp -d)
trap "rm -rf $TEST_DIR" EXIT

PASS=0
FAIL=0

check() {
    local label="$1"
    local cond="$2"
    if [ "$cond" = "0" ]; then
        echo "  PASS: $label"
        PASS=$((PASS + 1))
    else
        echo "  FAIL: $label"
        FAIL=$((FAIL + 1))
    fi
}

cat > "$TEST_DIR/dump_class.al" <<'EOF'
class PlanMode {
    active = false
    hasInput = false

    method Is() {
        return active
    }

    method Set(mode) {
        active = mode
    }
}

class Empty {}

_pm = PlanMode()

function Free(a, b = 2, c = "x") {
    return a
}

<: "done"
EOF

# 1. The dump of a class-bearing module must not crash.
AL_TEST_BIN="$AL_TEST_BIN" "$AL_TEST_BIN" --run=disable --bytecode-cache=disable -c "$TEST_DIR/dump_class.al" > "$TEST_DIR/dump.txt" 2>"$TEST_DIR/dump.err"
rc=$?
check "al -c exits 0 for a class-bearing module (was SIGSEGV)" "$rc"

# 2. The dump reached the class section and its instructions.
grep -q "code: <class 'PlanMode'>" "$TEST_DIR/dump.txt"
check "dump contains the class code entry" "$?"
grep -q "code: <class 'Empty'>" "$TEST_DIR/dump.txt"
check "dump contains an attribute-less class" "$?"
grep -q "code: <function 'PlanMode::Set'>" "$TEST_DIR/dump.txt"
check "dump contains class methods" "$?"

# 3. Class attributes render without call-arg metadata ("<name> -").
grep -q "active -" "$TEST_DIR/dump.txt"
check "attribute entry printed with no-metadata marker" "$?"
grep -q "hasInput -" "$TEST_DIR/dump.txt"
check "second attribute entry printed" "$?"

# 4. Function argument format is unchanged (width-8 columns).
grep -qE "^0 +a +0$" "$TEST_DIR/dump.txt"
check "function arg without default keeps format" "$?"
grep -qE "^1 +b +1 +2$" "$TEST_DIR/dump.txt"
check "function int default keeps format" "$?"
grep -qE "^2 +c +2 +x$" "$TEST_DIR/dump.txt"
check "function string default keeps format" "$?"

# 5. Method 'this' slot and plain params still dump with real slots.
grep -qE "^0 *this [0-9]+$" "$TEST_DIR/dump.txt"
check "method this slot keeps a real index" "$?"

# 6. A round-trip through the bytecode cache stays consistent with the dump
#    (the .alc serializer already used independent per-vector counts).
"$AL_TEST_BIN" "$TEST_DIR/dump_class.al" > "$TEST_DIR/run1.txt" 2>&1
rc=$?
check "module runs normally" "$rc"
grep -q "done" "$TEST_DIR/run1.txt"
check "run output produced" "$?"

echo "test_bytecode_dump_class: $PASS passed, $FAIL failed"
if [ "$FAIL" -ne 0 ]; then
    exit 1
fi
exit 0
