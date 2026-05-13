#!/usr/bin/env python3
"""A-Lang C Emitter Unit Test Framework"""

import subprocess
import tempfile
import os
import sys

ALANG_BIN = "../../build/lang/alang"
GCC = "gcc"

class TestResult:
    def __init__(self, name, passed, expected, actual, error=None):
        self.name = name
        self.passed = passed
        self.expected = expected
        self.actual = actual
        self.error = error

class CEmitterTests:
    def __init__(self):
        self.results = []
        self.pass_count = 0
        self.fail_count = 0
    
    def run_test(self, name, code, expected_output):
        """Run a single test: emit C, compile, execute, check output"""
        with tempfile.NamedTemporaryFile(mode='w', suffix='.al', delete=False) as al_file:
            al_file.write(code)
            al_path = al_file.name
        
        c_path = al_path.replace('.al', '.c')
        exe_path = al_path.replace('.al', '.exe')
        
        try:
            # Emit C code
            result = subprocess.run([ALANG_BIN, '-e', al_path], 
                                    capture_output=True, text=True, timeout=10)
            if result.returncode != 0:
                self.results.append(TestResult(name, False, expected_output, "", "Emit failed"))
                self.fail_count += 1
                return
            
            with open(c_path, 'w') as f:
                f.write(result.stdout)
            
            # Compile C code
            result = subprocess.run([GCC, '-o', exe_path, c_path],
                                    capture_output=True, text=True, timeout=10)
            if result.returncode != 0:
                self.results.append(TestResult(name, False, expected_output, "", f"Compile: {result.stderr}"))
                self.fail_count += 1
                return
            
            # Execute
            result = subprocess.run([exe_path], capture_output=True, text=True, timeout=5)
            actual = result.stdout.strip()
            
            if actual == expected_output:
                self.results.append(TestResult(name, True, expected_output, actual))
                self.pass_count += 1
            else:
                self.results.append(TestResult(name, False, expected_output, actual))
                self.fail_count += 1
        
        except Exception as e:
            self.results.append(TestResult(name, False, expected_output, "", str(e)))
            self.fail_count += 1
        
        finally:
            # Cleanup
            for path in [al_path, c_path, exe_path]:
                if os.path.exists(path):
                    os.unlink(path)
    
    def print_results(self):
        print("\n=== Test Results ===")
        for r in self.results:
            status = "PASS" if r.passed else "FAIL"
            color = "\033[92m" if r.passed else "\033[91m"
            print(f"{color}{status}\033[0m: {r.name}")
            if not r.passed:
                print(f"  Expected: {r.expected}")
                print(f"  Actual: {r.actual}")
                if r.error:
                    print(f"  Error: {r.error}")
        
        print(f"\nPassed: {self.pass_count}")
        print(f"Failed: {self.fail_count}")
        
        return self.fail_count == 0

def run_all_tests():
    tests = CEmitterTests()
    
    # === Basic Types ===
    tests.run_test("int_literal", "x = 42\n<: x", "42")
    tests.run_test("float_literal", "x = 3.14\n<: x", "3.14")
    tests.run_test("string_literal", "x = \"hello\"\n<: x", "hello")

    # === Arithmetic ===
    tests.run_test("add", "<: 5 + 3", "8")
    tests.run_test("sub", "<: 10 - 4", "6")
    tests.run_test("mul", "<: 6 * 7", "42")
    tests.run_test("div", "<: 20 / 4", "5")
    tests.run_test("mod", "<: 17 % 5", "2")

    # === Comparisons ===
    tests.run_test("eq_true", "if 5 == 5 {\n  <: 1\n}", "1")
    tests.run_test("lt_true", "if 3 < 5 {\n  <: 1\n}", "1")
    tests.run_test("gt_true", "if 7 > 3 {\n  <: 1\n}", "1")

    # === Logical ===
    tests.run_test("and_true", "if 1 && 1 {\n  <: 1\n}", "1")
    tests.run_test("or_true", "if 0 || 1 {\n  <: 1\n}", "1")

    # === Control Flow ===
    tests.run_test("if_else", "x = 2\nif x > 3 {\n  <: \"big\"\n} else {\n  <: \"small\"\n}", "small")
    tests.run_test("while_loop", "i = 0\nwhile i < 3 {\n  <: i\n  i = i + 1\n}", "012")
    tests.run_test("for_loop", "arr = (1, 2, 3)\nfor i : arr {\n  <: i\n}", "123")
    tests.run_test("break", "i = 0\nwhile i < 5 {\n  if i == 2 {\n    break\n  }\n  <: i\n  i = i + 1\n}", "01")
    tests.run_test("continue", "i = 0\nwhile i < 3 {\n  i = i + 1\n  if i == 2 {\n    continue\n  }\n  <: i\n}", "13")

    # === Functions ===
    tests.run_test("func_simple", "function add(a, b) {\n  return a + b\n}\n<: add(3, 4)", "7")
    tests.run_test("func_recursive", "function fib(n) {\n  if n <= 1 {\n    return n\n  }\n  return fib(n-1) + fib(n-2)\n}\n<: fib(6)", "8")

    # === Arrays ===
    tests.run_test("array_len", "arr = (1, 2, 3, 4, 5)\n<: arr.len()", "5")
    tests.run_test("array_get", "arr = (10, 20, 30)\n<: arr.get(1)\n<: arr.get(2)", "1020")
    tests.run_test("array_empty", "arr = ()\n<: arr.empty()", "1")

    # === Strings ===
    tests.run_test("str_concat", "s = \"Hello\" + \" World\"\n<: s", "Hello World")
    tests.run_test("str_func", "function greet(name) {\n  return \"Hi \" + name\n}\n<: greet(\"Bob\")", "Hi Bob")

    # === Classes ===
    tests.run_test("class_basic", "class Point(x, y) {\n  function Point(a, b) {\n    this.x = a\n    this.y = b\n  }\n}\np = Point(5, 7)\n<: p.x", "5")
    
    success = tests.print_results()
    return 0 if success else 1

if __name__ == "__main__":
    sys.exit(run_all_tests())
