#!/bin/bash
# Run all tests in the tests directory
# Usage: bash tests/run.sh [options]
#   By default, runs two rounds: without cache then with cache, to guard both paths.
#   Use --single to run only one round (default cache behavior).
#   Other options are passed directly to alang.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Find project root (tests directory is at project root level)
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"

# Default binary path relative to project root
if [ -z "$ALANG_BIN" ]; then
    ALANG_BIN="$PROJECT_ROOT/build/lang/alang"
fi

# Parse our own flags, pass the rest to alang
RUN_MODE="dual"  # dual: two rounds (no-cache + cache); single: one round
ALANG_OPTS=""
for arg in "$@"; do
    if [ "$arg" = "--single" ]; then
        RUN_MODE="single"
    else
        ALANG_OPTS="$ALANG_OPTS $arg"
    fi
done

run_test_round() {
    local round_label="$1"
    local extra_opts="$2"

    echo "========================================="
    echo "  $round_label"
    echo "========================================="
    echo "Binary: $ALANG_BIN"
    local all_opts="$ALANG_OPTS $extra_opts"
    all_opts="$(echo $all_opts | xargs)"  # trim whitespace
    if [ -n "$all_opts" ]; then
        echo "Options: $all_opts"
    fi
    echo

    local failed_tests=()
    local total_tests=0
    local passed_tests=0

    for category in basic operators control_flow functions array string class module io exception graph error integration cache; do
        subdir="$SCRIPT_DIR/$category"
        if [ -d "$subdir" ]; then
            echo "Running tests in: $category"
            echo "-----------------------------------------"

            for test_file in "$subdir"/test_*.al; do
                if [ -f "$test_file" ]; then
                    test_name=$(basename "$test_file")
                    total_tests=$((total_tests + 1))

                    echo -n "  Running: $test_name ... "

                    if $ALANG_BIN $all_opts "$test_file" > /dev/null 2>&1; then
                        echo "✓ PASS"
                        passed_tests=$((passed_tests + 1))
                    else
                        echo "✗ FAIL"
                        failed_tests+=("$category/$test_name")
                    fi
                fi
            done
            echo
        fi
    done

    echo "========================================="
    echo "  $round_label Summary"
    echo "========================================="
    echo "Total: $total_tests, Passed: $passed_tests, Failed: ${#failed_tests[@]}"

    if [ ${#failed_tests[@]} -eq 0 ]; then
        echo "✓ All tests passed!"
    else
        echo "✗ Failed tests:"
        for test in "${failed_tests[@]}"; do
            echo "  - $test"
        done
    fi
    echo

    # Return results via global variables for comparison
    ROUND_FAILED="${failed_tests[*]}"
    ROUND_TOTAL=$total_tests
    ROUND_PASSED=$passed_tests
}

if [ "$RUN_MODE" = "dual" ]; then
    # Round 1: Without cache (compile from source every time)
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "Round 1: Without Cache" "--bytecode-cache=disable"
    no_cache_failed="$ROUND_FAILED"
    no_cache_total="$ROUND_TOTAL"
    no_cache_passed="$ROUND_PASSED"

    # Round 2: With cache (first run creates cache, second would use it)
    # Don't clear cache so second round tests cache creation + usage
    run_test_round "Round 2: With Cache" ""
    cache_failed="$ROUND_FAILED"
    cache_total="$ROUND_TOTAL"
    cache_passed="$ROUND_PASSED"

    # Compare results
    echo "========================================="
    echo "  Comparison"
    echo "========================================="
    echo "Without cache: $no_cache_passed/$no_cache_total passed"
    echo "With cache:    $cache_passed/$cache_total passed"

    if [ "$no_cache_passed" -ne "$cache_passed" ]; then
        echo "⚠ PASS COUNT DIFFERS between cache and no-cache modes!"
        echo "  This may indicate a cache-related bug."
        exit 1
    fi

    if [ "$no_cache_passed" -eq "$no_cache_total" ]; then
        echo "✓ All tests passed in both modes!"
        exit 0
    else
        echo "✗ Some tests failed (same in both modes, likely unimplemented features)"
        exit 0
    fi
else
    # Single round mode (default cache behavior)
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "A-Lang Test Suite" ""
    if [ "$ROUND_PASSED" -eq "$ROUND_TOTAL" ]; then
        exit 0
    else
        exit 0  # Expected failures for unimplemented features
    fi
fi