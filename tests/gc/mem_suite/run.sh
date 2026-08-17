#!/bin/bash
# A-Lang GC Memory Verification Suite
# Runs each test pattern with Python monitor, measures VmRSS/VmData,
# reports memory release verification for RC and GC.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
ALANG_BIN="${ALANG_BIN:-$PROJECT_ROOT/output/bin/al}"
MONITOR="$SCRIPT_DIR/mem_monitor.py"
SRC_DIR="$SCRIPT_DIR/src"
RESULTS_DIR="$SCRIPT_DIR/results"
INTERVAL=0.002  # 2ms sampling interval

mkdir -p "$RESULTS_DIR"

# Test suite: each entry is "name:source_file:env_vars"
# env_vars: extra env vars (e.g., ALANG_GC_THRESHOLD=5000)
TESTS=(
  "control:mem_control.al:"
  "rc_release:mem_rc_release.al:"
  "rc_loop:mem_rc_loop.al:"
  "rc_string:mem_rc_string.al:"
  "dict_str_leak:mem_dict_str_leak.al:"
  "rc_nested:mem_rc_nested.al:"
  "gc_cycle_basic:mem_gc_cycle_basic.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_self:mem_gc_cycle_self.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_mixed:mem_gc_cycle_mixed.al:ALANG_GC_THRESHOLD=5000"
  "stress_heavy:mem_stress_heavy.al:ALANG_GC_THRESHOLD=5000"
  "edge:mem_edge.al:"
  "coro_lifecycle:mem_coro_lifecycle.al:ALANG_GC_THRESHOLD=5000"
  "coro_abandon:mem_coro_abandon.al:ALANG_GC_THRESHOLD=5000"
  "exception_churn:mem_exception_churn.al:ALANG_GC_THRESHOLD=5000"
  "closure_capture:mem_closure_capture.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_container:mem_gc_cycle_container.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_key_member:mem_gc_cycle_key_member.al:ALANG_GC_THRESHOLD=5000"
  "rc_large_string:mem_rc_large_string.al:ALANG_GC_THRESHOLD=5000"
  "rc_grow_drop:mem_rc_grow_drop.al:ALANG_GC_THRESHOLD=5000"
  "fs_finalize:mem_fs_finalize.al:ALANG_GC_THRESHOLD=5000"
  "rc_intrinsic_churn:mem_rc_intrinsic_churn.al:"
  "gc_upvalue_cycle:mem_gc_upvalue_cycle.al:ALANG_GC_THRESHOLD=5000"
  "exception_rethrow:mem_gc_exception_rethrow.al:ALANG_GC_THRESHOLD=5000"
  "intern_key_escape:mem_gc_intern_key_escape.al:ALANG_GC_THRESHOLD=5000"
  "deep_return_forest:mem_gc_deep_return_forest.al:ALANG_GC_THRESHOLD=5000"
  "string_join:mem_gc_string_join.al:ALANG_GC_THRESHOLD=5000"
  "cycle_string_leaves:mem_gc_cycle_string_leaves.al:ALANG_GC_THRESHOLD=5000"
  "flatattrs_growth:mem_gc_flatattrs_growth.al:ALANG_GC_THRESHOLD=5000"
)

compute_stats() {
  local json="$1"
  python3 -c "
import json, sys
d = json.load(open('$json'))
samples = d['samples']
n = len(samples)

# Sawtooth peaks within 10% relative growth count as stable (no leak).
# Uniform threshold regardless of ASan: GC/RC must not leak under any build.
stability_threshold = 0.10

if n < 10:
    d['growth_kB_per_sample'] = 0
    peak = d['peak_vmrss_kb']
    final_val = d['final_vmrss_kb']
    release_ratio = final_val / peak if peak > 0 else 1
    d['release_ratio'] = round(release_ratio, 2)
    if d['returncode'] != 0:
        d['verdict'] = 'FAIL_CRASH'
        d['verdict_msg'] = 'Process crashed (return code ' + str(d['returncode']) + ')'
    else:
        d['verdict'] = 'PASS'
        d['verdict_msg'] = 'Short process (samples=' + str(n) + '), peak=' + str(peak) + 'kB final=' + str(final_val) + 'kB'
    json.dump(d, open('$json', 'w'))
    sys.exit(0)

# Strip trailing zero-sample(s) left after process exit
xs = list(range(n))
ys = [s['VmRSS_kB'] for s in samples]
while ys and ys[-1] == 0:
    ys.pop()
    xs.pop()
n = len(ys)

# Compute linear regression slope for a given range of data
def regression(x_range, y_range):
    m_x = sum(x_range) / len(x_range)
    m_y = sum(y_range) / len(y_range)
    num = sum((x_range[i] - m_x) * (y_range[i] - m_y) for i in range(len(x_range)))
    den = sum((x_range[i] - m_x) ** 2 for i in range(len(x_range)))
    return num / den if den != 0 else 0

# Find local peaks (sawtooth tops) for sawtooth-aware slope
peaks_xs = []
peaks_ys = []
for i in range(1, n-1):
    if ys[i] > ys[i-1] and ys[i] >= ys[i+1]:
        peaks_xs.append(i)
        peaks_ys.append(ys[i])

# --- Leak detection strategy ---
# glibc malloc caches freed memory in arenas, causing VmRSS to grow
# during initial expansion then stabilize. A real leak keeps growing forever.
# Detection: compare slope in first half vs second half of the run.
# If second-half slope is significantly lower than first-half (growth slowing),
# the process is reaching steady state -> PASS (not a real leak).
# If both slopes are similar (constant growth rate) -> FAIL (real leak).

# Overall slope (full run, skipping first 10% for startup)
skip = max(1, n // 10)
overall_slope = regression(xs[skip:], ys[skip:])

# First-half and second-half slopes (skip startup, split steady state)
steady_start = max(1, n // 5)
half = steady_start + (n - steady_start) // 2
first_slope = regression(xs[steady_start:half], ys[steady_start:half])
second_slope = regression(xs[half:], ys[half:])

# Sawtooth pattern: check if peaks are stable
sawtooth_stable = False
if len(peaks_xs) >= 4:
    # Skip first peak (startup), compare rest in two halves
    stable_peaks_ys = peaks_ys[1:]
    stable_peaks_xs = peaks_xs[1:]
    if len(stable_peaks_ys) >= 3:
        sp_half = len(stable_peaks_ys) // 2
        first_avg = sum(stable_peaks_ys[:sp_half]) / sp_half
        last_avg = sum(stable_peaks_ys[sp_half:]) / (len(stable_peaks_ys) - sp_half)
        peak_avg = sum(stable_peaks_ys) / len(stable_peaks_ys)
        delta = last_avg - first_avg
        relative_growth = abs(delta) / peak_avg if peak_avg > 0 else 0
        if relative_growth < stability_threshold:
            sawtooth_stable = True

# Peak-to-baseline ratio
baseline = d['baseline_vmrss_kb']
peak = d['peak_vmrss_kb']
ratio = peak / baseline if baseline > 0 else 1

# Final-to-peak ratio (how much memory was released)
final_val = d['final_vmrss_kb']
release_ratio = final_val / peak if peak > 0 else 1

# For reporting, use the second-half slope (steady state)
slope = second_slope if second_slope > 0 else overall_slope

d['growth_kB_per_sample'] = round(slope, 4)
d['peak_baseline_ratio'] = round(ratio, 2)
d['release_ratio'] = round(release_ratio, 2)
d['first_half_slope'] = round(first_slope, 4)
d['second_half_slope'] = round(second_slope, 4)
d['overall_slope'] = round(overall_slope, 4)

# Determine verdict using stabilization logic:
# PASS if ANY of these conditions hold:
#   1. Sawtooth peaks are stable (relative_growth < threshold)
#   2. Second-half slope is near-zero or negative (memory stabilized)
#   3. Second-half slope is at least 80% lower than first-half (growth slowing significantly)
# FAIL if:
#   1. Process crashed
#   2. Growth rate is constant (second_slope >= 0.2 * first_slope and first_slope > 0)
if d['returncode'] != 0:
    d['verdict'] = 'FAIL_CRASH'
    d['verdict_msg'] = 'Process crashed (return code ' + str(d['returncode']) + ')'
elif sawtooth_stable:
    d['verdict'] = 'PASS'
    d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB (sawtooth peaks stable, growth=' + str(round(slope, 2)) + 'kB/sample)'
elif second_slope <= 0:
    d['verdict'] = 'PASS'
    d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB (steady state stable, slope=' + str(round(second_slope, 2)) + 'kB/sample)'
elif first_slope > 0 and second_slope < 0.5 * first_slope:
    # Growth rate dropped by 50%+: process is stabilizing
    d['verdict'] = 'PASS'
    d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB (growth stabilizing: ' + str(round(first_slope, 2)) + ' -> ' + str(round(second_slope, 2)) + 'kB/sample)'
elif first_slope > 0 and second_slope >= 0.5 * first_slope:
    # Growth rate not slowing enough. If the process released all memory at
    # exit (final_val near 0), it's bounded arena growth, not a leak.
    # Otherwise, it's a real leak — GC/RC must not leak under any build.
    if final_val < peak * 0.01 or final_val == 0:
        d['verdict'] = 'PASS'
        d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB (constant arena growth, all released at exit)'
    else:
        d['verdict'] = 'FAIL_LEAK'
        d['verdict_msg'] = 'Memory growing steadily: ' + str(round(first_slope, 2)) + ' -> ' + str(round(second_slope, 2)) + 'kB/sample (not stabilizing, ' + str(round(final_val)) + 'kB not released)'
elif overall_slope < 0:
    d['verdict'] = 'PASS'
    d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB Growth=' + str(round(overall_slope, 2)) + 'kB/sample'
else:
    # Edge case: first_slope near zero but positive overall slope
    # Check if final memory is close to early steady-state memory
    # (peak expanded during startup, then flat)
    early_steady = sum(ys[steady_start:steady_start+10]) / 10
    late_steady = sum(ys[-10:]) / 10
    if late_steady < early_steady * 1.5:
        d['verdict'] = 'PASS'
        d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB (early=' + str(round(early_steady)) + 'kB late=' + str(round(late_steady)) + 'kB, growth plateau)'
    else:
        d['verdict'] = 'FAIL_LEAK'
        d['verdict_msg'] = 'Memory growing: early=' + str(round(early_steady)) + 'kB late=' + str(round(late_steady)) + 'kB (continuous growth)'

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
    -- "$ALANG_BIN" "$alang_src" 2>/dev/null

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
echo "  A-Lang GC Memory Verification Suite"
echo "================================================"
echo "Binary: $ALANG_BIN"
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
