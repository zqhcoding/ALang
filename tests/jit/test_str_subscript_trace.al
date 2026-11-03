#!al
# Traced-coverage guard for the string-subscript trace family (JIT coverage).
#
# The exact char_at inner shape: string subscript (borrowed intern char),
# string equality against a constant, and the if/else whose merge the
# forward-jump continuation records. The .jitdump marker (matched against
# the .expected "Trace IR" pattern) asserts this loop actually compiles -
# before the string trace support, the shape was permanently untraceable
# (string locals, string subscripts, string compares and the forward merge
# jump all aborted recording). Value semantics live in the dual-mode locks
# (test_str_subscript_ascii_equiv / test_str_cmp_hot_equiv).

function bench() {
  alpha = "abcdefghijklmnopqrstuvwxyz"
  outer = 4000 : int
  hitA = 0 : int
  sumZ = 0 : int
  o = 0 : int
  while o < outer {
    j = 0 : int
    while j < 26 {
      c = alpha[j]
      if c == "a" {
        hitA = hitA + 1
      } else {
        if c == "z" {
          sumZ = sumZ + 1
        }
      }
      j = j + 1
    }
    o = o + 1
  }
  assert(hitA == outer, "one 'a' per window")
  assert(sumZ == outer, "one 'z' per window")
  <: "str-trace-ok"
}
bench()
