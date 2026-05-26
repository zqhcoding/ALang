#!/bin/bash
# A-Lang Performance Benchmark Suite
# Compares A-Lang performance against Python, C, and C++ across multiple dimensions.
# Usage: bash benchmark/run_bench.sh
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
ALANG_BIN="$PROJECT_ROOT/build/lang/alang"
WARMUP=3    # Warmup runs (stabilize CPU cache, branch prediction, NUMA locality)
RUNS=7      # Measured runs (take median, more runs = more stable)

# CPU isolation: bind benchmark processes to reduce noise from scheduler
# migration, context switches, and NUMA remote memory access.
# Strategy: auto-detect best core based on NUMA topology.
#   - If numactl available: pin to first core of first NUMA node (local memory)
#   - If only taskset available: pin to core 0
#   - Override via: PIN_CORE=N bash benchmark/run_bench.sh
#   - Disable pinning: NO_PIN=1 bash benchmark/run_bench.sh
PIN_CMD=""
if [ "${NO_PIN:-0}" = "1" ]; then
    echo "CPU pinning: disabled (NO_PIN=1)"
elif [ -n "${PIN_CORE:-}" ]; then
    # User-specified core
    if command -v taskset &> /dev/null; then
        PIN_CMD="taskset -c $PIN_CORE"
        echo "CPU pinning: using core $PIN_CORE (user-specified)"
    else
        echo "CPU pinning: taskset not available, skipping"
    fi
elif command -v numactl &> /dev/null; then
    # Auto-detect: use first core of first NUMA node for local memory access
    FIRST_NUMA_NODE=$(numactl --hardware | grep "^available:" | sed 's/[()]/ /g' | awk '{print $4}' | cut -d- -f1 | cut -d, -f1)
    FIRST_CORE=$(numactl --hardware | awk "/^node ${FIRST_NUMA_NODE} cpus:/ {print \$4}")
    PIN_CMD="numactl --cpunodebind=$FIRST_NUMA_NODE --membind=$FIRST_NUMA_NODE taskset -c $FIRST_CORE"
    echo "CPU pinning: NUMA node $FIRST_NUMA_NODE, core $FIRST_CORE (auto-detected)"
elif command -v taskset &> /dev/null; then
    # Fallback: taskset to core 0
    PIN_CMD="taskset -c 0"
    echo "CPU pinning: core 0 (taskset, no NUMA)"
else
    echo "CPU pinning: numactl/taskset not available, running without pinning"
fi

BENCHMARKS=("loop" "fibonacci" "recursive" "heavy" "string" "mutual")

# Compile C/C++ benchmarks with -O3 (same optimization level as alang binary)
compile_native() {
    echo "Compiling native benchmarks..."
    for bench in "${BENCHMARKS[@]}"; do
        gcc -O3 -o "$SCRIPT_DIR/bench_${bench}_c" "$SCRIPT_DIR/bench_${bench}.c"
        g++ -O3 -o "$SCRIPT_DIR/bench_${bench}_cpp" "$SCRIPT_DIR/bench_${bench}.cpp"
    done
    echo "Done."
}

# Run a benchmark multiple times and compute median time (ms)
# Includes warmup runs to fill CPU cache and stabilize branch prediction
# Uses CPU pinning (taskset) to reduce scheduler noise
run_bench() {
    local label="$1"
    local cmd="$2"
    local timeout_sec="$3"
    local times=""

    # Warmup: run without measuring (stabilize CPU cache, branch prediction, core migration)
    for i in $(seq 1 $WARMUP); do
        timeout $timeout_sec $PIN_CMD $cmd > /dev/null 2>&1 || true
    done

    # Measured runs (pinned to reduce noise)
    for i in $(seq 1 $RUNS); do
        TIMEFORMAT='%R'
        local elapsed=$( { time timeout $timeout_sec $PIN_CMD $cmd > /dev/null 2>&1; } 2>&1 )
        local ms_int=$( echo "$elapsed * 1000" | bc | cut -d. -f1 )
        times="$times $ms_int"
    done

    # Compute median (most stable statistic for benchmarking)
    local sorted=$( echo $times | tr ' ' '\n' | sort -n | head -$RUNS )
    local mid=$(( RUNS / 2 + 1 ))
    local median=$( echo "$sorted" | sed -n "${mid}p" )
    echo "$median"
}

# Get command for a given benchmark and language
get_cmd() {
    local bench="$1"
    local lang="$2"
    case "$lang" in
        C)       echo "$SCRIPT_DIR/bench_${bench}_c" ;;
        C++)     echo "$SCRIPT_DIR/bench_${bench}_cpp" ;;
        Python)  echo "python3 $SCRIPT_DIR/bench_${bench}.py" ;;
        TS+Bun)  echo "bun run $SCRIPT_DIR/bench_${bench}.ts" ;;
        A-Lang)  echo "$ALANG_BIN --bytecode-cache=disable $SCRIPT_DIR/bench_${bench}.al" ;;
    esac
}

# Timeout per benchmark (A-Lang recursion needs more time)
get_timeout() {
    local bench="$1"
    case "$bench" in
        fibonacci|recursive) echo "120" ;;
        *)         echo "60" ;;
    esac
}

echo "==============================================="
echo "  A-Lang Performance Benchmark Suite"
echo "==============================================="
echo "Date: $(date)"
echo "A-Lang binary: $ALANG_BIN"
echo "Warmup: $WARMUP runs, Measured: $RUNS runs (median reported)"
echo "Pinning strategy: $PIN_CMD (override: PIN_CORE=N or NO_PIN=1)"
echo ""

# Check prerequisites
if [ ! -f "$ALANG_BIN" ]; then
    echo "ERROR: alang binary not found at $ALANG_BIN"
    echo "Please run 'bash build.sh' first."
    exit 1
fi

if ! command -v bc &> /dev/null; then
    echo "ERROR: 'bc' command not found (needed for time calculation)"
    exit 1
fi

if ! command -v bun &> /dev/null; then
    echo "ERROR: 'bun' command not found (needed for TS+Bun benchmarks)"
    echo "Please install bun: curl -fsSL https://bun.sh/install | bash"
    exit 1
fi

# Compile native benchmarks
compile_native

# Verify all benchmarks produce correct output before measuring performance.
# Integer benchmarks use exact string comparison; heavy (float) uses numeric tolerance.

# Compare two float strings within tolerance (handles scientific notation via printf).
float_eq() {
    local a="$1" b="$2" tol="${3:-0.001}"
    a=$(echo "$a" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
    b=$(echo "$b" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
    if echo "$a" | grep -qi 'e'; then
        a=$(printf "%.15f" "$a" 2>/dev/null)
    fi
    if echo "$b" | grep -qi 'e'; then
        b=$(printf "%.15f" "$b" 2>/dev/null)
    fi
    local diff
    diff=$(echo "scale=15; d=$a-$b; if(d<0) d=-d; d" | bc -l 2>/dev/null)
    [ -z "$diff" ] && return 1
    echo "$diff < $tol" | bc -l | grep -q 1
}

echo ""
echo "Verifying benchmark outputs..."
echo "---------------------------------------------"

ALL_CORRECT=true
for bench in "${BENCHMARKS[@]}"; do
    tout=$( get_timeout "$bench" )
    ref=$( timeout $tout $PIN_CMD "$SCRIPT_DIR/bench_${bench}_c" 2>/dev/null )
    echo "  $bench (C reference): $ref"

    for lang in "C++" "Python" "TS+Bun" "A-Lang"; do
        cmd=$( get_cmd "$bench" "$lang" )
        output=$( timeout $tout $PIN_CMD $cmd 2>/dev/null )

        if [ -z "$output" ]; then
            echo "    ✗ $bench/$lang: no output (timeout or execution error)"
            ALL_CORRECT=false
            continue
        fi

        if [ "$bench" = "heavy" ]; then
            if float_eq "$output" "$ref"; then
                :  # match OK
            else
                echo "    ✗ $bench/$lang: got $output, expected $ref"
                ALL_CORRECT=false
            fi
        else
            if [ "$output" != "$ref" ]; then
                echo "    ✗ $bench/$lang: got $output, expected $ref"
                ALL_CORRECT=false
            fi
        fi
    done
done

echo ""
if [ "$ALL_CORRECT" != "true" ]; then
    echo "✗ Some benchmarks produced incorrect output. Performance results would be meaningless."
    echo "  Fix correctness before measuring performance."
    # Clean up compiled binaries
    for bench in "${BENCHMARKS[@]}"; do
        rm -f "$SCRIPT_DIR/bench_${bench}_c" "$SCRIPT_DIR/bench_${bench}_cpp"
    done
    exit 1
fi
echo "✓ All outputs match reference."
echo ""

# Run performance measurements
echo "==============================================="
echo "  Running Performance Measurements"
echo "==============================================="
echo ""

declare -A RESULTS

echo "Running benchmarks ($WARMUP warmup + $RUNS measured, reporting median)..."

for bench in "${BENCHMARKS[@]}"; do
    tout=$( get_timeout "$bench" )
    for lang in "C" "C++" "Python" "TS+Bun" "A-Lang"; do
        echo -n "  $bench/$lang... "
        cmd=$( get_cmd "$bench" "$lang" )
        RESULTS["$bench,$lang"]=$( run_bench "$bench/$lang" "$cmd" "$tout" )
        echo "${RESULTS["$bench,$lang"]} ms"
    done
done

echo ""
echo "==============================================="
echo "  Performance Comparison Results"
echo "==============================================="
echo ""

# Print comparison table
printf "%-15s | %-10s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s | %-12s\n" \
    "Benchmark" "C(ms)" "C++(ms)" "Python(ms)" "Bun(ms)" "A-Lang(ms)" "AL/C ratio" "AL/Py ratio" "AL/Bun ratio"
echo "-------------------------------------------------------------------------------------------------------------------"

for bench in "${BENCHMARKS[@]}"; do
    c_ms=${RESULTS["$bench,C"]}
    cpp_ms=${RESULTS["$bench,C++"]}
    py_ms=${RESULTS["$bench,Python"]}
    bun_ms=${RESULTS["$bench,TS+Bun"]}
    al_ms=${RESULTS["$bench,A-Lang"]}

    # Compute ratios
    if [ "$c_ms" -gt 0 ] && [ "$al_ms" -gt 0 ]; then
        al_c_ratio=$( echo "scale=2; $al_ms / $c_ms" | bc )
    else
        al_c_ratio="N/A"
    fi

    if [ "$py_ms" -gt 0 ] && [ "$al_ms" -gt 0 ]; then
        al_py_ratio=$( echo "scale=2; $al_ms / $py_ms" | bc )
    else
        al_py_ratio="N/A"
    fi

    if [ "$bun_ms" -gt 0 ] && [ "$al_ms" -gt 0 ]; then
        al_bun_ratio=$( echo "scale=2; $al_ms / $bun_ms" | bc )
    else
        al_bun_ratio="N/A"
    fi

    printf "%-15s | %-10s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s | %-12s\n" \
        "$bench" "$c_ms" "$cpp_ms" "$py_ms" "$bun_ms" "$al_ms" "${al_c_ratio}x" "${al_py_ratio}x" "${al_bun_ratio}x"
done

echo ""
echo "==============================================="
echo "  Analysis"
echo "==============================================="
echo ""
echo "Ratio interpretation:"
echo "  AL/C ratio   = How many times slower A-Lang is than C"
echo "  AL/Py ratio  = How many times slower (or faster) A-Lang is than Python"
echo "  AL/Bun ratio = How many times slower (or faster) A-Lang is than Bun/TS"
echo "  AL/Py < 1.0x means A-Lang is FASTER than Python"
echo "  AL/Py > 1.0x means A-Lang is SLOWER than Python"
echo ""

echo "Summary:"
for bench in "${BENCHMARKS[@]}"; do
    al_ms=${RESULTS["$bench,A-Lang"]}
    py_ms=${RESULTS["$bench,Python"]}
    c_ms=${RESULTS["$bench,C"]}
    bun_ms=${RESULTS["$bench,TS+Bun"]}
    vs_py=$( echo "scale=2; $al_ms / $py_ms" | bc )
    vs_c=$( echo "scale=2; $al_ms / $c_ms" | bc )
    vs_bun=$( echo "scale=2; $al_ms / $bun_ms" | bc )
    echo "  $bench: A-Lang is ${vs_py}x Python, ${vs_bun}x Bun/TS, ${vs_c}x C"
done

echo ""
echo "Benchmark completed at $(date)"

# Clean up compiled binaries
for bench in "${BENCHMARKS[@]}"; do
    rm -f "$SCRIPT_DIR/bench_${bench}_c" "$SCRIPT_DIR/bench_${bench}_cpp"
done