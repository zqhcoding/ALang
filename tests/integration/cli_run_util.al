#!al
# Shared helpers for the integration category: locate the interpreter binary
# and this directory without embedding absolute paths.
import sys
import path

function SysExec() {
  return sys.executable
}

function EntryDir() {
  return path.dirName(sys.argv[0])
}
