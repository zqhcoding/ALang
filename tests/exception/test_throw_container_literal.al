#!al
# Guard: `throw <list literal>` must throw the list value itself
# (SPEC 18.1.1: throw accepts arbitrary values).
#
# Current behavior: the parser yields no value expression for a list literal
# directly after `throw`, so the statement compiles as a BARE re-throw
# (Inst_Throw with offset -1). Consequences:
#   - with an active exception in flight it silently re-throws that older
#     exception instead of the list (observed: catch received the previous
#     string exception);
#   - with no active exception it raises "rethrow: no active exception".
# `throw {dict literal}` is rejected at compile time with an unrelated
# "invalid type annotation" message (separate guard:
# tests/error/test_throw_dict_literal_compile.al).
#
# Expected after fix: the list value flies and is caught below.

try {
  throw "sentinel"
} catch e {
  assert(str(e) == "sentinel", "sanity: first catch must see the sentinel")
}

try {
  throw [1, 2, 3]
} catch e : list {
  assert(str(e) == "[1, 2, 3]", %"list value must fly intact, got {e}")
} catch e {
  assert(false, %"list literal after throw must not rethrow the sentinel, got {type(e).name}:{e}")
}

<: "PASS: throw list literal"
