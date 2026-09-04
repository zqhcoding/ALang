# SPEC 12.3.7 alignment guards: typed errors, no silent failures
import path
import os
import sys

# --- join: non-str arg -> TypeError ---
try {
  path.join("a", 42)
  assert(false)
} catch e : TypeError {
}
try {
  path.join()
  assert(false)
} catch e : TypeError {
}

# --- normalize: non-str -> TypeError ---
try {
  path.normalize(42)
  assert(false)
} catch e : TypeError {
}

# --- commonPath: fewer than 2 args -> TypeError (SPEC: count < 2) ---
try {
  path.commonPath("/a/b")
  assert(false)
} catch e : TypeError {
}
try {
  path.commonPath()
  assert(false)
} catch e : TypeError {
}
try {
  path.commonPath(42, "/a")
  assert(false)
} catch e : TypeError {
}

# --- format: present-but-non-string field -> ValueError ---
try {
  path.format({"dir": "/usr/local", "name": 42})
  assert(false, "format non-str field should throw ValueError")
} catch e : ValueError {
}
try {
  path.format({"base": [1, 2]})
  assert(false, "format non-str base should throw ValueError")
} catch e : ValueError {
}
try {
  path.format(42)
  assert(false)
} catch e : TypeError {
}

# --- expandUser: ~user expansion ---
if sys.platform == "windows" {
  try {
    path.expandUser("~someuser/file")
    assert(false, "~user on Windows should throw OSError")
  } catch e : OSError {
  }
} else {
  user = os.getEnv("USER")
  if user == void || user == "" {
    user = os.getEnv("LOGNAME")
  }
  if user != void && user != "" {
    expanded = path.expandUser("~" + user + "/docs")
    assert(expanded.contains("/docs"), "~user should expand to home, got: " + expanded)
    assert(!expanded.contains("~"), "~ should be replaced, got: " + expanded)
  }
  try {
    path.expandUser("~__no_such_user_xyz_9q/files")
    assert(false, "unknown user should throw OSError")
  } catch e : OSError {
  }
}

# --- expandUser: ~ in middle is not expanded ---
assert(path.expandUser("/usr/~u/file") == "/usr/~u/file")

print("test_path_spec_alignment: PASS")
