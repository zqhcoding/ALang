#!/bin/bash
# Run all tests in the tests directory.
# Usage: bash tests/run.sh --help   for the full option list.
set -e

# Platform detection
OS_TYPE="linux"
case "$(uname -s)" in
    Darwin) OS_TYPE="macos" ;;
    Linux)  OS_TYPE="linux" ;;
    *)      echo "Unsupported OS: $(uname -s)"; exit 1 ;;
esac

# 16-byte struct atomics (GcString::subAnchor) compile to __atomic_load_16 /
# __atomic_store_16 calls on GCC/Clang x86-64, so every C++ UT link that
# embeds VM code needs libatomic there; the main CMake build probes and
# links it the same way. macOS is native lock-free; Windows builds via
# run.ps1.
UT_ATOMIC_LIBS=""
if [ "$OS_TYPE" = "linux" ]; then
    UT_ATOMIC_LIBS="-latomic"
fi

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
# stdout+stderr), RUN_EXIT_CODES, and RUN_EXIT_CODE (the first nonzero exit
# code, except that a timeout ends the attempt and takes precedence).
exec_test_runs() {
    local tf="$1" inf="$2" budget="$3" renv="$4" nenv="$5"
    shift 5
    local run_opts rc temp_out="$SUITE_TMP_DIR/test_output"
    RUN_OUTPUT=""
    RUN_EXIT_CODE=0
    RUN_EXIT_CODES=()
    for run_opts in "$@"; do
        rc=0
        # `|| rc=$?` keeps the capture set-e-safe: a plain failing statement
        # here would abort the whole suite before the exit code lands in rc
        # (the standard pass/fail path runs outside any set +e region).
        if [ -f "$inf" ]; then
            timeout_run $budget env $renv $nenv $AL_TEST_BIN $run_opts "$tf" < "$inf" > "$temp_out" 2>&1 || rc=$?
        else
            timeout_run $budget env $renv $nenv $AL_TEST_BIN $run_opts "$tf" > "$temp_out" 2>&1 || rc=$?
        fi
        RUN_OUTPUT="$RUN_OUTPUT$(cat "$temp_out")"$'\n'
        RUN_EXIT_CODES+=("$rc")
        if [ $rc -eq 124 ]; then
            RUN_EXIT_CODE=$rc
            break
        fi
        if [ "$RUN_EXIT_CODE" -eq 0 ]; then
            RUN_EXIT_CODE=$rc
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

# Suite children land their crash dumps in a suite-local directory: the
# watchdog/fault-injection tests (straggler, rawmode, ...) produce BY-DESIGN
# dumps on every run, and routing them into the shared TMPDIR/alang_crash
# flood hid real field evidence under test artifacts. Tests that must inspect
# the shared dir explicitly (they read the watchdog dump they triggered)
# keep working: their child processes inherit this export too, so the dump
# they check is the suite-local one they just caused.
export AL_CRASH_DUMP_DIR="$PROJECT_ROOT/tests/.crash_dumps"
mkdir -p "$AL_CRASH_DUMP_DIR"

# Parse our own flags, pass the rest to al
RUN_MODE="single"   # single: 1 round (default); double: 2 rounds
RUN_SPEC_SET=""     # set by --spec / --no-spec; empty = derive from the run shape
MODE_ROUNDS=true    # single-worker + forced-parallel rounds run by default; --parallel-only skips them
STRESS_ROUNDS=true  # stress scheduling + GC stress rounds run by default; --no-stress skips
STRESS_ONLY=""      # --stress-only [cats]: run ONLY the stress rounds (crash-topic focus)
FRESH=false         # --fresh discards the resume checkpoint and runs everything
ONLY_CATS=""        # --only a,b,c: focused run over these categories
SKIP_CATS=""        # --skip a,b,c: full run except these categories
TEST_SPEC=""        # --test <spec>: single-test focused run
WITH_SUITES=false   # --with-suites: re-include the sub-suites in a focused run
NO_UT=false         # --no-ut: skip C++ unit tests (full run)
NO_MEM=false        # --no-mem: skip the GC memory suite (full run)
FORCE_LIST=false    # --list: print categories + counts, then exit
SHOW_HELP=false     # --help / -h
AL_OPTS=""

print_usage() {
    cat <<'USAGE'
ALang Test Suite Runner

Usage: bash tests/run.sh [options] [al options...]
       Unknown options are passed through to the al binary.

Options:
  -h, --help        Show this help and exit.
  --list            Print all categories with their test counts, then exit.
  --single          One round only (default).
  --double          Two rounds: cache creation, then cache-load comparison.
  --only a,b,c      Focused run: restrict every round to these categories.
                    Skips the SPEC / C++-UT / GC-mem / cache sub-suites
                    unless --with-suites or --spec is given.
  --skip a,b,c      Full run except these categories.
  --test <spec>     Run a single test: "category/test_x.al",
                    "tests/category/test_x.al", or a bare "test_x.al"
                    searched across all categories.
  --with-suites     In a focused run (--only / --test), also run the SPEC
                    suite, C++ unit tests, GC memory suite and cache suites.
  --spec            Force the SPEC suite on (no-op in a full run).
  --no-spec         Skip the SPEC suite (full run).
  --no-ut           Skip C++ unit tests (full run).
  --no-mem          Skip the GC memory suite (full run).
  --parallel-only   Default round only: skip the single-worker, forced-parallel
                    and stress scheduling rounds.
  --no-stress       Skip the stress scheduling and GC stress rounds (the
                    single-worker round still runs).
  --stress-only [cats]
                    Crash-topic focus: run ONLY the stress rounds and skip
                    the default M:N and single-worker rounds entirely.
                    Rounds: stress scheduling (AL_CO_SCHED_STRESS=on +
                    AL_MARK_VERIFY=1) and GC stress (adds a low
                    AL_GC_THRESHOLD so collections fire during churn).
                    Optional comma category list restricts the selection
                    (default: full stress coverage incl. gc).
  --fresh           Discard the resume checkpoint; re-run everything.

Examples:
  bash tests/run.sh                            # full suite, all rounds
  bash tests/run.sh --only coroutine,socket    # focused regression
  bash tests/run.sh --test coroutine/test_co_basic.al
  bash tests/run.sh --double                   # cache create vs load
  bash tests/run.sh --no-spec --no-ut          # faster full pass
USAGE
}

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help)
            SHOW_HELP=true; shift ;;
        --list)
            FORCE_LIST=true; shift ;;
        --single)
            RUN_MODE="single"; shift ;;
        --double)
            RUN_MODE="double"; shift ;;
        --spec)
            RUN_SPEC_SET=true; shift ;;
        --no-spec)
            RUN_SPEC_SET=false; shift ;;
        --parallel-only)
            MODE_ROUNDS=false; shift ;;
        --no-stress)
            STRESS_ROUNDS=false; shift ;;
        --stress-only)
            STRESS_ONLY="all"
            # Consume an adjacent non-option argument as the category list.
            if [ $# -ge 2 ] && [ "${2#-}" = "$2" ]; then
                STRESS_ONLY="$2"; shift
            fi
            shift ;;
        --fresh)
            FRESH=true; shift ;;
        --with-suites)
            WITH_SUITES=true; shift ;;
        --no-ut)
            NO_UT=true; shift ;;
        --no-mem)
            NO_MEM=true; shift ;;
        --only|--skip|--test)
            if [ $# -lt 2 ]; then
                echo "ERROR: $1 requires a value" >&2
                exit 1
            fi
            case "$1" in
                --only) ONLY_CATS="$2" ;;
                --skip) SKIP_CATS="$2" ;;
                --test) TEST_SPEC="$2" ;;
            esac
            shift 2 ;;
        *)
            AL_OPTS="$AL_OPTS $1"
            shift ;;
    esac
done

if [ "$SHOW_HELP" = true ]; then
    print_usage
    exit 0
fi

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
    # Stale per-round summary files would poison the final summary: rounds
    # the new run does not execute keep their old verdicts, and their round
    # labels no longer resolve in the truncated index (empty "fail in: ").
    rm -f "$STATE_DIR"/summary_r*.txt
elif ls "$STATE_DIR"/round*.state >/dev/null 2>&1; then
    RESUMING=true
    echo "Resuming interrupted run: PASS-verdict tests are skipped (--fresh to discard the checkpoint)."
fi
exec > >(tee "$LOG_FILE") 2>&1

# Final-summary bookkeeping shared by all rounds (run_test_round appends).
ROUND_IDX=0
SUMMARY_INDEX_FILE="$STATE_DIR/summary_index.txt"
: > "$SUMMARY_INDEX_FILE"

# record_verdict <PASS|FAIL> <key> [secs]  — append to the current round's
# state; the optional third field carries the wall-clock seconds the entry
# took (consumed by the final summary's slowest-tests list).
STATE_FILE="$STATE_DIR/round1.state"
record_verdict() {
    if [ -n "${3:-}" ]; then
        printf '%s %s %s\n' "$1" "$2" "$3" >> "$STATE_FILE"
    else
        printf '%s %s\n' "$1" "$2" >> "$STATE_FILE"
    fi
}

# state_has_pass <key>  — true when the key is already recorded PASS.
# Field-exact match (not fixed-string line match) so state lines that carry
# the timing third field still resolve, and so "PASS a.al" cannot satisfy a
# lookup for a different key that merely shares the prefix.
state_has_pass() {
    awk -v k="$1" '$1 == "PASS" && $2 == k { found = 1 } END { exit found ? 0 : 1 }' "$STATE_FILE" 2>/dev/null
}

# The authoritative category list. Order is presentation order for --list
# and the execution order of a full round; entries without a top-level
# tests/<name> directory resolve to tests/coroutine/<name>.
ALL_CATEGORIES="basic lexer parser operators type_annot control_flow functions list array dict set string class class/cross_module_import logging module module/hotreload lsp fs time os json math codec sys signal debug path io exception graph error integration cache void builtin repl safety cli coroutine eventloop socket http pty gc re error_lineno jit native native_module module_dedup watchdog fuzz digest random uuid"

# category_dir <name>  — resolve a category to its directory (global SUBDIR)
category_dir() {
    SUBDIR="$SCRIPT_DIR/$1"
    if [ ! -d "$SUBDIR" ] && [ -d "$SCRIPT_DIR/coroutine/$1" ]; then
        SUBDIR="$SCRIPT_DIR/coroutine/$1"
    fi
}

# list_categories: print every category with its test count, then exit.
if [ "$FORCE_LIST" = true ]; then
    grand_total=0
    for category in $ALL_CATEGORIES; do
        category_dir "$category"
        count=0
        if [ -d "$SUBDIR" ]; then
            for f in "$SUBDIR"/test_*.al; do
                [ -f "$f" ] && count=$((count + 1))
            done
        fi
        printf '%-26s %4d\n' "$category" "$count"
        grand_total=$((grand_total + count))
    done
    echo "-----------------------------------------"
    printf '%-26s %4d\n' "total" "$grand_total"
    echo "(plus tests/SPEC (~$(find "$SCRIPT_DIR/SPEC" -name '*.al' -not -path '*/support/*' | wc -l | tr -d ' ') tests),"
    echo " tests/ut ($(ls -d "$SCRIPT_DIR"/ut/*/ 2>/dev/null | wc -l | tr -d ' ') dirs), gc/mem_suite and cache suites)"
    exit 0
fi

# Suite-switch derivation. A focused run (--only / --test) is a fast loop:
# sub-suites are excluded unless explicitly re-included; a full run keeps
# today's defaults with the orthogonal --no-* opt-outs.
FOCUSED=false
if [ -n "$ONLY_CATS" ] || [ -n "$TEST_SPEC" ]; then
    FOCUSED=true
fi
if [ -n "$RUN_SPEC_SET" ]; then
    RUN_SPEC=$RUN_SPEC_SET
elif [ "$FOCUSED" = true ]; then
    if [ "$WITH_SUITES" = true ]; then
        RUN_SPEC=true
    else
        RUN_SPEC=false
    fi
else
    RUN_SPEC=true
fi
if [ "$FOCUSED" = true ]; then
    RUN_UT=$WITH_SUITES
    RUN_MEM=$WITH_SUITES
    RUN_CACHE_SUITES=$WITH_SUITES
else
    if [ "$NO_UT" = true ]; then
        RUN_UT=false
    else
        RUN_UT=true
    fi
    if [ "$NO_MEM" = true ]; then
        RUN_MEM=false
    else
        RUN_MEM=true
    fi
    RUN_CACHE_SUITES=true
fi

# validate_category_list <csv> <flagname>  — exit if any entry is unknown
validate_category_list() {
    local list="$1" flag="$2" entry ok
    for entry in $(echo "$list" | tr ',' ' '); do
        ok=false
        for category in $ALL_CATEGORIES; do
            if [ "$category" = "$entry" ]; then
                ok=true
                break
            fi
        done
        if [ "$ok" != true ]; then
            echo "ERROR: unknown category '$entry' in $flag (see --list)" >&2
            exit 1
        fi
    done
}

# categories_intersect <listA> <listB>  — echo the word-wise intersection
categories_intersect() {
    local a="$1" b="$2" entry
    for entry in $a; do
        case " $b " in
            *" $entry "*) echo "$entry" ;;
        esac
    done
}

# Resolve the category filter into FILTERED_CATEGORIES (empty = no filter).
FILTERED_CATEGORIES=""
if [ -n "$ONLY_CATS" ]; then
    validate_category_list "$ONLY_CATS" "--only"
    FILTERED_CATEGORIES="$(echo "$ONLY_CATS" | tr ',' ' ')"
fi
if [ -n "$SKIP_CATS" ]; then
    validate_category_list "$SKIP_CATS" "--skip"
    if [ -n "$ONLY_CATS" ]; then
        echo "ERROR: --only and --skip are mutually exclusive" >&2
        exit 1
    fi
    FILTERED_CATEGORIES=""
    for category in $ALL_CATEGORIES; do
        case " $(echo "$SKIP_CATS" | tr ',' ' ') " in
            *" $category "*) ;;
            *) FILTERED_CATEGORIES="$FILTERED_CATEGORIES $category" ;;
        esac
    done
    FILTERED_CATEGORIES="$(echo $FILTERED_CATEGORIES | xargs)"
fi

# --stress-only [cats]: an optional comma list narrows the stress-round
# selection (combined with --only when both are given). "all" keeps the
# selection as-is.
if [ -n "$STRESS_ONLY" ] && [ "$STRESS_ONLY" != "all" ]; then
    validate_category_list "$STRESS_ONLY" "--stress-only"
    STRESS_ONLY_CATS="$(echo "$STRESS_ONLY" | tr ',' ' ')"
    if [ -n "$FILTERED_CATEGORIES" ]; then
        FILTERED_CATEGORIES="$(categories_intersect "$FILTERED_CATEGORIES" "$STRESS_ONLY_CATS")"
    else
        FILTERED_CATEGORIES="$STRESS_ONLY_CATS"
    fi
    FILTERED_CATEGORIES="$(echo $FILTERED_CATEGORIES | xargs)"
fi

# Resolve --test into concrete test files. TEST_MATCHES is a newline list of
# "category/test_name.al" paths relative to tests/; the category set it
# spans becomes FILTERED_CATEGORIES and the per-round test loop keeps only
# the matching basenames (TEST_FILTER_LIST).
TEST_MATCHES=""
TEST_FILTER_ACTIVE=false
TEST_FILTER_LIST=""
if [ -n "$TEST_SPEC" ]; then
    TEST_FILTER_ACTIVE=true
    spec="$TEST_SPEC"
    rel=""
    case "$spec" in
        tests/*) rel="${spec#tests/}" ;;
        */*) rel="$spec" ;;
    esac
    if [ -n "$rel" ]; then
        if [ -f "$SCRIPT_DIR/$rel" ]; then
            TEST_MATCHES="$rel"
        elif [ -f "$SCRIPT_DIR/$rel.al" ]; then
            TEST_MATCHES="$rel.al"
        else
            echo "ERROR: no test file at tests/$spec" >&2
            exit 1
        fi
        # The category key is the longest ALL_CATEGORIES entry that prefixes
        # the path (nested categories like class/cross_module_import).
        tcat=""
        for category in $ALL_CATEGORIES; do
            case "${TEST_MATCHES%%.al}" in
                "$category"/*)
                    if [ ${#category} -gt ${#tcat} ]; then
                        tcat="$category"
                    fi
                    ;;
            esac
        done
        if [ -z "$tcat" ]; then
            echo "ERROR: tests/$TEST_MATCHES is not inside a known category (see --list)" >&2
            exit 1
        fi
        FILTERED_CATEGORIES="$tcat"
    else
        for category in $ALL_CATEGORIES; do
            category_dir "$category"
            for f in "$SUBDIR/$spec"; do
                if [ -f "$f" ]; then
                    TEST_MATCHES="$TEST_MATCHES$category/$(basename "$f")"$'\n'
                fi
            done
        done
        if [ -z "$TEST_MATCHES" ]; then
            echo "ERROR: no test named '$spec' found in any category (see --list)" >&2
            exit 1
        fi
    fi
    while IFS= read -r rel; do
        [ -n "$rel" ] || continue
        TEST_FILTER_LIST="$TEST_FILTER_LIST $(basename "$rel")"
        cat="${rel%%/*}"
        case " $FILTERED_CATEGORIES " in
            *" $cat "*) ;;
            *) FILTERED_CATEGORIES="$FILTERED_CATEGORIES $cat" ;;
        esac
    done <<< "$TEST_MATCHES"
    TEST_FILTER_LIST="$(echo $TEST_FILTER_LIST | xargs)"
    FILTERED_CATEGORIES="$(echo $FILTERED_CATEGORIES | xargs)"
fi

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

# run_one_test <category> <test_file> <test_budget>  — execute one test and
# book its verdict. Reads the round context from globals (ROUND_ALL_OPTS,
# ROUND_ENV, STATE_FILE, VERDICT_LOG_FILE) and sets ONE_PASSED
# (1 = pass/skip/resumed, 0 = fail/timeout). Every executed verdict is
# mirrored as a "VERDICT <v> <key> <secs>" line into the round's verdict
# log for the cross-round final summary; resumed tests write none (their
# earlier verdict lives in the checkpoint).
run_one_test() {
    local category="$1" test_file="$2" test_budget="$3"
    local test_name
    test_name=$(basename "$test_file")

    # Resume checkpoint: a test already recorded PASS in this round's state
    # file is skipped entirely (its verdict was durable from the interrupted
    # run).
    if state_has_pass "$category/$test_name"; then
        echo "  Running: $test_name ... ✓ PASS (resumed)"
        ONE_PASSED=1
        return 0
    fi

    # Cache-category tests self-guard both execution modes: run each twice
    # even in single mode (fresh compile that creates the .alc cache, then a
    # cache-hit reload).
    # Opt-in JIT/interpreter equivalence: a "<test>.al.jitoff" marker file
    # adds a second run with --jit=disable. Both runs must pass (output
    # patterns are matched against the combined output of all runs).
    local test_modes=("$ROUND_ALL_OPTS")
    if [ "$category" = "cache" ]; then
        test_modes=("$ROUND_ALL_OPTS" "$ROUND_ALL_OPTS")
    fi
    if [ -f "${test_file}.jitoff" ]; then
        test_modes+=("$ROUND_ALL_OPTS --jit=disable")
    fi
    # Opt-in traced-coverage check: a "<test>.al.jitdump" marker adds a
    # --jit-dump run whose stderr (combined into the matched output) must
    # contain "Trace IR" — an .expected pattern. Lets a test assert that its
    # loop is actually JIT-traced, not merely executed correctly.
    if [ -f "${test_file}.jitdump" ]; then
        test_modes+=("$ROUND_ALL_OPTS --jit-dump")
    fi

    echo -n "  Running: $test_name ... "

    local expected_file="${test_file%.al}.expected"
    local input_file="${test_file%.al}.al.input"
    local env_file="${test_file%.al}.env"
    local extra_env=""
    if [ -f "$env_file" ]; then
        # Each non-empty, non-comment line is a KEY=VAL pair passed to `env`
        # before the binary. Lets a test pin runtime knobs (e.g.
        # AL_GC_THRESHOLD=1 for GC-stress cases).
        local line
        while IFS= read -r line; do
            case "$line" in
                ''|\#*) continue ;;
                *) extra_env="$extra_env $line" ;;
            esac
        done < "$env_file"
    fi

    local t0=$SECONDS
    # Mirror a verdict into the state checkpoint and the summary log.
    verdict() {
        local secs=$((SECONDS - t0))
        record_verdict "$1" "$2" "$secs"
        echo "VERDICT $1 $2 $secs" >> "$VERDICT_LOG_FILE"
    }

    if [ -f "$expected_file" ]; then
        # Expected-output based verification
        # Use timeout to prevent hanging on I/O-blocked coroutines.
        # Temporarily disable set -e to safely capture exit code.
        set +e
        local combined_out=""
        local exit_code=0
        # Parse .expected file before the attempts: the retry verdict needs
        # the patterns in-loop.
        local exp_exit_code=1
        local patterns=()
        local trimmed
        while IFS= read -r line; do
            trimmed="$(echo "$line" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')"
            case "$trimmed" in
                \#*) continue ;;
                //[[:space:]]*EXIT_CODE=*) exp_exit_code="${trimmed##*=}" ;;
                //EXIT_CODE=*) exp_exit_code="${trimmed#//EXIT_CODE=}" ;;
                *) [ -n "$trimmed" ] && patterns+=("$trimmed") ;;
            esac
        done < "$expected_file"

        local attempts=1
        local ok=false
        local leak_ok=true
        local timed_out=false
        local skipped=false
        # Load-flake retry: the 3-mode gate makes budget-marginal tests
        # flake once per round; a failing verdict gets exactly one re-run
        # before the FAIL bookkeeping. Timeouts do not retry (a hang doubles
        # the cost for a likely-genuine verdict).
        local p mode_exit
        while :; do
            exec_test_runs "$test_file" "$input_file" $test_budget "$ROUND_ENV" "$extra_env" "${test_modes[@]}"
            combined_out="$combined_out$RUN_OUTPUT"
            exit_code=$RUN_EXIT_CODE
            if [ $exit_code -eq 124 ]; then
                timed_out=true
                break
            fi
            local output="$combined_out"

            # Platform self-skip: a test that prints a line starting with
            # "SKIP" (same convention as test_http_serve_main_blocking and
            # the pty platform guards) declares itself not applicable on
            # this platform - e.g. the Windows-only pty tests on POSIX. Skip
            # the .expected checks and count as passed.
            if echo "$output" | grep -q "^SKIP"; then
                skipped=true
                break
            fi

            # Leak gate: a sanitizer report in the captured output fails the
            # test regardless of the .expected verdict (report is printed by
            # leak_gate_check itself).
            leak_ok=true
            if ! leak_gate_check "$output"; then
                leak_ok=false
            fi

            ok=true
            # Check exit code
            if [ "$exp_exit_code" != "any" ]; then
                for mode_exit in "${RUN_EXIT_CODES[@]}"; do
                    if [ "$mode_exit" -ne "$exp_exit_code" ]; then
                        ok=false
                    fi
                done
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
            verdict "TIMEOUT" "$category/$test_name"
            ONE_PASSED=0
            return 0
        fi
        output="$combined_out"
        if $skipped; then
            echo "✓ SKIP"
            verdict "PASS" "$category/$test_name"
            ONE_PASSED=1
            return 0
        fi

        if $ok && $leak_ok; then
            echo "✓ PASS"
            verdict "PASS" "$category/$test_name"
            ONE_PASSED=1
        else
            echo "✗ FAIL"
            verdict "FAIL" "$category/$test_name"
            echo "--- output ---" >&2
            echo "$output" >&2
            echo "--- expected patterns ---" >&2
            cat "$expected_file" >&2
            ONE_PASSED=0
        fi
    else
        # Standard pass/fail test
        # timeout prevents hanging on I/O-blocked coroutines
        # A sibling .al.input feeds stdin (readRaw/readLine/stdin suites
        # depend on it); tests without one run with the caller's stdin
        # (standalone behavior).
        local exec_ok=true
        # Capture output for the leak gate (assert-driven tests print
        # nothing on success, so the temp file normally ends up empty).
        local leak_report=""
        local attempts=1
        # Same load-flake retry contract as the .expected path: one re-run
        # before the verdict bookkeeping.
        while :; do
            exec_test_runs "$test_file" "$input_file" $test_budget "$ROUND_ENV" "$extra_env" "${test_modes[@]}"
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
        # Leak gate runs even when the command already failed so the report
        # (if any) is always printed.
        local leak_ok=true
        if ! leak_gate_check "$leak_report"; then
            leak_ok=false
        fi
        if $exec_ok && $leak_ok; then
            echo "✓ PASS"
            verdict "PASS" "$category/$test_name"
            ONE_PASSED=1
        else
            echo "✗ FAIL"
            verdict "FAIL" "$category/$test_name"
            if [ -n "$leak_report" ]; then
                printf '%s\n' "$leak_report" >&2
            fi
            ONE_PASSED=0
        fi
    fi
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

    # Final-summary bookkeeping: a per-round verdict log (consumed by
    # print_final_summary) and a one-line index entry with the round's
    # totals and wall time.
    ROUND_IDX=$((ROUND_IDX + 1))
    VERDICT_LOG_FILE="$STATE_DIR/summary_r$ROUND_IDX.txt"
    : > "$VERDICT_LOG_FILE"
    local round_t0=$SECONDS

    echo "========================================="
    echo "  $round_label"
    echo "========================================="
    echo "Binary: $AL_TEST_BIN"
    ROUND_ALL_OPTS="$AL_OPTS $extra_opts"
    ROUND_ALL_OPTS="$(echo $ROUND_ALL_OPTS | xargs)"  # trim whitespace
    if [ -n "$ROUND_ALL_OPTS" ]; then
        echo "Options: $ROUND_ALL_OPTS"
    fi
    echo

    local failed_tests=()
    local total_tests=0
    local passed_tests=0

    for category in $ALL_CATEGORIES; do
        if [ -n "$round_categories" ]; then
            case " $round_categories " in
                *" $category "*) ;;
                *) continue ;;
            esac
        fi
        category_dir "$category"
        if [ -d "$SUBDIR" ]; then
            echo "Running tests in: $category"
            echo "-----------------------------------------"
            # Per-category budgets on a release binary; an ASan-instrumented
            # binary runs everything 2-3x slower, so its ceiling is 120s
            # (mirrors run.ps1 - the gate used to run 30s on ASan trees and
            # every budget-marginal test timed out).
            local test_budget=30
            # Stress scheduling collapses slices: compute-heavy interpreter
            # loops take ~100x wall time (test_co_slice_interleave needs
            # ~135s per mode under AL_CO_SCHED_STRESS=on vs 1s normal), so
            # the amplifier round gets a wider budget instead of
            # deterministic false-positive timeouts (a known stress-mode interaction).
            case "$ROUND_ENV" in
                *AL_CO_SCHED_STRESS=on*)
                    if [ "$test_budget" -lt 180 ]; then
                        test_budget=180
                    fi ;;
            esac
            if [ "$category" = "gc" ] && [ "$test_budget" -lt 90 ]; then
                test_budget=90
            elif [ "$category" = "coroutine" ] && [ "$test_budget" -lt 90 ]; then
                # The wait-point storm soaks measure ~28s standalone on the
                # Linux build host and cross the 30s/60s ceilings inside a
                # loaded suite (the budget covers the spawned child too).
                test_budget=90
            elif [ "$category" = "http" ] && [ "$test_budget" -lt 60 ]; then
                test_budget=60
            elif [ "$category" = "io" ]; then
                # test_stdout_park_pty_slow_reader drives 300KB through a
                # throttled pty in per-write cooperative parks; the ~2-3x
                # ASan slowdown pushes it past 4 minutes (measured 284s).
                test_budget=90
            fi
            if [ "$asan_mode" = true ]; then
                if [ "$category" = "io" ]; then
                    test_budget=300
                elif [ "$category" = "gc" ]; then
                    # gc churn soaks under the GC-stress mode + ASan measured
                    # 189s (closure_container_churn) - the old 120s ceiling
                    # turned the soak into a deterministic false timeout.
                    test_budget=240
                elif [ "$category" = "coroutine" ]; then
                    # The wait-point churn soaks (threshold-driven GC at
                    # AL_GC_THRESHOLD=200 + ASan) measure ~125s standalone
                    # and cross the old 120s ceiling inside a loaded suite -
                    # same false-timeout shape as the gc budget above.
                    test_budget=240
                elif [ "$test_budget" -lt 120 ]; then
                    test_budget=120
                fi
            fi

            # Build native module before running native_module tests
            if [ "$category" = "native_module" ]; then
                echo "  Building native module plugins ..."
                (cd "$SCRIPT_DIR/native_module" && bash build.sh) 2>&1 | tail -1
                ln -sf "test_native_mod${SHARED_LIB_EXT}" "$SCRIPT_DIR/native_module/testNativeMod${SHARED_LIB_EXT}" 2>/dev/null || true
            fi

            for test_file in "$SUBDIR"/test_*.al; do
                if [ -f "$test_file" ]; then
                    test_name=$(basename "$test_file")
                    # --test filter: when a single-test selection is active,
                    # only the resolved basenames run inside the category.
                    if [ "$TEST_FILTER_ACTIVE" = true ]; then
                        case " $TEST_FILTER_LIST " in
                            *" $test_name "*) ;;
                            *) continue ;;
                        esac
                    fi
                    total_tests=$((total_tests + 1))
                    run_one_test "$category" "$test_file" $test_budget
                    if [ "$ONE_PASSED" = 1 ]; then
                        passed_tests=$((passed_tests + 1))
                    else
                        failed_tests+=("$category/$test_name")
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
        local spec_t0=$SECONDS
        if LSAN_OPTIONS="exitcode=23" timeout_run 1800 bash "$SCRIPT_DIR/SPEC/run.sh" $ROUND_ALL_OPTS; then
            echo "✓ SPEC Tests: PASS"
            passed_tests=$((passed_tests + 1))
            record_verdict "PASS" "SPEC" "$((SECONDS - spec_t0))"
            echo "VERDICT PASS SPEC $((SECONDS - spec_t0))" >> "$VERDICT_LOG_FILE"
        else
            echo "✗ SPEC Tests: FAIL"
            failed_tests+=("SPEC")
            record_verdict "FAIL" "SPEC" "$((SECONDS - spec_t0))"
            echo "VERDICT FAIL SPEC $((SECONDS - spec_t0))" >> "$VERDICT_LOG_FILE"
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
        # modules/json/cjson-src/cJSON.c joins the archive: the lang/lsp
        # JSON-RPC layer calls the cJSON API, and without its TU every heavy
        # UT link fails on unresolved cJSON_* symbols.
        srcs=$(find "$PROJECT_ROOT/lang" -name '*.cc' -not -path '*CMakeFiles*' -not -path '*/cli/*' -not -path '*/api/*' -not -path '*/lsp/main.cc' | sort
            printf '%s\n' "$PROJECT_ROOT/modules/json/cjson-src/cJSON.c")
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
            obj="$obj_dir/$(printf '%s' "$src" | sed "s|$PROJECT_ROOT/||; s|/|__|g; s|\.cc\$|.o|; s|\.c\$|.o|")"
            # -flto=auto (fat objects): the VM headers mark several hot
            # instruction handlers always_inline while their bodies live in
            # other TUs (fused.cc). Plain -O2 compilation of those TUs hard-errors
            # with "function body not available"; with LTO the call sites defer
            # resolution to the link stage, matching how the main CMake build
            # compiles them. Fat objects keep plain `ar` usable for the archive.
            # modules/json/cjson-src: the lang/lsp JSON-RPC layer includes
            # the vendored cJSON headers.
            c++ -std=c++17 -O2 -g0 -flto=auto -c "$src" -o "$obj" -I "$PROJECT_ROOT/lang" -I "$PROJECT_ROOT/lang/c" -I "$PROJECT_ROOT/lang/ir" -I "$PROJECT_ROOT/lang/rt" -I "$PROJECT_ROOT/lang/c/compiler" -I "$PROJECT_ROOT/modules/json/cjson-src" 2>> "$obj_dir/build_err.txt"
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
            # sandbox_display drives the macOS Seatbelt display grant with an
            # AppKit probe loaded at run time; the Objective-C runtime link
            # cannot resolve anywhere else.
            if [ "$OS_TYPE" != "macos" ] && [ "$ut_name" = "sandbox_display" ]; then
                echo "    SKIP (macOS-only): $ut_name"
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
            # "$OPENSSL_INC" / "$OPENSSL_LIB" are substituted with the locally
            # discovered openssl include and library directories (http_hv.cc
            # includes <openssl/ssl.h> and links the TLS identity pinning
            # symbols; the main build gets both from CMake's find_package, the
            # UT harness must probe them: pkg-config first, then the common
            # keg/homebrew prefixes, then the default system locations).
            ut_flags=""
            if [ -f "$ut_dir/extra_flags.txt" ]; then
                if [ -z "$OPENSSL_INC_DIR" ]; then
                    # The main build anchors on OPENSSL_ROOT_DIR (cmake's
                    # find_package), so the UT probe honors it first - a host
                    # without system libssl-dev points the build at a conda
                    # or local OpenSSL and the UTs follow the same root.
                    if [ -n "$OPENSSL_ROOT_DIR" ] && [ -f "$OPENSSL_ROOT_DIR/include/openssl/ssl.h" ]; then
                        OPENSSL_INC_DIR="-I$OPENSSL_ROOT_DIR/include"
                        if [ -d "$OPENSSL_ROOT_DIR/lib" ]; then
                            OPENSSL_LIB_DIR="-L$OPENSSL_ROOT_DIR/lib"
                        fi
                    fi
                    if [ -z "$OPENSSL_INC_DIR" ]; then
                        # Follow the main build: CMakeCache.txt records the
                        # resolved OpenSSL include dir and library path from
                        # find_package, so a host whose OpenSSL lives outside
                        # the pkg-config/default probe chain (a conda env, a
                        # custom prefix) needs no env cooperation in the shell
                        # that runs this suite.
                        cacheInc="$(sed -n 's/^OPENSSL_INCLUDE_DIR:PATH=//p' "$PROJECT_ROOT/build/CMakeCache.txt" 2>/dev/null | head -1)"
                        cacheSsl="$(sed -n 's/^OPENSSL_SSL_LIBRARY:FILEPATH=//p' "$PROJECT_ROOT/build/CMakeCache.txt" 2>/dev/null | head -1)"
                        if [ -n "$cacheInc" ] && [ -f "$cacheInc/openssl/ssl.h" ]; then
                            OPENSSL_INC_DIR="-I$cacheInc"
                            if [ -n "$cacheSsl" ]; then
                                cacheLibDir="$(dirname "$cacheSsl")"
                                if [ -d "$cacheLibDir" ]; then
                                    OPENSSL_LIB_DIR="-L$cacheLibDir"
                                fi
                            fi
                        fi
                    fi
                    if [ -z "$OPENSSL_INC_DIR" ]; then
                        OPENSSL_INC_DIR="$(pkg-config --cflags-only-I openssl 2>/dev/null || true)"
                        OPENSSL_LIB_DIR="$(pkg-config --libs-only-L openssl 2>/dev/null || true)"
                    fi
                    if [ -z "$OPENSSL_INC_DIR" ]; then
                        for cand in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3 /opt/homebrew /usr/local /usr; do
                            if [ -f "$cand/include/openssl/ssl.h" ]; then
                                OPENSSL_INC_DIR="-I$cand/include"
                                if [ -d "$cand/lib" ] && [ "$cand" != "/usr" ]; then
                                    OPENSSL_LIB_DIR="-L$cand/lib"
                                fi
                                break
                            fi
                        done
                    fi
                fi
                while IFS= read -r line; do
                    case "$line" in
                        ''|\#*) continue ;;
                        *) ut_flags="$ut_flags ${line//\$PROJECT_ROOT/$PROJECT_ROOT}" ;;
                    esac
                    ut_flags="${ut_flags//\$OPENSSL_INC/$OPENSSL_INC_DIR}"
                    ut_flags="${ut_flags//\$OPENSSL_LIB/$OPENSSL_LIB_DIR}"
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
                    echo "VERDICT FAIL ut/$ut_name 0" >> "$VERDICT_LOG_FILE"
                    continue
                fi
                ut_link_libs="-lpthread"
                if [ "$OS_TYPE" != "macos" ]; then
                    ut_link_libs="$ut_link_libs -ldl"
                fi
                ut_link_libs="$ut_link_libs $UT_ATOMIC_LIBS"
                # -flto=auto: the archive objects are LTO IR (see the archive
                # build above); the link stage resolves the cross-TU
                # always_inline handlers here.
                if ! c++ -std=c++17 -O2 -flto=auto -o "$ut_bin" $test_srcs "$UT_LANG_LIB" -I "$vm_dir" -I "$PROJECT_ROOT/lang" -I "$PROJECT_ROOT/lang/c" -I "$PROJECT_ROOT/lang/ir" -I "$PROJECT_ROOT/lang/rt" -I "$PROJECT_ROOT/lang/c/compiler" -I "$PROJECT_ROOT/modules/json/cjson-src" $ut_link_libs 2>&1; then
                    echo "    ⚡ Build failed for $ut_name"
                    failed_tests+=("ut/$ut_name")
                    ut_total=$((ut_total + 1))
                    echo "VERDICT FAIL ut/$ut_name 0" >> "$VERDICT_LOG_FILE"
                    continue
                fi
            elif ! c++ -std=c++17 -O2 -o "$ut_bin" $test_srcs "$vm_dir"/event_loop.cc "$vm_dir"/crash_dump.cc "$vm_dir"/core/io/terminal.cc "$PROJECT_ROOT"/lang/common/logger.cc $ut_extra -I "$vm_dir" -I "$PROJECT_ROOT"/lang -I "$PROJECT_ROOT"/lang/c $ut_flags -lpthread $UT_ATOMIC_LIBS 2>&1; then
                echo "    ⚡ Build failed for $ut_name"
                failed_tests+=("ut/$ut_name")
                ut_total=$((ut_total + 1))
                echo "VERDICT FAIL ut/$ut_name 0" >> "$VERDICT_LOG_FILE"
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
            # A UT may carry a ut_budget.txt marker (one integer line =
            # seconds) for hosts where the probes are legitimately slower;
            # run.ps1 honors it and this suite must too, or a UT that
            # outlives the 10-second default only on a loaded host flips
            # here while passing on the PowerShell side.
            if [ -f "$ut_dir/ut_budget.txt" ]; then
                budget_value=$(head -n 1 "$ut_dir/ut_budget.txt" | tr -d '[:space:]')
                case "$budget_value" in
                    ''|*[!0-9]*) ;;
                    *) ut_timeout="$budget_value" ;;
                esac
            fi
            local ut_t0=$SECONDS
            # The preload must not sit on the timeout wrapper itself: uutils
            # coreutils (rust) times out via fork+wait, and an ASan-preloaded
            # rust timeout runs LeakSanitizer on its own allocations at exit
            # and exits 1 regardless of the UT's verdict (rust allocator
            # chunks look unreachable to LSan). Indirect through env so the
            # exec chain replaces the preloaded image before the leak sweep.
            if timeout_run $ut_timeout env LD_PRELOAD="$ut_preload" "$ut_bin" > /dev/null 2>&1; then
                echo "    ✓ PASS"
                ut_passed=$((ut_passed + 1))
                record_verdict "PASS" "ut/$ut_name" "$((SECONDS - ut_t0))"
                echo "VERDICT PASS ut/$ut_name $((SECONDS - ut_t0))" >> "$VERDICT_LOG_FILE"
            else
                echo "    ✗ FAIL"
                failed_tests+=("ut/$ut_name")
                record_verdict "FAIL" "ut/$ut_name" "$((SECONDS - ut_t0))"
                echo "VERDICT FAIL ut/$ut_name $((SECONDS - ut_t0))" >> "$VERDICT_LOG_FILE"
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
    else
        local mem_t0=$SECONDS
        if bash "$SCRIPT_DIR/gc/mem_suite/run.sh"; then
            echo "✓ GC Memory Suite: PASS"
            passed_tests=$((passed_tests + 1))
            total_tests=$((total_tests + 1))
            record_verdict "PASS" "gc/mem_suite" "$((SECONDS - mem_t0))"
            echo "VERDICT PASS gc/mem_suite $((SECONDS - mem_t0))" >> "$VERDICT_LOG_FILE"
        else
            echo "✗ GC Memory Suite: FAIL"
            failed_tests+=("gc/mem_suite")
            total_tests=$((total_tests + 1))
            record_verdict "FAIL" "gc/mem_suite" "$((SECONDS - mem_t0))"
            echo "VERDICT FAIL gc/mem_suite $((SECONDS - mem_t0))" >> "$VERDICT_LOG_FILE"
        fi
    fi
    echo

    if [ "$RUN_CACHE_SUITES" != true ]; then
        echo "Cache suites: skipped for this selection"
        echo
    fi
    if [ "$RUN_CACHE_SUITES" = true ]; then
    # Run Cache Consistency Suite
    echo "Running Cache Consistency Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/consistency"; then
        echo "✓ Cache Consistency Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    else
        local cc_t0=$SECONDS
        if bash "$SCRIPT_DIR/cache/test_cache_consistency.sh"; then
            echo "✓ Cache Consistency Suite: PASS"
            passed_tests=$((passed_tests + 1))
            record_verdict "PASS" "cache/consistency" "$((SECONDS - cc_t0))"
            echo "VERDICT PASS cache/consistency $((SECONDS - cc_t0))" >> "$VERDICT_LOG_FILE"
        else
            echo "✗ Cache Consistency Suite: FAIL"
            failed_tests+=("cache/consistency")
            record_verdict "FAIL" "cache/consistency" "$((SECONDS - cc_t0))"
            echo "VERDICT FAIL cache/consistency $((SECONDS - cc_t0))" >> "$VERDICT_LOG_FILE"
        fi
    fi
    total_tests=$((total_tests + 1))
    echo

    # Run Cache Flat-Name Suite
    echo "Running Cache Flat-Name Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/flat_name"; then
        echo "✓ Cache Flat-Name Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    else
        local fn_t0=$SECONDS
        if bash "$SCRIPT_DIR/cache/test_cache_flat_name.sh"; then
            echo "✓ Cache Flat-Name Suite: PASS"
            passed_tests=$((passed_tests + 1))
            record_verdict "PASS" "cache/flat_name" "$((SECONDS - fn_t0))"
            echo "VERDICT PASS cache/flat_name $((SECONDS - fn_t0))" >> "$VERDICT_LOG_FILE"
        else
            echo "✗ Cache Flat-Name Suite: FAIL"
            failed_tests+=("cache/flat_name")
            record_verdict "FAIL" "cache/flat_name" "$((SECONDS - fn_t0))"
            echo "VERDICT FAIL cache/flat_name $((SECONDS - fn_t0))" >> "$VERDICT_LOG_FILE"
        fi
    fi
    total_tests=$((total_tests + 1))
    echo

    # Run Bytecode Dump Class-Code Suite (class attr dump must not segfault)
    echo "Running Bytecode Dump Class-Code Suite ..."
    echo "-----------------------------------------"
    if state_has_pass "cache/dump_class"; then
        echo "✓ Bytecode Dump Class-Code Suite: PASS (resumed)"
        passed_tests=$((passed_tests + 1))
    else
        local dc_t0=$SECONDS
        if bash "$SCRIPT_DIR/cache/test_bytecode_dump_class.sh"; then
            echo "✓ Bytecode Dump Class-Code Suite: PASS"
            passed_tests=$((passed_tests + 1))
            record_verdict "PASS" "cache/dump_class" "$((SECONDS - dc_t0))"
            echo "VERDICT PASS cache/dump_class $((SECONDS - dc_t0))" >> "$VERDICT_LOG_FILE"
        else
            echo "✗ Bytecode Dump Class-Code Suite: FAIL"
            failed_tests+=("cache/dump_class")
            record_verdict "FAIL" "cache/dump_class" "$((SECONDS - dc_t0))"
            echo "VERDICT FAIL cache/dump_class $((SECONDS - dc_t0))" >> "$VERDICT_LOG_FILE"
        fi
    fi
    total_tests=$((total_tests + 1))
    echo
    fi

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

    # Final-summary index entry: <idx>|<label>|<total>|<passed>|<failed>|<secs>
    echo "$ROUND_IDX|$round_label|$total_tests|$passed_tests|${#failed_tests[@]}|$((SECONDS - round_t0))" >> "$SUMMARY_INDEX_FILE"

    # Return results via global variables for comparison
    ROUND_FAILED="${failed_tests[*]}"
    ROUND_TOTAL=$total_tests
    ROUND_PASSED=$passed_tests
}

# fmt_secs <n> — human-readable "XmYYs"
fmt_secs() {
    printf '%dm%02ds' $(( $1 / 60 )) $(( $1 % 60 ))
}

# print_final_summary — aggregate every round's verdict log into the final
# cross-round report: per-round table, aggregate failed list with round
# tags, an inconsistency section (failed in one round, passed in another —
# compared only over keys both rounds actually ran) and the slowest tests
# of the main round. Sets FINAL_EXIT (1 on any failure or inconsistency).
print_final_summary() {
    local rounds
    rounds=$(grep -c . "$SUMMARY_INDEX_FILE" 2>/dev/null)
    rounds="${rounds:-0}"
    echo "========================================="
    echo "  Final Summary ($rounds round$( [ "$rounds" -eq 1 ] || echo 's' ))"
    echo "========================================="
    printf '%-4s %-52s %7s %7s %6s %8s\n' "No." "Round" "Total" "Pass" "Fail" "Time"
    local overall_fail=0 idx label tot pass fail secs
    while IFS='|' read -r idx label tot pass fail secs; do
        [ -n "${idx:-}" ] || continue
        printf '%-4s %-52s %7s %7s %6s %8s\n' "$idx" "$label" "$tot" "$pass" "$fail" "$(fmt_secs "$secs")"
        if [ "$fail" -gt 0 ]; then
            overall_fail=1
        fi
    done < "$SUMMARY_INDEX_FILE"
    echo

    # key -> verdict tags across rounds: "key roundIdx PASS|FAIL" lines are
    # aggregated with the round labels from the index file.
    local agg_tmp="$STATE_DIR/summary_agg.tmp"
    : > "$agg_tmp"
    local f r
    for f in "$STATE_DIR"/summary_r*.txt; do
        [ -f "$f" ] || continue
        r="$(basename "$f" .txt)"
        r="${r#summary_r}"
        awk -v r="$r" '$1 == "VERDICT" { print $3, r, $2 }' "$f" >> "$agg_tmp"
    done

    if [ -s "$agg_tmp" ]; then
        agg_rc=0
        awk -v idxfile="$SUMMARY_INDEX_FILE" '
            BEGIN {
                while ((getline line < idxfile) > 0) {
                    split(line, a, "|")
                    lbl[a[1]] = a[2]
                }
            }
            {
                if ($3 == "FAIL" || $3 == "TIMEOUT") { fail[$1] = fail[$1] ", " lbl[$2] }
                else if ($3 == "PASS") { pass[$1] = pass[$1] ", " lbl[$2] }
            }
            END {
                nf = 0
                for (k in fail) { nf++ }
                if (nf > 0) {
                    print "Failed tests (across rounds):"
                    for (k in fail) {
                        printf "  %s\n", k
                        sub(/^, /, "", fail[k])
                        printf "    fail in: %s\n", fail[k]
                    }
                    print ""
                }
                ni = 0
                for (k in fail) {
                    if (k in pass) { ni++ }
                }
                if (ni > 0) {
                    print "Inconsistent verdicts across rounds (fail in one round, pass in another):"
                    for (k in fail) {
                        if (k in pass) {
                            sub(/^, /, "", pass[k])
                            printf "  %s\n    FAIL: %s | PASS: %s\n", k, fail[k], pass[k]
                        }
                    }
                    print ""
                }
                exit (nf > 0 ? 1 : 0) + (ni > 0 ? 2 : 0)
            }' "$agg_tmp" || agg_rc=$?
        if [ $((agg_rc & 1)) -ne 0 ]; then
            overall_fail=1
        fi
        if [ $((agg_rc & 2)) -ne 0 ]; then
            if [ "$RUN_MODE" = "double" ]; then
                echo "  ⚠ Verdict differs between the cache-create and cache-load rounds;"
                echo "    a cache-related bug is suspected."
            else
                echo "  ⚠ Verdict differs across scheduler/mode rounds;"
                echo "    a scheduling-related bug is suspected."
            fi
            echo
            overall_fail=1
        fi
    fi
    rm -f "$agg_tmp"

    # Slowest entries of the main round (>= 1s), most expensive first.
    if [ -f "$STATE_DIR/summary_r1.txt" ]; then
        local slow
        slow=$(awk '$1 == "VERDICT" && ($4 + 0) >= 1 { printf "%06d %s\n", $4, $3 }' "$STATE_DIR/summary_r1.txt" | sort -r | head -10)
        if [ -n "$slow" ]; then
            echo "Slowest tests (main round):"
            while read -r secs key; do
                printf '  %6ss  %s\n' "$((10#$secs))" "$key"
            done <<< "$slow"
            echo
        fi
    fi

    if [ "$overall_fail" -eq 0 ]; then
        echo "Overall: ✓ PASS"
        FINAL_EXIT=0
    else
        echo "Overall: ✗ FAIL"
        FINAL_EXIT=1
    fi
    echo
}

# Per-run scratch dir for UT artifacts (archive, object dir, test binaries).
# Never share them across concurrent runs, even across trees.
SUITE_TMP_DIR="$(mktemp -d "$STATE_DIR/suite_XXXXXX")"

# Per-tree suite lock: two concurrent runs in the same tree corrupt each
# other (shared .alc cache clears, fixed test ports, shared UT artifacts in
# the run state directory) and produce confusing false failures. The lock is mkdir-based with a
# stale-pid takeover so a crashed run cannot wedge the tree permanently.
SUITE_LOCK_DIR="$STATE_DIR/suite.lock"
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

# Sub-suite skips for the main/double rounds derive from the resolved
# suite switches; the mode rounds below set their own skips explicitly.
if [ "$RUN_UT" != true ]; then
    ROUND_SKIP_UT="true"
else
    ROUND_SKIP_UT="false"
fi
if [ "$RUN_MEM" != true ]; then
    ROUND_SKIP_MEM="true"
else
    ROUND_SKIP_MEM="false"
fi
ROUND_SKIP_SPEC="false"
# The category filter applies to every round; empty = all categories.
ROUND_CATEGORIES="$FILTERED_CATEGORIES"

if [ -n "$STRESS_ONLY" ]; then
    # Crash-topic focus: only the stress rounds below run; the default
    # round is skipped entirely (bytecode caches are still prepared here).
    rm -rf "$PROJECT_ROOT/.alc"
    echo "Default round: skipped (--stress-only)"
elif [ "$RUN_MODE" = "double" ]; then
    # Round 1: Cache creation - compile from source and save cache files
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "Round 1: Cache Creation (compile from source, creates .alc)" ""

    # Round 2: Cache loading - load from cache, skip compile
    # Don't clear cache so this round uses the .alc files created in Round 1
    run_test_round "Round 2: Cache Loading (load from .alc)" ""
else
    # Single round mode (default cache behavior)
    rm -rf "$PROJECT_ROOT/.alc"
    run_test_round "ALang Test Suite" ""
fi

# Scheduler-mode rounds: the default round exercises the LAZY promotion form
# (single executor until the first spawn promotes), so the eager full-pool
# form and the single-worker form stay unverified without these. All forms
# run on the caches created above (loading bytecode is mode-independent);
# the stress rounds widen the per-test budget to absorb the documented
# slice-collapse slowdown (see run_test_round).

# Forced-parallel amplifier: AL_CO_MN=2 starts the FULL pool immediately -
# the promotion-free eager form. Every default-round test (including
# spawn-less ones) runs with workers present and the container locks
# active, which is the coverage the lazy default no longer gives
# spawn-less shapes.
run_forced_parallel_round() {
    echo ""
    echo "========================================="
    echo "  Mode round: forced parallel (AL_CO_MN=2 - eager full pool)"
    echo "========================================="
    ROUND_ENV="AL_CO_MN=2"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "Forced-Parallel Round" ""
    ROUND_ENV=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
}

# Scheduling amplifier: collapses slices and forces worker hand-offs so a
# timing race that escapes 100 plain runs shows up on most runs. The mark
# verifier is enabled here as well: silent stale-reference corruption in a
# stress run becomes a loud, symbolized failure instead of a stray crash.
# The eager form pins the full pool: the hand-off amplifier needs workers
# to exist even for spawn-less tests.
run_scheduling_stress_round() {
    STRESS_CATS="coroutine eventloop socket http time native_module"
    if [ -n "$FILTERED_CATEGORIES" ]; then
        STRESS_EFFECTIVE="$(categories_intersect "$FILTERED_CATEGORIES" "$STRESS_CATS")"
        STRESS_EFFECTIVE="$(echo $STRESS_EFFECTIVE | xargs)"
    else
        STRESS_EFFECTIVE="$STRESS_CATS"
    fi
    if [ -z "$STRESS_EFFECTIVE" ]; then
        echo ""
        echo "Stress Round: skipped (selection has no scheduling-sensitive categories)"
        echo
        return 0
    fi
    echo ""
    echo "========================================="
    echo "  Mode round: stress scheduling (AL_CO_SCHED_STRESS=on + AL_CO_MN=2 + AL_MARK_VERIFY=1)"
    echo "========================================="
    ROUND_ENV="AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1"
    ROUND_CATEGORIES="$STRESS_EFFECTIVE"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "Stress Round" ""
    ROUND_ENV=""
    ROUND_CATEGORIES=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
}

# GC amplifier: the scheduling stress round interleaves races, but the
# dead-object crash family needs GC boundaries crossing parks and churn -
# a low collection threshold makes collections fire constantly while
# AL_MARK_VERIFY converts silent corruption into symbolized failures.
# Per-test .env pins still win (applied after ROUND_ENV).
run_gc_stress_round() {
    local gc_effective=""
    if [ -n "$FILTERED_CATEGORIES" ]; then
        gc_effective="$(categories_intersect "$FILTERED_CATEGORIES" "gc")"
        gc_effective="$(echo $gc_effective | xargs)"
    else
        gc_effective="gc"
    fi
    if [ -z "$gc_effective" ]; then
        return 0
    fi
    echo ""
    echo "========================================="
    echo "  Mode round: GC stress (AL_CO_SCHED_STRESS=on + AL_CO_MN=2 + AL_GC_THRESHOLD=64 + AL_MARK_VERIFY=1)"
    echo "========================================="
    ROUND_ENV="AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64 AL_MARK_VERIFY=1"
    ROUND_CATEGORIES="$gc_effective"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "GC Stress Round" ""
    ROUND_ENV=""
    ROUND_CATEGORIES=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
}

# Cycle-collector round: the process default is AL_GC_MODE=rc (pure
# refcounting), so the cycle collector only runs where a test pins it or in
# this round. Every gc-category test runs twice per gate - once in the
# default round under rc (the shape the default runtime sees) and once here
# under the opt-in production collector (island reclamation). A test whose
# own .env pins AL_GC_MODE wins (per-test pins apply after ROUND_ENV), so
# collector-dependent assertions hold in both passes.
run_gc_cycle_round() {
    local gc_effective=""
    if [ -n "$FILTERED_CATEGORIES" ]; then
        gc_effective="$(categories_intersect "$FILTERED_CATEGORIES" "gc")"
        gc_effective="$(echo $gc_effective | xargs)"
    else
        gc_effective="gc"
    fi
    if [ -z "$gc_effective" ]; then
        return 0
    fi
    echo ""
    echo "========================================="
    echo "  Mode round: cycle collector (AL_GC_MODE=cycle)"
    echo "========================================="
    ROUND_ENV="AL_GC_MODE=cycle"
    ROUND_CATEGORIES="$gc_effective"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "GC Cycle-Collector Round" ""
    ROUND_ENV=""
    ROUND_CATEGORIES=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
}

# Full-forensics round: the forensic mark-sweep collector under the gc
# category. The default round covers the RC-only process default and the
# cycle round covers the opt-in trial-deletion collector; this covers the
# third mode - the leak-verdict oracle the memory suite keys on (grace
# ladder, holder-island verdicts, sweep invariants). Tests that pin their
# own AL_GC_MODE win (per-test pins apply after ROUND_ENV).
run_gc_full_round() {
    local gc_effective=""
    if [ -n "$FILTERED_CATEGORIES" ]; then
        gc_effective="$(categories_intersect "$FILTERED_CATEGORIES" "gc")"
        gc_effective="$(echo $gc_effective | xargs)"
    else
        gc_effective="gc"
    fi
    if [ -z "$gc_effective" ]; then
        return 0
    fi
    echo ""
    echo "========================================="
    echo "  Mode round: full forensics (AL_GC_MODE=full)"
    echo "========================================="
    ROUND_ENV="AL_GC_MODE=full"
    ROUND_CATEGORIES="$gc_effective"
    ROUND_SKIP_SPEC="true"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "GC Full-Forensics Round" ""
    ROUND_ENV=""
    ROUND_CATEGORIES=""
    ROUND_SKIP_SPEC="false"
    ROUND_SKIP_UT="false"
    ROUND_SKIP_MEM="false"
}

if [ -n "$STRESS_ONLY" ]; then
    # Crash-topic focus: run the stress rounds only. The default M:N round
    # and the single-worker round are skipped entirely so a crash hunt
    # spends zero time on unrelated categories or sub-suites.
    echo ""
    echo "Stress-only mode: default and single-worker rounds skipped (--stress-only)"
    run_scheduling_stress_round
    run_gc_stress_round
    run_gc_cycle_round
    run_gc_full_round
elif [ "$MODE_ROUNDS" = true ] && [ "$RUN_MODE" = "single" ]; then
    echo ""
    echo "========================================="
    echo "  Mode round: single worker (AL_CO_MN=0)"
    echo "========================================="
    ROUND_ENV="AL_CO_MN=0"
    ROUND_SKIP_UT="true"
    ROUND_SKIP_MEM="true"
    run_test_round "Single-Worker Round" ""

    run_forced_parallel_round
    if [ "$STRESS_ROUNDS" = true ]; then
        run_scheduling_stress_round
        run_gc_stress_round
    fi
    run_gc_cycle_round
    run_gc_full_round
    ROUND_ENV=""
    ROUND_CATEGORIES=""
else
    # Plain gate (single or double round, no mode rounds): the cycle
    # collector round is still part of the standard verification - the
    # default round covers the RC-only process default, this covers the
    # opt-in collector, and the full round covers the forensic oracle.
    run_gc_cycle_round
    run_gc_full_round
fi

print_final_summary
exit "$FINAL_EXIT"
