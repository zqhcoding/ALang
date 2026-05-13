#!/bin/bash
# Run C emitter tests
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

echo "========================================="
echo "  C Emitter Tests"
echo "========================================="
echo

# Check if build exists
if [ ! -f "$PROJECT_ROOT/build/lang/alang" ]; then
    echo "Error: Build not found. Please run 'bash build.sh' first."
    exit 1
fi

# Run Python test framework
cd "$SCRIPT_DIR"
if [ -f "test_framework.py" ]; then
    echo "Running test_framework.py..."
    python3 test_framework.py
    TEST_RESULT=$?
    if [ $TEST_RESULT -eq 0 ]; then
        echo
        echo "✓ C emitter unit tests passed"
    else
        echo
        echo "✗ C emitter unit tests FAILED"
        exit 1
    fi
else
    echo "Warning: test_framework.py not found"
fi

# Run import tests
if [ -f "test_import.py" ]; then
    echo "Running test_import.py..."
    python3 test_import.py
    IMPORT_RESULT=$?
    if [ $IMPORT_RESULT -eq 0 ]; then
        echo
        echo "✓ Import tests passed"
    else
        echo
        echo "✗ Import tests FAILED"
        exit 1
    fi
fi

echo
echo "========================================="
echo "  C Emitter Examples"
echo "========================================="
echo

# Test examples
EXAMPLES_DIR="$SCRIPT_DIR/examples"
if [ -d "$EXAMPLES_DIR" ]; then
    PASSED=0
    FAILED=0

    for example in "$EXAMPLES_DIR"/*.al; do
        if [ -f "$example" ]; then
            name=$(basename "$example")
            # Skip complex examples that are not yet fully supported
            if [[ "$name" == "student_management.al" ]] || \
               [[ "$name" == "student_management_simple.al" ]] || \
               [[ "$name" == "student_simple.al" ]]; then
                echo "Skipping: $name (complex features not yet supported)"
                continue
            fi

            echo "Testing: $name"

            # Emit C code
            C_FILE="/tmp/${name%.al}.c"
            EXE_FILE="/tmp/${name%.al}"

            $PROJECT_ROOT/build/lang/alang -e "$example" > "$C_FILE" 2>&1
            if [ $? -ne 0 ]; then
                echo "  ✗ Emit failed"
                FAILED=$((FAILED + 1))
                continue
            fi

            # Compile C code (ignore warnings)
            gcc "$C_FILE" -o "$EXE_FILE" 2>&1 || true
            if [ ! -f "$EXE_FILE" ]; then
                echo "  ✗ Compile failed"
                FAILED=$((FAILED + 1))
                continue
            fi

            # Run executable (just check it doesn't crash)
            timeout 5 "$EXE_FILE" >/dev/null 2>&1
            if [ $? -eq 0 ]; then
                echo "  ✓ Passed"
                PASSED=$((PASSED + 1))
            else
                echo "  ✗ Execution failed"
                FAILED=$((FAILED + 1))
            fi

            # Cleanup
            rm -f "$C_FILE" "$EXE_FILE"
        fi
    done

    echo
    echo "Examples: $PASSED passed, $FAILED failed"

    if [ $FAILED -gt 0 ]; then
        exit 1
    fi
fi

echo
echo "✓ All C emitter tests passed"
exit 0