# GC stress tests: verify that string + array operations don't crash
# when GC triggers during binary operations (regression test for
# "malloc(): unaligned tcache chunk detected" bug).

_LOW_GC = 500
_PASS = 0
_FAIL = 0

function check(name, cond) {
  extern _PASS
  extern _FAIL
  if cond {
    _PASS = _PASS + 1
    <: "PASS: " + name
  } else {
    _FAIL = _FAIL + 1
    <: "FAIL: " + name
  }
}

function gcTrigger(count) {
  # Force GC by creating enough garbage
  _garbage = []
  for i = 0; i < count; i = i + 1 {
    _garbage.append("x" * 100)
  }
}

# Test 1: Rapid string concatenation with GC pressure
function TestStringConcatGC() {
  _s = ""
  # ALANG_GC_THRESHOLD=100 ~ 200 iterations should trigger GC
  # during string concatenation
  for i = 0; i < 500; i = i + 1 {
    _s = _s + "hello world " + str(i)
    if i % 50 == 0 {
      _s = _s[0:100]  # Trim to prevent OOM
    }
  }
  check("string concat under GC pressure", type(_s).name == "string")
}

# Test 2: Array + element under GC pressure
function TestArrayAddGC() {
  _arr = []
  # Set low GC threshold to trigger GC during array operations
  for i = 0; i < 500; i = i + 1 {
    _arr = _arr + [i]
  }
  check("array concat under GC pressure", len(_arr) == 500)
  check("array elements correct", _arr[499] == 499)
}

# Test 3: Interleaved string + array ops with GC
function TestMixedGC() {
  _result = ""
  _items = []
  for i = 0; i < 300; i = i + 1 {
    _items.append("item_" + str(i))
    if i % 10 == 0 {
      _result = _result + _items[0] + ", "
      _items = []
    }
  }
  check("mixed string+array GC", type(_result).name == "string")
}

# Test 4: String += const (InstIncLocal string path)
function TestStringIncConstGC() {
  _s = ""
  # ALANG_GC_THRESHOLD ~ 500, trigger GC during +=
  for i = 0; i < _LOW_GC; i = i + 1 {
    _s = _s + str(i) + ","
    if _i % 100 == 0 {
      _s = _s[0:50]
    }
  }
  check("string += const under GC", type(_s).name == "string")
}

# Test 5: Nested string concatenation in function calls
function makeString(prefix, n) {
  _r = prefix
  for i = 0; i < n; i = i + 1 {
    _r = _r + str(i) + "|"
  }
  return _r
}

function TestNestedConcatGC() {
  _a = makeString("a", 100)
  _b = makeString("b", 100)
  _c = _a + _b + makeString("c", 100)
  check("nested concat under GC", len(_c) > 0)
}

# Test 6: Binary ops (Sub, Mul, Div) - no crash with GC
function TestBinaryOpsGC() {
  _x = 1000
  _y = 500
  for i = 0; i < 100; i = i + 1 {
    _x = _x - 1
    _y = _y * 2 / 3 + 1
  }
  check("binary ops under GC pressure", _x == 900)
}

# Test 7: Large string creation with GC
function TestLargeStringGC() {
  _parts = []
  for i = 0; i < 200; i = i + 1 {
    _parts.append("part" + str(i) + "data")
  }
  _combined = ""
  for _s : _parts {
    _combined = _combined + _s + ";"
  }
  check("large string concat under GC", len(_combined) > 1000)
}

# Test 8: f-string heavy use with GC
function TestFStringGC() {
  _r = ""
  for i = 0; i < 200; i = i + 1 {
    _r = %"iteration #{i}: value=#{i*2}, sqrt=~{i**0.5}"
    if i % 10 == 0 {
      gcTrigger(10)
    }
  }
  check("f-string under GC pressure", type(_r).name == "string")
}

# Test 9: String join with GC
function TestStringJoinGC() {
  _words = []
  for i = 0; i < 300; i = i + 1 {
    _words.append("word" * 5)
  }
  _joined = " ".join(_words)
  check("string join under GC", len(_joined) > 0)
}

# Test 10: Rapid-fire string operations
function TestRapidStringGC() {
  _s = ""
  for i = 0; i < 500; i = i + 1 {
    _s = _s + chr(65 + (i % 26))
    if i % 100 == 0 {
      _s = _s[::-1]  # reverse
    }
  }
  check("rapid string ops under GC", len(_s) == 500)
}

# Run all tests
<: "\n=== GC Stress Tests ==="
<: "GC threshold: " + str(_LOW_GC)

ALANG_GC_THRESHOLD = str(_LOW_GC)
TestStringConcatGC()
TestArrayAddGC()
TestMixedGC()
TestStringIncConstGC()
TestNestedConcatGC()
TestBinaryOpsGC()
TestLargeStringGC()
TestFStringGC()
TestStringJoinGC()
TestRapidStringGC()

<: "\n=== Results ==="
<: "PASS: " + str(_PASS) + " / " + str(_PASS + _FAIL)
if _FAIL > 0 {
  <: "FAIL: " + str(_FAIL)
  exit(1)
} else {
  <: "All tests passed!"
  exit(0)
}
