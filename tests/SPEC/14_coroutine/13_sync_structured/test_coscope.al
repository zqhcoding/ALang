# SPEC 14.13 coScope: structured join; fail-fast on child fault; timeout
# cancels the remaining children.
import time

sc = coScope()
function Quick() {
  return 7
}
h = sc.run(Quick)
r = sc.wait(5000)
assert(r.len == 1 && r[0] == 7, "scope result: " + str(r))
assert(h.done, "child done after wait")

sc2 = coScope()
function Faulty() {
  time.sleep(20)
  panic("scope boom")
}
sc2.run(Faulty)
caught = false
try {
  sc2.wait(5000)
} catch e {
  caught = true
}
assert(caught, "scope fail-fast rethrows")

sc3 = coScope()
function Slow() {
  time.sleep(200)
  return "late"
}
sc3.run(Slow)
caught2 = false
try {
  sc3.wait(10)
} catch e {
  caught2 = true
  assert(type(e).name == "TimeoutError", "scope timeout class: " + type(e).name)
}
assert(caught2, "scope timeout throws TimeoutError")
