#!al
# Guard: every path entry refuses input carrying an embedded NUL with a
# ValueError, mirroring the fs and os modules - a C-string truncation must
# never land the operation on the prefix path. format rejects the NUL in its
# dict fields for the same reason.

import path

nul = "a\x00b"
plain = "/tmp/x"

try {
  path.join("a", nul, "c")
  assert(false, "join must refuse a NUL component")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"join message: {e.message[0:60]}")
}

try {
  path.normalize(nul)
  assert(false, "normalize must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"normalize message: {e.message[0:60]}")
}

try {
  path.resolve(plain, nul)
  assert(false, "resolve must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"resolve message: {e.message[0:60]}")
}

try {
  path.relative(nul, plain)
  assert(false, "relative must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"relative message: {e.message[0:60]}")
}

try {
  path.dirName(nul)
  assert(false, "dirName must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"dirName message: {e.message[0:60]}")
}

try {
  path.baseName(nul)
  assert(false, "baseName must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"baseName message: {e.message[0:60]}")
}

try {
  path.extName(nul)
  assert(false, "extName must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"extName message: {e.message[0:60]}")
}

try {
  path.parse(nul)
  assert(false, "parse must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"parse message: {e.message[0:60]}")
}

try {
  path.isAbsolute(nul)
  assert(false, "isAbsolute must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"isAbsolute message: {e.message[0:60]}")
}

try {
  path.toSlash(nul)
  assert(false, "toSlash must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"toSlash message: {e.message[0:60]}")
}

try {
  path.fromSlash(nul)
  assert(false, "fromSlash must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"fromSlash message: {e.message[0:60]}")
}

try {
  path.expandUser(nul)
  assert(false, "expandUser must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"expandUser message: {e.message[0:60]}")
}

try {
  path.commonPath(plain, nul)
  assert(false, "commonPath must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"commonPath message: {e.message[0:60]}")
}

try {
  path.sameFile(nul, plain)
  assert(false, "sameFile must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"sameFile message: {e.message[0:60]}")
}

try {
  path.isLink(nul)
  assert(false, "isLink must refuse NUL")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"isLink message: {e.message[0:60]}")
}

try {
  path.format({"base": nul})
  assert(false, "format must refuse a NUL field")
} catch e : ValueError {
  assert(e.message.contains("NUL"), %"format message: {e.message[0:60]}")
}

# The NUL rejection must not alter the plain-input behavior.
assert(path.join("a", "b") == "a/b", "join still works without NULs")
assert(path.normalize("/a/../b") == "/b", "normalize still works without NULs")

print("path NUL rejection guard complete")
