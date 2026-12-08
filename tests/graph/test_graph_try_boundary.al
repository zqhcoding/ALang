#!al
# Guard: a graph compiled inside a try body must not inherit the outer
# frame's live-handler state. The graph's return used to inline the outer
# finally body into the graph bytecode (and emit TryExit instructions for
# the outer frame's handlers), so calling the graph fired the outer finally
# - counted here as a second "gfin" - before the function's own exit path
# ran it again. With the frame boundary the finally fires exactly once per
# call.

log = []
function GraphInTry() {
  r = 0
  try {
    graph G(x) {
      return x * 2
    }
    r = G(21)
  } finally {
    log.append("gfin")
  }
  return r
}

v = 0
try {
  v = GraphInTry()
} catch e {
  if str(e).contains("disabled in this build") {
    <: "SKIP: tensor graph runtime not enabled\n"
    exit(0)
  }
  throw e
}

assert(v == 42, %"graph return value, got {v}")
assert(log.len == 1, %"outer finally must fire exactly once per graph call, log: {log}")
print("graph try-boundary guard complete")
