#!al
# Guard: container method semantics are consistent with the rest of the
# language. filter() uses the if truthiness table, join() keeps NUL bytes in
# the separator, sort/min/max reject arguments instead of ignoring them,
# slice() rejects non-int boundaries, sum() rejects non-numeric elements
# (same contract as the global sum()), and equal doubles hash equal (the
# -0.0/0.0 pair is one set member and one dict key).
failures = ""

# Arm 1: filter follows the if truthiness table.
r = [1, 2, 3, 4].filter(function(x) { return x % 2 })
if str(r) != "[1, 3]" {
    failures += "list.filter lost the truthy contract; got: " + str(r) + "; "
}
rd = {"a": 0, "b": 2}.filter(function(k, v) { return v })
if str(rd) != "{b: 2}" {
    failures += "dict.filter lost the truthy contract; got: " + str(rd) + "; "
}
rs = {1, 0, 2}.filter(function(x) { return x })
if str(rs) != "{1, 2}" {
    failures += "set.filter lost the truthy contract; got: " + str(rs) + "; "
}

# Arm 2: the join separator keeps NUL bytes.
nul = chr(0)
joined = ["x", "y"].join(nul)
if joined.len != 3 {
    failures += "list.join truncated a NUL separator; got: " + str(joined.len) + " codepoints; "
}
joined = {"a": 1, "b": 2}.join(nul)
if !joined.contains(nul) {
    failures += "dict.join truncated a NUL separator; got: " + str(joined.len) + " codepoints; "
}
joined = {"x", "y"}.join(nul)
if !joined.contains(nul) {
    failures += "set.join truncated a NUL separator; got: " + str(joined.len) + " codepoints; "
}

# Arm 3: sort/min/max reject arguments instead of ignoring them.
raised = false
try {
    [3, 1, 2].sort(function(a, b) { return 0 })
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "list.sort accepted a comparator argument; "
}
raised = false
try {
    [3, 1, 2].min(1)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "list.min accepted an argument; "
}
raised = false
try {
    [3, 1, 2].max(1)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "list.max accepted an argument; "
}

# Arm 4: slice boundaries must be ints.
raised = false
try {
    [1, 2, 3].slice("1", "4")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "slice accepted non-int boundaries; "
}

# Arm 5: sum rejects non-numeric elements (global sum() contract).
raised = false
try {
    [1, 2, "x"].sum()
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "list.sum silently skipped a non-numeric element; "
}
if [1, 2, 3].sum() != 6 {
    failures += "list.sum broke the numeric path; "
}

# Arm 6: -0.0 and 0.0 are one set member and one dict key.
d = {0.0: "a"}
d[-0.0] = "b"
if len(d) != 1 {
    failures += "-0.0 split into a second dict key; "
}
s = {0.0}
if !s.contains(-0.0) {
    failures += "set.contains missed the -0.0 member; "
}
s.remove(-0.0)
if len(s) != 0 {
    failures += "set.remove missed the -0.0 member; "
}

# Arm 7: str.replace takes exactly two string arguments.
raised = false
try {
    "aaa".replace("a", "b", 1)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "str.replace silently ignored a third argument; "
}

assert(failures == "", failures)
<: "test_container_method_semantics: PASS"
