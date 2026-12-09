#!al
# Guard: the path module honors its documented edge semantics. relative()
# falls back to the target path itself when lexically_relative yields empty,
# commonPath refuses mixed absolute/relative inputs and returns the root
# only as an actual prefix, format() requires a dict, baseName() validates
# its extension argument, extra positionals are rejected, and normalize()
# keeps a literal trailing backslash on POSIX.
import path
import sys

failures = ""

# Arm 1: relative() proximate fallback.
if path.relative("/a/b", "b/c") != "b/c" {
    failures += "mixed absolute/relative relative() returned empty; "
}
if path.relative("/a/b", "/a/b/c") != "c" {
    failures += "same-root relative() broke; "
}
if path.relative("/a/b", "/a/b") != "." {
    failures += "identical relative() broke; "
}

# Arm 2: commonPath edge semantics.
if path.commonPath("/", "/a") != "/" {
    failures += "root as an actual prefix did not return /; "
}
if path.commonPath("/a/b", "/c/d") != "" {
    failures += "absolute paths sharing only the root returned a value; "
}
if path.commonPath("/a/b", "a/b") != "" {
    failures += "mixed absolute/relative inputs were treated as common; "
}
if path.commonPath("/a", "/a/b") != "/a" {
    failures += "prefix path did not win; "
}

# Arm 3: format() requires a dict.
raised = false
try {
    path.format(["a", "b"])
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "format accepted a list; "
}

# Arm 4: baseName validates its extension argument.
raised = false
try {
    path.baseName("file.txt", 5)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "baseName ignored a non-string ext; "
}

# Arm 5: extra positionals are rejected.
raised = false
try {
    path.relative("/a", "/a", "extra")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "relative ignored extra positionals; "
}

# Arm 6: POSIX keeps a literal trailing backslash (a legal filename byte
# there); Windows treats backslash as the separator and collapses it.
n = path.normalize("/a/b\\")
if sys.platform == "windows" {
    if n != "/a/b" {
        failures += "normalize collapsed the separator backslash; got: " + n + "; "
    }
} else {
    if n != "/a/b\\" {
        failures += "normalize ate a literal trailing backslash; got: " + n + "; "
    }
}

assert(failures == "", failures)
<: "test_path_edge_semantics: PASS"
