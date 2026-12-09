#!al
# fs.copyTree copies interior symlinks AS links by default (the cp -R /
# rsync -a / Node fs.cp default): nothing outside the source tree is read,
# link cycles cannot arise, and dangling links are recreated as links.
# followLinks=true dereferences interior links instead - directory links
# expand into real directories with a cycle refusal scoped to the recursion
# path (diamond links expand twice, ancestor links refuse), file links copy
# their target's content. The quota pre-pass walks with its own bookkeeping,
# so quota + followLinks composes. The destination may not sit inside the
# source. POSIX only: the fixture layout depends on symlink support.
import fs
import os
import sys
import path

if sys.platform == "windows" {
    <: "SKIP: copyTree link semantics are POSIX-only; run on a POSIX host\n"
    exit(0)
}

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/copytree_follow_child.al"

BASE = "/tmp/alang_ctreelinks"
SRC = BASE + "/src"
DST = BASE + "/dst"
OUTSIDE = BASE + "/outside"

try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(SRC + "/nested/deep", true, false)
fs.mkDir(SRC + "/v2", true, false)
fs.writeFile(SRC + "/root.txt", "r")
fs.writeFile(SRC + "/nested/deep/leaf.txt", "l")
fs.writeFile(SRC + "/v2/shared.txt", "s")
fs.writeFile(OUTSIDE + ".txt", "o")
fs.mkDir(OUTSIDE, true, false)
fs.writeFile(OUTSIDE + "/inner.txt", "i")
assert(os.system("ln -sfn " + OUTSIDE + ".txt " + SRC + "/link_file") == 0, "ln setup failed")
assert(os.system("ln -sfn " + OUTSIDE + " " + SRC + "/link_dir") == 0, "ln setup failed")
assert(os.system("ln -sfn " + BASE + "/nowhere.txt " + SRC + "/link_dangling") == 0, "ln setup failed")
assert(os.system("ln -sfn " + SRC + "/v2 " + SRC + "/cur") == 0, "ln setup failed")
assert(os.system("ln -sfn " + SRC + "/v2 " + SRC + "/stable") == 0, "ln setup failed")

# 1) Default: links arrive as links; nothing outside the tree is copied.
fs.copyTree(SRC, DST)
assert(fs.readFile(DST + "/root.txt") == "r", "regular files must copy")
assert(fs.readFile(DST + "/nested/deep/leaf.txt") == "l", "nested files must copy")
assert(fs.isLink(DST + "/link_file"), "a file link must copy as a link")
assert(fs.isLink(DST + "/link_dir"), "a dir link must copy as a link")
assert(fs.isLink(DST + "/link_dangling"), "a dangling link must copy as a link")
assert(!fs.exists(DST + "/link_dangling"), "the dangling link stays dangling through the copy")
assert(fs.readBytes(OUTSIDE + ".txt").len == 1, "the link targets stay untouched outside the tree")
names = fs.listDir(DST)
expanded = false
for n : names {
  if n == "outside" {
    expanded = true
  }
}
assert(!expanded, "a followed dir must NOT be expanded by default")

# 2) followLinks=true: file links copy content, dir links expand. The
#    dangling link from shape 1 is removed first - a follow-mode copy cannot
#    materialize an absent target, which shape 2b pins.
fs.removeFile(SRC + "/link_dangling")
DST2 = BASE + "/dst2"
fs.copyTree(SRC, DST2, followLinks=true)
assert(!fs.isLink(DST2 + "/link_file") && fs.readFile(DST2 + "/link_file") == "o",
       "a file link must copy its target content when following")
assert(fs.isDir(DST2 + "/link_dir"), "a dir link must expand into a real directory when following")
assert(fs.readFile(DST2 + "/link_dir/inner.txt") == "i", "the expanded dir must carry its content")

# 2c) Diamond links (two links to one target) must each expand: the cycle
#     refusal is scoped to the current recursion path, not a global-once set.
DST3 = BASE + "/dst3"
fs.copyTree(SRC, DST3, followLinks=true)
assert(fs.isDir(DST3 + "/cur") && fs.readFile(DST3 + "/cur/shared.txt") == "s",
       "the first diamond arm must expand")
assert(fs.isDir(DST3 + "/stable") && fs.readFile(DST3 + "/stable/shared.txt") == "s",
       "the second diamond arm must expand too")

# 2b) Following a dangling link must fail (an absent target cannot be
#     materialized). Mid-walk failures leave a partial destination, matching
#     cp semantics; the fail-before-side-effect contract belongs to the
#     quota check, not to walk errors.
DG = BASE + "/dang"
fs.mkDir(DG, true, false)
assert(os.system("ln -sfn " + BASE + "/absent_target " + DG + "/d") == 0, "ln setup failed")
threw = false
try {
  fs.copyTree(DG, BASE + "/dang_copy", followLinks=true)
} catch e : OSError {
  threw = true
}
assert(threw, "following a dangling link must fail")
assert(fs.isDir(BASE + "/dang_copy") && fs.listDir(BASE + "/dang_copy").len == 0,
       "the dangling link itself must not be materialized in the destination")

# 3) Cycle refusal: a self-referencing link only loops when following. The
#    refusal reports a loop (message + errno) and does not expand the link
#    into the destination.
CYC = BASE + "/cyc"
fs.mkDir(CYC, true, false)
fs.writeFile(CYC + "/f.txt", "x")
assert(os.system("ln -sfn " + CYC + " " + CYC + "/self") == 0, "ln setup failed")
fs.copyTree(CYC, BASE + "/cyc_copy")
assert(fs.isLink(BASE + "/cyc_copy/self"), "the default copy must keep the cycle link as a link")
threw = false
loopMsg = false
loopErrno = false
try {
  fs.copyTree(CYC, BASE + "/cyc_copy2", followLinks=true)
} catch e : OSError {
  threw = true
  loopMsg = e.message.contains("loop")
  loopErrno = e.errno != 0
}
assert(threw, "following a self-referencing link must fail instead of recursing forever")
assert(loopMsg, "the cycle refusal must report a loop")
assert(loopErrno, "the cycle refusal must carry an errno")
assert(!fs.exists(BASE + "/cyc_copy2/self"), "the refused cycle must not expand the link in the destination")

# 4) The destination may not sit inside the source (it would recurse into
#    itself while copying).
threw = false
try {
  fs.copyTree(SRC, SRC + "/inside")
} catch e : OSError {
  threw = true
}
assert(threw, "a destination inside the source must fail")
assert(!fs.exists(SRC + "/inside"), "the refused copy must not create the destination")

# 5) Established contracts: non-empty dst refuses, empty dst merges,
#    missing src reports FileNotFoundError, and a FILE source refuses
#    before any destination side effect.
fs.mkDir(BASE + "/nonempty", true, false)
fs.writeFile(BASE + "/nonempty/x.txt", "x")
threw = false
try {
  fs.copyTree(SRC, BASE + "/nonempty")
} catch e : FileExistsError {
  threw = true
}
assert(threw, "a non-empty destination must refuse")
MERGE = BASE + "/merge"
fs.mkDir(MERGE, true, false)
fs.copyTree(SRC, MERGE)
assert(fs.readFile(MERGE + "/root.txt") == "r", "an empty destination must merge")
threw = false
try {
  fs.copyTree(BASE + "/missing_src", BASE + "/never")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "a missing source must report FileNotFoundError")
assert(!fs.exists(BASE + "/never"), "the failed copy must not create the destination")
threw = false
try {
  fs.copyTree(SRC + "/root.txt", BASE + "/file_src")
} catch e : NotADirectoryError {
  threw = true
}
assert(threw, "a file source must report NotADirectoryError")
assert(!fs.exists(BASE + "/file_src"), "the file-source refusal must not create the destination")

# 6) Quota interplay with follow mode: a follow-mode copy with a directory
#    link succeeds under a generous budget (the pre-pass must not poison the
#    copy's cycle bookkeeping), and an over-budget copy rejects BEFORE any
#    destination side effect.
QS = BASE + "/qsrc"
fs.mkDir(QS + "/v2", true, false)
fs.writeFile(QS + "/v2/g.txt", "zz")
assert(os.system("ln -sfn " + QS + "/v2 " + QS + "/one") == 0, "ln setup failed")
r = os.popen(%"{bin} --max-fs-bytes=10000 {child} 2>&1")
assert(r.find("CHILD-OK") >= 0, %"a follow-mode copy under a generous budget must pass, got: {r}")
assert(fs.readFile(BASE + "/qdst/one/g.txt") == "zz", "the followed link must expand under quota")
assert(fs.readFile(BASE + "/qdst/v2/g.txt") == "zz", "the real directory must copy under quota")
if fs.exists(BASE + "/qdst") {
  fs.removeTree(BASE + "/qdst")
}
r = os.popen(%"{bin} --max-fs-bytes=1 {child} 2>&1")
assert(r.find("BUDGET fs") >= 0, %"a follow-mode copy over budget must reject, got: {r}")
assert(!fs.exists(BASE + "/qdst"), "the over-budget rejection must leave no destination")

fs.removeTree(BASE)

<: "PASS: copyTree link semantics"
