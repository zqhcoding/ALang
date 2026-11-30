#!al
# The for-in visit count over a list/dict is the live entry count at loop
# entry. Body-driven appends/inserts are not visited (a self-appending body
# terminates); removals keep the cursor moving and can end the loop early.

arr = [1, 2, 3]
seen = []
for x : arr {
  seen.append(x)
  arr.append(x * 10)
}
assert(seen.len == 3, %"visit count is the loop-entry element count, got: {seen.len}")
assert(arr.len == 6, %"the appended elements stay in the list, got: {arr.len}")

d = {"a": 1}
ks = []
for k : d {
  ks.append(k)
  d[%"x{k}"] = 1
}
assert(ks.len == 1, %"visit count is the loop-entry entry count, got: {ks.len}")
assert(d.len == 2, %"the inserted entries stay in the dict, got: {d.len}")

<: "PASS: for-in loop-entry bound"
