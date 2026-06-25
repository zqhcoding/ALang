# Test: nested coroutine .result with repeated create/wait cycles
# Verifies that mainCoro stays in readyQueue_ across multiple
# coroutine create-and-wait cycles, preventing GC from sweeping
# mainCoro's stack frames.
#
# Run with: ALANG_GC_THRESHOLD=500 .al/bin/al tests/gc/test_coro_reuse.al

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

function CoroWorker(id) {
  _i = 0
  while _i < 50 {
    _s = "worker_" + str(id) + "_" + str(_i)
    _i = _i + 1
  }
}

function CoroWorkerGc(id) {
  _i = 0
  while _i < 100 {
    _s = "worker_" + str(id) + "_" + str(_i) + "x"
    _t = _s.upper() + _s.lower()
    _i = _i + 1
  }
}

function TestBasicCoroReuse() {
  _i = 0
  while _i < 5 {
    _co = co CoroWorker(_i)
    _r = _co.result
    _i = _i + 1
  }
  Check("basic coroutine reuse (5 cycles)", _i == 5)
}

function TestCoroReuseWithGc() {
  _i = 0
  while _i < 8 {
    _co1 = co CoroWorkerGc(_i)
    _co2 = co CoroWorkerGc(_i + 100)
    _r1 = _co1.result
    _r2 = _co2.result
    _i = _i + 1
  }
  Check("coroutine reuse with GC (8 cycles, 2 coros each)", _i == 8)
}

function TestNestedCoroResult() {
  _i = 0
  while _i < 6 {
    _outer = co CoroWorkerGc(_i)
    _inner = co CoroWorkerGc(_i + 50)
    _r1 = _outer.result
    _r2 = _inner.result
    _i = _i + 1
  }
  Check("nested coro create+result (6 cycles)", _i == 6)
}

function TestCoroInterleavedString() {
  _s = ""
  _i = 0
  while _i < 10 {
    _co = co CoroWorkerGc(_i)
    _s = _s + "pre_" + str(_i) + " "
    _r = _co.result
    _s = _s + "post_" + str(_i) + " "
    _i = _i + 1
  }
  Check("coroutine interleaved with string ops (10 cycles)", len(_s) > 0)
}

function TestManyIterations() {
  _i = 0
  while _i < 20 {
    _co = co CoroWorker(_i % 3)
    _r = _co.result
    _i = _i + 1
  }
  Check("many coroutine iterations (20 cycles)", _i == 20)
}

<: ""
<: "=== Coroutine Reuse GC Tests ==="

TestBasicCoroReuse()
TestCoroReuseWithGc()
TestNestedCoroResult()
TestCoroInterleavedString()
TestManyIterations()

<: ""
<: "=== Results ==="
<: "PASS: " + str(_PASS) + " / " + str(_PASS + _FAIL)
if _FAIL > 0 {
  <: "FAIL: " + str(_FAIL)
  exit(1)
} else {
  <: "All coroutine reuse GC tests passed!"
  exit(0)
}
