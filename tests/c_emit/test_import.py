#!/usr/bin/env python3
"""Test import statement support"""

import sys
import os
import subprocess

ALANG_BIN = "../../build/lang/alang"

def test_import_parse():
    """Test import parsing in VM mode"""
    test_code = """
# Test import statement
import math
import utils
<: "Import test passed"
"""
    with open("/tmp/test_import_parse.al", "w") as f:
        f.write(test_code)

    result = subprocess.run(
        [ALANG_BIN, "/tmp/test_import_parse.al"],
        capture_output=True,
        text=True,
        timeout=5
    )

    assert "Import test passed" in result.stdout, f"Expected output not found: {result.stdout}"
    print("✓ test_import_parse passed")

def test_import_c_emit():
    """Test import statement in C emit mode"""
    test_code = """
import math
import utils
<: "Import C emit test"
"""
    with open("/tmp/test_import_emit.al", "w") as f:
        f.write(test_code)

    result = subprocess.run(
        [ALANG_BIN, "-e", "/tmp/test_import_emit.al"],
        capture_output=True,
        text=True,
        timeout=5
    )

    c_code = result.stdout
    assert "/* import math */" in c_code, f"Expected import math comment not found"
    assert "/* import utils */" in c_code, f"Expected import utils comment not found"
    assert "alang_print_str(\"Import C emit test\")" in c_code, f"Expected print not found"
    print("✓ test_import_c_emit passed")

def main():
    tests = [
        test_import_parse,
        test_import_c_emit,
    ]

    passed = 0
    failed = 0

    for test in tests:
        try:
            test()
            passed += 1
        except Exception as e:
            print(f"✗ {test.__name__} failed: {e}")
            failed += 1

    print(f"\n{passed}/{passed+failed} tests passed")
    return 0 if failed == 0 else 1

if __name__ == "__main__":
    sys.exit(main())