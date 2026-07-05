# GC stress tests: verify that string + array operations don't crash
# when GC triggers during binary operations (regression test for
# "malloc(): unaligned tcache chunk detected" bug).

_LOW_GC = 500
_PASS = 0
_FAIL = 0

function Check(name, cond) {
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

function GcTrigger(count) {
  _garbage = []
  for i : range(count) {
    _garbage.append(str(i))
  }
}

function TestStringConcatGC() {
  _s = ""
  for i : range(500) {
    _s = _s + "hello world " + str(i)
    if i % 50 == 0 {
      _s = _s[0:100]
    }
  }
  Check("string concat under GC pressure", type(_s).name == "str")
}

function TestArrayAddGC() {
  _arr = []
  for i : range(500) {
    _arr = _arr + [i]
  }
  Check("array concat under GC pressure", len(_arr) == 500)
  Check("array elements correct", _arr[499] == 499)
}

function TestMixedGC() {
  _result = ""
  _items = []
  for i : range(300) {
    _items.append("item_" + str(i))
    if i % 10 == 0 {
      _result = _result + _items[0] + ", "
      _items = []
    }
  }
  Check("mixed string+array GC", type(_result).name == "str")
}

function TestStringIncConstGC() {
  _s = ""
  for i : range(_LOW_GC) {
    _s = _s + str(i) + ","
    if i % 100 == 0 {
      _s = _s[0:50]
    }
  }
  Check("string += const under GC", type(_s).name == "str")
}

function MakeString(prefix, n) {
  _r = prefix
  for i : range(n) {
    _r = _r + str(i) + "|"
  }
  return _r
}

function TestNestedConcatGC() {
  _a = MakeString("a", 100)
  _b = MakeString("b", 100)
  _c = _a + _b + MakeString("c", 100)
  Check("nested concat under GC", len(_c) > 0)
}

function TestBinaryOpsGC() {
  _x = 1000
  _y = 500
  for i : range(100) {
    _x = _x - 1
    _y = _y * 2 / 3 + 1
  }
  Check("binary ops under GC pressure", _x == 900)
}

function TestLargeStringGC() {
  _parts = []
  for i : range(200) {
    _parts.append("part" + str(i) + "data")
  }
  _combined = ""
  for _s : _parts {
    _combined = _combined + _s + ";"
  }
  Check("large string concat under GC", len(_combined) > 1000)
}

function TestFStringGC() {
  _r = ""
  for i : range(200) {
    _r = %"iteration {i}: value={i*2}, cubed={i*i*i}"
    if i % 10 == 0 {
      GcTrigger(10)
    }
  }
  Check("f-string under GC pressure", type(_r).name == "str")
}

function TestStringJoinGC() {
  _words = []
  for i : range(300) {
    _words.append("word" + str(i))
  }
  _joined = _words.join(" ")
  Check("string join under GC", len(_joined) > 0)
}

function TestRapidStringGC() {
  _s = ""
  for i : range(500) {
    _s = _s + chr(65 + (i % 26))
    if i % 100 == 0 {
      _s = _s[::-1]
    }
  }
  Check("rapid string ops under GC", len(_s) == 500)
}

<: "\n=== GC Stress Tests ==="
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
