#!al
# Semantic lock for string comparison across every VM compare path.
#
# The VM answers string equality and ordering on several code paths (the
# expression compare, the fused local-vs-const compare jump, the fused
# local-vs-local compare jump, and the container key equality/hash used by
# dict and set). These guards pin the observable semantics those paths must
# agree on while they gain pointer-identity fast paths:
#   - interned literals and runtime-built strings compare by content;
#   - equal strings answer true for == and >=/<=, false for != and >/<;
#   - ordering is full lexicographic (common prefix first, length breaks
#     ties), so "b" < "aa" is false in every path;
#   - a NUL byte never terminates the comparison (chr(0) is not "").

failures = 0

function Check(name, cond) {
  extern failures
  if cond {
    return true
  }
  failures = failures + 1
  <: "FAIL: " + name + "\n"
  return false
}

# --- interned literal vs interned literal (same pooled object) ---
Check("lit eq same literal", "ok" == "ok")
Check("lit ne different literal", "ok" != "loading")
Check("lit eq empty", "" == "")
Check("lit order lt", "apple" < "banana")
Check("lit order gt", "banana" > "apple")
Check("lit lexicographic not length-first", !("b" < "aa"))
Check("lit prefix lt", "ok" < "okc")
Check("lit equal not lt", !("ok" < "ok"))
Check("lit equal ge", "ok" >= "ok")
Check("lit equal le", "ok" <= "ok")

# --- runtime-built strings (unique allocations, never interned) ---
built = "o" + "k"
Check("runtime eq literal", built == "ok")
Check("literal eq runtime", "ok" == built)
Check("runtime eq runtime", built == ("o" + "k"))
Check("runtime ne literal", built != "loading")
built2 = "l" + "ong"
Check("runtime order lt", built2 < built)
Check("runtime order gt", built > built2)
Check("runtime equal not gt", !(built > ("o" + "k")))
Check("runtime equal ge", built >= ("o" + "k"))

# --- long runtime strings (memcmp path with equal and differing tails) ---
longA = "x" + "abcdefghij".repeat(18) + "tail"
longB = "x" + "abcdefghij".repeat(18) + "tail"
longC = "x" + "abcdefghij".repeat(18) + "TAIL"
Check("long runtime eq", longA == longB)
Check("long runtime ne", longA != longC)
Check("long runtime order", longA > longC)

# --- NUL safety: chr(0) must not compare equal to "" ---
nul = chr(0)
Check("nul not empty", nul != "")
Check("empty not nul", "" != nul)
Check("nul not lt empty", !(nul < ""))
Check("nul nul eq", chr(0) == chr(0))

# --- fused local-vs-const compare jump (the superinstruction path) ---
function FusedConstForms() {
  s = "ok"
  hitEq = 0
  if s == "ok" {
    hitEq = 1
  }
  hitNe = 0
  if s != "loading" {
    hitNe = 1
  }
  # Local-vs-const ordering goes through the fused lexicographic compare.
  b = "b"
  tookWrongBranch = 0
  if b < "aa" {
    tookWrongBranch = 1
  }
  tookRightBranch = 0
  if b >= "aa" {
    tookRightBranch = 1
  }
  return [hitEq, hitNe, tookWrongBranch, tookRightBranch]
}
fusedRes = FusedConstForms()
Check("fused const eq", fusedRes[0] == 1)
Check("fused const ne", fusedRes[1] == 1)
Check("fused const order rejects length-first", fusedRes[2] == 0)
Check("fused const order ge", fusedRes[3] == 1)

# --- fused local-vs-local compare jump ---
function FusedLocalForms() {
  a = "ok"
  b = "ok"
  c = "loading"
  eqPair = 0
  if a == b {
    eqPair = 1
  }
  nePair = 0
  if a != c {
    nePair = 1
  }
  ordPair = 0
  if c < a {
    ordPair = 1
  }
  return [eqPair, nePair, ordPair]
}
localRes = FusedLocalForms()
Check("fused local eq", localRes[0] == 1)
Check("fused local ne", localRes[1] == 1)
Check("fused local order lt", localRes[2] == 1)

# --- container keys: dict and set membership with runtime-built keys ---
# The literal keys enter the dict as interned objects; the probe keys are
# unique runtime allocations, so lookup crosses the two string encodings.
book = {"ok": 1, "loading": 2, "": 3}
Check("dict lookup runtime key", book["o" + "k"] == 1)
Check("dict lookup literal key", book["loading"] == 2)
Check("dict lookup empty key", book[""] == 3)
Check("dict contains runtime key", book.contains("o" + "k"))
Check("dict contains literal key", book.contains("ok"))
bag = {"ok", "loading"}
Check("set contains runtime member", bag.contains("o" + "k"))
Check("set contains literal member", bag.contains("ok"))

# --- mixed-type compare stays false, never a cross-type match ---
Check("string vs int not equal", !("ok" == 5))
Check("int vs string not equal", !(5 == "ok"))

if failures != 0 {
  <: %"string compare semantics: {failures} check(s) failed\n"
  assert(false)
}
<: "string compare semantics: all checks passed\n"
