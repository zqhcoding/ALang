#!al
# fs.copyFile edge scenarios: missing source, directory source, missing
# destination parent, directory destination, overwrite of an existing
# destination, same-source-destination identity, and a symlink source
# copying the target's content (POSIX symlink support required for the last
# shape).
import fs
import os
import sys

BASE = "/tmp/alang_copyfile_edges"
if sys.platform == "windows" {
  BASE = os.getEnv("TEMP") + "/alang_copyfile_edges"
}
if fs.exists(BASE) {
  fs.removeTree(BASE)
}
fs.mkDir(BASE + "/dir", true, false)
fs.writeFile(BASE + "/src.txt", "payload")

# 1) Missing source -> FileNotFoundError, no destination created.
threw = false
try {
  fs.copyFile(BASE + "/missing.txt", BASE + "/out.txt")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "missing source must throw FileNotFoundError")
assert(!fs.exists(BASE + "/out.txt"), "the failed copy must not create the destination")

# 2) Directory source -> IsADirectoryError (copyTree is the tool for dirs).
threw = false
try {
  fs.copyFile(BASE + "/dir", BASE + "/out2.txt")
} catch e : IsADirectoryError {
  threw = true
}
assert(threw, "a directory source must throw IsADirectoryError")

# 3) Destination in a missing parent -> FileNotFoundError.
threw = false
try {
  fs.copyFile(BASE + "/src.txt", BASE + "/nope/out.txt")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "a missing destination parent must throw FileNotFoundError")
assert(!fs.exists(BASE + "/nope"), "the failed copy must not create the parent chain")

# 4) Directory destination cannot be opened for writing.
threw = false
try {
  fs.copyFile(BASE + "/src.txt", BASE + "/dir")
} catch e {
  threw = true
}
assert(threw, "a directory destination must fail")
assert(fs.isDir(BASE + "/dir"), "the directory destination must survive")

# 5) An existing destination file is overwritten wholesale.
fs.writeFile(BASE + "/dst.txt", "old-and-longer")
fs.copyFile(BASE + "/src.txt", BASE + "/dst.txt")
assert(fs.readFile(BASE + "/dst.txt") == "payload", "the copy overwrites the destination")

# 6) Copying a file onto itself is refused BEFORE the destination opens -
#    the naive "wb"-then-read order would truncate the shared file to empty
#    (Python's SameFileError and GNU cp refuse the same shape). The refusal
#    is OSError(EINVAL) with a same-file message.
threw = false
sameMsg = false
sameErrno = false
try {
  fs.copyFile(BASE + "/src.txt", BASE + "/src.txt")
} catch e : OSError {
  threw = true
  sameMsg = e.message.contains("same file")
  sameErrno = e.errno == 22
}
assert(threw, "self-copy must be refused")
assert(sameMsg, "the same-file refusal must carry a same-file message")
assert(sameErrno, "the same-file refusal must carry errno 22 (EINVAL)")
assert(fs.readFile(BASE + "/src.txt") == "payload", "self-copy refusal preserves the content")

# 6b) The same-file refusal also holds through different spellings of one
#     path (relative vs absolute) and through a leaf symlink pointing at the
#     source itself.
threw = false
try {
  fs.copyFile(BASE + "/src.txt", BASE + "/dir/../src.txt")
} catch e : OSError {
  threw = true
}
assert(threw, "spelled-differently same-file copy must be refused too")
assert(fs.readFile(BASE + "/src.txt") == "payload", "content intact after the refusal")

# 6c) A hard-linked destination shares the source's inode under a different
#     path string: identity is the (st_dev, st_ino) pair, and the refusal
#     must leave the shared content intact under BOTH names. POSIX only
#     (hard links).
if sys.platform != "windows" {
  assert(os.system("ln -f " + BASE + "/src.txt " + BASE + "/hard.txt") == 0, "ln setup failed")
  threw = false
  try {
    fs.copyFile(BASE + "/src.txt", BASE + "/hard.txt")
  } catch e : OSError {
    threw = true
  }
  assert(threw, "a hard-linked destination must be refused as the same file")
  assert(fs.readFile(BASE + "/src.txt") == "payload", "the hard-link refusal preserves the source")
  assert(fs.readFile(BASE + "/hard.txt") == "payload", "the hard-link refusal preserves the linked name")
}

# 6d) Error classification stays stable at the same path: a missing source
#     reports FileNotFoundError and a directory source reports
#     IsADirectoryError (the same-file check must not shadow them).
threw = false
try {
  fs.copyFile(BASE + "/missing.txt", BASE + "/missing.txt")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "a missing same-path source must report FileNotFoundError")
threw = false
try {
  fs.copyFile(BASE + "/dir", BASE + "/dir")
} catch e : IsADirectoryError {
  threw = true
}
assert(threw, "a directory same-path source must report IsADirectoryError")

# 7) A symlink source copies the target's content (the link is not carried).
if sys.platform != "windows" {
  assert(os.system("ln -sfn " + BASE + "/src.txt " + BASE + "/link.txt") == 0, "ln setup failed")
  fs.copyFile(BASE + "/link.txt", BASE + "/via_link.txt")
  assert(fs.readFile(BASE + "/via_link.txt") == "payload", "a symlink source copies the target content")
  assert(!fs.isLink(BASE + "/via_link.txt"), "the copy is a regular file, not a link")
}

# 8) A failed destination close fails the copy: a small payload lands on
#    disk at fclose time, and /dev/full turns that close into ENOSPC - the
#    copy must report the error instead of a fake success over an empty
#    destination. Linux only (the sink device does not exist elsewhere).
if sys.platform == "linux" {
  threw = false
  try {
    fs.copyFile(BASE + "/src.txt", "/dev/full")
  } catch e : OSError {
    threw = true
  }
  assert(threw, "a failed destination close must fail the copy (ENOSPC)")
}

fs.removeTree(BASE)

<: "PASS: copyFile edges"
