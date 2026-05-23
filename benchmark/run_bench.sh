#!/bin/bash
# A-Lang Performance Benchmark Suite
# Compares A-Lang performance against Python, C, and C++ across multiple dimensions.
# Usage: bash benchmark/run_bench.sh
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
ALANG_BIN="$PROJECT_ROOT/build/lang/alang"
WARMUP=1    # Warmup runs (not counted, for CPU cache预热)
RUNS=5      # Measured runs (take median, more runs = more stable)

BENCHMARKS=("loop" "fibonacci" "heavy" "string")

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
run_bench() {
    local label="$1"
    local cmd="$2"
    local timeout_sec="$3"
    local times=""

    # Warmup: run without measuring (stabilize CPU cache, branch prediction)
    for i in $(seq 1 $WARMUP); do
        timeout $timeout_sec $cmd > /dev/null 2>&1 || true
    done

    # Measured runs
    for i in $(seq 1 $RUNS); do
        TIMEFORMAT='%R'
        local elapsed=$( { time timeout $timeout_sec $cmd > /dev/null 2>&1; } 2>&1 )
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
        A-Lang)  echo "$ALANG_BIN --bytecode-cache=disable $SCRIPT_DIR/bench_${bench}.al" ;;
    esac
}

# Timeout per benchmark (A-Lang recursion needs more time)
get_timeout() {
    local bench="$1"
    case "$bench" in
        fibonacci) echo "120" ;;
        *)         echo "60" ;;
    esac
}

echo "==============================================="
echo "  A-Lang Performance Benchmark Suite"
echo "==============================================="
echo "Date: $(date)"
echo "A-Lang binary: $ALANG_BIN"
echo "Warmup: $WARMUP run, Measured: $RUNS runs (median reported)"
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

# Compile native benchmarks
compile_native

# Verify all benchmarks produce correct output
echo ""
echo "Verifying benchmark outputs..."
echo "---------------------------------------------"

for bench in "${BENCHMARKS[@]}"; do
    tout=$( get_timeout "$bench" )
    ref=$( timeout $tout "$SCRIPT_DIR/bench_${bench}_c" 2>/dev/null )
    echo "  $bench (C reference): $ref"

    for lang in "C++" "Python" "A-Lang"; do
        cmd=$( get_cmd "$bench" "$lang" )
        output=$( timeout $tout $cmd 2>/dev/null )
        if [ "$output" != "$ref" ]; then
            echo "    WARNING: $bench/$lang output mismatch! Got: $output"
        fi
    done
done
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
    for lang in "C" "C++" "Python" "A-Lang"; do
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
printf "%-15s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s\n" \
    "Benchmark" "C(ms)" "C++(ms)" "Python(ms)" "A-Lang(ms)" "AL/C ratio" "AL/Py ratio"
echo "-----------------------------------------------------------------------------------------------"

for bench in "${BENCHMARKS[@]}"; do
    c_ms=${RESULTS["$bench,C"]}
    cpp_ms=${RESULTS["$bench,C++"]}
    py_ms=${RESULTS["$bench,Python"]}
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

    printf "%-15s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s\n" \
        "$bench" "$c_ms" "$cpp_ms" "$py_ms" "$al_ms" "${al_c_ratio}x" "${al_py_ratio}x"
done

echo ""
echo "==============================================="
echo "  Analysis"
echo "==============================================="
echo ""
echo "Ratio interpretation:"
echo "  AL/C ratio  = How many times slower A-Lang is than C"
echo "  AL/Py ratio = How many times slower (or faster) A-Lang is than Python"
echo "  AL/Py < 1.0x means A-Lang is FASTER than Python"
echo "  AL/Py > 1.0x means A-Lang is SLOWER than Python"
echo ""

echo "Summary:"
for bench in "${BENCHMARKS[@]}"; do
    al_ms=${RESULTS["$bench,A-Lang"]}
    py_ms=${RESULTS["$bench,Python"]}
    c_ms=${RESULTS["$bench,C"]}
    ratio=$( echo "scale=2; $al_ms / $py_ms" | bc )
    vs_c=$( echo "scale=2; $al_ms / $c_ms" | bc )
    echo "  $bench: A-Lang is ${ratio}x Python, ${vs_c}x C"
done

echo ""
echo "Benchmark completed at $(date)"

# Clean up compiled binaries
for bench in "${BENCHMARKS[@]}"; do
    rm -f "$SCRIPT_DIR/bench_${bench}_c" "$SCRIPT_DIR/bench_${bench}_cpp"
done