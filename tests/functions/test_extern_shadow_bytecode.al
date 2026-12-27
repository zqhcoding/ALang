#!al
# Bytecode-level guard for the extern write rule: inside a nested
# function, a write-first assignment to an outer-scope name without `extern`
# silently creates a new local instead of updating the outer variable. Reads
# resolve through the scope chain but stores land in a fresh local slot, so
# write-first accumulation callbacks lose every update between invocations.
# The read-then-bare-assign shape is rejected by the compiler itself; this
# guard keeps scanning the legal-but-suspicious write-first signature.
#
# The guard compiles tracked production .al files (bytecode dump, run
# disabled) and flags two shadow signatures:
#   C1: a function loads an upvalue (captured parent-local) and stores the
#       same name as a local -> unreachable in compilable code since the
#       read-then-shadow compile error, kept as a belt-and-braces signature.
#   C2: a function stores a local whose name is a module-level variable of
#       the same file, and the name is not a function-level import binding
#       -> the write silently shadows the module global.
# Stores compiled as StoreUpvalue/StoreGlobal (extern) and stores immediately
# following a function-level `import ... as name` are excluded. Detector
# self-tests with known bad/good snippets run first so a parser defect
# cannot let the guard pass vacuously. tests/ is skipped: test code
# intentionally uses same-name locals and function-scoped imports.
# lang/sample/ is skipped too: those files are bytecode-dump fixtures that
# deliberately exercise shadowing patterns and error-path imports.

import os
import re
import fs
import sys

# cmd.exe rejects the bare extensionless "output/bin/al" name.
ALBIN = void
ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

# Temp scratch: POSIX /tmp does not exist on Windows.
tmpDir = os.getEnv("TMPDIR", void)
if tmpDir == void { tmpDir = os.getEnv("TEMP", void) }
if tmpDir == void { tmpDir = "/tmp" }

LOAD_UV = "LoadUpvalue +[0-9]+ [(]([A-Za-z_][A-Za-z0-9_]*)[)]"
STORE = "StoreLocal(Fast)? +[0-9]+ [(](symbol:)?([A-Za-z_][A-Za-z0-9_]*)[)]"

# Module-level variable names per source file, accumulated across dumps
# (keyed "src|name"). Function-level imports elsewhere reuse the same dict.
MODVARS = {}

# Parse one `al -c` bytecode dump. Returns {"hits": [str], "srcs": [str]}.
# Hit format: "src|fnName|name|C1" or "src|fnName|name|C2" (unfiltered).
function ScanDump(dump) {
    extern MODVARS
    hits = []
    srcs = []
    seenSrc = {}
    lines = re.split("\n", dump)
    lines.append("code: <module '__end__'> source: ")
    src = ""
    fnName = ""
    isMod = false
    prevImp = false
    uv = {}
    storeNonImp = {}
    funcImp = {}
    for line : lines {
        if line.startsWith("code: ") {
            if fnName != "" && !isMod {
                for name : storeNonImp.keys() {
                    if uv.get(name, false) == true {
                        hits.append(src + "|" + fnName + "|" + name + "|C1")
                    } else if MODVARS.get(src + "|" + name, false) == true && funcImp.get(name, false) == false {
                        hits.append(src + "|" + fnName + "|" + name + "|C2")
                    }
                }
            }
            if line.contains("<module") {
                isMod = true
                fnName = ""
            } else {
                isMod = false
                i = line.find("function '")
                if i >= 0 {
                    j = line.find("'>", i)
                    fnName = line.slice(i + 10, j)
                } else {
                    fnName = "unknown"
                }
            }
            si = line.find("source: ")
            if si >= 0 {
                src = line.slice(si + 8).trim()
                if seenSrc.get(src, false) != true {
                    seenSrc[src] = true
                    srcs.append(src)
                }
            }
            uv = {}
            storeNonImp = {}
            funcImp = {}
            prevImp = false
            continue
        }
        if line.contains("ImportModule") || line.contains("ImportNativeModule") {
            prevImp = true
            continue
        }
        m = re.findAll(LOAD_UV, line)
        if m.len > 0 {
            uv[m[0][0]] = true
            continue
        }
        m = re.findAll(STORE, line)
        if m.len > 0 {
            name = m[0][2]
            if isMod {
                if !prevImp {
                    MODVARS[src + "|" + name] = true
                }
            } else {
                if prevImp {
                    funcImp[name] = true
                } else {
                    storeNonImp[name] = true
                }
            }
        }
        prevImp = false
    }
    return {"hits": hits, "srcs": srcs}
}

# --- detector self-tests ---------------------------------------------------
SELFTEST = tmpDir + "/al_extern_shadow_selftest.al"

# The read-then-shadow shape (C1) is a compile error since the extern rules made
# read-then-bare-assign of an outer name illegal: verify the compiler rejects
# it (the message text itself is pinned by the SPEC negative tests).
badCode1 = "function Make() {\n    c = 0\n"
badCode1 = badCode1 + "    function Inc() {\n        c = c + 1\n        return c\n    }\n"
badCode1 = badCode1 + "    return Inc\n}\n"
badCode1 = badCode1 + "Make()\n"
fs.writeFile(SELFTEST, badCode1)
dumpRejected = os.popen(ALBIN + " --run=disable --bytecode-cache=disable -c " + SELFTEST + " 2>&1", "r")
assert(dumpRejected.find("was read earlier in this scope") != -1,
       "self-test: read-then-shadow of an outer name must be a compile error, got: " + dumpRejected)

# The write-first module-global shadow (C2) stays legal; the detector must
# still flag its bytecode signature.
badCode2 = "g = 0\n"
badCode2 = badCode2 + "function SetG() {\n    g = 5\n}\n"
fs.writeFile(SELFTEST, badCode2)
dumpBad = os.popen(ALBIN + " --run=disable --bytecode-cache=disable -c " + SELFTEST + " 2>&1", "r")
resBad = ScanDump(dumpBad)
c2 = 0
for h : resBad["hits"] {
    if h.contains("|C2") {
        c2 = c2 + 1
    }
}
assert(c2 == 1, "self-test: module-global shadow detected (C2), got " + str(c2))

goodCode = "g = 0\n"
goodCode = goodCode + "function Make() {\n    c = 0\n"
goodCode = goodCode + "    function Inc() {\n        extern c\n        c = c + 1\n        return c\n    }\n"
goodCode = goodCode + "    return Inc\n}\n"
goodCode = goodCode + "function SetG() {\n    extern g\n    g = 5\n}\n"
fs.writeFile(SELFTEST, goodCode)
dumpGood = os.popen(ALBIN + " --run=disable --bytecode-cache=disable -c " + SELFTEST + " 2>&1", "r")
resGood = ScanDump(dumpGood)
assert(resGood["hits"].len == 0, "self-test: extern declarations are clean")

# --- repository sweep ------------------------------------------------------
# Compile the REPL entry first: its dump carries the whole repl/ module
# graph, so those files are scanned without separate compiler invocations.
# Double quotes: cmd.exe does not treat single quotes as quoting, so the
# glob would reach git as "'*.al'" and match nothing.
listOut = os.popen("git ls-files \"*.al\"" + " 2>&1", "r")
files = re.split("\n", listOut.trim())
filesDict = {}
for f2 : files {
    filesDict[f2] = true
}
ordered = []
if filesDict.get("stdlib/repl/repl.al", false) == true {
    ordered.append("stdlib/repl/repl.al")
}
for f : files {
    if f != "stdlib/repl/repl.al" {
        ordered.append(f)
    }
}

covered = {}
hitsAll = {}
distinctSrc = {}
filesScanned = 0
root = ""
for f : ordered {
    if f == "" || f.startsWith("tests/") || f.startsWith("lang/sample/") {
        continue
    }
    if covered.get(f, false) {
        continue
    }
    dump = os.popen(ALBIN + " --run=disable --bytecode-cache=disable -c " + f + " 2>&1", "r")
    res = ScanDump(dump)
    assert(res["srcs"].len > 0, "compiles with bytecode dump: " + f)
    filesScanned = filesScanned + 1
    if root == "" && res["srcs"][0].endsWith("/" + f) {
        s0 = res["srcs"][0]
        root = s0.slice(0, s0.len - f.len - 1)
    }
    for s : res["srcs"] {
        distinctSrc[s] = true
        if root != "" && s.startsWith(root + "/") {
            covered[s.slice(root.len + 1)] = true
        }
    }
    for h : res["hits"] {
        p = h.slice(0, h.find("|"))
        if !(root != "" && p.startsWith(root + "/tests/")) {
            hitsAll[h] = true
        }
    }
}

assert(filesScanned >= 5, "sweep covered enough entry files, got " + str(filesScanned))
assert(distinctSrc.keys().len >= 20, "sweep parsed enough modules, got " + str(distinctSrc.keys().len))
if hitsAll.keys().len > 0 {
    for h : hitsAll.keys() {
        <: %"  SHADOW: {h}"
    }
}
assert(hitsAll.keys().len == 0, "no extern-shadow sites in production code")

<: %"extern-shadow guard: {filesScanned} entries, {distinctSrc.keys().len} modules scanned"
<: "PASS: extern shadow bytecode guard"
