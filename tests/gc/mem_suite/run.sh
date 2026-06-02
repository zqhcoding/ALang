#!/bin/bash
# A-Lang GC Memory Verification Suite
# Runs each test pattern with Python monitor, measures VmRSS/VmData,
# reports memory release verification for RC and GC.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
ALANG_BIN="${ALANG_BIN:-$PROJECT_ROOT/build/lang/alang}"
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
  "rc_nested:mem_rc_nested.al:"
  "gc_cycle_basic:mem_gc_cycle_basic.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_self:mem_gc_cycle_self.al:ALANG_GC_THRESHOLD=5000"
  "gc_cycle_mixed:mem_gc_cycle_mixed.al:ALANG_GC_THRESHOLD=5000"
  "stress_heavy:mem_stress_heavy.al:ALANG_GC_THRESHOLD=5000"
  "edge:mem_edge.al:"
)

compute_stats() {
  local json="$1"
  python3 -c "
import json, sys
d = json.load(open('$json'))
samples = d['samples']
n = len(samples)
if n < 3:
    d['growth_kB_per_sample'] = 0
    d['growth_verdict'] = 'insufficient_samples'
    json.dump(d, open('$json', 'w'))
    sys.exit(0)

# Linear regression: VmRSS ~ sample_index
xs = list(range(n))
ys = [s['VmRSS_kB'] for s in samples]
mean_x = sum(xs)/n
mean_y = sum(ys)/n
num = sum((xs[i]-mean_x)*(ys[i]-mean_y) for i in range(n))
den = sum((xs[i]-mean_x)**2 for i in range(n))
slope = num/den if den != 0 else 0

# Peak-to-baseline ratio
baseline = d['baseline_vmrss_kb']
peak = d['peak_vmrss_kb']
ratio = peak / baseline if baseline > 0 else 1

# Final-to-peak ratio (how much memory was released)
final_val = d['final_vmrss_kb']
release_ratio = final_val / peak if peak > 0 else 1

d['growth_kB_per_sample'] = round(slope, 4)
d['peak_baseline_ratio'] = round(ratio, 2)
d['release_ratio'] = round(release_ratio, 2)

# Determine verdict
if d['returncode'] != 0:
    d['verdict'] = 'FAIL_CRASH'
    d['verdict_msg'] = 'Process crashed (return code ' + str(d['returncode']) + ')'
elif slope > 2.0:
    d['verdict'] = 'FAIL_LEAK'
    d['verdict_msg'] = 'Memory growing: ' + str(round(slope, 2)) + ' kB/sample (threshold: 2.0)'
elif release_ratio > 0.95:
    d['verdict'] = 'WARN_NO_RELEASE'
    d['verdict_msg'] = 'Final memory close to peak: ' + str(round(release_ratio*100, 1)) + '% (no release detected)'
else:
    d['verdict'] = 'PASS'
    d['verdict_msg'] = 'Peak=' + str(peak) + 'kB Final=' + str(final_val) + 'kB Growth=' + str(round(slope, 2)) + 'kB/sample'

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
    local json_out="$RESULTS_DIR/${name}.json"
    verdict=$(python3 -c "import json; d=json.load(open('$json_out')); print(d['verdict'])")
    if [ "$verdict" != "PASS" ]; then
      msg=$(python3 -c "import json; d=json.load(open('$json_out')); print(d['verdict_msg'])")
      echo "  - $name: $verdict ($msg)"
    fi
  done
  exit 1
fi

exit 0
