#!/bin/bash
# Run all tests in the tests directory
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "========================================="
echo "  A-Lang Test Suite"
echo "========================================="
echo

FAILED_DIRS=()

# Run subdirectory tests
for subdir in "$SCRIPT_DIR"/*/; do
    if [ -d "$subdir" ]; then
        dir_name=$(basename "$subdir")
        run_script="$subdir/run.sh"

        if [ -f "$run_script" ]; then
            echo "Running tests in: $dir_name"
            echo "-----------------------------------------"

            cd "$subdir"
            bash run.sh
            RESULT=$?
            cd "$SCRIPT_DIR"

            if [ $RESULT -eq 0 ]; then
                echo "✓ $dir_name tests passed"
            else
                echo "✗ $dir_name tests FAILED"
                FAILED_DIRS+=("$dir_name")
            fi

            echo
        fi
    fi
done

echo "========================================="
echo "  Summary"
echo "========================================="

if [ ${#FAILED_DIRS[@]} -eq 0 ]; then
    echo "✓ All tests passed!"
    exit 0
else
    echo "✗ Failed directories: ${FAILED_DIRS[*]}"
    exit 1
fi