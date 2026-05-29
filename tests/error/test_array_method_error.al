#!al
# Test: array method errors (standalone cases, one error per run)

function test_pop_empty() {
  arr = []
  arr.pop()
}
function test_map_non_func() {
  arr = [1, 2, 3]
  arr.map(42)
}
function test_first_empty() {
  arr = []
  arr.first()
}
function test_last_empty() {
  arr = []
  arr.last()
}
function test_min_empty() {
  arr = []
  arr.min()
}
function test_max_empty() {
  arr = []
  arr.max()
}
test_pop_empty()
