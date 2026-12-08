#!al
# Guard: the re engine matches non-ASCII subjects with codepoint-correct
# offsets, keeps \w and \b on the ASCII word definition (CJK neighbors are
# boundaries, CJK itself is not a word character), keeps the $ anchor at end
# of subject and before a trailing newline (MULTILINE extends it before every
# newline and ^ after each), distinguishes greedy from lazy quantifiers,
# supports lookahead and lookbehind, accepts (?P<name>) groups but exposes
# them only under the 1-based int groupDict keys (name-based group() is a
# TypeError), applies caseless matching to non-ASCII pairs, and terminates
# pathological backtracking with the match-limit RegexError instead of
# hanging.
import re

failures = ""

# Arm 1: CJK literal match with codepoint-correct offsets.
m = re.search("中", "a中b")
if m == void || m.start() != 1 || m.group() != "中" {
    failures += "CJK literal match broke; "
}

# Arm 2: \w is ASCII-only - the CJK codepoint is not a word character.
m = re.search("\\w+", "a中b")
if m == void || m.group() != "a" || m.end() != 1 {
    failures += "\\w must stay ASCII; got: " + str(m.group()) + "; "
}
if re.search("\\w", "中") != void {
    failures += "\\w must not match a CJK codepoint; "
}
fa = re.findAll("\\w", "a中b")
if str(fa) != "[a, b]" {
    failures += "\\w findAll must split around the CJK; got: " + str(fa) + "; "
}

# Arm 3: \b is the ASCII word boundary - it fires around CJK neighbors.
if re.search("中\\b", "a中b") == void {
    failures += "\\b must fire at the ASCII-to-CJK transition; "
}
if re.search("\\b中\\b", "x中y") == void {
    failures += "\\b must fire around a CJK flanked by ASCII words; "
}

# Arm 4: the $ anchor - plain form matches at end and before a trailing
# newline only; MULTILINE extends it before every newline.
if re.search("o$", "hello") == void {
    failures += "$ must match at end of subject; "
}
m = re.search("world$", "hello\nworld\n")
if m == void || m.group() != "world" {
    failures += "$ must match before a trailing newline without MULTILINE; "
}
if re.search("hello$", "hello\nworld\n") != void {
    failures += "$ without MULTILINE must not match before an inner newline; "
}
m = re.search("world$", "hello\nworld\n", re.M)
if m == void || m.group() != "world" {
    failures += "$ under MULTILINE must match before each newline; "
}
m = re.search("^world", "hello\nworld", re.M)
if m == void || m.group() != "world" {
    failures += "^ under MULTILINE must match after each newline; "
}

# Arm 5: greedy vs lazy quantifiers.
if re.search("<.*?>", "<a><b>").group() != "<a>" {
    failures += "lazy quantifier broke; "
}
if re.search("<.*>", "<a><b>").group() != "<a><b>" {
    failures += "greedy quantifier broke; "
}

# Arm 6: lookahead and lookbehind.
if re.search("(?<=a)中", "a中b") == void {
    failures += "lookbehind broke; "
}
if re.search("中(?=b)", "a中b") == void {
    failures += "lookahead broke; "
}
if re.search("(?<=x)中", "a中b") != void {
    failures += "failed lookbehind must not match; "
}

# Arm 7: named groups compile but expose int keys only.
gd = re.search("(?P<y>\\d+)-(\\d+)", "2024-12").groupDict()
if gd.len != 2 || gd[1] != "2024" || gd[2] != "12" {
    failures += "groupDict must expose 1-based int keys; got: " + str(gd) + "; "
}
raised = false
try {
    re.search("(?P<y>\\d+)", "2024").group("y")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "group() by name must raise TypeError; "
}

# Arm 8: caseless matching covers non-ASCII pairs.
if re.search("À", "à", re.I) == void {
    failures += "caseless non-ASCII matching broke; "
}

# Arm 9: pathological backtracking terminates with the match-limit error.
raised = false
try {
    re.search("(a+)+$", "a".repeat(25) + "b")
} catch e : RegexError {
    raised = true
} catch e {
    failures += "pathological pattern threw the wrong type; "
}
if !raised {
    failures += "pathological backtracking must stop at the match limit; "
}

assert(failures == "", failures)
<: "test_re_nonascii_advanced: PASS"
