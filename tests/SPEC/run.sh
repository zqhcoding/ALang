#!/bin/bash
# Run all SPEC validation tests
# Usage: bash tests/SPEC/run.sh [al options]
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"

# Default binary
if [ -z "$AL_TEST_BIN" ]; then
    AL_TEST_BIN="$PROJECT_ROOT/output/bin/al"
fi

# Per-test timeout helper (prevents a single hang from blocking the suite)
if command -v gtimeout &>/dev/null; then
    TIMEOUT_CMD="gtimeout"
elif command -v timeout &>/dev/null; then
    TIMEOUT_CMD="timeout"
else
    TIMEOUT_CMD=""
fi
SPEC_TEST_TIMEOUT="${SPEC_TEST_TIMEOUT:-30}"
timeout_run() {
    local sec="$1"
    shift
    if [ -n "$TIMEOUT_CMD" ]; then
        $TIMEOUT_CMD "$sec" "$@"
    elif command -v perl &>/dev/null; then
        perl -e '
            my ($sec, @cmd) = @ARGV;
            my $pid = fork();
            if ($pid == 0) { exec @cmd; exit 127; }
            $SIG{ALRM} = sub { kill "TERM", $pid; exit 124; };
            alarm $sec;
            waitpid $pid, 0;
            exit(($? >> 8) & 0xff);
        ' "$sec" "$@"
    else
        "$@"
    fi
}

# Build the native test module so native-module SPEC tests (e.g. keyword-arg
# support in §6.3.5) can import testNativeMod, and expose its dir via AL_MODULE_PATH.
NATIVE_MOD_DIR="$PROJECT_ROOT/tests/native_module"
if [ -f "$NATIVE_MOD_DIR/build.sh" ]; then
    (cd "$NATIVE_MOD_DIR" && bash build.sh) > /dev/null 2>&1 || true
    NATIVE_MOD_EXT=".so"
    case "$(uname -s)" in
        Darwin) NATIVE_MOD_EXT=".dylib" ;;
    esac
    ln -sf "test_native_mod${NATIVE_MOD_EXT}" "$NATIVE_MOD_DIR/testNativeMod${NATIVE_MOD_EXT}" 2>/dev/null || true
    export AL_MODULE_PATH="$NATIVE_MOD_DIR${AL_MODULE_PATH:+:$AL_MODULE_PATH}"
fi

# Start a delayed-response HTTP fixture so http-client SPEC tests (§12.3.3)
# can verify per-request timeout semantics deterministically. The fixture is
# an ALang script (dogfooding); the runner stops it on exit.
DELAY_PORT=19199
DELAY_SERVER_PID=""
if [ -f "$SCRIPT_DIR/support/delay_server.al" ] && [ -x "$AL_TEST_BIN" ]; then
    # The support server idles for the whole suite; the sysmon quiescent-pump
    # check would abort it long before the SPEC tests finish. It must never
    # be reaped by the watchdog.
    AL_VM_WATCHDOG=off "$AL_TEST_BIN" "$SCRIPT_DIR/support/delay_server.al" "$DELAY_PORT" > /dev/null 2>&1 &
    DELAY_SERVER_PID=$!
    # Wait for the listener so a slow bind does not race the first client.
    delay_ready=0
    for _ in $(seq 1 50); do
        if (exec 3<>/dev/tcp/127.0.0.1/$DELAY_PORT) 2>/dev/null; then
            exec 3>&- 3<&- 2>/dev/null || true
            delay_ready=1
            break
        fi
        sleep 0.1
    done
    if [ "$delay_ready" != 1 ]; then
        echo "WARNING: delay fixture on :$DELAY_PORT never became reachable; §12.3.3 timeout tests will fail" >&2
    fi
fi
cleanup() {
    if [ -n "$DELAY_SERVER_PID" ]; then
        kill "$DELAY_SERVER_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT

failed_tests=()
total_tests=0
passed_tests=0

while IFS= read -r -d '' test_file; do
    test_name="${test_file#$SCRIPT_DIR/}"
    total_tests=$((total_tests + 1))
    echo -n "  Running: $test_name ... "
    if timeout_run "$SPEC_TEST_TIMEOUT" "$AL_TEST_BIN" "$@" "$test_file" < /dev/null > /dev/null 2>&1; then
        echo "✓ PASS"
        passed_tests=$((passed_tests + 1))
    else
        rc=$?
        if [ "$rc" -eq 124 ]; then
            echo "⏰ TIMEOUT"
        else
            echo "✗ FAIL"
        fi
        failed_tests+=("$test_name")
    fi
done < <(find "$SCRIPT_DIR" -name 'test_*.al' -type f -print0 | sort -z)

echo
echo "========================================="
echo "  SPEC Test Summary"
echo "========================================="
echo "Total: $total_tests, Passed: $passed_tests, Failed: ${#failed_tests[@]}"

if [ ${#failed_tests[@]} -eq 0 ]; then
    echo "✓ All SPEC tests passed!"
    exit 0
else
    echo "✗ Failed tests:"
    for test in "${failed_tests[@]}"; do
        echo "  - $test"
    done
    exit 1
fi
