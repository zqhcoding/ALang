#!al
# Test: dict method errors

function test_pop_key_not_found() {
  d = {"a": 1}
  d.pop("nonexistent")
}
function test_map_non_func() {
  d = {"a": 1}
  d.map(42)
}
function test_filter_non_func() {
  d = {"a": 1}
  d.filter(42)
}
test_pop_key_not_found()
