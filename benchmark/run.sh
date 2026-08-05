#!/bin/bash
# A-Lang Performance Benchmark Suite
# Compares A-Lang performance against Python, C, C++, Java, Go, and Bun/TS across multiple dimensions.
# Usage: bash benchmark/run.sh [--al-only] [--c-only]
#   (no flags)         Run all languages (C, C++, Java, Go, Python, TS+Bun, A-Lang)
#   --al-only       Only run A-Lang (combine with --c-only to also run C)
#   --c-only           Only run C (combine with --al-only to also run A-Lang)
# Examples:
#   bash benchmark/run.sh --al-only --c-only   # Run A-Lang + C only
#   bash benchmark/run.sh --al-only            # Run A-Lang only
#   bash benchmark/run.sh --c-only                # Run C only
set -e

# Platform detection
OS_TYPE="linux"
case "$(uname -s)" in
    Darwin) OS_TYPE="macos" ;;
    Linux)  OS_TYPE="linux" ;;
    *)      echo "Unsupported OS: $(uname -s)"; exit 1 ;;
esac

# macOS ships Bash 3.2 which lacks associative arrays (declare -A) needed below.
# Re-exec with a newer bash (e.g., Homebrew's) when available. No-op elsewhere.
if [ "${BASH_VERSINFO[0]:-3}" -lt 4 ]; then
    for newer_bash in /opt/homebrew/bin/bash /usr/local/bin/bash /bin/bash; do
        if [ -x "$newer_bash" ] && "$newer_bash" -c 'exit $((BASH_VERSINFO[0] < 4))'; then
            exec "$newer_bash" "$0" "$@"
        fi
    done
    echo "error: bash 4+ required (associative arrays). Install via 'brew install bash'." >&2
    exit 1
fi

# Portable timeout
if command -v gtimeout &>/dev/null; then
    TIMEOUT_CMD="gtimeout"
elif command -v timeout &>/dev/null; then
    TIMEOUT_CMD="timeout"
else
    TIMEOUT_CMD=""
fi
timeout_run() {
    local sec="$1"
    shift
    if [ -n "$TIMEOUT_CMD" ]; then
        $TIMEOUT_CMD "$sec" "$@"
    else
        "$@"
    fi
}

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
ALANG_BIN="$PROJECT_ROOT/output/bin/al"
WARMUP=3    # Warmup runs (stabilize CPU cache, branch prediction, NUMA locality)
RUNS=7      # Measured runs (take median, more runs = more stable)

# CPU isolation: bind benchmark processes to reduce noise from scheduler
# migration, context switches, and NUMA remote memory access.
# Strategy: auto-detect best core based on NUMA topology.
#   - If numactl available: pin to first core of first NUMA node (local memory)
#   - If only taskset available: pin to core 0
#   - Override via: PIN_CORE=N bash benchmark/run.sh
#   - Disable pinning: NO_PIN=1 bash benchmark/run.sh
PIN_CMD=""
if [ "${NO_PIN:-0}" = "1" ]; then
    echo "CPU pinning: disabled (NO_PIN=1)"
elif [ -n "${PIN_CORE:-}" ]; then
    if command -v taskset &> /dev/null; then
        PIN_CMD="taskset -c $PIN_CORE"
        echo "CPU pinning: using core $PIN_CORE (user-specified)"
    else
        echo "CPU pinning: taskset not available, skipping"
    fi
elif command -v numactl &> /dev/null; then
    FIRST_NUMA_NODE=$(numactl --hardware | grep "^available:" | sed 's/[()]/ /g' | awk '{print $4}' | cut -d- -f1 | cut -d, -f1)
    FIRST_CORE=$(numactl --hardware | awk "/^node ${FIRST_NUMA_NODE} cpus:/ {print \$4}")
    PIN_CMD="numactl --cpunodebind=$FIRST_NUMA_NODE --membind=$FIRST_NUMA_NODE taskset -c $FIRST_CORE"
    echo "CPU pinning: NUMA node $FIRST_NUMA_NODE, core $FIRST_CORE (auto-detected)"
elif command -v taskset &> /dev/null; then
    PIN_CMD="taskset -c 0"
    echo "CPU pinning: core 0 (taskset, no NUMA)"
else
    echo "CPU pinning: numactl/taskset not available, running without pinning"
fi

# Auto-discover all subdirectory benchmarks: <subdir>/<name> from benchmark/*/*.al
# Skip helper files (prefixed with bench_module_lib or similar non-runnable helpers)
ALL_BENCHES=()
for dir in "$SCRIPT_DIR"/*/; do
    [ -d "$dir" ] || continue
    for alfile in "$dir"*.al; do
        [ -f "$alfile" ] || continue
        rel="${alfile#$SCRIPT_DIR/}"
        subdir=$(dirname "$rel")
        base=$(basename "$alfile" .al)
        # Skip helper modules that are imported by other benchmarks
        case "$base" in
            bench_module_lib) continue ;;
        esac
        ALL_BENCHES+=("$subdir/$base")
    done
done

# Temp directory for all compiled artifacts (C/C++/Go/Java binaries and class files)
BUILD_TMPDIR=$(mktemp -d)
trap "rm -rf '$BUILD_TMPDIR'" EXIT

AL_ONLY=false
C_ONLY=false
for arg in "$@"; do
  case "$arg" in
    --al-only) AL_ONLY=true ;;
    --c-only)     C_ONLY=true ;;
    "") ;;
    *) echo "Unknown option: $arg"; echo "Usage: $0 [--al-only] [--c-only]"; exit 1 ;;
  esac
done

# If neither flag is set, run all languages (including A-Lang and C)
if ! $AL_ONLY && ! $C_ONLY; then
  RUN_ALL=true
else
  RUN_ALL=false
fi

# Compile C/C++ benchmarks with -O3
compile_native() {
    echo "Compiling native benchmarks to $BUILD_TMPDIR..."
    for bench in "${ALL_BENCHES[@]}"; do
        subdir="${bench%%/*}"
        name="${bench#*/}"
        cc -O3 -o "$BUILD_TMPDIR/${subdir}_${name}_c" "$SCRIPT_DIR/$subdir/${name}.c"
        c++ -O3 -o "$BUILD_TMPDIR/${subdir}_${name}_cpp" "$SCRIPT_DIR/$subdir/${name}.cpp"
    done
    echo "Done."
}

compile_java() {
    JAVA_AVAILABLE=false
    JAVAC_CMD=""
    if command -v javac &> /dev/null; then
        JAVAC_CMD="javac"
    elif command -v java &> /dev/null; then
        ECJ_JAR="/tmp/opencode/ecj.jar"
        if [ ! -f "$ECJ_JAR" ]; then
            echo "Warning: neither 'javac' nor ecj.jar found. Java benchmarks will be skipped."
            echo "  Install JDK: sudo apt-get install openjdk-11-jdk"
            return
        fi
        JAVAC_CMD="java -jar $ECJ_JAR"
    else
        echo "Warning: 'java' not found. Java benchmarks will be skipped."
        return
    fi
    JAVA_AVAILABLE=true
    echo "Compiling Java benchmarks to $BUILD_TMPDIR..."
    for bench in "${ALL_BENCHES[@]}"; do
        subdir="${bench%%/*}"
        name="${bench#*/}"
        $JAVAC_CMD -d "$BUILD_TMPDIR" "$SCRIPT_DIR/$subdir/${name}.java" 2>&1
    done
    echo "Done."
}

compile_go() {
    GO_AVAILABLE=false
    if command -v go &> /dev/null; then
        GO_AVAILABLE=true
        echo "Compiling Go benchmarks to $BUILD_TMPDIR..."
        for bench in "${ALL_BENCHES[@]}"; do
            subdir="${bench%%/*}"
            name="${bench#*/}"
            go build -o "$BUILD_TMPDIR/${subdir}_${name}_go" "$SCRIPT_DIR/$subdir/${name}.go"
        done
        echo "Done."
    else
        echo "Warning: 'go' not found. Go benchmarks will be skipped."
        echo "  Install Go: https://go.dev/dl/"
    fi
}

# Run a benchmark multiple times and compute median time (ms)
run_bench() {
    local label="$1"
    local cmd="$2"
    local timeout_sec="$3"
    local times=""

    for i in $(seq 1 $WARMUP); do
        timeout_run $timeout_sec $PIN_CMD $cmd > /dev/null 2>&1 || true
    done

    for i in $(seq 1 $RUNS); do
        TIMEFORMAT='%R'
        local elapsed=$( { time timeout_run $timeout_sec $PIN_CMD $cmd > /dev/null 2>&1; } 2>&1 )
        local ms_int=$( echo "$elapsed * 1000" | bc | cut -d. -f1 )
        times="$times $ms_int"
    done

    local sorted=$( echo $times | tr ' ' '\n' | sort -n | head -$RUNS )
    local mid=$(( RUNS / 2 + 1 ))
    local median=$( echo "$sorted" | sed -n "${mid}p" )
    echo "$median"
}

# Get command for a given benchmark and language
get_cmd() {
    local bench="$1"
    local lang="$2"
    local subdir="${bench%%/*}"
    local name="${bench#*/}"
    case "$lang" in
        C)       echo "$BUILD_TMPDIR/${subdir}_${name}_c" ;;
        C++)     echo "$BUILD_TMPDIR/${subdir}_${name}_cpp" ;;
        Go)      echo "$BUILD_TMPDIR/${subdir}_${name}_go" ;;
        Python)  echo "python3 $SCRIPT_DIR/$subdir/${name}.py" ;;
        TS+Bun)  echo "bun run $SCRIPT_DIR/$subdir/${name}.ts" ;;
        A-Lang)  echo "$ALANG_BIN --bytecode-cache=disable $SCRIPT_DIR/$subdir/${name}.al" ;;
        Java)    echo "java -cp $BUILD_TMPDIR $name" ;;


    esac
}

# Timeout per benchmark
get_timeout() {
    local bench="$1"
    case "$bench" in
        recursion/*)   echo "120" ;;
        gc/*)          echo "120" ;;
        exception/*)   echo "120" ;;
        micro/*)       echo "60" ;;
        oop/*)         echo "90" ;;
        *)             echo "60" ;;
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

if ! $AL_ONLY && ! $C_ONLY; then
  if ! command -v bun &> /dev/null; then
      echo "ERROR: 'bun' command not found (needed for TS+Bun benchmarks)"
      echo "Please install bun: curl -fsSL https://bun.sh/install | bash"
      echo "Or use --al-only to skip non-C benchmarks."
      exit 1
  fi
fi

if $RUN_ALL || $C_ONLY; then
  compile_native
fi

if $RUN_ALL; then
  compile_java
  compile_go
fi

# Compare two float strings within tolerance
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

if $RUN_ALL; then
  # Full verification: C reference vs all other languages
  ALL_CORRECT=true
  for bench in "${ALL_BENCHES[@]}"; do
      tout=$( get_timeout "$bench" )
      ref_cmd=$( get_cmd "$bench" "C" )
      ref=$( timeout_run $tout $PIN_CMD $ref_cmd 2>/dev/null )
      echo "  $bench (C reference): $ref"

      for lang in "C++" "Java" "Go" "Python" "TS+Bun" "A-Lang"; do
          [ "$lang" = "Java" ] && [ "$JAVA_AVAILABLE" != "true" ] && continue
          [ "$lang" = "Go" ] && [ "$GO_AVAILABLE" != "true" ] && continue
          cmd=$( get_cmd "$bench" "$lang" )
          output=$( timeout_run $tout $PIN_CMD $cmd 2>/dev/null )

          if [ -z "$output" ]; then
              echo "    ✗ $bench/$lang: no output (timeout or execution error)"
              ALL_CORRECT=false
              continue
          fi

          if [ "$bench" = "arithmetic/heavy" ] || [ "$bench" = "micro/binop_float" ]; then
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
    for bench in "${ALL_BENCHES[@]}"; do
        subdir="${bench%%/*}"
        name="${bench#*/}"
        rm -f "$SCRIPT_DIR/$subdir/${name}_c" "$SCRIPT_DIR/$subdir/${name}_cpp"
    done
    exit 1
fi
echo "✓ All outputs match reference."
elif $AL_ONLY && $C_ONLY; then
  # Combined mode: verify A-Lang against C reference
  echo "  Verifying A-Lang against C reference..."
  echo "---------------------------------------------"
  ALL_CORRECT=true
  for bench in "${ALL_BENCHES[@]}"; do
      tout=$( get_timeout "$bench" )
      ref_cmd=$( get_cmd "$bench" "C" )
      ref=$( timeout_run $tout $PIN_CMD $ref_cmd 2>/dev/null )
      echo "  $bench (C reference): $ref"

      cmd=$( get_cmd "$bench" "A-Lang" )
      output=$( timeout_run $tout $PIN_CMD $cmd 2>/dev/null )

      if [ -z "$output" ]; then
          echo "    ✗ $bench/A-Lang: no output (timeout or execution error)"
          ALL_CORRECT=false
          continue
      fi

      if [ "$bench" = "arithmetic/heavy" ] || [ "$bench" = "micro/binop_float" ]; then
          if float_eq "$output" "$ref"; then
              echo "    ✓ $bench/A-Lang: matches C reference"
          else
              echo "    ✗ $bench/A-Lang: got $output, expected $ref"
              ALL_CORRECT=false
          fi
      else
          if [ "$output" != "$ref" ]; then
              echo "    ✗ $bench/A-Lang: got $output, expected $ref"
              ALL_CORRECT=false
          else
              echo "    ✓ $bench/A-Lang: matches C reference"
          fi
      fi
  done

  echo ""
  if [ "$ALL_CORRECT" != "true" ]; then
      echo "✗ Some benchmarks produced incorrect output. Performance results would be meaningless."
      exit 1
  fi
  echo "✓ All A-Lang outputs match C reference."
else
  echo "  (verification skipped in --al-only or --c-only mode; use both to verify against C)"
fi
echo ""

echo "==============================================="
echo "  Running Performance Measurements"
echo "==============================================="
echo ""

declare -A RESULTS

echo "Running benchmarks ($WARMUP warmup + $RUNS measured, reporting median)..."

for bench in "${ALL_BENCHES[@]}"; do
    tout=$( get_timeout "$bench" )
    if $RUN_ALL; then
        LANGS=("C" "C++" "Java" "Go" "Python" "TS+Bun" "A-Lang")
    else
        # Build list from individual flags
        LANGS=()
        $C_ONLY && LANGS+=("C")
        $AL_ONLY && LANGS+=("A-Lang")
        [ ${#LANGS[@]} -eq 0 ] && LANGS=("A-Lang")  # fallback
    fi
    for lang in "${LANGS[@]}"; do
        [ "$lang" = "Java" ] && [ "$JAVA_AVAILABLE" != "true" ] && continue
        [ "$lang" = "Go" ] && [ "$GO_AVAILABLE" != "true" ] && continue
        echo -n "  $bench/$lang... "
        cmd=$( get_cmd "$bench" "$lang" )
        RESULTS["$bench,$lang"]=$( run_bench "$bench/$lang" "$cmd" "$tout" )
        echo "${RESULTS["$bench,$lang"]} ms"
    done
done

if $RUN_ALL; then
  echo ""
  echo "==============================================="
  echo "  Performance Comparison Results"
echo "==============================================="
echo ""

printf "%-20s | %-12s | %-10s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s | %-12s | %-12s | %-12s\n" \
    "Benchmark" "C/C++(ms)" "Java(ms)" "Go(ms)" "Python(ms)" "Bun(ms)" "A-Lang(ms)" "AL/C" "AL/Java" "AL/Go" "AL/Py" "AL/Bun"
echo "-------------------------------------------------------------------------------------------------------------------------------------------"

for bench in "${ALL_BENCHES[@]}"; do
    c_ms=${RESULTS["$bench,C"]}
    cpp_ms=${RESULTS["$bench,C++"]}
    java_ms=${RESULTS["$bench,Java"]}
    go_ms=${RESULTS["$bench,Go"]}
    py_ms=${RESULTS["$bench,Python"]}
    bun_ms=${RESULTS["$bench,TS+Bun"]}
    al_ms=${RESULTS["$bench,A-Lang"]}

    ratio_suffix() {
        local val="$1"
        if [ "$val" = "N/A" ]; then echo "N/A"; else echo "${val}x"; fi
    }

    if [ -n "$c_ms" ] && [ "$c_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_c_ratio=$( echo "scale=2; $al_ms / $c_ms" | bc )
    else
        al_c_ratio="N/A"
    fi

    if [ -n "$py_ms" ] && [ "$py_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_py_ratio=$( echo "scale=2; $al_ms / $py_ms" | bc )
    else
        al_py_ratio="N/A"
    fi

    if [ -n "$bun_ms" ] && [ "$bun_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_bun_ratio=$( echo "scale=2; $al_ms / $bun_ms" | bc )
    else
        al_bun_ratio="N/A"
    fi

    if [ -z "$java_ms" ] || [ "$java_ms" = "" ]; then
        java_ms="N/A"
    fi

    if [ -n "$java_ms" ] && [ "$java_ms" != "N/A" ] && [ "$java_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_java_ratio=$( echo "scale=2; $al_ms / $java_ms" | bc )
    else
        al_java_ratio="N/A"
    fi

    if [ "$java_ms" = "N/A" ]; then
        java_disp="N/A"
    else
        java_disp="$java_ms"
    fi

    if [ -z "$go_ms" ] || [ "$go_ms" = "" ]; then
        go_ms="N/A"
    fi

    if [ -n "$go_ms" ] && [ "$go_ms" != "N/A" ] && [ "$go_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_go_ratio=$( echo "scale=2; $al_ms / $go_ms" | bc )
    else
        al_go_ratio="N/A"
    fi

    if [ "$go_ms" = "N/A" ]; then
        go_disp="N/A"
    else
        go_disp="$go_ms"
    fi

    printf "%-20s | %-12s | %-10s | %-10s | %-10s | %-10s | %-10s | %-12s | %-12s | %-12s | %-12s | %-12s\n" \
        "$bench" "$c_ms/$cpp_ms" "$java_disp" "$go_disp" "$py_ms" "$bun_ms" "$al_ms" \
        "$(ratio_suffix "$al_c_ratio")" "$(ratio_suffix "$al_java_ratio")" "$(ratio_suffix "$al_go_ratio")" \
        "$(ratio_suffix "$al_py_ratio")" "$(ratio_suffix "$al_bun_ratio")"
done

echo ""
echo "==============================================="
echo "  Analysis"
echo "==============================================="
echo ""
echo "Ratio interpretation (using C as reference for AL/C):"
echo "  AL/C ratio    = How many times slower A-Lang is than C"
echo "  AL/Java ratio = How many times slower (or faster) A-Lang is than Java"
echo "  AL/Go ratio   = How many times slower (or faster) A-Lang is than Go"
echo "  AL/Py ratio   = How many times slower (or faster) A-Lang is than Python"
echo "  AL/Bun ratio  = How many times slower (or faster) A-Lang is than Bun/TS"
echo "  Ratio < 1.0x means A-Lang is FASTER"
echo "  Ratio > 1.0x means A-Lang is SLOWER"
echo ""

echo "Summary:"
for bench in "${ALL_BENCHES[@]}"; do
    al_ms=${RESULTS["$bench,A-Lang"]}
    py_ms=${RESULTS["$bench,Python"]}
    c_ms=${RESULTS["$bench,C"]}
    bun_ms=${RESULTS["$bench,TS+Bun"]}
    java_ms=${RESULTS["$bench,Java"]}
    go_ms=${RESULTS["$bench,Go"]}
    al_ms=${al_ms:-0}
    py_ms=${py_ms:-1}
    c_ms=${c_ms:-1}
    bun_ms=${bun_ms:-1}
    java_ms=${java_ms:-1}
    go_ms=${go_ms:-1}
    [ "$py_ms" -le 0 ] && py_ms=1
    [ "$c_ms" -le 0 ] && c_ms=1
    [ "$bun_ms" -le 0 ] && bun_ms=1
    [ "$java_ms" -le 0 ] && java_ms=1
    [ "$go_ms" -le 0 ] && go_ms=1
    vs_py=$( echo "scale=2; $al_ms / $py_ms" | bc )
    vs_c=$( echo "scale=2; $al_ms / $c_ms" | bc )
    vs_bun=$( echo "scale=2; $al_ms / $bun_ms" | bc )
    summary="  $bench: A-Lang is ${vs_py}x Python, ${vs_bun}x Bun/TS, ${vs_c}x C"
    if [ -n "$java_ms" ] && [ "$java_ms" -ge 1 ]; then
        vs_java=$( echo "scale=2; $al_ms / $java_ms" | bc )
        summary="$summary, ${vs_java}x Java"
    fi
    if [ -n "$go_ms" ] && [ "$go_ms" -ge 1 ]; then
        vs_go=$( echo "scale=2; $al_ms / $go_ms" | bc )
        summary="$summary, ${vs_go}x Go"
    fi
    echo "$summary"
done
elif $AL_ONLY && $C_ONLY; then
  # Combined mode: show C, A-Lang, and AL/C ratio
  echo ""
  echo "==============================================="
  echo "  A-Lang Performance Results (vs C)"
  echo "==============================================="
  echo ""
  printf "%-30s | %-10s | %-10s | %-10s\n" "Benchmark" "C(ms)" "AL(ms)" "AL/C"
  echo "---------------------------------------------------------------"
  for bench in "${ALL_BENCHES[@]}"; do
    c_ms=${RESULTS["$bench,C"]}
    al_ms=${RESULTS["$bench,A-Lang"]}
    if [ -n "$c_ms" ] && [ "$c_ms" -gt 0 ] && [ -n "$al_ms" ] && [ "$al_ms" -gt 0 ]; then
        al_c_ratio=$( echo "scale=2; $al_ms / $c_ms" | bc )
    else
        al_c_ratio="N/A"
    fi
    ratio_suffix() {
        local val="$1"
        if [ "$val" = "N/A" ]; then echo "N/A"; else echo "${val}x"; fi
    }
    printf "%-30s | %-10s | %-10s | %-10s\n" "$bench" "$c_ms" "$al_ms" "$(ratio_suffix "$al_c_ratio")"
  done
elif $AL_ONLY; then
  # A-Lang only mode: no C reference available
  echo ""
  echo "==============================================="
  echo "  A-Lang Performance Results"
  echo "==============================================="
  echo ""
  for bench in "${ALL_BENCHES[@]}"; do
    al_ms=${RESULTS["$bench,A-Lang"]}
    echo "  $bench: ${al_ms} ms"
  done
elif $C_ONLY; then
  # C only mode
  echo ""
  echo "==============================================="
  echo "  C Benchmark Results"
  echo "==============================================="
  echo ""
  for bench in "${ALL_BENCHES[@]}"; do
    c_ms=${RESULTS["$bench,C"]}
    echo "  $bench: ${c_ms} ms"
  done
fi  # end report block

echo ""
echo "Benchmark completed at $(date)"
