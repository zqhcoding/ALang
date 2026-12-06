#!al
# enumerate(arr, start) requires an int start (SPEC); the old path
# silently read a non-int slot as 0.
for p : enumerate(["a"], "1") {
    <: p
}
<: "unreachable"
