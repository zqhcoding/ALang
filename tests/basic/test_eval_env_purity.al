#!al
# Guard: eval must not write anything back into the caller's environment
# dict. The env sync used to InternDeep through c_str, adding truncated
# shadow keys (NUL-prefixed keys collapsing into "") to the caller's dict.
nul = chr(0)
d = {}
d.put(nul + "a", 1)
d.put(nul + "ab", 2)
before = d.len
eval("2 + 3", d)
after = d.len
assert(after == before, "eval added shadow keys to the caller env: " + str(before) + " -> " + str(after))
plain = {"x": 1}
eval("1 + 1", plain)
assert(plain.len == 1, "eval mutated a plain env: " + str(plain.len))
println("PASS eval env purity")
