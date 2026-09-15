#!/bin/bash
# ALang GC Memory Verification Suite
# Runs each test pattern with Python monitor, measures VmRSS/VmData,
# reports memory release verification for RC and GC.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
AL_TEST_BIN="${AL_TEST_BIN:-$PROJECT_ROOT/output/bin/al}"
MONITOR="$SCRIPT_DIR/mem_monitor.py"
SRC_DIR="$SCRIPT_DIR/src"
RESULTS_DIR="$SCRIPT_DIR/results"
INTERVAL=0.002  # 2ms sampling interval

mkdir -p "$RESULTS_DIR"

# RSS-based leak detection is invalid under an ASan build: the ASan allocator
# quarantines freed chunks and adds redzones, so process RSS grows steadily
# even for perfectly released allocations until the quarantine saturates.
# Skip the suite instead of reporting allocator artifacts as leaks.
if grep -iq '^ENABLE_ASAN:BOOL=ON' "$PROJECT_ROOT/build/CMakeCache.txt" 2>/dev/null; then
  echo "SKIP: RSS-based leak detection is invalid under an ASan build"
  echo "(the ASan allocator quarantines freed chunks, so RSS growth is an"
  echo "allocator artifact, not a leak signal). Run the suite on a Release build."
  exit 0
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
  "coro_abandon:mem_coro_abandon.al:AL_GC_THRESHOLD=5000"
  "exception_churn:mem_exception_churn.al:AL_GC_THRESHOLD=5000"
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
  # Delegate to mem_monitor.compute_verdict (single source of truth for the
  # verdict heuristic, shared with run.ps1/Windows). Recompute here so the
  # JSON on disk always reflects the current logic even if the monitor that
  # wrote it was older.
  python3 -c "
import json, sys
sys.path.insert(0, '$SCRIPT_DIR')
from mem_monitor import compute_verdict
d = json.load(open('$json'))
d = compute_verdict(d)
json.dump(d, open('$json', 'w'))
"
}

run_test() {
  local name="$1"
  local src="$2"
  local env_vars="$3"
  local json_out="$RESULTS_DIR/${name}.json"
  local alang_src="$SRC_DIR/$src"

  echo -n "  [$name] running ... "

  # Build command with env vars
  local env_prefix=""
  if [ -n "$env_vars" ]; then
    env_prefix="env $env_vars"
  fi

  # Run with monitor
  $env_prefix python3 "$MONITOR" \
    --label "$name" \
    --interval $INTERVAL \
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
  IFS=':' read -r name src env_vars <<< "$entry"
  total=$((total + 1))
  run_test "$name" "$src" "$env_vars"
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
    IFS=':' read -r name src env_vars <<< "$entry"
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
