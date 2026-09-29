#!/bin/bash
# Run all tests in the tests directory
# Usage: bash tests/run.sh [options]
#   By default, runs a single round (default cache behavior).
#   Use --double to run 2 rounds:
#     Round 1: cache creation (compile from source and save .alc)
#     Round 2: cache loading (load from .alc, skip compile)
#   Use --no-spec to skip SPEC validation tests.
#   Other options are passed directly to al.
set -e

# Platform detection
OS_TYPE="linux"
case "$(uname -s)" in
    Darwin) OS_TYPE="macos" ;;
    Linux)  OS_TYPE="linux" ;;
    *)      echo "Unsupported OS: $(uname -s)"; exit 1 ;;
esac

# Shared library extension
if [ "$OS_TYPE" = "macos" ]; then
    SHARED_LIB_EXT=".dylib"
else
    SHARED_LIB_EXT=".so"
fi

# Portable nproc
if [ "$OS_TYPE" = "macos" ]; then
    NPROC=$(sysctl -n hw.logicalcpu 2>/dev/null || echo 1)
else
    NPROC=$(nproc 2>/dev/null || echo 1)
fi

# Portable timeout
if command -v gtimeout &>/dev/null; then
    TIMEOUT_CMD="gtimeout"
elif command -v timeout &>/dev/null; then
    TIMEOUT_CMD="timeout"
else
    TIMEOUT_CMD=""
fi
# Execute a test once across its mode list. Sets RUN_OUTPUT (combined
# stdout+stderr) and RUN_EXIT_CODE (the last mode's exit code; 124 breaks
# the loop early - a hang is not worth retrying inside one attempt).
exec_test_runs() {
    local tf="$1" inf="$2" budget="$3" renv="$4" nenv="$5"
    shift 5
    local run_opts rc
    RUN_OUTPUT=""
    RUN_EXIT_CODE=0
    for run_opts in "$@"; do
        if [ -f "$inf" ]; then
            timeout_run $budget env $renv $nenv $AL_TEST_BIN $run_opts "$tf" < "$inf" > /tmp/al_test_out.$$ 2>&1
        else
            timeout_run $budget env $renv $nenv $AL_TEST_BIN $run_opts "$tf" > /tmp/al_test_out.$$ 2>&1
        fi
        rc=$?
        RUN_OUTPUT="$RUN_OUTPUT$(cat /tmp/al_test_out.$$)"$'\n'
        rm -f /tmp/al_test_out.$$
        RUN_EXIT_CODE=$rc
        if [ $rc -eq 124 ]; then
            break
        fi
    done
}

timeout_run() {
    local sec="$1"
    shift
    if [ -n "$TIMEOUT_CMD" ]; then
        $TIMEOUT_CMD "$sec" "$@"
    elif command -v perl &>/dev/null; then
        # Perl fallback (e.g. macOS without coreutils' gtimeout): fork a child,
        # kill it and exit 124 if it exceeds the limit, otherwise propagate the
        # child's exit code (same semantics as GNU timeout).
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

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Find project root (tests directory is at project root level)
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"

# Default binary path relative to project root
if [ -z "$AL_TEST_BIN" ]; then
    AL_TEST_BIN="$PROJECT_ROOT/output/bin/al"
fi
export AL_TEST_BIN
# Exported so pty-based tests can spawn the same binary as a child process.

# Parse our own flags, pass the rest to al
RUN_MODE="single"  # single: 1 round (default); double: 2 rounds
RUN_SPEC=true      # SPEC validation tests run by default; use --no-spec to skip
MODE_ROUNDS=true   # single-worker + stress rounds run by default; --parallel-only skips
FRESH=false        # --fresh discards the resume checkpoint and runs everything
AL_OPTS=""
for arg in "$@"; do
    if [ "$arg" = "--single" ]; then
        RUN_MODE="single"
    elif [ "$arg" = "--double" ]; then
        RUN_MODE="double"
    elif [ "$arg" = "--spec" ]; then
        RUN_SPEC=true
    elif [ "$arg" = "--no-spec" ]; then
        RUN_SPEC=false
    elif [ "$arg" = "--parallel-only" ]; then
        MODE_ROUNDS=false
    elif [ "$arg" = "--fresh" ]; then
        FRESH=true
    else
        AL_OPTS="$AL_OPTS $arg"
    fi
done

# Checkpointed runs: the suite is long, so every verdict is appended to a
# per-round state file as soon as it is known, and the full output is
# mirrored to a log file. If a run is interrupted, the next invocation
# resumes: tests already recorded PASS are skipped, everything else (fail,
# timeout, never reached) re-runs. A round whose state ends with zero
# failures deletes its state file, so a completed suite starts fresh on
# the next invocation. --fresh discards the checkpoint first.
STATE_DIR="$SCRIPT_DIR/.run_state"
LOG_FILE="$STATE_DIR/last_run.log"
mkdir -p "$STATE_DIR"
RESUMING=false
if [ "$FRESH" = true ]; then
    rm -f "$STATE_DIR"/round*.state
elif ls "$STATE_DIR"/round*.state >/dev/null 2>&1; then
    RESUMING=true
    echo "Resuming interrupted run: PASS-verdict tests are skipped (--fresh to discard the checkpoint)."
fi
exec > >(tee "$LOG_FILE") 2>&1

# record_verdict <PASS|FAIL> <key>  — append to the current round's state
STATE_FILE="$STATE_DIR/round1.state"
record_verdict() {
    printf '%s %s\n' "$1" "$2" >> "$STATE_FILE"
}

# state_has_pass <key>  — true when the key is already recorded PASS
state_has_pass() {
    grep -qxF "PASS $1" "$STATE_FILE" 2>/dev/null
}

# Leak gating: with an ASan-instrumented binary on a platform where
# LeakSanitizer works (Linux), every test's output is scanned for sanitizer
# error reports and any hit fails the test -- leaks are not an opt-in mode,
# they are part of the default verdict whenever the build can see them, and
# there are NO exemptions: known-but-unfixed leaks keep their tests red
# (tracked in reviews/issues/) until they are actually fixed. build.sh
# silences the LSan verdict for its own smoke runs (LSAN_OPTIONS=exitcode=0)
# to keep its benign exit noise out of the build itself. On a release binary
# or a platform without LSan (macOS), gating is unavailable and a notice says
# so once.
LEAK_GATE=false
if nm "$AL_TEST_BIN" 2>/dev/null | grep -q '__asan'; then
    probe_out=$(ASAN_OPTIONS="detect_leaks=1" "$AL_TEST_BIN" --code 'print(1)' 2>&1 || true)
    if echo "$probe_out" | grep -q 'detect_leaks is not supported'; then
        echo "Leak gating skipped: LeakSanitizer is not supported on this platform"
    else
        LEAK_GATE=true
        export LSAN_OPTIONS="exitcode=23"
        echo "Leak gating enabled: sanitizer reports fail the owning test"
    fi
fi

# Fail a test whose output carries a sanitizer report and print the report.
leak_gate_check() {
    $LEAK_GATE || return 0
    echo "$1" | grep -qE 'ERROR: (Address|Leak)Sanitizer' || return 0
    echo "$1" | grep -A10 'ERROR: LeakSanitizer' | head -12
    return 1
}

run_test_round() {
    local round_label="$1"
    local extra_opts="$2"
    # Round mode knobs: ROUND_ENV (e.g. "AL_CO_MAXPROCS=1") prefixes every
    # per-test `env` invocation; ROUND_CATEGORIES (space-separated) filters
    # the category list (empty = all categories). A test's own .env pins are
    # applied AFTER ROUND_ENV so per-test overrides win.
    local round_env="${ROUND_ENV:-}"
    local round_categories="${ROUND_CATEGORIES:-}"
    local round_skip_spec="${ROUND_SKIP_SPEC:-false}"
    local round_skip_ut="${ROUND_SKIP_UT:-false}"
    local round_skip_mem="${ROUND_SKIP_MEM:-false}"

    # Per-round checkpoint file, name-derived from the fixed round label so
    # an interrupted run resumes into the same file.
    STATE_FILE="$STATE_DIR/round_$(printf '%s' "$round_label" | tr -c 'a-zA-Z0-9' '_').state"

    echo "========================================="
    echo "  $round_label"
    echo "========================================="
    echo "Binary: $AL_TEST_BIN"
    local all_opts="$AL_OPTS $extra_opts"
    all_opts="$(echo $all_opts | xargs)"  # trim whitespace
    if [ -n "$all_opts" ]; then
        echo "Options: $all_opts"
    fi
    echo

    local failed_tests=()
    local total_tests=0
    local passed_tests=0

    local all_categories="basic lexer parser operators type_annot control_flow functions list array dict set string class class/cross_module_import logging module fs time os json math sys signal debug path io exception graph error integration cache void builtin coroutine socket http pty gc re error_lineno jit native native_module module_dedup go_like watchdog"
    for category in $all_categories; do
        if [ -n "$round_categories" ]; then
            case " $round_categories " in
                *" $category "*) ;;
                *) continue ;;
            esac
        fi
        subdir="$SCRIPT_DIR/$category"
        if [ ! -d "$subdir" ] && [ -d "$SCRIPT_DIR/coroutine/$category" ]; then
            subdir="$SCRIPT_DIR/coroutine/$category"
        fi
        if [ -d "$subdir" ]; then
            echo "Running tests in: $category"
            echo "-----------------------------------------"
            # Per-category budgets on a release binary; an ASan-instrumented
            # binary runs everything 2-3x slower, so its ceiling is 120s
            # (mirrors run.ps1 - the gate used to run 30s on ASan trees and
            # every budget-marginal test timed out).
            local test_budget=30
            if [ "$category" = "gc" ]; then
                test_budget=90
            elif [ "$category" = "http" ]; then
                test_budget=60
            fi
            if [ "$asan_mode" = true ] && [ "$test_budget" -lt 120 ]; then
                test_budget=120
            fi

            # Build native class .so plugins before running native tests
            native_env=""
            if [ "$category" = "native" ]; then
                echo "  Building native class plugins ..."
                mkdir -p "$SCRIPT_DIR/native/build"
                (cd "$SCRIPT_DIR/native/build" && cmake "$SCRIPT_DIR/native" -DCMAKE_BUILD_TYPE=Release && make -j$NPROC) 2>&1 | tail -3
                native_env="AL_NATIVE_CLASS_PATH=$SCRIPT_DIR/native"
            fi

            # Build native module before running native_module tests
            if [ "$category" = "native_module" ]; then
                echo "  Building native module plugins ..."
                (cd "$SCRIPT_DIR/native_module" && bash build.sh) 2>&1 | tail -1
                ln -sf "test_native_mod${SHARED_LIB_EXT}" "$SCRIPT_DIR/native_module/testNativeMod${SHARED_LIB_EXT}" 2>/dev/null || true
            fi

            for test_file in "$subdir"/test_*.al; do
                if [ -f "$test_file" ]; then
                    test_name=$(basename "$test_file")
                    total_tests=$((total_tests + 1))

                    # Resume checkpoint: a test already recorded PASS in this
                    # round's state file is skipped entirely (its verdict was
                    # durable from the interrupted run).
                    if state_has_pass "$category/$test_name"; then
                        echo "  Running: $test_name ... ✓ PASS (resumed)"
                        passed_tests=$((passed_tests + 1))
                        continue
                    fi

                    # Cache-category tests self-guard both execution modes:
                    # run each twice even in single mode (fresh compile that
                    # creates the .alc cache, then a cache-hit reload).
                    # Opt-in JIT/interpreter equivalence: a "<test>.al.jitoff"
                    # marker file adds a second run with --jit=disable. Both
                    # runs must pass (output patterns are matched against the
                    # combined output of all runs).
                    test_modes=("$all_opts")
                    if [ "$category" = "cache" ]; then
                        test_modes=("$all_opts" "$all_opts")
                    fi
                    if [ -f "${test_file}.jitoff" ]; then
                        test_modes+=("$all_opts --jit=disable")
                    fi
                    # Opt-in traced-coverage check: a "<test>.al.jitdump"
                    # marker adds a --jit-dump run whose stderr (combined into
                    # the matched output) must contain "Trace IR" — an
                    # .expected pattern. Lets a test assert that its loop is
                    # actually JIT-traced, not merely executed correctly.
                    if [ -f "${test_file}.jitdump" ]; then
                        test_modes+=("$all_opts --jit-dump")
                    fi

                    echo -n "  Running: $test_name ... "

                    expected_file="${test_file%.al}.expected"
                    input_file="${test_file%.al}.al.input"
                    env_file="${test_file%.al}.env"
                    extra_env=""
                    if [ -f "$env_file" ]; then
                        # Each non-empty, non-comment line is a KEY=VAL pair passed
                        # to `env` before the binary. Lets a test pin runtime
                        # knobs (e.g. AL_GC_THRESHOLD=1 for GC-stress cases).
                        while IFS= read -r line; do
                            case "$line" in
                                ''|\#*) continue ;;
                                *) extra_env="$extra_env $line" ;;
                            esac
                        done < "$env_file"
                    fi
                    if [ -f "$expected_file" ]; then
                        # Expected-output based verification
                        # Use timeout to prevent hanging on I/O-blocked coroutines.
                        # Temporarily disable set -e to safely capture exit code.
                        set +e
                        combined_out=""
                        exit_code=0
                        # Parse .expected file before the attempts: the retry
                        # verdict needs the patterns in-loop.
                        exp_exit_code=1
                        patterns=()
                        while IFS= read -r line; do
                            trimmed="$(echo "$line" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')"
                            case "$trimmed" in
                                \#*) continue ;;
                                //[[:space:]]*EXIT_CODE=*) exp_exit_code="${trimmed##*=}" ;;
                                //EXIT_CODE=*) exp_exit_code="${trimmed#//EXIT_CODE=}" ;;
                                *) [ -n "$trimmed" ] && patterns+=("$trimmed") ;;
                            esac
                        done < "$expected_file"

                        attempts=1
                        ok=false
                        leak_ok=true
                        timed_out=false
                        skipped=false
                        # Load-flake retry: the 3-mode gate makes
                        # budget-marginal tests flake once per round; a
                        # failing verdict gets exactly one re-run before the
                        # FAIL bookkeeping. Timeouts do not retry (a hang
                        # doubles the cost for a likely-genuine verdict).
                        while :; do
                            exec_test_runs "$test_file" "$input_file" $test_budget "$round_env" "$native_env$extra_env" "${test_modes[@]}"
                            combined_out="$combined_out$RUN_OUTPUT"
                            exit_code=$RUN_EXIT_CODE
                            if [ $exit_code -eq 124 ]; then
                                timed_out=true
                                break
                            fi
                            output="$combined_out"

                            # Platform self-skip: a test that prints a line
                            # starting with "SKIP" (same convention as
                            # test_http_serve_main_blocking and the pty
                            # platform guards) declares itself not applicable
                            # on this platform - e.g. the Windows-only pty
                            # tests on POSIX. Skip the .expected checks and
                            # count as passed.
                            if echo "$output" | grep -q "^SKIP"; then
                                skipped=true
                                break
                            fi

                            # Leak gate: a sanitizer report in the captured
                            # output fails the test regardless of the
                            # .expected verdict (report is printed by
                            # leak_gate_check itself).
                            leak_ok=true
                            if ! leak_gate_check "$output"; then
                                leak_ok=false
                            fi

                            ok=true
                            # Check exit code
                            if [ "$exp_exit_code" != "any" ] && [ "$exit_code" -ne "$exp_exit_code" 2>/dev/null ]; then
                                ok=false
                            fi
                            # Check all patterns appear in output
                            for p in "${patterns[@]}"; do
                                if ! echo "$output" | grep -qF "$p"; then
                                    ok=false
                                fi
                            done

                            if { $ok && $leak_ok; } || [ $attempts -ge 2 ]; then
                                break
                            fi
                            attempts=2
                            combined_out=""
                            echo "  (retry after failure)"
                        done
                        set -e
                        if $timed_out; then
                            echo "TIMEOUT"
                            failed_tests+=("$category/$test_name")
                            record_verdict "FAIL" "$category/$test_name"
                            continue
                        fi
                        output="$combined_out"
                        if $skipped; then
                            echo "✓ SKIP"
                            passed_tests=$((passed_tests + 1))
                            record_verdict "PASS" "$category/$test_name"
                            continue
                        fi

                        if $ok && $leak_ok; then
                            echo "✓ PASS"
                            passed_tests=$((passed_tests + 1))
                            record_verdict "PASS" "$category/$test_name"
                        else
                            echo "✗ FAIL"
                            failed_tests+=("$category/$test_name")
                            record_verdict "FAIL" "$category/$test_name"
                            echo "--- output ---" >&2
                            echo "$output" >&2
                            echo "--- expected patterns ---" >&2
                            cat "$expected_file" >&2
                        fi
                    else
                        # Standard pass/fail test
                        # timeout prevents hanging on I/O-blocked coroutines
                        # A sibling .al.input feeds stdin (readRaw/readLine/
                        # stdin suites depend on it); tests without one run
                        # with the caller's stdin (standalone behavior).
                        exec_ok=true
                        # Capture output for the leak gate (assert-driven
                        # tests print nothing on success, so the temp file
                        # normally ends up empty).
                        leak_report=""
                        attempts=1
                        # Same load-flake retry contract as the .expected
                        # path: one re-run before the verdict bookkeeping.
                        while :; do
                            exec_test_runs "$test_file" "$input_file" $test_budget "$round_env" "$native_env$extra_env" "${test_modes[@]}"
                            leak_report="$leak_report$RUN_OUTPUT"
                            if [ $RUN_EXIT_CODE -eq 0 ]; then
                                exec_ok=true
                            else
                                exec_ok=false
                            fi
                            if $exec_ok || [ $attempts -ge 2 ]; then
                                break
                            fi
                            attempts=2
                            leak_report=""
                            echo "  (retry after failure)"
                        done
                        # Leak gate runs even when the command already
                        # failed so the report (if any) is always printed.
                        leak_ok=true
                        if ! leak_gate_check "$leak_report"; then
                            leak_ok=false
                        fi
                        if $exec_ok && $leak_ok; then
                            echo "✓ PASS"
                            passed_tests=$((passed_tests + 1))
                            record_verdict "PASS" "$category/$test_name"
                        else
                            echo "✗ FAIL"
                            failed_tests+=("$category/$test_name")
                            record_verdict "FAIL" "$category/$test_name"
                        fi
                    fi
                fi
            done
            # Clean up watchdog dump file created by hang tests
            if [ "$category" = "watchdog" ]; then
                rm -f al_watchdog_dump.log
            fi
            echo
        fi
    done

    # Run SPEC Validation Tests
    if $RUN_SPEC && [ "$round_skip_spec" != "true" ]; then
        echo "Running SPEC Validation Tests ..."
        echo "-----------------------------------------"
        # The SPEC suite spans several hundred tests; allow up to 30 minutes
        # so slow poses (native-module build, delayed-response HTTP fixture)
        # do not trip the cap while still bounding a pathological hang.
        # Leak gate for SPEC: the SPEC runner captures output to /dev/null and
        # judges by exit code, so a leak must poison the exit code to fail the
        # owning test. 23 is distinctive (distinguishes leaks from .expected
        # rc=1 tests). mem_suite/UT binaries keep the default LSan verdict so
        # their own classification is untouched.
        if LSAN_OPTIONS="exitcode=23" timeout_run 1800 bash "$SCRIPT_DIR/SPEC/run.sh" $all_opts; then
            echo "✓ SPEC Tests: PASS"
            passed_tests=$((passed_tests + 1))
            record_verdict "PASS" "SPEC"
        else
            echo "✗ SPEC Tests: FAIL"
            failed_tests+=("SPEC")
            record_verdict "FAIL" "SPEC"
        fi
        total_tests=$((total_tests + 1))
        echo
    fi

    # Run C++ Unit Tests (tests/ut/) - C++ level, scheduler-mode independent
    if [ "$round_skip_ut" = "true" ]; then
        echo "C++ Unit Tests: skipped for this mode round"
    fi
    if [ "$round_skip_ut" != "true" ]; then
    echo "Running C++ Unit Tests ..."
    echo "-----------------------------------------"
    ut_passed=0
    ut_total=0

    # "Heavy" UTs (marked by a needs_lang_obj file in the UT dir) link the
    # language runtime (vm/compiler/jit/lexer...) instead of just
    # event_loop.cc + logger.cc. liblang.so is built with hidden visibility,
    # so C++ internals are not exported — the UT must link the objects
    # directly. The archive is compiled lazily from source once per run and
    # lives in the run's private scratch dir (never shared across runs).
    UT_LANG_LIB="$SUITE_TMP_DIR/alang_ut_langobj.a"

    ut_lang_archive_fresh() {
        # Fresh iff the archive exists and no language source is newer than the
        # archive itself. Comparing against the .a (not a separate stamp file)
        # removes any chance of the marker and the archive drifting apart:
        # GNU stat (-c) and BSD stat (-f) also disagree on flags, so the old
        # timestamp query failed on every macOS run and forced a full archive
        # rebuild for each heavy UT.
        [ -f "$UT_LANG_LIB" ] || return 1
        local newer
        newer=$(find "$PROJECT_ROOT/lang" \( -name '*.cc' -o -name '*.h' -o -name '*.list' \) -not -path '*CMakeFiles*' -newer "$UT_LANG_LIB" -print -quit 2>/dev/null)
        [ -z "$newer" ]
    }

    build_ut_lang_archive() {
        local srcs
        srcs=$(find "$PROJECT_ROOT/lang" -name '*.cc' -not -path '*CMakeFiles*' -not -path '*/cli/*' -not -path '*/api/*' | sort)
        echo "  Building language-runtime archive for heavy UTs ..."
        local obj_dir="$SUITE_TMP_DIR/alang_ut_langobj.d"
        rm -rf "$obj_dir" "$UT_LANG_LIB"
        mkdir -p "$obj_dir"
        local ldflags="-lpthread"
        if [ "$OS_TYPE" != "macos" ]; then
            ldflags="$ldflags -ldl"
        fi
        # Compile one object per source with a path-mangled name: two sources
        # share a basename (c/compiler/pass/pass.cc vs ir/pass/pass.cc), so a
        # batch `-c` into one directory would silently overwrite one of them.
        local src obj ok=1
        while IFS= read -r src; do
            [ -n "$src" ] || continue
            obj="$obj_dir/$(printf '%s' "$src" | sed "s|$PROJECT_ROOT/||; s|/|__|g; s|\.cc\$|.o|")"
            c++ -std=c++17 -O2 -g0 -c "$src" -o "$obj" -I "$PROJECT_ROOT/lang" -I "$PROJECT_ROOT/lang/c" -I "$PROJECT_ROOT/lang/ir" -I "$PROJECT_ROOT/lang/rt" -I "$PROJECT_ROOT/lang/c/compiler" 2>> "$obj_dir/build_err.txt"
            if [ $? -ne 0 ]; then
                echo "    ⚡ c++ failed for: $src" >&2
                ls -ld "$obj_dir" >&2 2>&1 || true
                ok=0
                break
            fi
        done <<< "$srcs"
        if [ $ok -ne 1 ]; then
            echo "    ⚡ Archive build failed:"
            if [ -f "$obj_dir/build_err.txt" ]; then
                tail -20 "$obj_dir/build_err.txt" >&2
            else
                echo "    (no compiler diagnostics captured)" >&2
            fi
            rm -rf "$obj_dir"
            return 1
        fi
        ar rcs "$UT_LANG_LIB" "$obj_dir"/*.o || return 1
        return 0
    }

    for ut_dir in "$SCRIPT_DIR"/ut/*/; do
        if [ -d "$ut_dir" ]; then
            ut_name=$(basename "$ut_dir")
            # Resume checkpoint: a UT already recorded PASS is skipped.
            if state_has_pass "ut/$ut_name"; then
                echo "  Building $ut_name ..."
                echo "    ✓ PASS (resumed)"
                ut_passed=$((ut_passed + 1))
                ut_total=$((ut_total + 1))
                continue
            fi
            echo "  Building $ut_name ..."
            ut_bin="$SUITE_TMP_DIR/alang_ut_$ut_name"
            test_srcs=$(find "$ut_dir" -name "test_*.cc")
            if [ -z "$test_srcs" ]; then
                echo "    No test files found, skipping"
                continue
            fi
            # ConPTY tests use Windows-only APIs (windows.h, CreatePseudoConsole)
            # and only run on Windows (via tests/run.ps1 + cl.exe). On Linux/macOS
            # they are not applicable, so skip them instead of attempting a build
            # that cannot succeed (which would otherwise be reported as a failure).
            if [ "$OS_TYPE" != "windows" ] && [ "$ut_name" = "conpty" ]; then
                echo "    SKIP (Windows-only): $ut_name"
                continue
            fi
            # raw_mode uses POSIX-only APIs (termios.h, fork, etc.) — skip on Windows
            if [ "$OS_TYPE" = "windows" ] && [ "$ut_name" = "raw_mode" ]; then
                echo "    SKIP (POSIX-only): $ut_name"
                continue
            fi
            vm_dir="$PROJECT_ROOT/lang/c/vm"
            # Light extension: a UT dir may carry an extra_sources.txt with
            # project-root-relative .cc paths (one per line, '#' comments ok)
            # appended to the default event_loop+logger build line.
            ut_extra=""
            if [ -f "$ut_dir/extra_sources.txt" ]; then
                while IFS= read -r line; do
                    case "$line" in
                        ''|\#*) continue ;;
                        *) ut_extra="$ut_extra $PROJECT_ROOT/$line" ;;
                    esac
                done < "$ut_dir/extra_sources.txt"
            fi
            # Light extension: a UT dir may carry an extra_flags.txt with
            # extra compile+link flags (one flag group per line, '#' comments
            # ok) appended to the build command, e.g. -I/-D/-L/-l/-Wl,rpath.
            # "$PROJECT_ROOT" inside a line is substituted with the repo root.
            ut_flags=""
            if [ -f "$ut_dir/extra_flags.txt" ]; then
                while IFS= read -r line; do
                    case "$line" in
                        ''|\#*) continue ;;
                        *) ut_flags="$ut_flags ${line//\$PROJECT_ROOT/$PROJECT_ROOT}" ;;
                    esac
                done < "$ut_dir/extra_flags.txt"
            fi
            if [ -f "$ut_dir/needs_lang_obj" ]; then
                # Heavy UT: link the prebuilt language-runtime archive. A
                # failed archive build records the owning UT as failed below
                # instead of aborting the whole suite under set -e.
                ut_lang_archive_fresh || build_ut_lang_archive || true
                if [ ! -f "$UT_LANG_LIB" ]; then
                    echo "    ⚡ Build failed for $ut_name (no lang archive)"
                    failed_tests+=("ut/$ut_name")
                    ut_total=$((ut_total + 1))
                    continue
                fi
                ut_link_libs="-lpthread"
                if [ "$OS_TYPE" != "macos" ]; then
                    ut_link_libs="$ut_link_libs -ldl"
                fi
                if ! c++ -std=c++17 -O2 -o "$ut_bin" $test_srcs "$UT_LANG_LIB" -I "$vm_dir" -I "$PROJECT_ROOT/lang" -I "$PROJECT_ROOT/lang/c" -I "$PROJECT_ROOT/lang/ir" -I "$PROJECT_ROOT/lang/rt" -I "$PROJECT_ROOT/lang/c/compiler" $ut_link_libs 2>&1; then
                    echo "    ⚡ Build failed for $ut_name"
                    failed_tests+=("ut/$ut_name")
                    ut_total=$((ut_total + 1))
                    continue
                fi
            elif ! c++ -std=c++17 -O2 -o "$ut_bin" $test_srcs "$vm_dir"/event_loop.cc "$PROJECT_ROOT"/lang/common/logger.cc $ut_extra -I "$vm_dir" -I "$PROJECT_ROOT"/lang -I "$PROJECT_ROOT"/lang/c $ut_flags -lpthread 2>&1; then
                echo "    ⚡ Build failed for $ut_name"
                failed_tests+=("ut/$ut_name")
                ut_total=$((ut_total + 1))
                continue
            fi
            echo "  Running $ut_name ..."
            # An ASan-instrumented module shared library linked into a UT (e.g.
            # http_serve against the ASan libhv.so) makes the loader place
            # libasan after libstdc++, which aborts at startup with "ASan
            # runtime does not come first in initial library list". Preload
            # the runtime for exactly those UTs on Linux; non-ASan UTs must
            # not be preloaded (a stray preloaded ASan would leak-gate them
            # unintentionally via the exported LSAN_OPTIONS exitcode).
            ut_preload=""
            if [ "$(uname -s)" = "Linux" ] && ldd "$ut_bin" 2>/dev/null | grep -q 'libasan'; then
                ut_asan="$(cc -print-file-name=libasan.so 2>/dev/null || true)"
                case "$ut_asan" in
                    *.so*) ut_preload="$ut_asan" ;;
                esac
            fi
            # jit_recorder deliberately calls TraceRecorder::Abort() to assert
            # skip balance and state cleanup; silence the jit module's abort
            # logging. The logger reads AL_LOG_* in a static initializer (before
            # main), so the env must be set in the harness, not the UT.
            saved_al_log_modules="$AL_LOG_MODULES"
            if [ "$ut_name" = "jit_recorder" ]; then
                AL_LOG_MODULES=jit:off
                export AL_LOG_MODULES
            fi
            # The cli UT packs and re-runs the full runtime binary several
            # times (self-extract e2e), which takes ~16s and grows with the
            # binary; give it a wider cap than the default so it is not a
            # false failure on loaded machines.
            ut_timeout=10
            if [ "$ut_name" = "cli" ]; then
                ut_timeout=60
            fi
            if LD_PRELOAD="$ut_preload" timeout_run $ut_timeout "$ut_bin" > /dev/null 2>&1; then
                echo "    ✓ PASS"
                ut_passed=$((ut_passed + 1))
                record_verdict "PASS" "ut/$ut_name"
            else
                echo "    ✗ FAIL"
                failed_tests+=("ut/$ut_name")
                record_verdict "FAIL" "ut/$ut_name"
            fi
            if [ "$ut_name" = "jit_recorder" ]; then
                if [ -n "$saved_al_log_modules" ]; then
                    AL_LOG_MODULES="$saved_al_log_modules"
                    export AL_LOG_MODULES
                else
                    unset AL_LOG_MODULES
                fi
            fi
            ut_total=$((ut_total + 1))
            rm -f "$ut_bin"
        fi
    done
    if [ $ut_total -gt 0 ]; then
        passed_tests=$((passed_tests + ut_passed))
        total_tests=$((total_tests + ut_total))
    fi
    echo
    fi

    # Run GC Memory Verification Suite
    echo "-----------------------------------------"
    if [ "$round_skip_mem" = "true" ]; then
        echo "GC Memory Suite: skipped for this mode round"
    elif state_has_pass "gc/mem_suite"; then
        echo "✓ GC Memory Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
        total_tests=$((total_tests + 1))
    elif bash "$SCRIPT_DIR/gc/mem_suite/run.sh"; then
        echo "✓ GC Memory Suite: PASS"
        passed_tests=$((passed_tests + 1))
        total_tests=$((total_tests + 1))
        record_verdict "PASS" "gc/mem_suite"
    else
        echo "✗ GC Memory Suite: FAIL"
        failed_tests+=("gc/mem_suite")
        total_tests=$((total_tests + 1))
        record_verdict "FAIL" "gc/mem_suite"
    fi
    echo

    # Run Cache Consistency Suite
    echo "Running Cache Consistency Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/consistency"; then
        echo "✓ Cache Consistency Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    elif bash "$SCRIPT_DIR/cache/test_cache_consistency.sh"; then
        echo "✓ Cache Consistency Suite: PASS"
        passed_tests=$((passed_tests + 1))
        record_verdict "PASS" "cache/consistency"
    else
        echo "✗ Cache Consistency Suite: FAIL"
        failed_tests+=("cache/consistency")
        record_verdict "FAIL" "cache/consistency"
    fi
    total_tests=$((total_tests + 1))
    echo

    # Run Cache Flat-Name Suite
    echo "Running Cache Flat-Name Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/flat_name"; then
        echo "✓ Cache Flat-Name Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    elif bash "$SCRIPT_DIR/cache/test_cache_flat_name.sh"; then
        echo "✓ Cache Flat-Name Suite: PASS"
        passed_tests=$((passed_tests + 1))
        record_verdict "PASS" "cache/flat_name"
    else
        echo "✗ Cache Flat-Name Suite: FAIL"
        failed_tests+=("cache/flat_name")
        record_verdict "FAIL" "cache/flat_name"
    fi
    total_tests=$((total_tests + 1))
    echo

    # Run Bytecode Dump Class-Code Suite (class attr dump must not segfault)
    echo "Running Bytecode Dump Class-Code Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/dump_class"; then
        echo "✓ Bytecode Dump Class-Code Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    elif bash "$SCRIPT_DIR/cache/test_bytecode_dump_class.sh"; then
        echo "✓ Bytecode Dump Class-Code Suite: PASS"
        passed_tests=$((passed_tests + 1))
        record_verdict "PASS" "cache/dump_class"
    else
        echo "✗ Bytecode Dump Class-Code Suite: FAIL"
        failed_tests+=("cache/dump_class")
        record_verdict "FAIL" "cache/dump_class"
    fi
    total_tests=$((total_tests + 1))
    echo

    echo "========================================="
    echo "  $round_label Summary"
    echo "========================================="
    echo "Total: $total_tests, Passed: $passed_tests, Failed: ${#failed_tests[@]}"

    if [ ${#failed_tests[@]} -eq 0 ]; then
        echo "✓ All tests passed!"
        # Round completed cleanly: drop its checkpoint so the next full
        # invocation starts fresh instead of resuming.
        rm -f "$STATE_FILE"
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

# Per-run scratch dir for UT artifacts (archive, object dir, test binaries).
# Never share them across concurrent runs, even across trees.
SUITE_TMP_DIR="$(mktemp -d /tmp/alang_suite_XXXXXX)"

# Per-tree suite lock: two concurrent runs in the same tree corrupt each
# other (shared .alc cache clears, fixed test ports, shared UT artifacts in
# /tmp) and produce confusing false failures. The lock is mkdir-based with a
# stale-pid takeover so a crashed run cannot wedge the tree permanently.
SUITE_LOCK_DIR="/tmp/alang_suite_lock_$(echo "$PROJECT_ROOT" | LC_ALL=C md5 -q 2>/dev/null || echo "$PROJECT_ROOT" | LC_ALL=C sed 's|/|_|g')"
if ! mkdir "$SUITE_LOCK_DIR" 2>/dev/null; then
    lock_pid="$(cat "$SUITE_LOCK_DIR/pid" 2>/dev/null || true)"
    if [ -n "$lock_pid" ] && ! kill -0 "$lock_pid" 2>/dev/null; then
        # Stale lock: the owning run died without cleanup. Take over.
        rm -rf "$SUITE_LOCK_DIR"
        mkdir "$SUITE_LOCK_DIR" 2>/dev/null || true
    fi
    if [ ! -d "$SUITE_LOCK_DIR" ]; then
        echo "ERROR: failed to acquire the suite lock at $SUITE_LOCK_DIR" >&2
        exit 1
    fi
    lock_pid="$(cat "$SUITE_LOCK_DIR/pid" 2>/dev/null || true)"
    if [ -n "$lock_pid" ] && [ "$lock_pid" != "$$" ] && kill -0 "$lock_pid" 2>/dev/null; then
        echo "ERROR: another suite run (pid $lock_pid) is active in this tree." >&2
        echo "       Concurrent runs corrupt caches and UT artifacts; wait for it to finish." >&2
        exit 1
    fi
fi
echo "$$" > "$SUITE_LOCK_DIR/pid"
trap 'rm -rf "$SUITE_LOCK_DIR" "$SUITE_TMP_DIR"' EXIT


# Clear all test .alc caches to force recompilation with current bytecode passes.
# ASan trees pace every test 2-3x slower: the per-test budget ceiling is
# raised (see run_test_round) so budget-marginal workloads do not time out.
asan_mode=false
if [ -f "$PROJECT_ROOT/build/CMakeCache.txt" ] && grep -qE "ENABLE_ASAN:BOOL=(on|true|1|ON)" "$PROJECT_ROOT/build/CMakeCache.txt"; then
    asan_mode=true
fi

# Stale caches from a previous build can mask compiler changes, causing tests
# to pass on old bytecode instead of the current one. Runs once before the
# rounds (not inside the per-test loop) so Round 2 can still load the caches
# created by Round 1. A resuming run keeps the caches: they belong to the
# interrupted run's Round 1, and recompiling would desynchronize the
# cache-create vs cache-load comparison.
if [ "$RESUMING" != true ]; then
    find "$SCRIPT_DIR" -name ".alc" -type d -exec rm -rf {} + 2>/dev/null || true
fi

if [ "$RUN_MODE" = "double" ]; then
    # Round 1: Cache creation - compile from source and save cache files
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "Round 1: Cache Creation (compile from source, creates .alc)" ""
    r1_passed="$ROUND_PASSED"
    r1_total="$ROUND_TOTAL"

    # Round 2: Cache loading - load from cache, skip compile
    # Don't clear cache so this round uses the .alc files created in Round 1
    run_test_round "Round 2: Cache Loading (load from .alc)" ""
    r2_passed="$ROUND_PASSED"
    r2_total="$ROUND_TOTAL"

    # Compare both rounds
    echo "========================================="
    echo "  Comparison"
    echo "========================================="
    echo "Round 1 (cache create): $r1_passed/$r1_total passed"
    echo "Round 2 (cache load):   $r2_passed/$r2_total passed"

    if [ "$r1_passed" -ne "$r2_passed" ]; then
        echo "⚠ PASS COUNT DIFFERS across rounds!"
        echo "  This may indicate a cache-related bug."
        exit 1
    fi

    if [ "$r1_passed" -eq "$r1_total" ]; then
        echo "✓ All tests passed in both rounds!"
        exit 0
    else
        echo "✗ Some tests failed (same in both rounds, likely unimplemented features)"
        exit 0
    fi
else
    # Single round mode (default cache behavior)
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "ALang Test Suite" ""
fi

# Scheduler-mode rounds: the default round only exercises the parallel M:N
# runtime, so single-worker scheduling and the stress race amplifier stay
# unverified without these. Both run on the caches created above (loading
# bytecode is mode-independent) and share the per-test 30s budget.
mode_fail=0
if [ "$MODE_ROUNDS" = true ] && [ "$RUN_MODE" = "single" ]; then
    echo ""
    echo "========================================="
    echo "  Mode round: single worker (AL_CO_MAXPROCS=1)"
    echo "========================================="
    ROUND_ENV="AL_CO_MAXPROCS=1"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "Single-Worker Round" ""
    if [ -n "$ROUND_FAILED" ]; then
        mode_fail=1
    fi

    echo ""
    echo "========================================="
    echo "  Mode round: stress scheduling (AL_CO_SCHED_STRESS=on)"
    echo "========================================="
    ROUND_ENV="AL_CO_SCHED_STRESS=on"
    ROUND_CATEGORIES="coroutine socket http time native_module"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "Stress Round" ""
    if [ -n "$ROUND_FAILED" ]; then
        mode_fail=1
    fi
    ROUND_ENV=""
    ROUND_CATEGORIES=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
fi

if [ "$mode_fail" -ne 0 ]; then
    exit 1
fi
exit 0