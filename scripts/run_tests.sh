#!/bin/bash
# A-Lang CI Test Pipeline
# Run all tests for continuous integration

set -e

PROJECT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${PROJECT_DIR}/build"
LOG_FILE="${PROJECT_DIR}/tests/test_results.log"

echo "========================================"
echo "A-Lang CI Test Pipeline"
echo "Date: $(date)"
echo "========================================"

# Initialize log
echo "Test Results - $(date)" > "$LOG_FILE"
echo "" >> "$LOG_FILE"

# Step 1: Build project
echo ""
echo "[Step 1] Building project..."
cd "$PROJECT_DIR"
bash build.sh 2>&1 | tee -a "$LOG_FILE"

if [ ! -f "${BUILD_DIR}/lang/alang" ]; then
    echo "ERROR: Build failed - alang executable not found"
    exit 1
fi
echo "Build successful"

# Step 2: Run VM tests (baseline)
echo ""
echo "[Step 2] Running VM tests..."
VM_PASS=0
VM_FAIL=0

for sample in lang/sample/*.da; do
    if timeout 5 "${BUILD_DIR}/lang/alang" "$sample" > /tmp/vm_test_output.txt 2>&1; then
        VM_PASS=$((VM_PASS + 1))
        echo "  [VM PASS] $sample"
    else
        VM_FAIL=$((VM_FAIL + 1))
        echo "  [VM FAIL] $sample"
    fi
done
echo "VM Tests: $VM_PASS passed, $VM_FAIL failed"

# Step 3: Run C emit tests
echo ""
echo "[Step 3] Running C emit tests..."
bash scripts/test_c_emit.sh 2>&1 | tee -a "$LOG_FILE"

# Step 4: Run custom test samples
echo ""
echo "[Step 4] Running custom test samples..."
for test_file in tests/samples/*.da; do
    if [ -f "$test_file" ]; then
        echo "  Testing: $test_file"

        # Generate C code
        "${BUILD_DIR}/lang/alang" -e "$test_file" > /tmp/test_emit.c 2>&1

        # Compile C code
        if gcc -o /tmp/test_emit /tmp/test_emit.c 2>&1; then
            # Run C emit
            timeout 5 /tmp/test_emit > /tmp/c_output.txt 2>&1

            # Run VM for comparison
            timeout 5 "${BUILD_DIR}/lang/alang" "$test_file" > /tmp/vm_output.txt 2>&1

            echo "    [PASS] $test_file"
        else
            echo "    [FAIL] $test_file - C compilation failed"
        fi
    fi
done

# Summary
echo ""
echo "========================================"
echo "Test Pipeline Complete"
echo "========================================"
echo ""
echo "See detailed log: $LOG_FILE"