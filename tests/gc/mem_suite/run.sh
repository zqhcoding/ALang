#!/bin/bash
# ALang GC Memory Verification Suite
# Runs each test pattern with the ALang monitor (mem_monitor.al), measures
# RSS via sys.processMemory, reports memory release verification for RC and GC.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
AL_TEST_BIN="${AL_TEST_BIN:-$PROJECT_ROOT/output/bin/al}"
MONITOR="$SCRIPT_DIR/mem_monitor.al"
SRC_DIR="$SCRIPT_DIR/src"
RESULTS_DIR="$SCRIPT_DIR/results"
INTERVAL=0.002  # 2ms sampling interval
# Leak verdicts run under the forensic full mark-sweep (AL_GC_MODE=full):
# the suite verifies the strictest global liveness semantics - root-reachable
# objects survive, everything else reclaims - and the mark-sweep exercises the
# verdict/island path the production cycle collector does not. The gate moved
# back to full mode now that the verdict-condemnation stale-slot defect is
# fixed (reviews/issues/issue_266: borrow-pinned data children of condemned
# islands kept entry slots into freed members; their deferred release unreffed
# freed memory). The cycle collector remains selectable by hand for its own
# forensics.
export AL_GC_MODE=full
# Round census for the short-span skip honesty: the monitor counts [GCSTATS]
# lines and warns when a run fired zero reclaim rounds (nothing was
# collectable-judged - the plateau it passes may be un-reclaimed cycles).
export AL_GC_STATS=1

mkdir -p "$RESULTS_DIR"

# Memory-contract tests pin single-worker runtime semantics: the RSS-slope
# leak verdicts measure deterministic allocation patterns that the parallel
# scheduler's worker startup/thread timing would noise (verdict envelope
# assumptions assume one thread). Parallel coverage lives in the functional
# suites instead.
export AL_CO_MAXPROCS=1
export AL_CO_MN=1

# Under an ASan build the RSS-slope leak verdict is invalid: the ASan
# allocator quarantines freed chunks and adds redzones, so RSS climbs even
# when every allocation is released. Run the suite anyway with a verdict that
# holds under ASan: process exit status, ASan/LSan runtime error reports, and
# the slope of the GC heap's byte footprint (AL_GC_ALLOC_TRACE_MS makes the
# runtime emit SlabAllocator::ReservedBytes checkpoints; the monitor verifies
# the tail slope). Release trees keep the RSS leak verdict.
MONITOR_ARGS=()
ALLOC_TRACE_MS=""
# Per-case wall budget: the monitor kills the child at the deadline and
# records FAIL_BUDGET, so a stuck or pathologically slow case fails its own
# run instead of blocking the whole suite (a past fs_finalize monitor-starve
# observation held the gate for 39+ minutes). ASan runs get more headroom
# (the sanitizer multiplies the churn cases' cost); AL_MEM_SUITE_BUDGET
# overrides for local experiments.
#
# The bigstring_container_churn case runs the json stringify/parse pipeline
# several-fold slower on the Linux hosts than on the macOS development host
# (measured 263-264s vs 85s at the same commit, verdict clean - the workload
# is host-speed-bound, not leak-bound; the Windows runner widens its budget
# for the same reason). Linux gets the correspondingly wider release budget.
CASE_BUDGET="240"
if [ "$(uname -s)" = "Linux" ]; then
  CASE_BUDGET="480"
fi
if grep -iq '^ENABLE_ASAN:BOOL=ON' "$PROJECT_ROOT/build/CMakeCache.txt" 2>/dev/null; then
  CASE_BUDGET="600"
  MONITOR_ARGS=(--verdict-mode asan)
  # 10ms keeps short tests (>0.1s) above the monitor's 10-sample floor for
  # the live-byte slope verdict.
  ALLOC_TRACE_MS="10"
  # Bound the ASan quarantine: churn tests free multi-MB buffers every
  # iteration, and the default quarantine holds them until RSS climbs past
  # 700MB and the allocator throws bad_alloc (the VM then exits with
  # MemoryError). 32MB keeps use-after-free detection within a recent window
  # while capping the RSS inflation.
  if [ -z "${ASAN_OPTIONS:-}" ]; then
    export ASAN_OPTIONS="quarantine_size_mb=32"
  fi
  # Scale the heavy churn workloads down: the ASan binary is ~40x slower on
  # the big-container json churn than release (300 iterations would run for
  # over an hour). The leak verdict is scale-free (post-sweep live floor and
  # ASan reports), so 60 iterations keep the grow/plateau phases intact
  # within minutes.
  export AL_MEM_SUITE_CHURN_ITERS=60
  echo "ASan build: verdict = exit status + ASan reports + GC heap byte slope (AL_GC_ALLOC_TRACE_MS)."
  echo ""
fi
if [ -n "${AL_MEM_SUITE_BUDGET:-}" ]; then
  CASE_BUDGET="$AL_MEM_SUITE_BUDGET"
fi

# Test suite: each entry is "name:source_file:env_vars"
# env_vars: extra env vars (e.g., AL_GC_THRESHOLD=5000)
TESTS=(
  "control:mem_control.al:"
  "rc_release:mem_rc_release.al:"
  "rc_loop:mem_rc_loop.al:"
  "rc_string:mem_rc_string.al:"
  "dict_str_leak:mem_dict_str_leak.al:"
  "rc_nested:mem_rc_nested.al:"
  "gc_cycle_basic:mem_gc_cycle_basic.al:AL_GC_THRESHOLD=5000"
  "gc_cycle_self:mem_gc_cycle_self.al:AL_GC_THRESHOLD=5000"
  "gc_cycle_mixed:mem_gc_cycle_mixed.al:AL_GC_THRESHOLD=5000"
  "stress_heavy:mem_stress_heavy.al:AL_GC_THRESHOLD=5000"
  "bigstring_container_churn:mem_gc_bigstring_container_churn.al:AL_GC_THRESHOLD=5000"
  "edge:mem_edge.al:"
  "coro_lifecycle:mem_coro_lifecycle.al:AL_GC_THRESHOLD=5000"
  "container_observe:mem_container_observe.al:AL_GC_THRESHOLD=5000"
  "coro_abandon:mem_coro_abandon.al:AL_GC_THRESHOLD=5000"
  "exception_churn:mem_exception_churn.al:AL_GC_THRESHOLD=5000:5000"
  "closure_capture:mem_closure_capture.al:AL_GC_THRESHOLD=5000"
  "gc_cycle_container:mem_gc_cycle_container.al:AL_GC_THRESHOLD=5000"
  "gc_cycle_key_member:mem_gc_cycle_key_member.al:AL_GC_THRESHOLD=5000"
  "rc_large_string:mem_rc_large_string.al:AL_GC_THRESHOLD=5000"
  "rc_grow_drop:mem_rc_grow_drop.al:AL_GC_THRESHOLD=5000"
  "fs_finalize:mem_fs_finalize.al:AL_GC_THRESHOLD=5000"
  "rc_intrinsic_churn:mem_rc_intrinsic_churn.al:"
  "gc_upvalue_cycle:mem_gc_upvalue_cycle.al:AL_GC_THRESHOLD=5000"
  "exception_rethrow:mem_gc_exception_rethrow.al:AL_GC_THRESHOLD=5000"
  "intern_key_escape:mem_gc_intern_key_escape.al:AL_GC_THRESHOLD=5000"
  "deep_return_forest:mem_gc_deep_return_forest.al:AL_GC_THRESHOLD=5000"
  "string_join:mem_gc_string_join.al:AL_GC_THRESHOLD=5000"
  "cycle_string_leaves:mem_gc_cycle_string_leaves.al:AL_GC_THRESHOLD=5000"
  "flatattrs_growth:mem_gc_flatattrs_growth.al:AL_GC_THRESHOLD=5000"
)

compute_stats() {
  local json="$1"
  # Delegate to the monitor's recompute mode (single source of truth for the
  # verdict heuristic, shared with run.ps1/Windows). Recompute here so the
  # JSON on disk always reflects the current logic even if the monitor that
  # wrote it was older.
  "$AL_TEST_BIN" "$MONITOR" --recompute "$json"
}

run_test() {
  local name="$1"
  local src="$2"
  local env_vars="$3"
  # Optional 4th field: the end-state live-object ceiling for the short-span
  # honesty check (the monitor's [GCSTATS] census vs this bound).
  local max_end_live="$4"
  local json_out="$RESULTS_DIR/${name}.json"
  local alang_src="$SRC_DIR/$src"

  echo -n "  [$name] running ... "

  # Build command with env vars (plus the ASan live-byte trace when enabled)
  local env_prefix=""
  if [ -n "$ALLOC_TRACE_MS" ]; then
    env_prefix="env AL_GC_ALLOC_TRACE_MS=$ALLOC_TRACE_MS"
  fi
  if [ -n "$env_vars" ]; then
    if [ -n "$env_prefix" ]; then
      env_prefix="$env_prefix $env_vars"
    else
      env_prefix="env $env_vars"
    fi
  fi

  # Run with the ALang monitor (child inherits the env: AL_CO_*, AL_GC_*,
  # ASAN_OPTIONS, and the ASan live-byte trace when enabled)
  local ceiling_args=()
  if [ -n "$max_end_live" ]; then
    ceiling_args=(--max-end-live "$max_end_live")
  fi
  $env_prefix "$AL_TEST_BIN" "$MONITOR" \
    "${MONITOR_ARGS[@]}" \
    "${ceiling_args[@]}" \
    --label "$name" \
    --interval $INTERVAL \
    --budget "$CASE_BUDGET" \
    --output "$json_out" \
    -- "$AL_TEST_BIN" "$alang_src" 2>/dev/null

  # Compute statistics and verdict
  compute_stats "$json_out"

  # Print result
  local verdict=$(python3 -c "import json; print(json.load(open('$json_out'))['verdict'])")
  local msg=$(python3 -c "import json; print(json.load(open('$json_out'))['verdict_msg'])")
  local samples=$(python3 -c "import json; print(len(json.load(open('$json_out'))['samples']))")

  if [ "$verdict" = "PASS" ]; then
    echo "✓ PASS  ($msg, samples=$samples)"
  else
    echo "✗ $verdict  ($msg, samples=$samples)"
  fi
}

echo "================================================"
echo "  ALang GC Memory Verification Suite"
echo "================================================"
echo "Binary: $AL_TEST_BIN"
echo "Monitor: $MONITOR"
echo "Interval: ${INTERVAL}s"
echo ""

passed=0
failed=0
total=0

for entry in "${TESTS[@]}"; do
  IFS=':' read -r name src env_vars ceiling <<< "$entry"
  total=$((total + 1))
  run_test "$name" "$src" "$env_vars" "$ceiling"
  verdict=$(python3 -c "import json; print(json.load(open('$RESULTS_DIR/${name}.json'))['verdict'])")
  if [ "$verdict" = "PASS" ]; then
    passed=$((passed + 1))
  else
    failed=$((failed + 1))
  fi
done

echo ""
echo "================================================"
echo "  Summary: $passed/$total passed, $failed failed"
echo "================================================"

if [ $failed -gt 0 ]; then
  echo ""
  echo "Failed tests:"
  for entry in "${TESTS[@]}"; do
    IFS=':' read -r name src env_vars ceiling <<< "$entry"
    json_out="$RESULTS_DIR/${name}.json"
    verdict=$(python3 -c "import json; d=json.load(open('$json_out')); print(d['verdict'])")
    if [ "$verdict" != "PASS" ]; then
      msg=$(python3 -c "import json; d=json.load(open('$json_out')); print(d['verdict_msg'])")
      echo "  - $name: $verdict ($msg)"
    fi
  done
  exit 1
fi

# Generate memory curves plot (optional: needs matplotlib; skipped if absent)
echo ""
PLOT_SCRIPT="$SCRIPT_DIR/plot_mem.py"
if [ -f "$PLOT_SCRIPT" ]; then
  if python3 -c "import matplotlib" 2>/dev/null; then
    echo "Generating memory curves plot ..."
    python3 "$PLOT_SCRIPT" "$RESULTS_DIR" "$RESULTS_DIR/mem_curves.png"
  else
    echo "Skipping memory curves plot (matplotlib not installed)"
  fi
fi

exit 0
