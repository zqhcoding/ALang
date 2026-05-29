#!al
# Test: set method errors

function test_pop_empty() {
  s = set()
  s.pop()
}
function test_map_non_func() {
  s = {1, 2}
  s.map(42)
}
function test_filter_non_func() {
  s = {1, 2}
  s.filter(42)
}
test_pop_empty()
