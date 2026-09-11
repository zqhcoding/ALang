#!al
# Regression guard: bare rethrow (throw) inside a loop must preserve the
# exception value across coroutine slice boundaries.
#
# RunCoroSlice saved/restored thrownValue_ at each 100-instruction
# slice boundary. When the slice ended between handlerSearch setting
# thrownValue_ and the rethrow executing, the next slice resumed with the
# stale value, so the outer catch variable became SlotInvalid ("variable used
# before initialization"). Reproduced only with >= ~12 iterations (instruction
# count dependent). Fixed by persisting thrownValue_ in HeapFrame.

function RethrowInLoop() {
  result = []
  for i : range(20) {
    try {
      try {
        throw "msg_" + str(i)
      } catch e2 {
        if i == 1 {
          throw
        }
      }
      result.append("ok:" + str(i))
    } catch e {
      result.append("caught:" + str(e))
    }
  }
  assert(result.len == 20)
  assert(result[0] == "ok:0")
  assert(result[1] == "caught:msg_1")
  assert(result[2] == "ok:2")
  assert(result[19] == "ok:19")
  <: "RethrowInLoop passed"
}

function RethrowEveryIteration() {
  for i : range(15) {
    try {
      throw "val_" + str(i)
    } catch e {
      try {
        throw
      } catch e2 {
        assert(type(e2).name == "str")
      }
    }
  }
  <: "RethrowEveryIteration passed"
}

RethrowInLoop()
RethrowEveryIteration()
<: "all rethrow loop tests passed"