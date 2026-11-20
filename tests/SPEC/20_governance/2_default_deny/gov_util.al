#!al
# Shared helper for the governance chapter: locate the interpreter binary
# and this directory (sys.executable self-introspection, no env vars).
import sys
import path

function SysExec() {
  return sys.executable
}

function EntryDir() {
  return path.dirName(sys.argv[0])
}
