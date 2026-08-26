# Test fs error paths and type/arg mismatches - SPEC sec.12.3.6
# Updated to new SPEC semantics: type/count mismatches throw TypeError.
import fs

TMP = "/tmp/alang_fs_errors_test.txt"
fs.writeFile(TMP, "data")

try {
  fs.readFile(42)
  assert(false)
} catch e : TypeError {
}
try {
  fs.readFile(void)
  assert(false)
} catch e : TypeError {
}

# readBytes with non-string throws TypeError
try {
  fs.readBytes(42)
  assert(false)
} catch e : TypeError {
}

# writeFile with bad types throws TypeError
try {
  fs.writeFile(42, "x")
  assert(false)
} catch e : TypeError {
}
try {
  fs.writeFile(TMP, 42)
  assert(false)
} catch e : TypeError {
}

# exists with bad type throws TypeError
try {
  fs.exists(42)
  assert(false)
} catch e : TypeError {
}

# removeFile with bad type throws TypeError
try {
  fs.removeFile(42)
  assert(false)
} catch e : TypeError {
}

# rename with bad types throws TypeError
try {
  fs.rename(42, "x")
  assert(false)
} catch e : TypeError {
}

# copyFile with bad types throws TypeError
try {
  fs.copyFile(42, "x")
  assert(false)
} catch e : TypeError {
}

# mkDir with bad type throws TypeError
try {
  fs.mkDir(42)
  assert(false)
} catch e : TypeError {
}

# removeDir with bad type throws TypeError
try {
  fs.removeDir(42)
  assert(false)
} catch e : TypeError {
}

# listDir with bad type throws TypeError
try {
  fs.listDir(42)
  assert(false)
} catch e : TypeError {
}

# isDir/isFile with bad type throw TypeError
try {
  fs.isDir(42)
  assert(false)
} catch e : TypeError {
}
try {
  fs.isFile(42)
  assert(false)
} catch e : TypeError {
}

# size with bad type throws TypeError
try {
  fs.size(42)
  assert(false)
} catch e : TypeError {
}

# --- realpath throws TypeError on non-string arg ---
try {
  fs.realpath(42)
  assert(false, "realpath should throw on non-string arg")
} catch e : TypeError {
} catch e {
  assert(false, "realpath should throw TypeError, got: " + type(e).name)
}

# --- size on missing path throws FileNotFoundError; dir returns -1 ---
try {
  fs.size("/tmp/alang_fs_does_not_exist_xyz_12345")
  assert(false)
} catch e : FileNotFoundError {
} catch e {
  assert(false, "size missing should throw FileNotFoundError, got: " + type(e).name)
}
assert(fs.size("/tmp") == -1)

fs.removeFile(TMP)
print("test_fs_errors: PASS")
