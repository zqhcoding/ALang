#!/bin/bash
# Run all tests in the tests directory
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ALANG_BIN="${ALANG_BIN:-./build/lang/alang}"

echo "========================================="
echo "  A-Lang Test Suite"
echo "========================================="
echo "Binary: $ALANG_BIN"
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

        for test_file in "$subdir"/*.al; do
            if [ -f "$test_file" ]; then
                test_name=$(basename "$test_file")
                TOTAL_TESTS=$((TOTAL_TESTS + 1))

                echo -n "  Running: $test_name ... "

                if $ALANG_BIN "$test_file" > /dev/null 2>&1; then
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

# Also run samples directory tests
samples_dir="$SCRIPT_DIR/samples"
if [ -d "$samples_dir" ]; then
    echo "Running tests in: samples"
    echo "-----------------------------------------"

    # Only run module files that are needed for imports
    for test_file in "$samples_dir"/test_*.al; do
        if [ -f "$test_file" ]; then
            test_name=$(basename "$test_file")
            TOTAL_TESTS=$((TOTAL_TESTS + 1))

            echo -n "  Running: $test_name ... "

            if $ALANG_BIN "$test_file" > /dev/null 2>&1; then
                echo "✓ PASS"
                PASSED_TESTS=$((PASSED_TESTS + 1))
            else
                echo "✗ FAIL"
                FAILED_TESTS+=("samples/$test_name")
            fi
        fi
    done
    echo
fi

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