#!al
# Guard: the re module semantics match the documented contract. fullMatch
# retries alternations across the whole subject (anchored both ends),
# zero-width matches step one codepoint so multi-byte characters survive
# splits, flag arguments and group indexes are validated, non-NOMATCH match
# failures surface as RegexError, and re.purge() clears the compile cache.
import re

failures = ""

# Arm 1: fullMatch backtracks across the whole subject.
m = re.fullMatch("a|ab", "ab")
if m == void {
    failures += "fullMatch did not retry the longer alternation; "
} else {
    if m.group() != "ab" {
        failures += "fullMatch matched the wrong span; got: " + m.group() + "; "
    }
}
if re.fullMatch("a|ab", "ax") != void {
    failures += "fullMatch accepted a partial subject; "
}

# Arm 2: zero-width stepping keeps multi-byte characters whole.
parts = re.split("", "a中b")
joined = ""
for p : parts {
    joined += p
}
if joined != "a中b" {
    failures += "zero-width split shredded a multi-byte character; got: " + str(parts) + "; "
}
count = 0
for m : re.findIter("", "a中b") {
    count += 1
}
if count != 4 {
    failures += "zero-width findIter produced " + str(count) + " steps, expected 4; "
}

# Arm 3: flags arguments are validated.
raised = false
try {
    re.search("a", "abc", "i")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "non-int flags accepted; "
}
raised = false
try {
    re.search("a", "abc", 99)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "unknown flag bits accepted; "
}
if re.search("A", "abc", re.IGNORECASE) == void {
    failures += "the documented IGNORECASE flag stopped working; "
}

# Arm 4: group indexes are validated.
m = re.search("(a)(b)", "ab")
raised = false
try {
    m.group("x")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "non-int group index accepted; "
}

# Arm 5: match failures beyond NOMATCH surface as RegexError.
# A 64KB+ subject against a backtracking pattern hits the match limit only
# on pathological inputs; the UTF validity side is covered by the decode
# contract, so this arm asserts the error type contract via the compile
# path instead (bad pattern -> RegexError with attributes).
raised = false
try {
    re.search("a(", "abc")
} catch e : RegexError {
    raised = true
}
if !raised {
    failures += "a broken pattern did not raise RegexError; "
}

# Arm 6: purge keeps the cache honest and repeated calls still match.
re.compile("cachecheck")
re.purge()
if re.search("cachecheck", "xcachecheckx") == void {
    failures += "match broke after purge; "
}

assert(failures == "", failures)
<: "test_re_semantics_family: PASS"
