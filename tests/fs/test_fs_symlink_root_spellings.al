#!al
# Guard: destructive fs operations judge the link-root question on the
# spelling they act on, so spelled variants cannot slip a raw-spelling probe
# and reach the link's target through resolution. removeTree/removeDir and
# copyTree (as source or destination) refuse every spelling with the target
# untouched and the link alive; removeFile takes the LINK itself under every
# spelling and never touches the target. POSIX only: the fixture layout
# depends on symlink support.
import fs
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: symlink root spellings are POSIX-only; run on a POSIX host\n"
    exit(0)
}

HOME = os.getEnv("HOME")
assert(HOME != "", "fixture: HOME must be set for the tilde spelling")
BASE = HOME + "/alang_link_spellings"
TARGET = BASE + "/victim"
try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(TARGET, true, false)
fs.writeFile(TARGET + "/data.txt", "keep")

# The spellings: a tilde-rooted link, a trailing separator, a trailing dot
# segment, and a trailing dot-dot segment that lexically names the link.
TILDE_LINK = HOME + "/alang_link_spellings/link"
spellings = [TILDE_LINK, BASE + "/link/", BASE + "/link/.", BASE + "/link/x/.."]

function MkLink() {
  if fs.exists(BASE + "/link") {
    fs.removeFile(BASE + "/link")
  }
  assert(os.system("ln -sfn " + TARGET + " " + BASE + "/link") == 0, "fixture: ln setup failed")
}

for sp : spellings {
  # removeTree refuses; the target tree and the link survive.
  MkLink()
  threw = false
  try {
    fs.removeTree(sp)
  } catch e : OSError {
    threw = true
  }
  assert(threw, "removeTree must refuse the link spelling: " + sp)
  assert(fs.readFile(TARGET + "/data.txt") == "keep", "removeTree must not touch the target: " + sp)
  assert(fs.isLink(BASE + "/link"), "removeTree must leave the link alive: " + sp)

  # removeDir refuses; the target tree survives.
  threw = false
  try {
    fs.removeDir(sp)
  } catch e {
    threw = true
  }
  assert(threw, "removeDir must refuse the link spelling: " + sp)
  assert(fs.readFile(TARGET + "/data.txt") == "keep", "removeDir must not touch the target: " + sp)

  # copyTree refuses the link as source and as destination.
  threw = false
  try {
    fs.copyTree(sp, BASE + "/copied_src")
  } catch e : OSError {
    threw = true
  }
  assert(threw, "copyTree must refuse a link source spelling: " + sp)
  assert(fs.readFile(TARGET + "/data.txt") == "keep", "copyTree must not read through the spelling: " + sp)
  threw = false
  try {
    fs.copyTree(TARGET, sp)
  } catch e : OSError {
    threw = true
  }
  assert(threw, "copyTree must refuse a link destination spelling: " + sp)
  assert(fs.readFile(TARGET + "/data.txt") == "keep", "copyTree must not write through the spelling: " + sp)

  # removeFile takes the link itself under every spelling; the target stays.
  MkLink()
  threw = false
  try {
    fs.removeFile(sp)
  } catch e {
    threw = true
  }
  assert(!threw, "removeFile must take the link spelling itself: " + sp)
  assert(fs.readFile(TARGET + "/data.txt") == "keep", "removeFile must not touch the target: " + sp)
  assert(!fs.isLink(BASE + "/link"), "removeFile must remove the link entry: " + sp)
}

fs.removeTree(BASE)

<: "PASS: symlink root spelling matrix"
