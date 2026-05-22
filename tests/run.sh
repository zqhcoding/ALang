#!/bin/bash
# Run all tests in the tests directory
# Usage: bash tests/run.sh [options]
#   Options are passed directly to alang (e.g., --bytecode-cache=disable)
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Find project root (tests directory is at project root level)
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"

# Default binary path relative to project root
if [ -z "$ALANG_BIN" ]; then
    ALANG_BIN="$PROJECT_ROOT/build/lang/alang"
fi

# Combine environment variable options with command line options
ALANG_OPTS="${ALANG_OPTS:-} $*"

echo "========================================="
echo "  A-Lang Test Suite"
echo "========================================="
echo "Project root: $PROJECT_ROOT"
echo "Binary: $ALANG_BIN"
if [ -n "$ALANG_OPTS" ]; then
    echo "Options: $ALANG_OPTS"
fi
echo

FAILED_TESTS=()
TOTAL_TESTS=0
PASSED_TESTS=0

# Run tests from subdirectories (ordered)
for category in basic operators control_flow functions array string class module io exception graph error integration; do
    subdir="$SCRIPT_DIR/$category"
    if [ -d "$subdir" ]; then
        echo "Running tests in: $category"
        echo "-----------------------------------------"

        for test_file in "$subdir"/test_*.al; do
            if [ -f "$test_file" ]; then
                test_name=$(basename "$test_file")
                TOTAL_TESTS=$((TOTAL_TESTS + 1))

                echo -n "  Running: $test_name ... "

                if $ALANG_BIN $ALANG_OPTS "$test_file" > /dev/null 2>&1; then
                    echo "✓ PASS"
                    PASSED_TESTS=$((PASSED_TESTS + 1))
                else
                    echo "✗ FAIL"
                    FAILED_TESTS+=("$category/$test_name")
                fi
            fi
        done
        echo
    fi
done

echo "========================================="
echo "  Summary"
echo "========================================="
echo "Total: $TOTAL_TESTS, Passed: $PASSED_TESTS, Failed: ${#FAILED_TESTS[@]}"

if [ ${#FAILED_TESTS[@]} -eq 0 ]; then
    echo "✓ All tests passed!"
    exit 0
else
    echo "✗ Failed tests:"
    for test in "${FAILED_TESTS[@]}"; do
        echo "  - $test"
    done
    exit 1
fi