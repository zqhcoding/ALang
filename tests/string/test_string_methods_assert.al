#!al
# Assert-backed string method battery (SPEC 9.6). Older
# tests/string/test_string_methods.al is print-only; this pins the contracts.
# All string operations work on codepoint level (SPEC 9.1).

function ListEq(x, y) {
    if x.len != y.len {
        return false
    }
    i = 0
    while i < x.len {
        if x[i] != y[i] {
            return false
        }
        i += 1
    }
    return true
}

s = "Hello, World"

# upper/lower are ASCII-only: non-ASCII letters stay unchanged
assert("hello".upper() == "HELLO")
assert("HELLO".lower() == "hello")
assert("abcÜ".upper() == "ABCÜ", "non-ASCII must stay unchanged")
assert("ABCÜ".lower() == "abcÜ", "non-ASCII must stay unchanged")
assert("Straße".upper() == "STRAßE", "ß is non-ASCII, stays unchanged")

# trim
assert("  hi  ".trim() == "hi")

# find / rfind return codepoint indexes, -1 when missing
assert(s.find("World") == 7)
assert(s.find("xyz") == -1)
assert("abab".find("ab") == 0)
assert("abab".rfind("ab") == 2)
assert("你好世界".find("世") == 2, "find is codepoint-based")

# contains / startsWith / endsWith (both casings)
assert(s.contains("lo,") == true && s.contains("zz") == false)
assert(s.startsWith("Hell") == true && s.startsWith("hell") == false)
assert(s.endsWith("rld") == true)

# replace: all occurrences
assert("aaa".replace("a", "b") == "bbb")
assert("abab".replace("ab", "X") == "XX")
assert("abc".replace("zz", "y") == "abc")

# split: separator form and per-codepoint form (SPEC 9.6: split(""))
assert(ListEq("a,b,c".split(","), ["a", "b", "c"]))
assert(ListEq("你好".split(""), ["你", "好"]), "split('') splits per UTF-8 char")
assert("aXXbXXc".split("XX").len == 3)

# repeat
assert("ab".repeat(3) == "ababab")
assert("ab".repeat(0) == "")
assert("你".repeat(2) == "你你")

# reverse is codepoint-based
assert("你好".reverse() == "好你")
assert("abc".reverse() == "cba")

# count: non-overlapping
assert("aaaa".count("aa") == 2, "count must not overlap matches")
assert("abc".count("zz") == 0)
assert("abab".count("ab") == 2)

# strip(prefix) / rstrip(suffix): remove only when matched
assert("HelloWorld".strip("Hello") == "World")
assert("HelloWorld".strip("World") == "HelloWorld", "no prefix match -> unchanged")
assert("HelloWorld".rstrip("World") == "Hello")
assert("HelloWorld".rstrip("Hello") == "HelloWorld", "no suffix match -> unchanged")

# char / byte / bytes / byteLen / len (codepoint level)
u = "你好"
assert(u.len == 2 && u.byteLen == 6)
assert(u.char(0) == "你" && u[1] == "好")
assert(u.byte(0) == 0xE4)
assert("A".byte(0) == 65)
b = u.bytes()
assert(b.len == 6)
assert(str(b) == u, "UTF-8 round trip")

<: "string-methods-assert OK"
