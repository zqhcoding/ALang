#!al
# Guard: a checkout copied to a new location, caches included, keeps working.
# Each .alc cache entry anchors to the absolute source path recorded when it
# was built, so after the copy the loader must reject the stale anchor,
# recompile under the new root, and record the new path in a fresh cache.
# A reuse-the-stale-path bug would make the moved tree load bytes compiled
# for the original tree or fail outright.
import fs
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
  binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_moved_" + str(os.pid()))
srcRoot = path.join(scratch, "tree_a")
dstRoot = path.join(scratch, "tree_b")
if fs.exists(scratch) {
  fs.removeTree(scratch)
}
fs.mkDir(scratch)
fs.mkDir(srcRoot)
fs.writeFile(srcRoot + "/mylib.al", "function Value() {\n    return 20\n}\n")
fs.writeFile(srcRoot + "/main.al", "import mylib\nassert(mylib.Value() == 20, \"module value\")\n<: \"MOVED-OK\"")

failures = ""
try {
  # Build at the original location; this writes the .alc cache beside main.al.
  r1 = os.popen("\"" + exe + "\" \"" + srcRoot + "/main.al\"", "r")
  if r1.find("MOVED-OK") < 0 {
    failures += "the original-tree run broke, got: " + r1 + "; "
  }
  assert(fs.exists(path.join(srcRoot, ".alc")), "the original tree must own an .alc cache")

  # Move the whole tree, caches included, to a sibling root.
  fs.copyTree(srcRoot, dstRoot)

  # First run from the moved tree: the stale anchor must force a recompile.
  r2 = os.popen("\"" + exe + "\" \"" + dstRoot + "/main.al\"", "r")
  if r2.find("MOVED-OK") < 0 {
    failures += "the moved-tree first run broke, got: " + r2 + "; "
  }

  # The recompile must have left a cache under the new root, and its entries
  # must differ from the copied ones: the rewritten headers carry the new
  # absolute source paths, so byte equality would mean the stale anchors were
  # silently reused instead of rejected.
  assert(fs.exists(path.join(dstRoot, ".alc")), "the moved tree must rebuild its .alc cache")
  srcMainCache = fs.readBytes(path.join(srcRoot, ".alc", "main.alc"))
  dstMainCache = fs.readBytes(path.join(dstRoot, ".alc", "main.alc"))
  srcLibCache = fs.readBytes(path.join(srcRoot, ".alc", "mylib.alc"))
  dstLibCache = fs.readBytes(path.join(dstRoot, ".alc", "mylib.alc"))
  assert(str(srcMainCache) != str(dstMainCache), "the main cache entry must be rewritten for the new path")
  assert(str(srcLibCache) != str(dstLibCache), "the module cache entry must be rewritten for the new path")

  # Second run loads the rebuilt cache and must still be correct.
  r3 = os.popen("\"" + exe + "\" \"" + dstRoot + "/main.al\"", "r")
  if r3.find("MOVED-OK") < 0 {
    failures += "the moved-tree cached re-run broke, got: " + r3 + "; "
  }
} finally {
  fs.removeTree(scratch)
}

assert(failures == "", failures)
<: "PASS: moved checkout keeps working with its caches"
